// SPDX-License-Identifier: MIT
// Internal to the translator (translator*.cpp): the Translator class every part of the translation adds to. Not
// staged API; nothing outside src/runtime/gpu/shader/translator*.cpp includes it.
//
// How a module is built (Translator::run, translator.cpp):
//   1. declare: types, the contract globals (push constants, buffer structs), the stage interface
//      (translator_export.cpp), the register array;
//   2. main's entry block: the buffer pointers (load_contract_pointers), the register array and export variables set
//      to zero, the stage prologue (VS r0.x = vertex index; PS r0..r15 from the interpolators, param_gen);
//   3. emit_control_flow() (translator_cf.cpp): the CF state in the entry block (p0, the loop/call stacks, pc), then
//      the CF program (straight-line blocks or the pc-switch loop), which runs exec clauses through
//      emit_alu()/emit_fetch(); the current block afterwards is the one the program leaves through;
//   4. the stage epilogue (translator_export.cpp): exports to outputs, position transform, alpha test, final kill.
// Values that must dominate every later block (buffer pointers, CF state) are made in step 2/3, so the CF can put
// the clauses in any blocks.
//
// Fetches: emit_fetch (translator_fetch.cpp): vertex fetch (15.8) and texture fetch (15.9). A predicated fetch
// evaluates unconditionally and merges with OpSelect on pred_matches(). What it cannot translate is reported with
// unsupported().
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/result.h"
#include "runtime/gpu/shader/contract.h"
#include "runtime/gpu/shader/ir.h"
#include "runtime/gpu/shader/spirv_builder.h"
#include "runtime/gpu/shader/translator.h"

namespace lr::gpu::shader::detail {

// Temporaries an instruction reads or writes, as the decoder counts them (only the sources the issued ops read).
struct TempUse {
  std::bitset<kMaxTemps> absolute;
  bool relative = false;
};
TempUse referenced_temps(const Program& program);
// Fills ShaderInfo::attributes and interpolator_sources of a vertex shader (interpolator_trace.cpp).
void trace_interpolators(const Program& program, ShaderInfo& info);
// Dwords of one element of a vertex format; 0 for a format the translator does not fetch (translator_fetch.cpp).
uint32_t vertex_format_words(uint32_t format);

// The components an ALU instruction writes with each unit's result (the export masks on an export).
inline uint32_t vector_result_mask(const AluInstr& a) {
  return a.export_data ? a.export_vector_mask : a.vector_write_mask;
}
inline uint32_t scalar_result_mask(const AluInstr& a) {
  return a.export_data ? a.export_scalar_mask : a.scalar_write_mask;
}
// Whether the vector unit runs: it writes something or has a side effect (predicate push, kill, a0).
inline bool vector_unit_runs(const AluInstr& a) {
  return vector_result_mask(a) != 0 || vector_op_has_side_effect(a.vector_op);
}
// Whether the scalar unit runs: every op but RETAIN_PREV runs whatever its write mask, because its result becomes the
// previous scalar result `ps` (as in Xenia); RETAIN_PREV only when it writes ps somewhere.
inline bool scalar_unit_runs(const AluInstr& a) {
  return a.scalar_op != ScalarOp::RetainPrev || scalar_result_mask(a) != 0;
}
// Whether the scalar op reads ps.
inline bool scalar_op_reads_ps(ScalarOp op) {
  return op == ScalarOp::AddPrev || op == ScalarOp::MulPrev || op == ScalarOp::MulPrev2 || op == ScalarOp::SubPrev ||
         op == ScalarOp::RetainPrev;
}

class Translator {
 public:
  Translator(const Program& program, const TranslateOptions& options);
  Result<TranslatedShader> run();

  // --- errors ---
  // "instruction <index> (<kind>): <what> is not supported"
  static Error unsupported(uint32_t index, std::string_view kind, std::string_view what);
  static Error internal(std::string_view what);
  // For helpers that return an Id: keeps the first internal error, which run() returns once emission ends.
  void record_internal(std::string_view what);

