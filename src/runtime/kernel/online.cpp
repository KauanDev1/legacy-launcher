// SPDX-License-Identifier: MIT
#include "runtime/kernel/online.h"

#include <sys/random.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "runtime/kernel/kernel.h"
#include "runtime/kernel/xam.h"

namespace lr::kernel {

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kMostSaving = std::chrono::minutes(5);  // from accepting an invitation to leaving the world the player was in

void store(uint8_t* p, uint64_t v, int bytes) {  // big-endian
  for (int i = bytes - 1; i >= 0; --i, v >>= 8) p[i] = static_cast<uint8_t>(v);
}
uint64_t load(const uint8_t* p, int bytes) {
  uint64_t v = 0;
  for (int i = 0; i < bytes; ++i) v = v << 8 | p[i];
  return v;
}
void random_bytes(uint8_t* p, size_t n) {
  while (getrandom(p, n, 0) != static_cast<ssize_t>(n)) {}
}

// XNADDR: local address +0, public +4, port +8, Ethernet +0xA, the console's +0x10 (its number at +8 of that).
constexpr size_t kMachine = 0x18;

XnAddr address_of(uint64_t game) {
  XnAddr a{};
  const uint32_t ip = net::Lan::address_of(game);
  store(a.data(), ip, 4);
  store(a.data() + 4, ip, 4);
  store(a.data() + 8, 3074, 2);
  a[10] = 0x02;  // a locally administered one
  store(a.data() + 11, game, 5);
  store(a.data() + 0x10, ip, 4);
  store(a.data() + 0x14, 1, 4);
  store(a.data() + kMachine, game, 8);
  a[0x20] = 1;
  return a;
}

constexpr uint64_t kNickBits = 0x0000FFFFFFFFFFFFull, kOnline = 0x0009000000000000ull, kVisitor = 0xE001000000000000ull;

// The game tells who joins by either number of theirs.
uint64_t as_online(uint64_t xuid) { return (xuid & ~kNickBits) == kVisitor ? kOnline | (xuid & kNickBits) : xuid; }

uint64_t hash_of(const std::string& nick) {  // FNV-1a, without the case
  uint64_t h = 0xcbf29ce484222325ull;
  for (const char c : nick) h = (h ^ static_cast<uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 0x100000001b3ull;
  return h ^ h >> 48;
}

}  // namespace

Session::~Session() { kernel_.pool_free(body_); }

Result<void> Online::connect(const net::Lan::Options& options, Handlers handlers) {
  handlers_ = std::move(handlers);
  net::Lan::Handlers h;
  h.datagram = [this](uint32_t from, uint16_t from_port, uint16_t to_port, std::span<const uint8_t> d) {
    {
      // Whoever writes first is known by its address alone.
      std::lock_guard<std::mutex> lock(mutex_);
      if (lan_ != nullptr && !addresses_.contains(from))
        if (const auto p = lan_->peer_at(from)) addresses_[from] = {p->id, keys_.empty() ? net::SessionId{} : keys_.back()};
    }
    sockets_.deliver(from, from_port, to_port, d);
  };
  h.invitation = [this](const net::Invitation& v) { if (handlers_.invitation) handlers_.invitation(v); };
  h.answer = [this](const net::Peer& p, bool yes) { if (handlers_.answer) handlers_.answer(p, yes); };
  h.entry = [this](const net::Peer& p, const net::SessionId& s) { return entry(p, s); };
  h.details = [this](const net::SessionId& s) -> std::optional<std::vector<uint8_t>> {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = probe_answers_.find(s);
    return it == probe_answers_.end() ? std::nullopt : std::optional(it->second);
  };
  auto r = net::Lan::open(options, std::move(h));
  if (!r) return r.error();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    lan_ = std::move(r.value());
  }
  sockets_.connect(lan_.get());
  return {};
}

void Online::disconnect() {
  std::unique_ptr<net::Lan> gone;  // its thread may be waiting for the lock
  std::lock_guard<std::mutex> last(ending_);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    gone = std::move(lan_);
  }
}

uint64_t Online::online_xuid_of(const std::string& nick) { return kOnline | (hash_of(nick) & kNickBits); }
uint64_t Online::online_xuid() const { return visiting() ? online_xuid_of(lan_->nick()) : kLocalXuid; }

uint64_t Online::visitor_xuid_of(const std::string& nick) { return kVisitor | (hash_of(nick) & kNickBits); }

