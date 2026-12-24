// SPDX-License-Identifier: MIT
// What Xbox LIVE was to the game, played by the local network: who the player is to the others, sessions (a world others can be
// in), the invitation that was accepted. Until connect() there is no network at all and the game is as offline as ever.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "common/result.h"
#include "runtime/kernel/objects.h"
#include "runtime/kernel/sockets.h"
#include "runtime/net/lan.h"

namespace lr::kernel {

inline constexpr uint32_t kMostPlayers = 8;
inline constexpr uint32_t kXnAddrBytes = 36;
using XnAddr = std::array<uint8_t, kXnAddrBytes>;

class Session final : public KObject {
 public:
  Session(Kernel& kernel, uint32_t body) : KObject(ObjectKind::Other), kernel_(kernel), body_(body) {}
  ~Session() override;

  struct Member {
    uint64_t xuid = 0;
    uint32_t user = 0;
    bool in_private_slot = false;
  };
  // The rest behind Online's lock.
  bool created = false, host = false;
  uint32_t flags = 0, public_slots = 0, private_slots = 0, state = 0;
  uint64_t nonce = 0;
  net::SessionInfo info{};
  std::vector<Member> members;

 private:
  Kernel& kernel_;
  const uint32_t body_;
};

class Online {
 public:
  explicit Online(Kernel& kernel) : kernel_(kernel), sockets_(kernel) {}

  struct Handlers {  // on the network's thread: they must not block
    std::function<void(const net::Invitation&)> invitation;
    std::function<void(const net::Peer& who, bool accepted)> answer;
  };
  Result<void> connect(const net::Lan::Options& options, Handlers handlers);
  void disconnect();
  bool on() const { return lan_ != nullptr; }
  // From being let in to being in the session. After it the way there is given up.
  std::chrono::steady_clock::duration on_the_way = std::chrono::seconds(45);

  std::chrono::steady_clock::duration host_wait = std::chrono::seconds(5);

  net::Lan& lan() { return *lan_; }
  Sockets& sockets() { return sockets_; }

  // The saves know a player by the online number. In a world of the player's own both are always the same, whatever the name; in
  // somebody else's they come from the name, so that who returns with it finds what was left.
  uint64_t offline_xuid() const;
  uint64_t online_xuid() const;
  bool in_anothers_world() const;
  bool host_gone();  // in somebody else's world, and whose it is has been off the network for `host_wait`
  bool visiting() const;  // in somebody else's world, or on the way there
  static uint64_t online_xuid_of(const std::string& nick);
  static uint64_t visitor_xuid_of(const std::string& nick);  // the offline number in somebody else's world

  XnAddr address() const;                                   // this game's, as the others are given it
  static uint64_t machine_of(const uint8_t* xnaddr);        // the game it is of
  uint32_t ip_of(const uint8_t* xnaddr, const uint8_t* session);  // 0: not one of ours. Remembered for the next
  bool address_at(uint32_t ip, XnAddr& out, net::SessionId& session) const;
  void set_key(const net::SessionId& session, bool registered);

  // Sessions, by guest object. False: no such one.
  std::shared_ptr<Session> new_session(uint32_t& handle);
  std::shared_ptr<Session> session(uint32_t object) const;
  void create(Session& s, bool host, uint32_t flags, uint32_t public_slots, uint32_t private_slots, const net::SessionInfo* info);
  void end(Session& s);
  void join(Session& s, uint64_t xuid, uint32_t user, bool in_private_slot);  // 0: the local player
  void leave(Session& s, uint64_t xuid);
  std::vector<Session::Member> members(const Session& s) const;

  // What answers the others' quality of service probes.
  void set_probe_answer(const net::SessionId& session, std::optional<std::vector<uint8_t>> data);

  // The world the player is in, for inviting somebody else; nullopt outside one others can enter.
  std::optional<net::Invitation> world() const;
  uint32_t players() const;  // in it
  bool inside(const std::string& nick) const;  // so named, in it
  // Asks the owner; welcome: the game is told and goes there. Blocks.
  net::Entry enter(const net::Invitation& invitation);
  std::optional<net::Invitation> accepted() const;  // the last one entered

 private:
  net::Entry entry(const net::Peer& who, const net::SessionId& session);
  std::shared_ptr<Session> current() const;  // locked
  void tell();
  std::string nick_of(uint64_t xuid) const;

  Kernel& kernel_;
  Sockets sockets_;
  Handlers handlers_;
  std::unique_ptr<net::Lan> lan_;
  std::mutex ending_;
  mutable std::mutex mutex_;
  std::vector<std::weak_ptr<Session>> sessions_;
  struct Admitted {
    uint64_t game = 0;
    std::chrono::steady_clock::time_point when;
  };
  std::map<uint64_t, Admitted> admitted_;  // by online xuid
  struct Known {
    uint64_t game = 0;
    net::SessionId session{};
  };
  std::map<uint32_t, Known> addresses_;
  std::vector<net::SessionId> keys_;
  std::map<net::SessionId, std::vector<uint8_t>> probe_answers_;
  std::optional<std::chrono::steady_clock::time_point> host_missing_;  // since when
  std::optional<net::Invitation> accepted_;
  std::optional<std::chrono::steady_clock::time_point> leaving_for_;  // let in, and the session there not made yet
};

}  // namespace lr::kernel
