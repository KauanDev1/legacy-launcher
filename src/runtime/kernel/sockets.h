// SPDX-License-Identifier: MIT
// The guest's datagram sockets over the local network (runtime/net/lan.h). Streams do not exist: the game's go to servers that
// are gone. A port is only a number here, so several games on one machine do not fight for them.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace lr::net {
class Lan;
}

namespace lr::kernel {

class Kernel;
class GuestThread;

// Winsock's.
inline constexpr uint32_t kWsaIoIncomplete = 996, kWsaIoPending = 997, kWsaAborted = 995, kWsaEFault = 10014, kWsaEInval = 10022,
                          kWsaEWouldBlock = 10035, kWsaENotSock = 10038, kWsaEMsgSize = 10040, kWsaENoProtoOpt = 10042,
                          kWsaEOpNotSupp = 10045, kWsaEAddrInUse = 10048, kWsaENetDown = 10050, kWsaENotConn = 10057;

struct SocketAddress {
  uint32_t ip = 0;
  uint16_t port = 0;
};
struct GuestBuffer {
  uint32_t data = 0, size = 0;
};

class Sockets {
 public:
  explicit Sockets(Kernel& kernel) : kernel_(kernel) {}
  void connect(net::Lan* lan) { lan_ = lan; }

  // Each returns 0 or a Winsock error.
  uint32_t open(uint32_t& handle);
  uint32_t close(uint32_t handle);
  uint32_t bind(uint32_t handle, SocketAddress to);
  uint32_t connect(uint32_t handle, SocketAddress to);
  uint32_t name(uint32_t handle, SocketAddress& out) const;
  uint32_t peer(uint32_t handle, SocketAddress& out) const;
  uint32_t set_blocking(uint32_t handle, bool blocking);
  uint32_t waiting_bytes(uint32_t handle, uint32_t& out) const;
  uint32_t set_option(uint32_t handle, uint32_t option, uint32_t value);
  uint32_t option(uint32_t handle, uint32_t option, uint32_t& value) const;
  uint32_t select_event(uint32_t handle, uint32_t event, uint32_t what);
  bool exists(uint32_t handle) const;
  bool readable(uint32_t handle) const;
  // Until one of them is readable, or `milliseconds` (forever: negative) went by. True: one is.
  bool wait_readable(std::span<const uint32_t> handles, int64_t milliseconds) const;

  // `to`: nullopt for where it is connected.
  uint32_t send(uint32_t handle, std::span<const uint8_t> data, std::optional<SocketAddress> to);
  struct Received {
    uint32_t bytes = 0;
    SocketAddress from;
  };
  // Waits when the socket blocks. kWsaEMsgSize: the rest of the datagram was lost.
  uint32_t receive(uint32_t handle, std::span<const GuestBuffer> buffers, bool peek, Received& out);
  // The same through a WSAOVERLAPPED: kWsaIoPending when it is to come. Guest addresses, 0: not wanted.
  struct Pending {
    std::vector<GuestBuffer> buffers;
    uint32_t received = 0, from = 0, from_size = 0, overlapped = 0, routine = 0;
    std::shared_ptr<GuestThread> thread;
  };
  uint32_t receive_later(uint32_t handle, Pending pending);
  uint32_t cancel(uint32_t handle);

  // From the network, on the Lan's thread.
  void deliver(uint32_t from, uint16_t from_port, uint16_t to_port, std::span<const uint8_t> data);

 private:
  struct Datagram {
    SocketAddress from;
    std::vector<uint8_t> data;
  };
  struct Socket {
    uint16_t port = 0;
    std::optional<SocketAddress> peer;
    bool blocking = true;
    uint32_t event = 0, events = 0;
    std::map<uint32_t, uint32_t> options;
    std::deque<Datagram> queue;
    size_t queued = 0;  // bytes
    std::deque<Pending> pending;
  };
  Socket* find(uint32_t handle);
  const Socket* find(uint32_t handle) const;
  uint16_t free_port() const;
  uint32_t write(std::span<const GuestBuffer> buffers, const Datagram& d, uint32_t& bytes) const;
  void complete(const Pending& p, uint32_t error, uint32_t bytes, const SocketAddress* from) const;
  void set_event(uint32_t handle) const;

  Kernel& kernel_;
  net::Lan* lan_ = nullptr;
  mutable std::mutex mutex_;
  mutable std::condition_variable arrived_;
  std::map<uint32_t, Socket> sockets_;
  uint32_t next_ = 0x1000;
};

}  // namespace lr::kernel