bool Online::in_anothers_world() const {
  if (!on()) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  const auto s = current();
  return s != nullptr && !s->host;
}
bool Online::host_gone() {
  if (!on()) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  const auto s = current();
  if (s == nullptr || s->host || lan_->peer(machine_of(s->info.data() + 8))) {
    host_missing_.reset();
    return false;
  }
  if (!host_missing_) host_missing_ = Clock::now();
  return Clock::now() - *host_missing_ >= host_wait;
}
bool Online::visiting() const {
  if (!on()) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  const auto s = current();
  return s != nullptr ? !s->host : leaving_for_ && Clock::now() - *leaving_for_ < on_the_way;
}
uint64_t Online::offline_xuid() const { return visiting() ? visitor_xuid_of(lan_->nick()) : kLocalXuid; }

XnAddr Online::address() const { return address_of(lan_->id()); }
uint64_t Online::machine_of(const uint8_t* xnaddr) { return load(xnaddr + kMachine, 8); }

uint32_t Online::ip_of(const uint8_t* xnaddr, const uint8_t* session) {
  const uint64_t game = machine_of(xnaddr);
  if (game == 0) return 0;
  const uint32_t ip = net::Lan::address_of(game);
  std::lock_guard<std::mutex> lock(mutex_);
  Known& k = addresses_[ip];
  k.game = game;
  if (session != nullptr) std::copy_n(session, k.session.size(), k.session.begin());
  return ip;
}

bool Online::address_at(uint32_t ip, XnAddr& out, net::SessionId& session) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (ip == lan_->address() || ip == 0x7F000001) {
    out = address_of(lan_->id());
    session = keys_.empty() ? net::SessionId{} : keys_.back();
    return true;
  }
  const auto it = addresses_.find(ip);
  if (it == addresses_.end()) return false;
  out = address_of(it->second.game);
  session = it->second.session;
  return true;
}

void Online::set_key(const net::SessionId& session, bool registered) {
  std::lock_guard<std::mutex> lock(mutex_);
  std::erase(keys_, session);
  if (registered) keys_.push_back(session);
}

std::shared_ptr<Session> Online::new_session(uint32_t& handle) {
  const uint32_t body = kernel_.pool_alloc(16, 0);
  if (body == 0) return nullptr;
  auto s = std::make_shared<Session>(kernel_, body);
  s->set_guest_body(body);
  handle = kernel_.objects().add(s);
  *kernel_.memory().translate<lr::runtime::be<uint32_t>>(body) = handle;
  std::lock_guard<std::mutex> lock(mutex_);
  std::erase_if(sessions_, [](const auto& w) { return w.expired(); });
  sessions_.push_back(s);
  return s;
}

std::shared_ptr<Session> Online::session(uint32_t object) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& w : sessions_)
    if (auto s = w.lock(); s != nullptr && s->guest_body() == object) return s;
  return nullptr;
}

void Online::create(Session& s, bool host, uint32_t flags, uint32_t public_slots, uint32_t private_slots, const net::SessionInfo* info) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    s.created = true;
    s.host = host;
    s.flags = flags;
    s.public_slots = public_slots;
    s.private_slots = private_slots;
    s.state = 0;
    s.members.clear();
    if (info != nullptr) {
      s.info = *info;
    } else {
      random_bytes(s.info.data(), s.info.size());
      s.info[0] = static_cast<uint8_t>(0x80 | (s.info[0] & 0x0F));  // the kind of a session between consoles
      const XnAddr a = address_of(lan_->id());
      std::copy(a.begin(), a.end(), s.info.begin() + 8);
    }
    random_bytes(reinterpret_cast<uint8_t*>(&s.nonce), sizeof s.nonce);
    if (host) admitted_.clear();
    leaving_for_.reset();
  }
  tell();
}

void Online::end(Session& s) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    s.created = false;
    s.members.clear();
    // The player's own world was saved first, for as long as it took: the way to the other one starts here.
    if (leaving_for_) {
      if (Clock::now() - *leaving_for_ < kMostSaving) leaving_for_ = Clock::now();
      else leaving_for_.reset();
    }
    probe_answers_.erase(net::id_of(s.info));
  }
  tell();
}

void Online::join(Session& s, uint64_t xuid, uint32_t user, bool in_private_slot) {
  if (xuid == 0) xuid = offline_xuid();
  std::lock_guard<std::mutex> lock(mutex_);
  std::erase_if(s.members, [&](const auto& m) { return as_online(m.xuid) == as_online(xuid); });
  s.members.push_back({xuid, user, in_private_slot});
  std::fprintf(stderr, "[lan] session %08x: %s joined (%016llx), %zu in it\n", s.guest_body(), nick_of(xuid).c_str(),
               static_cast<unsigned long long>(xuid), s.members.size());
}

