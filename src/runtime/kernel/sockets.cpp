// SPDX-License-Identifier: MIT
#include "runtime/kernel/sockets.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>

#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/objects.h"
#include "runtime/kernel/threads.h"
#include "runtime/net/lan.h"

namespace lr::kernel {
using lr::runtime::be;

namespace {

constexpr size_t kMostQueued = 4 << 20;  // bytes a socket keeps for a game that does not read
constexpr size_t kEach = 64;  // what a datagram costs besides its bytes
constexpr uint32_t kReadEvent = 1, kWriteEvent = 2;
constexpr uint32_t kErrorOption = 0x1007, kTypeOption = 0x1008;

bool room(uint32_t address, uint32_t size) { return GuestPtr<uint8_t>{address}.valid_range(size); }

}  // namespace

Sockets::Socket* Sockets::find(uint32_t handle) {
  const auto it = sockets_.find(handle);
  return it == sockets_.end() ? nullptr : &it->second;
}
const Sockets::Socket* Sockets::find(uint32_t handle) const { return const_cast<Sockets*>(this)->find(handle); }

uint32_t Sockets::open(uint32_t& handle) {
  if (lan_ == nullptr) return kWsaENetDown;
  std::lock_guard<std::mutex> lock(mutex_);
  handle = next_;
  next_ += 4;
  sockets_[handle];
  return 0;
}

uint32_t Sockets::close(uint32_t handle) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return lan_ == nullptr ? kWsaENetDown : kWsaENotSock;
  for (const Pending& p : it->second.pending) complete(p, kWsaAborted, 0, nullptr);
  sockets_.erase(it);
  arrived_.notify_all();
  return 0;
}

uint16_t Sockets::free_port() const {
  for (uint32_t p = 49152; p < 65536; ++p)
    if (std::none_of(sockets_.begin(), sockets_.end(), [&](const auto& s) { return s.second.port == p; })) return static_cast<uint16_t>(p);
  return 0;
}

uint32_t Sockets::bind(uint32_t handle, SocketAddress to) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (s->port != 0) return kWsaEInval;
  if (to.port == 0) to.port = free_port();
  if (std::any_of(sockets_.begin(), sockets_.end(), [&](const auto& o) { return o.second.port == to.port; })) return kWsaEAddrInUse;
  s->port = to.port;
  return 0;
}

uint32_t Sockets::connect(uint32_t handle, SocketAddress to) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (s->port == 0) s->port = free_port();
  s->peer = to;
  return 0;
}

uint32_t Sockets::name(uint32_t handle, SocketAddress& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (s->port == 0) return kWsaEInval;
  out = {lan_->address(), s->port};
  return 0;
}

uint32_t Sockets::peer(uint32_t handle, SocketAddress& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (!s->peer) return kWsaENotConn;
  out = *s->peer;
  return 0;
}

uint32_t Sockets::set_blocking(uint32_t handle, bool blocking) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  s->blocking = blocking;
  return 0;
}

uint32_t Sockets::waiting_bytes(uint32_t handle, uint32_t& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  out = s->queue.empty() ? 0 : static_cast<uint32_t>(s->queue.front().data.size());
  return 0;
}

uint32_t Sockets::set_option(uint32_t handle, uint32_t option, uint32_t value) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  s->options[option] = value;  // remembered; none changes anything here
  return 0;
}

uint32_t Sockets::option(uint32_t handle, uint32_t option, uint32_t& value) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (option == kErrorOption) return value = 0, 0;
  if (option == kTypeOption) return value = 2, 0;  // SOCK_DGRAM
  const auto it = s->options.find(option);
  value = it == s->options.end() ? 0 : it->second;
  return 0;
}

uint32_t Sockets::select_event(uint32_t handle, uint32_t event, uint32_t what) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  s->event = what != 0 ? event : 0;
  s->events = what;
  s->blocking = false;  // as Winsock does
  if ((what & kWriteEvent) != 0 || ((what & kReadEvent) != 0 && !s->queue.empty())) set_event(event);
  return 0;
}

bool Sockets::exists(uint32_t handle) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return find(handle) != nullptr;
}

bool Sockets::readable(uint32_t handle) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const Socket* s = find(handle);
  return s != nullptr && !s->queue.empty();
}

bool Sockets::wait_readable(std::span<const uint32_t> handles, int64_t milliseconds) const {
  std::unique_lock<std::mutex> lock(mutex_);
  bool any = false;
  const auto ready = [&] {
    bool alive = false;
    any = false;
    for (const uint32_t h : handles) {
      const Socket* s = find(h);
      alive = alive || s != nullptr;
      any = any || (s != nullptr && !s->queue.empty());
    }
    return any || (!handles.empty() && !alive);  // all closed meanwhile
  };
  if (milliseconds < 0) arrived_.wait(lock, ready);
  else arrived_.wait_for(lock, std::chrono::milliseconds(milliseconds), ready);
  return any;
}

uint32_t Sockets::send(uint32_t handle, std::span<const uint8_t> data, std::optional<SocketAddress> to) {
  uint16_t port = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    Socket* s = find(handle);
    if (s == nullptr) return kWsaENotSock;
    if (!to) to = s->peer;
    if (!to) return kWsaENotConn;
    if (s->port == 0) s->port = free_port();
    port = s->port;
  }
  if (to->ip == lan_->address() || to->ip == 0x7F000001) deliver(lan_->address(), port, to->port, data);
  else lan_->send(port, to->ip, to->port, data);  // nobody there: lost, as on any network
  return 0;
}

