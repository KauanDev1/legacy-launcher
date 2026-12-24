// SPDX-License-Identifier: MIT
// The guest's sockets (runtime/kernel/sockets.h) as Winsock calls. Every NetDll_* import takes the calling module in r3. A call
// that fails returns SOCKET_ERROR and leaves why for WSAGetLastError, per thread. Semantics follow Winsock and Xenia's
// xam_net.cc (reference only, no code copied).
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/online.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/sockets.h"
#include "runtime/kernel/threads.h"

namespace lr::kernel {
using lr::runtime::be;

namespace {

using U32Ptr = GuestPtr<be<uint32_t>>;
using BytePtr = GuestPtr<uint8_t>;

constexpr uint32_t kSocketError = 0xFFFFFFFF;
constexpr uint32_t kPeek = 2;

thread_local uint32_t t_wsa_error = kWsaENetDown;  // until the network is there

uint32_t done(uint32_t error, uint32_t result = 0) {
  if (error == 0) return result;
  t_wsa_error = error;
  return kSocketError;
}
Sockets& sockets() { return kernel().online().sockets(); }
bool on() { return kernel().online().on(); }

// sockaddr_in: family +0, port +2, address +4, all as on the wire.
std::optional<SocketAddress> address_at(const GuestCall& c, uint32_t p) {
  if (!BytePtr{p}.valid_range(8)) return std::nullopt;
  return SocketAddress{*U32Ptr{p + 4}.get(c.base), *GuestPtr<be<uint16_t>>{p + 2}.get(c.base)};
}
void put_address(const GuestCall& c, uint32_t p, U32Ptr size, SocketAddress a) {
  if (!BytePtr{p}.valid_range(16)) return;
  std::memset(c.base + p, 0, 16);
  *GuestPtr<be<uint16_t>>{p}.get(c.base) = uint16_t{2};
  *GuestPtr<be<uint16_t>>{p + 2}.get(c.base) = a.port;
  *U32Ptr{p + 4}.get(c.base) = a.ip;
  if (size.valid_range(4)) *size.get(c.base) = 16u;
}
// WSABUF[count]: size +0, address +4.
std::optional<std::vector<GuestBuffer>> buffers_at(const GuestCall& c, U32Ptr p, uint32_t count) {
  if (count == 0 || count > 64 || !p.valid_range(count * 8)) return std::nullopt;
  std::vector<GuestBuffer> out;
  for (uint32_t i = 0; i < count; ++i) out.push_back({p.get(c.base)[i * 2 + 1], p.get(c.base)[i * 2]});
  return out;
}

uint32_t receive(GuestCall& c, uint32_t s, uint32_t buffer, uint32_t size, uint32_t flags, uint32_t from, U32Ptr from_size) {
  const GuestBuffer b{buffer, size};
  Sockets::Received got;
  const uint32_t error = sockets().receive(s, {&b, 1}, (flags & kPeek) != 0, got);
  if (error == 0 || error == kWsaEMsgSize) put_address(c, from, from_size, got.from);
  return done(error, got.bytes);
}

uint32_t send(GuestCall& c, uint32_t s, uint32_t buffer, uint32_t size, std::optional<SocketAddress> to) {
  if (size > 65000) return done(kWsaEMsgSize);
  if (size != 0 && !BytePtr{buffer}.valid_range(size)) return done(kWsaEFault);
  return done(sockets().send(s, {c.base + buffer, size}, to), size);
}

uint32_t receive_buffers(GuestCall& c, uint32_t s, U32Ptr buffers, uint32_t count, U32Ptr received, U32Ptr flags, uint32_t from,
                         U32Ptr from_size, uint32_t overlapped, uint32_t routine) {
  auto b = buffers_at(c, buffers, count);
  if (!b) return done(kWsaEFault);
  if (overlapped == 0) {
    Sockets::Received got;
    const uint32_t error = sockets().receive(s, *b, flags.valid_range(4) && (*flags.get(c.base) & kPeek) != 0, got);
    if (error == 0 || error == kWsaEMsgSize) {
      put_address(c, from, from_size, got.from);
      if (received.valid_range(4)) *received.get(c.base) = got.bytes;
    }
    return done(error);
  }
  Sockets::Pending p{std::move(*b), received.addr, from, from_size.addr, overlapped, routine, nullptr};
  if (GuestThread* t = current_thread(); t != nullptr) p.thread = std::static_pointer_cast<GuestThread>(t->shared_from_this());
  return done(sockets().receive_later(s, std::move(p)));
}

uint32_t send_buffers(GuestCall& c, uint32_t s, U32Ptr buffers, uint32_t count, U32Ptr sent, std::optional<SocketAddress> to,
                      uint32_t overlapped, uint32_t routine) {
  const auto b = buffers_at(c, buffers, count);
  if (!b) return done(kWsaEFault);
  std::vector<uint8_t> data;
  for (const GuestBuffer& g : *b) {
    if (g.size > 65000 || data.size() + g.size > 65000) return done(kWsaEMsgSize);
    if (g.size != 0 && !BytePtr{g.data}.valid_range(g.size)) return done(kWsaEFault);
    data.insert(data.end(), c.base + g.data, c.base + g.data + g.size);
  }
  const uint32_t error = sockets().send(s, data, to);
  if (error != 0) return done(error);
  const auto size = static_cast<uint32_t>(data.size());
  if (sent.valid_range(4)) *sent.get(c.base) = size;
  if (U32Ptr{overlapped}.valid_range(20)) {  // it is gone already
    *U32Ptr{overlapped + 4}.get(c.base) = size;
    *U32Ptr{overlapped}.get(c.base) = 0u;
    const uint32_t event = *U32Ptr{overlapped + 0x10}.get(c.base);
    if (routine != 0 && current_thread() != nullptr) current_thread()->queue_apc({routine, 0, size, overlapped});
    else if (const auto obj = kernel().objects().get(event); obj && obj->kind() == ObjectKind::Event && obj->guest_header() != 0)
      kernel().dispatcher().set_event(obj->guest_header());
  }
  return 0;
}

}  // namespace

namespace exports {

uint32_t NtCreateEvent(GuestCall& c, GuestPtr<be<uint32_t>> handle_out, uint32_t attributes, uint32_t event_type, uint32_t initial_state);
uint32_t NtSetEvent(GuestCall& c, uint32_t handle, GuestPtr<be<uint32_t>> previous);
uint32_t NtClearEvent(GuestCall& c, uint32_t handle);
uint32_t NtWaitForMultipleObjectsEx(GuestCall& c, uint32_t count, GuestPtr<be<uint32_t>> handles, uint32_t wait_type, uint32_t wait_mode,
                                    uint32_t alertable, GuestPtr<be<int64_t>> timeout);

uint32_t NetDll_WSAGetLastError(uint32_t /*caller*/) { return t_wsa_error; }
void NetDll_WSASetLastError(uint32_t /*caller*/, uint32_t error) { t_wsa_error = error; }

// socket(caller, family, type, protocol): only datagrams (type 2).
uint32_t NetDll_socket(uint32_t /*caller*/, uint32_t /*family*/, uint32_t type, uint32_t /*protocol*/) {
  if (!on() || type != 2) return done(kWsaENetDown);
  uint32_t handle = 0;
  const uint32_t error = sockets().open(handle);
  return done(error, handle);
}
uint32_t NetDll_closesocket(uint32_t /*caller*/, uint32_t s) { return done(sockets().close(s)); }
uint32_t NetDll_shutdown(uint32_t /*caller*/, uint32_t s, uint32_t /*how*/) { return done(sockets().exists(s) ? 0 : on() ? kWsaENotSock : kWsaENetDown); }

uint32_t NetDll_ioctlsocket(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t command, U32Ptr value) {
  if (!on()) return done(kWsaENetDown);
  if (!value.valid_range(4)) return done(kWsaEFault);
  if (command == 0x8004667E) return done(sockets().set_blocking(s, *value.get(c.base) == 0));  // FIONBIO
  if (command != 0x4004667F) return done(kWsaEInval);                                          // FIONREAD
  uint32_t bytes = 0;
  const uint32_t error = sockets().waiting_bytes(s, bytes);
  if (error == 0) *value.get(c.base) = bytes;
  return done(error);
}
uint32_t NetDll_setsockopt(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t /*level*/, uint32_t option, U32Ptr value, uint32_t size) {
  if (!on()) return done(kWsaENetDown);
  return done(sockets().set_option(s, option, size >= 4 && value.valid_range(4) ? static_cast<uint32_t>(*value.get(c.base)) : 0));
}
uint32_t NetDll_getsockopt(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t /*level*/, uint32_t option, U32Ptr value, U32Ptr size) {
  if (!on()) return done(kWsaENetDown);
  if (!value.valid_range(4) || !size.valid_range(4) || *size.get(c.base) < 4) return done(kWsaEFault);
  uint32_t v = 0;
  const uint32_t error = sockets().option(s, option, v);
  if (error == 0) *value.get(c.base) = v, *size.get(c.base) = 4u;
  return done(error);
}
uint32_t NetDll_getsockname(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t out, U32Ptr size) {
  if (!on()) return done(kWsaENetDown);
  SocketAddress a;
  const uint32_t error = sockets().name(s, a);
  if (error == 0) put_address(c, out, size, a);
  return done(error);
}
uint32_t NetDll_getpeername(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t out, U32Ptr size) {
  if (!on()) return done(kWsaENetDown);
  SocketAddress a;
  const uint32_t error = sockets().peer(s, a);
  if (error == 0) put_address(c, out, size, a);
  return done(error);
}
uint32_t NetDll_bind(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t address, uint32_t /*size*/) {
  if (!on()) return done(kWsaENetDown);
  const auto a = address_at(c, address);
  return done(a ? sockets().bind(s, *a) : kWsaEFault);
}
uint32_t NetDll_connect(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t address, uint32_t /*size*/) {
  if (!on()) return done(kWsaENetDown);
  const auto a = address_at(c, address);
  return done(a ? sockets().connect(s, *a) : kWsaEFault);
}
uint32_t NetDll_listen(uint32_t /*caller*/, uint32_t /*s*/, uint32_t /*backlog*/) { return done(on() ? kWsaEOpNotSupp : kWsaENetDown); }
uint32_t NetDll_accept(uint32_t /*caller*/, uint32_t /*s*/, uint32_t /*address*/, uint32_t /*size*/) {
  return done(on() ? kWsaEOpNotSupp : kWsaENetDown);
}

uint32_t NetDll_recv(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t buffer, uint32_t size, uint32_t flags) {
  return on() ? receive(c, s, buffer, size, flags, 0, {}) : done(kWsaENetDown);
}
uint32_t NetDll_recvfrom(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t buffer, uint32_t size, uint32_t flags, uint32_t from,
                         U32Ptr from_size) {
  return on() ? receive(c, s, buffer, size, flags, from, from_size) : done(kWsaENetDown);
}
uint32_t NetDll_send(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t buffer, uint32_t size, uint32_t /*flags*/) {
  return on() ? send(c, s, buffer, size, std::nullopt) : done(kWsaENetDown);
}
uint32_t NetDll_sendto(GuestCall& c, uint32_t /*caller*/, uint32_t s, uint32_t buffer, uint32_t size, uint32_t /*flags*/, uint32_t to,
                       uint32_t /*to_size*/) {
  return on() ? send(c, s, buffer, size, address_at(c, to)) : done(kWsaENetDown);
}

// WSARecv(caller, s, buffers, count, received*, flags*, overlapped*, routine), WSARecvFrom with from* and its size before them.
uint32_t NetDll_WSARecv(GuestCall& c, uint32_t /*caller*/, uint32_t s, U32Ptr buffers, uint32_t count, U32Ptr received, U32Ptr flags,
                        uint32_t overlapped, uint32_t routine) {
  return on() ? receive_buffers(c, s, buffers, count, received, flags, 0, {}, overlapped, routine) : done(kWsaENetDown);
}
uint32_t NetDll_WSARecvFrom(GuestCall& c, uint32_t /*caller*/, uint32_t s, U32Ptr buffers, uint32_t count, U32Ptr received, U32Ptr flags,
                            uint32_t from, U32Ptr from_size, uint32_t overlapped, uint32_t routine) {
  return on() ? receive_buffers(c, s, buffers, count, received, flags, from, from_size, overlapped, routine) : done(kWsaENetDown);
}
// WSASend(caller, s, buffers, count, sent*, flags, overlapped*, routine), WSASendTo with to* and its size before them.
uint32_t NetDll_WSASend(GuestCall& c, uint32_t /*caller*/, uint32_t s, U32Ptr buffers, uint32_t count, U32Ptr sent, uint32_t /*flags*/,
                        uint32_t overlapped, uint32_t routine) {
  return on() ? send_buffers(c, s, buffers, count, sent, std::nullopt, overlapped, routine) : done(kWsaENetDown);
}
uint32_t NetDll_WSASendTo(GuestCall& c, uint32_t /*caller*/, uint32_t s, U32Ptr buffers, uint32_t count, U32Ptr sent, uint32_t /*flags*/,
                          uint32_t to, uint32_t /*to_size*/, uint32_t overlapped, uint32_t routine) {
  return on() ? send_buffers(c, s, buffers, count, sent, address_at(c, to), overlapped, routine) : done(kWsaENetDown);
}

// WSAGetOverlappedResult(caller, s, overlapped*, bytes*, wait, flags*): TRUE once it is over and went well.
uint32_t NetDll_WSAGetOverlappedResult(GuestCall& c, uint32_t /*caller*/, uint32_t /*s*/, uint32_t overlapped, U32Ptr bytes, uint32_t wait,
                                       U32Ptr flags) {
  if (!U32Ptr{overlapped}.valid_range(20)) return done(kWsaEFault), 0;
  constexpr uint32_t kPending = 0x103;
  const auto state = [&]() -> uint32_t { return *U32Ptr{overlapped}.get(c.base); };
  if (state() == kPending && wait != 0) {
    const auto obj = kernel().objects().get(*U32Ptr{overlapped + 0x10}.get(c.base));
    if (obj && obj->guest_header() != 0) {
      const uint32_t header[1] = {obj->guest_header()};
      kernel().dispatcher().wait(header, WaitType::Any, Timeout{Timeout::Infinite, 0}, false);
    }
  }
  if (state() == kPending) return done(kWsaIoIncomplete), 0;
  if (bytes.valid_range(4)) *bytes.get(c.base) = static_cast<uint32_t>(*U32Ptr{overlapped + 4}.get(c.base));
  if (flags.valid_range(4)) *flags.get(c.base) = 0u;
  if (state() != 0) return done(state()), 0;
  return 1;
}
uint32_t NetDll_WSACancelOverlappedIO(uint32_t /*caller*/, uint32_t s) { return done(on() ? sockets().cancel(s) : kWsaENetDown); }

uint32_t NetDll_WSACreateEvent(GuestCall& c) {
  const uint32_t out = kernel().pool_alloc(4, 0);
  if (out == 0) return 0;
  const uint32_t status = NtCreateEvent(c, U32Ptr{out}, 0, 0, 0);  // reset by hand, not set
  const uint32_t handle = status == 0 ? static_cast<uint32_t>(*U32Ptr{out}.get(c.base)) : 0;
  kernel().pool_free(out);
  return handle;
}
uint32_t NetDll_WSACloseEvent(uint32_t event) { return kernel().objects().close(event) == 0 ? 1 : 0; }
uint32_t NetDll_WSASetEvent(GuestCall& c, uint32_t event) { return NtSetEvent(c, event, {}) == 0 ? 1 : 0; }
uint32_t NetDll_WSAResetEvent(GuestCall& c, uint32_t event) { return NtClearEvent(c, event) == 0 ? 1 : 0; }
// WSAWaitForMultipleEvents(count, events*, all, milliseconds, alertable): the wait's own answers are Winsock's too.
uint32_t NetDll_WSAWaitForMultipleEvents(GuestCall& c, uint32_t count, U32Ptr events, uint32_t all, uint32_t milliseconds, uint32_t alertable) {
  if (count == 0 || count > 64 || !events.valid_range(count * 4)) return done(kWsaEInval);
  std::vector<std::shared_ptr<KObject>> held;
  std::vector<uint32_t> headers;
  for (uint32_t i = 0; i < count; ++i) {
    auto obj = kernel().objects().get(events.get(c.base)[i]);
    if (!obj || obj->guest_header() == 0) return done(6);  // WSA_INVALID_HANDLE
    headers.push_back(obj->guest_header());
    held.push_back(std::move(obj));
  }
  const Timeout t = milliseconds == 0xFFFFFFFF ? Timeout{Timeout::Infinite, 0}
                    : milliseconds == 0        ? Timeout{Timeout::Poll, 0}
                                               : Timeout{Timeout::Relative, int64_t{milliseconds} * 10'000};
  return kernel().dispatcher().wait(headers, all != 0 ? WaitType::All : WaitType::Any, t, alertable != 0);
}
uint32_t NetDll_WSAEventSelect(uint32_t /*caller*/, uint32_t s, uint32_t event, uint32_t what) {
  return done(on() ? sockets().select_event(s, event, what) : kWsaENetDown);
}

// fd_set: how many +0, then the sockets. select leaves in each those that are ready and returns how many.
uint32_t NetDll_select(GuestCall& c, uint32_t /*caller*/, uint32_t /*count*/, U32Ptr reads, U32Ptr writes, U32Ptr errors, U32Ptr timeout) {
  if (!on()) return done(kWsaENetDown);
  const auto load = [&](U32Ptr set) {
    std::vector<uint32_t> out;
    if (!set.valid_range(4 * 65)) return out;
    const be<uint32_t>* p = set.get(c.base);
    for (uint32_t i = 0; i < std::min<uint32_t>(p[0], 64); ++i) out.push_back(p[i + 1]);
    return out;
  };
  const auto store = [&](U32Ptr set, const std::vector<uint32_t>& in) {
    if (!set.valid_range(4 * 65)) return;
    be<uint32_t>* p = set.get(c.base);
    p[0] = static_cast<uint32_t>(in.size());
    for (size_t i = 0; i < in.size(); ++i) p[i + 1] = in[i];
  };
  std::vector<uint32_t> r = load(reads), w = load(writes);
  std::erase_if(w, [](uint32_t s) { return !sockets().exists(s); });
  const int64_t wait = !w.empty() ? 0
                       : timeout.valid_range(8)
                           ? int64_t{*timeout.get(c.base)} * 1000 + (static_cast<uint32_t>(timeout.get(c.base)[1]) + 999) / 1000
                           : -1;
  if (r.empty() && w.empty() && wait < 0) return done(kWsaEInval);
  sockets().wait_readable(r, wait);
  std::erase_if(r, [](uint32_t s) { return !sockets().readable(s); });
  store(reads, r);
  store(writes, w);
  store(errors, {});
  return static_cast<uint32_t>(r.size() + w.size());
}
uint32_t NetDll___WSAFDIsSet(GuestCall& c, uint32_t s, U32Ptr set) {
  if (!set.valid_range(4 * 65)) return 0;
  const be<uint32_t>* p = set.get(c.base);
  for (uint32_t i = 0; i < std::min<uint32_t>(p[0], 64); ++i)
    if (p[i + 1] == s) return 1;
  return 0;
}

}  // namespace exports

LR_KERNEL(NetDll_WSAGetLastError);
LR_KERNEL(NetDll_WSASetLastError);
LR_KERNEL(NetDll_socket);
LR_KERNEL(NetDll_closesocket);
LR_KERNEL(NetDll_shutdown);
LR_KERNEL(NetDll_ioctlsocket);
LR_KERNEL(NetDll_setsockopt);
LR_KERNEL(NetDll_getsockopt);
LR_KERNEL(NetDll_getsockname);
LR_KERNEL(NetDll_getpeername);
LR_KERNEL(NetDll_bind);
LR_KERNEL(NetDll_connect);
LR_KERNEL_STUB_FN(NetDll_listen);  // no streams
LR_KERNEL_STUB_FN(NetDll_accept);
LR_KERNEL(NetDll_recv);
LR_KERNEL(NetDll_recvfrom);
LR_KERNEL(NetDll_send);
LR_KERNEL(NetDll_sendto);
LR_KERNEL(NetDll_WSARecv);
LR_KERNEL(NetDll_WSARecvFrom);
LR_KERNEL(NetDll_WSASend);
LR_KERNEL(NetDll_WSASendTo);
LR_KERNEL(NetDll_WSAGetOverlappedResult);
LR_KERNEL(NetDll_WSACancelOverlappedIO);
LR_KERNEL(NetDll_WSACreateEvent);
LR_KERNEL(NetDll_WSACloseEvent);
LR_KERNEL(NetDll_WSASetEvent);
LR_KERNEL(NetDll_WSAResetEvent);
LR_KERNEL(NetDll_WSAWaitForMultipleEvents);
LR_KERNEL(NetDll_WSAEventSelect);
LR_KERNEL(NetDll_select);
LR_KERNEL(NetDll___WSAFDIsSet);

}  // namespace lr::kernel
