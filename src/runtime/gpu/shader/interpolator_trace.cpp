// SPDX-License-Identifier: MIT
// What each interpolator of a vertex shader is made of (ShaderInfo::interpolator_sources): a taint walk over the
// exec clauses in order. A register holds the union of what its value came from: bit k = the attribute of vertex
// fetch k, kInterpolatorVaries = anything else, 0 = constants only. It only has to be right in one direction: more
// bits than needed are allowed, fewer are not. So a write that may not happen (a predicate, a condition, part of a
// register) adds to what the register had, and shaders with loops, calls, jumps or relative registers are not walked.
#include "runtime/gpu/shader/translator_internal.h"

namespace lr::gpu::shader::detail {
namespace {

struct Taint {
  std::array<uint64_t, kMaxTemps> temp{};
  uint64_t ps = 0;  // the previous scalar result
  uint64_t a0 = 0;
  uint64_t p0 = 0;
  bool index_in_r0 = true;  // r0.x still holds the vertex index: nothing has written r0
};

void write(Taint& t, uint32_t reg, uint64_t value, bool whole) {
  if (reg >= kMaxTemps) return;
  t.temp[reg] = whole ? value : t.temp[reg] | value;
  if (reg == 0) t.index_in_r0 = false;
}

uint64_t source(const Taint& t, const AluSource& s, const AluInstr& a) {
  if (s.is_temp) return s.reg < kMaxTemps ? t.temp[s.reg] : kInterpolatorVaries;
  return s.const_relative && a.a0_rel ? t.a0 : 0;  // aL outside a loop is 0
}

void alu(Taint& t, const AluInstr& a, bool conditional, ShaderInfo& info) {
  const uint64_t pred = a.predicated || conditional ? t.p0 : 0;
  const bool certain = !a.predicated && !conditional;
  const bool vector_runs = vector_unit_runs(a), scalar_runs = scalar_unit_runs(a);
  uint64_t v = pred, s = pred;
  if (vector_runs)
    for (uint32_t i = 0; i < vector_op_source_count(a.vector_op); ++i) v |= source(t, a.src[i], a);
  if (scalar_runs) {
    if (scalar_op_reads_ps(a.scalar_op)) s |= t.ps;
    if (scalar_op_operand_count(a.scalar_op) > 0) {
      s |= source(t, a.src[2], a);
      if (scalar_op_is_const(a.scalar_op)) s |= t.temp[a.scalar_const_temp % kMaxTemps];
    }
  }
  // Both units read before either writes.
  if (a.export_data) {
    if (a.vector_dest < info.interpolator_sources.size()) {
      if (a.export_vector_mask) info.interpolator_sources[a.vector_dest] |= v;
      if (a.export_scalar_mask) info.interpolator_sources[a.vector_dest] |= s;
    }
  } else {
    const bool both = a.vector_write_mask && a.scalar_write_mask && a.scalar_dest == a.vector_dest;
    if (a.vector_write_mask) write(t, a.vector_dest, v, certain && a.vector_write_mask == 0xF);
    if (a.scalar_write_mask) write(t, a.scalar_dest, s, certain && a.scalar_write_mask == 0xF && !both);
  }
  const auto set = [&](uint64_t& state, uint64_t value) { state = certain ? value : state | value; };
  if (vector_runs && a.vector_op == VectorOp::MaxA) set(t.a0, v);
  if (vector_runs && a.vector_op >= VectorOp::PredSetEqPush && a.vector_op <= VectorOp::PredSetGePush) set(t.p0, v);
  if (scalar_runs) {
    if (a.scalar_op != ScalarOp::RetainPrev) set(t.ps, s);
    if (a.scalar_op == ScalarOp::MovA || a.scalar_op == ScalarOp::MovAFloor) set(t.a0, s);
    if (a.scalar_op >= ScalarOp::PredSetEq && a.scalar_op <= ScalarOp::PredSetRestore) set(t.p0, s);
  }
}

void fetch(Taint& t, const FetchInstr& f, bool conditional, ShaderInfo& info) {
  if (!fetch_writes_dest(f)) return;
  const bool certain = !f.predicated && !conditional;
  uint64_t value = certain ? 0 : t.p0;
  // An attribute only when the record read is the vertex's own: indexed by the untouched r0.x.
  const bool own_record = f.op == FetchOp::VertexFetch && f.src_reg == 0 && !f.src_rel && f.index_component == 0 &&
                          t.index_in_r0;
  const uint32_t words = own_record ? vertex_format_words(f.format) : 0;
  if (words != 0 && info.attributes.size() < 63) {
    value |= uint64_t{1} << info.attributes.size();
    info.attributes.push_back({f.slot, f.offset, f.stride, words});
  } else {
    value |= kInterpolatorVaries;
  }
  bool whole = certain;
  for (uint32_t i = 0; i < 4; ++i)
    if (((f.dst_swizzle >> (3 * i)) & 7) == kFetchSwizzleKeep) whole = false;
  write(t, f.dst_reg, value, whole);
}

}  // namespace

void trace_interpolators(const Program& program, ShaderInfo& info) {
  if (program.has_jumps_calls_or_loops || program.uses_relative_temps) {
    info.interpolator_sources.fill(kInterpolatorVaries);
    return;
  }
  Taint t;
  t.temp[0] = kInterpolatorVaries;  // r0.x: the vertex index
  bool may_have_ended = false;      // a conditional exec end: what follows may not run
  for (const CfInstr& c : program.cf) {
    if (!is_exec(c.op)) continue;
    // Anything but a plain exec runs under a predicate or a bool constant.
    const bool conditional = may_have_ended || (c.op != CfOp::Exec && c.op != CfOp::ExecEnd);
    for (uint32_t k = 0; k < c.count; ++k) {
      const uint32_t slot = c.address + k;
      if (slot >= program.slots.size()) break;
      if (const auto* a = std::get_if<AluInstr>(&program.slots[slot]))
        alu(t, *a, conditional, info);
      else
        fetch(t, std::get<FetchInstr>(program.slots[slot]), conditional, info);
    }
    if (c.op == CfOp::ExecEnd && !may_have_ended) break;
    if (is_exec_end(c.op)) may_have_ended = true;
  }
}

}  // namespace lr::gpu::shader::detail