  bool is_vs() const { return program_.stage == ShaderStage::Vertex; }

  // --- types, constants, globals (translator.cpp) ---
  struct Types {
    Id void_ = 0, bool_ = 0, f32 = 0, u32 = 0, i32 = 0, vec2 = 0, vec4 = 0, bvec4 = 0, uvec2 = 0, uvec4 = 0, ivec4 = 0;
  };
  Id const_f(float v) { return b_.constant_f32(v); }
  Id const_u(uint32_t v) { return b_.constant_u32(v); }
  Id const_vec4(float x, float y, float z, float w);
  // A global variable, added to the entry point's interface.
  Id global_var(spv::StorageClass storage, Id type, std::string_view name);
  Id glsl(Id result_type, uint32_t glsl_std_450_op, std::initializer_list<Id> operands) {
    return b_.ext_inst(result_type, glsl_std_450_op, operands);
  }
  Id extract(Id composite, uint32_t component, Id type = 0);

  // --- the contract (translator.cpp) ---
  void declare_contract();
  void load_contract_pointers();             // main's entry block
  Id load_float_constant(Id index);          // this stage's c<index> (index: a u32 value)
  Id load_shared(uint32_t contract_offset);  // a scalar or float4 member of the shared block, by its offset
  // Element `index` (a constant < 32) of a uint array member of the shared block (bools, loops, index tables).
  Id load_shared_u32(uint32_t contract_offset, uint32_t index);

  // --- registers (translator.cpp) ---
  Id reg_ptr(Id index);  // index: a u32 value < reg_count_
  Id load_reg(uint32_t index) { return b_.op(spv::OpLoad, t_.vec4, {reg_ptr(const_u(index))}); }
  // `value` where bit i of `mask` is set, `old_value` elsewhere.
  Id merge_masked(Id old_value, Id value, uint32_t mask);
  void store_reg_masked(uint32_t index, Id value, uint32_t mask);
  void store_reg_masked_at(Id index, Id value, uint32_t mask);  // index: a u32 value < reg_count_
  // r<reg> or, with `relative`, r[aL + reg]: the u32 register index (relative ones clamped to 0..kMaxTemps-1).
  Id temp_index(uint32_t reg, bool relative);

  // --- kill (PS) ---
  // ORs `condition` into the killed flag; main ends with OpKill when it is set (never a mid-shader OpKill, so later
  // fetches keep their derivatives).
  void kill_if(Id condition);

  // --- control flow (translator_cf.cpp) ---
  // The CF state (p0, the loop and call stacks, pc) in main's entry block, then the program: straight-line structured
  // blocks without jumps, calls or loops, otherwise the pc-switch loop. The epilogue follows in the current block.
  Result<void> emit_control_flow();
  Result<void> emit_exec_clause(uint32_t cf_index, const CfInstr& c);
  // `body` inside `if (cond) { ... }` (a selection construct); the current block is the merge block afterwards.
  template <class Body>
  Result<void> emit_if(Id cond, Body&& body) {
    const Id then_block = b_.new_block();
    const Id merge = b_.new_block();
    b_.selection_merge(merge);
    b_.branch_conditional(cond, then_block, merge);
    b_.set_block(then_block);
    LR_TRY(body());
    b_.branch(merge);
    b_.set_block(merge);
    return {};
  }
  Id pred_matches(bool condition);  // p0 == condition (for predicated instructions; fetches merge with OpSelect)
  Id bool_matches(uint32_t bool_index, bool condition);  // bool constant == condition
  Id current_al();                                       // aL (i32)