// Whose number it is, among those on the network; "?" is not known (yet).
std::string Online::nick_of(uint64_t xuid) const {
  if (lan_ == nullptr) return "?";
  if (xuid == kLocalXuid) return "the owner";
  xuid = as_online(xuid);
  if (xuid == online_xuid_of(lan_->nick())) return lan_->nick();
  for (const net::Peer& p : lan_->peers())
    if (xuid == online_xuid_of(p.nick)) return p.nick;
  return "?";
}

void Online::leave(Session& s, uint64_t xuid) {
  if (xuid == 0) xuid = offline_xuid();
  std::lock_guard<std::mutex> lock(mutex_);
  std::erase_if(s.members, [&](const auto& m) { return as_online(m.xuid) == as_online(xuid); });
  admitted_.erase(as_online(xuid));
  std::fprintf(stderr, "[lan] session %08x: %s left (%016llx), %zu in it\n", s.guest_body(), nick_of(xuid).c_str(),
               static_cast<unsigned long long>(xuid), s.members.size());
}

std::vector<Session::Member> Online::members(const Session& s) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return s.members;
}

void Online::set_probe_answer(const net::SessionId& session, std::optional<std::vector<uint8_t>> data) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (data) probe_answers_[session] = std::move(*data);
  else probe_answers_.erase(session);
}

// The last one created that is still there.
std::shared_ptr<Session> Online::current() const {
  for (auto it = sessions_.rbegin(); it != sessions_.rend(); ++it)
    if (auto s = it->lock(); s != nullptr && s->created) return s;
  return nullptr;
}

void Online::tell() {
  bool playing = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    playing = current() != nullptr;
  }
  lan_->set_playing(playing);
}

std::optional<net::Invitation> Online::world() const {
  if (!on()) return std::nullopt;
  net::Invitation v;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto s = current();
    if (s == nullptr) return std::nullopt;
    v.session = s->info;
  }
  v.from = lan_->id();
  v.nick = lan_->nick();
  v.owner = machine_of(v.session.data() + 8);
  if (v.owner == lan_->id()) v.owner_nick = v.nick;
  else if (const auto p = lan_->peer(v.owner)) v.owner_nick = p->nick;
  else return std::nullopt;
  return v;
}

uint32_t Online::players() const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto s = current();
  return s == nullptr ? 0 : static_cast<uint32_t>(s->members.size());
}

bool Online::inside(const std::string& nick) const {
  const uint64_t xuid = online_xuid_of(nick);
  std::lock_guard<std::mutex> lock(mutex_);
  const auto s = current();
  return s != nullptr && std::any_of(s->members.begin(), s->members.end(), [&](const auto& m) { return as_online(m.xuid) == xuid; });
}

net::Entry Online::enter(const net::Invitation& invitation) {
  const net::Entry e = lan_->ask_to_enter(invitation);
  if (e != net::Entry::Welcome) return e;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    accepted_ = invitation;
    leaving_for_ = Clock::now();
  }
  notify_listeners(kXnLiveInviteAccepted, 0);
  return e;
}

std::optional<net::Invitation> Online::accepted() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return accepted_;
}

// Who is in is known by the name's number: the game itself says who joins and leaves. Whoever was let in and is still on the way
// counts too, or two could take the last place.
net::Entry Online::entry(const net::Peer& who, const net::SessionId& id) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto s = current();
  if (lan_ == nullptr || s == nullptr || !s->host || net::id_of(s->info) != id) return net::Entry::Closed;
  const uint64_t xuid = online_xuid_of(who.nick);
  if (xuid == online_xuid_of(lan_->nick())) return net::Entry::NickInUse;
  const auto inside = [&](uint64_t x) { return std::any_of(s->members.begin(), s->members.end(), [&](const auto& m) { return as_online(m.xuid) == x; }); };
  const auto now = Clock::now();
  std::erase_if(admitted_, [&](const auto& a) {
    return !inside(a.first) && (now - a.second.when > on_the_way || !lan_->peer(a.second.game));
  });
  if (const auto it = admitted_.find(xuid); it != admitted_.end()) {
    // The same game again, or one that is gone whose place the session has not noticed empty yet.
    if (it->second.game != who.id && lan_->peer(it->second.game)) return net::Entry::NickInUse;
  } else if (inside(xuid)) {
    return net::Entry::NickInUse;
  }
  size_t count = std::max<size_t>(s->members.size(), 1);
  for (const auto& [x, a] : admitted_)
    if (!inside(x) && x != xuid) ++count;
  if (inside(xuid)) --count;
  if (count >= kMostPlayers) return net::Entry::Full;
  admitted_[xuid] = {who.id, now};
  return net::Entry::Welcome;
}

}  // namespace lr::kernel