uint32_t Sockets::write(std::span<const GuestBuffer> buffers, const Datagram& d, uint32_t& bytes) const {
  bytes = 0;
  for (const GuestBuffer& b : buffers) {
    const uint32_t n = std::min(b.size, static_cast<uint32_t>(d.data.size()) - bytes);
    if (n == 0) continue;
    if (!room(b.data, n)) return kWsaEFault;
    std::memcpy(kernel_.memory().base() + b.data, d.data.data() + bytes, n);
    bytes += n;
  }
  return bytes < d.data.size() ? kWsaEMsgSize : 0;
}

uint32_t Sockets::receive(uint32_t handle, std::span<const GuestBuffer> buffers, bool peek, Received& out) {
  std::unique_lock<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (s->queue.empty() && !s->blocking) return kWsaEWouldBlock;
  arrived_.wait(lock, [&] { return (s = find(handle)) == nullptr || !s->queue.empty(); });
  if (s == nullptr) return kWsaENotSock;
  const Datagram& d = s->queue.front();
  const uint32_t error = write(buffers, d, out.bytes);
  out.from = d.from;
  if (!peek) {
    s->queued -= d.data.size() + kEach;
    s->queue.pop_front();
  }
  return error;
}

uint32_t Sockets::receive_later(uint32_t handle, Pending p) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  if (s->queue.empty() || !s->pending.empty()) {
    if (room(p.overlapped, 20)) *kernel_.memory().translate<be<uint32_t>>(p.overlapped) = 0x103;  // STATUS_PENDING
    s->pending.push_back(std::move(p));
    return kWsaIoPending;
  }
  const Datagram d = std::move(s->queue.front());
  s->queue.pop_front();
  s->queued -= d.data.size() + kEach;
  uint32_t bytes = 0;
  const uint32_t error = write(p.buffers, d, bytes);
  if (room(p.received, 4)) *kernel_.memory().translate<be<uint32_t>>(p.received) = bytes;  // only now: see complete
  complete(p, error, bytes, &d.from);
  return error;
}

uint32_t Sockets::cancel(uint32_t handle) {
  std::lock_guard<std::mutex> lock(mutex_);
  Socket* s = find(handle);
  if (s == nullptr) return kWsaENotSock;
  for (const Pending& p : s->pending) complete(p, kWsaAborted, 0, nullptr);
  s->pending.clear();
  return 0;
}

// WSAOVERLAPPED: error +0, bytes +4, event +0x10.
// Never `received`, as Winsock: it is on the stack of who asked, who may have returned long ago. Writing there broke whatever
// had the stack by then, and the game fell at random with several players in.
void Sockets::complete(const Pending& p, uint32_t error, uint32_t bytes, const SocketAddress* from) const {
  uint8_t* base = kernel_.memory().base();
  const auto put = [&](uint32_t a, uint32_t v) { *reinterpret_cast<be<uint32_t>*>(base + a) = v; };
  if (from != nullptr && room(p.from, 16)) {
    std::memset(base + p.from, 0, 16);
    put(p.from, 2u << 16 | from->port);
    put(p.from + 4, from->ip);
    if (room(p.from_size, 4)) put(p.from_size, 16);
  }
  if (!room(p.overlapped, 20)) return;
  const uint32_t event = *reinterpret_cast<be<uint32_t>*>(base + p.overlapped + 0x10);
  put(p.overlapped + 4, bytes);
  std::atomic_thread_fence(std::memory_order_release);  // who polls the first word reads the rest after it
  put(p.overlapped, error);
  if (p.routine != 0 && p.thread != nullptr) p.thread->queue_apc({p.routine, error, bytes, p.overlapped});
  else if (event != 0) set_event(event);
}

void Sockets::set_event(uint32_t handle) const {
  const auto obj = kernel_.objects().get(handle);
  if (obj && obj->kind() == ObjectKind::Event && obj->guest_header() != 0) kernel_.dispatcher().set_event(obj->guest_header());
}

void Sockets::deliver(uint32_t from, uint16_t from_port, uint16_t to_port, std::span<const uint8_t> data) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (to_port == 0) return;
  for (auto& [handle, s] : sockets_) {
    if (s.port != to_port) continue;
    if (s.peer && (s.peer->ip != from || s.peer->port != from_port)) return;
    Datagram d{{from, from_port}, {data.begin(), data.end()}};
    if (!s.pending.empty()) {
      const Pending p = std::move(s.pending.front());
      s.pending.pop_front();
      uint32_t bytes = 0;
      const uint32_t error = write(p.buffers, d, bytes);
      complete(p, error, bytes, &d.from);
      return;
    }
    if (s.queued + data.size() + kEach > kMostQueued) return;
    s.queued += data.size() + kEach;
    s.queue.push_back(std::move(d));
    if (s.event != 0 && (s.events & kReadEvent) != 0) set_event(s.event);
    arrived_.notify_all();
    return;
  }
}

}  // namespace lr::kernel