  // --- ALU (translator_alu.cpp) ---
  // What a unit produces: its result (0 when the unit does not run), and the new p0 (vector PRED_SET*_PUSH, scalar
  // PRED_SET*) and a0 (MAXA, MOVA*), which emit_alu_unpredicated stores once the instruction's register writes are
  // done (0 = unchanged).
  struct UnitResult {
    Id value = 0, p0 = 0, a0 = 0;
  };
  // translator.cpp: sets uses_a0_ / uses_al_constants_ / uses_ps_ from the sources and ops the running units use.
  void scan_alu_state();
  void declare_alu_state();  // main's entry block: a0 and ps when the program uses them
  Result<void> emit_alu(uint32_t slot, const AluInstr& a);  // predicated instructions run under an emit_if
  Result<void> emit_alu_unpredicated(uint32_t slot, const AluInstr& a);
  Result<UnitResult> emit_vector_op(uint32_t slot, const AluInstr& a);  // value: a vec4
  Result<UnitResult> emit_scalar_op(uint32_t slot, const AluInstr& a);  // value: a float
  // Source i after relative addressing, swizzle, abs and negate (a vec4).
  Result<Id> load_source(uint32_t slot, const AluInstr& a, uint32_t i);
  // c[index + aL] or c[index + a0]: 0 when the sum is outside 0..255.
  Id load_relative_constant(const AluInstr& a, uint32_t reg);
  // A float add, sub, mul, div, negate or vector-times-scalar, decorated NoContraction: the driver may not fuse it
  // (into an FMA), so the same microcode gives the same bits in every pipeline (as Xenia does).
  Id arith(spv::Op opcode, Id type, std::initializer_list<Id> operands);
  // The Xenos product a * b: +0 where either factor is 0 (even 0 * inf or NaN), except in the components of
  // `identical` (a bit mask), where both factors are the same operand and IEEE multiplication already agrees.
  Id xenos_mul(Id a, Id b, uint32_t identical);
  Id xenos_mul_f32(Id a, Id b, bool identical);  // the same for two floats

  // --- fetch (translator_fetch.cpp; vertex fetch Task 15.8, texture fetch Task 15.9) ---
  Result<void> emit_fetch(uint32_t slot, const FetchInstr& f);
  Result<void> emit_vertex_fetch(uint32_t slot, const FetchInstr& f);
  Result<void> emit_texture_fetch(uint32_t slot, const FetchInstr& f);  // tfetch
  Result<void> emit_texture_op(uint32_t slot, const FetchInstr& f);     // setTexLOD, setGradients*, getGradients
  void declare_fetch_contract();       // the vertex-fetch table and vertex data pointer types (vfetch shaders only)
  void load_fetch_table_pointer();     // main's entry block: the table pointer and the mini-fetch base
  void declare_texture_state();        // main's entry block: the register LOD and gradients (when set by the shader)
  // The texture heap (kSetTexture2D / 3D / Cube) or the sampler heap (kSetSamplers), declared on first use.
  Id texture_heap(uint32_t set);
  Id heap_element_type(uint32_t set);  // the image type of a texture heap, or the sampler type
  // The descriptor of fetch constant `const_index` (< 32) in heap `set`, through the shared block's index table.
  Id load_heap_descriptor(uint32_t set, uint32_t const_index);
  // The destination swizzle (x..w, 0, 1 or keep per component) of `fetched` into the fetch's destination register;
  // with `predicate` (non-zero), merged with OpSelect so the old value stays where it is false.
  void store_fetch_result(const FetchInstr& f, Id fetched, Id predicate);
  // The coordinate operand of a texture instruction: component i (< 3) is the source register's component
  // (src_swizzle >> 2i) & 3.
  std::array<Id, 3> texture_operand(const FetchInstr& f);

  // --- stage interface and exports (translator_export.cpp) ---
  void declare_stage_interface();
  void emit_stage_prologue();  // after the registers are zeroed
  // An ALU export: `vector_result` / `scalar_result` are 0 when the instruction does not issue them.
  Result<void> emit_export(uint32_t slot, const AluInstr& a, Id vector_result, Id scalar_result);
  void emit_stage_epilogue();

