// SPDX-License-Identifier: MIT
// The other games on the local network: finding them, carrying the guest's datagrams between them, invitations and
// the question a player asks a world's owner before entering. Knows nothing of the guest. Every packet that arrives is checked: nothing here
// trusts the network beyond its being the player's own.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "common/result.h"

namespace lr::net {

// The guest's XSESSION_INFO, as it is: the session's id (8 bytes), its host's address and its key.
using SessionInfo = std::array<uint8_t, 60>;
using SessionId = std::array<uint8_t, 8>;
SessionId id_of(const SessionInfo& info);

struct Peer {
  uint64_t id = 0;
  std::string nick;
  bool playing = false;  // in a world
};

struct Invitation {
  uint64_t from = 0;
  std::string nick;       // who invites
  uint64_t owner = 0;     // whose world it is
  std::string owner_nick;
  SessionInfo session{};
};

// What a world's owner answers to somebody who wants in.
enum class Entry : uint8_t { Welcome, Full, NickInUse, Closed, NoAnswer };

class Lan {
 public:
  static constexpr uint16_t kPort = 36360;
  struct Options {
    std::string nick;
    uint64_t id = 0;            // 0: random
    uint16_t port = kPort;      // where the games find each other
    bool this_machine = false;  // only games on this machine (the tests)
  };
  // All called on the Lan's own thread; they must not block nor call ask_to_enter.
  struct Handlers {
    std::function<void(uint32_t from, uint16_t from_port, uint16_t to_port, std::span<const uint8_t>)> datagram;
    std::function<void(const Invitation&)> invitation;
    std::function<void(const Peer& from, bool accepted)> answer;  // to an invitation of ours
    std::function<Entry(const Peer& who, const SessionId& session)> entry;
    std::function<std::optional<std::vector<uint8_t>>(const SessionId& session)> details;  // what a host tells of its session
  };

  static Result<std::unique_ptr<Lan>> open(const Options& options, Handlers handlers);
  ~Lan();
  // Tells the others now, for a program about to end without destroying this. Nothing is sent after it.
  void leave();
  Lan(const Lan&) = delete;
  Lan& operator=(const Lan&) = delete;

  uint64_t id() const { return id_; }
  const std::string& nick() const { return options_.nick; }
  // The address of a game as the guest sees it, 10.x.y.z from its id: never one of the real network's.
  static uint32_t address_of(uint64_t id);
  uint32_t address() const { return address_of(id_); }

  std::vector<Peer> peers() const;  // seen lately, by nick
  std::optional<Peer> peer(uint64_t id) const;
  std::optional<Peer> peer_at(uint32_t address) const;
  void set_playing(bool playing);  // told to the others

  // A datagram for the game at `to`, or for all of them (0xFFFFFFFF). False: nobody is there.
  bool send(uint16_t from_port, uint32_t to, uint16_t to_port, std::span<const uint8_t> data);
  bool invite(uint64_t who, const Invitation& invitation);
  void answer(const Invitation& invitation, bool accepted);
  // These two wait for the other side, `timeout` at most.
  Entry ask_to_enter(const Invitation& invitation, std::chrono::milliseconds timeout = std::chrono::seconds(5));
  std::optional<std::vector<uint8_t>> ask_details(uint32_t address, const SessionId& session,
                                                  std::chrono::milliseconds timeout = std::chrono::seconds(2));

 private:
  struct Endpoint {
    uint32_t ip = 0;  // network order, as port
    uint16_t port = 0;
    bool operator==(const Endpoint&) const = default;
  };
  struct Path {
    Endpoint at;
    std::chrono::steady_clock::time_point seen;
  };
  struct Known {
    Peer peer;
    std::vector<Path> paths;  // it may be on several networks; the first is used. Never empty
    bool at(const Endpoint& e) const;
    std::chrono::steady_clock::time_point seen;
  };
  struct Waiting {
    uint64_t who = 0;  // may answer
    std::vector<uint8_t> reply;
    bool done = false;
  };

  Lan(const Options& options, Handlers handlers) : options_(options), handlers_(std::move(handlers)) {}
  Result<void> start();
  void run();
  void announce(bool leaving);
  void receive(int fd);
  void handle(std::span<const uint8_t> packet, const Endpoint& from);
  void send_to(const Endpoint& to, std::span<const uint8_t> packet) const;
  bool send_peer(uint64_t id, std::span<const uint8_t> packet) const;
  std::vector<uint8_t> beacon(uint8_t type) const;
  std::optional<std::vector<uint8_t>> ask(uint64_t who, uint8_t type, std::span<const uint8_t> body, std::chrono::milliseconds timeout);

  Options options_;
  Handlers handlers_;
  uint64_t id_ = 0;
  int socket_ = -1, discovery_ = -1, wake_ = -1;
  std::atomic<bool> stop_{false}, playing_{false};
  mutable std::mutex mutex_;
  std::map<uint64_t, Known> known_;
  std::map<uint32_t, Waiting> waiting_;
  std::map<std::pair<uint64_t, uint32_t>, std::vector<uint8_t>> answered_;  // questions already answered, for a repeated one
  std::condition_variable replied_;
  uint32_t next_question_ = 1;
  std::thread thread_;
};

}  // namespace lr::net