  // --- state ---
  const Program& program_;
  const TranslateOptions& options_;
  SpirvBuilder b_;
  Types t_;
  ShaderInfo info_;
  std::vector<Id> interface_;
  TempUse temps_;

  uint32_t reg_count_ = 1;  // max(temp_count, 1)
  Id regs_ = 0;             // Function vec4[reg_count_]
  Id reg_array_type_ = 0;

  // contract
  Id push_block_ = 0;      // PushConstant variable
  Id consts_ptr_type_ = 0;  // PhysicalStorageBuffer pointer to { vec4[256] }
  Id shared_ptr_type_ = 0;  // PhysicalStorageBuffer pointer to the shared block struct
  Id consts_ = 0;           // this stage's float constants (pointer value, entry block)
  Id shared_ = 0;           // the shared block (pointer value, entry block)
  // vertex fetch (0 unless the program has a vfetch)
  Id fetch_table_ptr_type_ = 0;  // PhysicalStorageBuffer pointer to { entry[96] }
  Id vertex_data_ptr_type_ = 0;  // PhysicalStorageBuffer pointer to { uint[] }
  Id fetch_table_ = 0;           // the table (pointer value, entry block)
  Id vfetch_base_ = 0;           // Function i32: index * stride of the last full vfetch (mini fetches reuse it)
  // texture fetch (Task 15.9)
  std::array<Id, 4> heaps_{};  // UniformConstant runtime arrays, by set (0 = not declared)
  Id tex_lod_ = 0;             // Function f32: the register LOD (setTexLOD); 0 when the shader never sets it
  Id grad_h_ = 0, grad_v_ = 0;  // Function vec4: the register gradients (setGradientsH/V); 0 when never set
  std::vector<std::pair<uint32_t, Id>> shared_members_;  // (contract offset, member type) in member order

  // exports: Function vec4 variables, by export register (0 = the register is never exported)
  std::array<Id, 64> export_vars_{};
  // stage interface
  std::array<Id, kInterpolatorLocations> interpolators_{};  // VS outputs / PS inputs (0 = not declared)
  std::array<Id, kExportColorCount> color_outputs_{};
  Id position_out_ = 0, point_size_out_ = 0, vertex_index_in_ = 0;
  Id depth_out_ = 0, frag_coord_in_ = 0, front_facing_in_ = 0, point_coord_in_ = 0;
  Id killed_ = 0;      // PS: Function bool, 0 when nothing can kill
  Id spec_alpha_ = 0;  // PS: spec constant 0
  Id spec_scale_ = 0;  // PS with param_gen: spec constant 1 (the internal resolution scale, in halves)

  // control flow state (Function variables, set in main's entry block; see translator_cf.cpp)
  Id p0_ = 0;           // bool predicate
  Id al_stack_ = 0;     // ivec4: x = aL, yzw = the saved aL of the enclosing loops (0 without loops or relative temps)
  Id loop_counts_ = 0;  // uvec4: x = iterations left in the innermost loop, yzw = the enclosing loops
  Id call_stack_ = 0;   // uvec4: x = the latest return address (a CF index)
  Id call_depth_ = 0;   // u32: 0..4
  Id pc_ = 0;           // u32: the next CF index, kPcEnd when the shader is done
  Id backward_ = 0;     // u32: backward branches taken (kCfBackwardBranchCap)
  Id ended_ = 0;        // straight-line form only: a conditional exec_end ended the shader
  Id a0_ = 0;           // i32 address register (0 when the program never uses it)
  Id ps_ = 0;           // f32 previous scalar result (0 when no op reads it)
  bool uses_a0_ = false;            // MAXA, MOVA*, or an a0-relative constant
  bool uses_ps_ = false;            // a *_PREV op or RETAIN_PREV runs
  bool uses_al_constants_ = false;  // an aL-relative constant (aL is declared even without loops)
  std::optional<Error> internal_error_;  // see record_internal()
};

}  // namespace lr::gpu::shader::detail
