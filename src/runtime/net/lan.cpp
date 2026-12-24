// SPDX-License-Identifier: MIT
#include "runtime/net/lan.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "common/player.h"

namespace lr::net {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr uint8_t kMagic[4] = {'L', 'R', 'L', 'N'};
constexpr uint8_t kVersion = 1;
enum Type : uint8_t { kHello = 1, kHelloBack, kBye, kData, kInvite, kAnswer, kEnter, kDetails, kReply };
constexpr size_t kLargest = 65000;
constexpr size_t kLongestNick = 32;
constexpr milliseconds kEvery{1000}, kGone{5000};
constexpr const char* kGroup = "239.255.76.82";  // administratively scoped: routers do not carry it

// Little-endian fields; a string has its length before it.
struct Writer {
  std::vector<uint8_t> out;
  void bytes(std::span<const uint8_t> b) { out.insert(out.end(), b.begin(), b.end()); }
  void u8(uint8_t v) { out.push_back(v); }
  void u16(uint16_t v) { u8(static_cast<uint8_t>(v)), u8(static_cast<uint8_t>(v >> 8)); }
  void u32(uint32_t v) { u16(static_cast<uint16_t>(v)), u16(static_cast<uint16_t>(v >> 16)); }
  void u64(uint64_t v) { u32(static_cast<uint32_t>(v)), u32(static_cast<uint32_t>(v >> 32)); }
  void text(const std::string& s) {
    const size_t n = std::min(s.size(), kLongestNick);
    u8(static_cast<uint8_t>(n));
    out.insert(out.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
  }
};
// Past the end everything reads as 0 and `ok` is false.
struct Reader {
  std::span<const uint8_t> in;
  bool ok = true;
  std::span<const uint8_t> bytes(size_t n) {
    if (n > in.size()) ok = false, n = 0;
    const auto b = in.first(n);
    in = in.subspan(n);
    return b;
  }
  uint64_t number(size_t n) {
    uint64_t v = 0;
    const auto b = bytes(n);
    for (size_t i = 0; i < b.size(); ++i) v |= uint64_t{b[i]} << (8 * i);
    return v;
  }
  uint8_t u8() { return static_cast<uint8_t>(number(1)); }
  uint16_t u16() { return static_cast<uint16_t>(number(2)); }
  uint32_t u32() { return static_cast<uint32_t>(number(4)); }
  uint64_t u64() { return number(8); }
  std::string text() {
    const size_t n = u8();
    if (n > kLongestNick) ok = false;
    const auto b = bytes(n);
    std::string s(b.begin(), b.end());
    if (s.empty() || s != player::clean_nick(s)) ok = false;  // it is shown, and tells the players apart
    return s;
  }
};

Writer packet(uint8_t type, uint64_t from) {
  Writer w;
  w.bytes(kMagic);
  w.u8(kVersion);
  w.u8(type);
  w.u64(from);
  return w;
}

Error failed(const char* what) {
  return Error{ErrorCode::IoError, std::string("local network: ") + what + ": " + std::strerror(errno), ""};
}

sockaddr_in at(uint32_t ip, uint16_t port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = ip;
  a.sin_port = port;
  return a;
}

}  // namespace

bool Lan::Known::at(const Endpoint& e) const {
  return std::any_of(paths.begin(), paths.end(), [&](const Path& x) { return x.at == e; });
}

SessionId id_of(const SessionInfo& info) {
  SessionId id{};
  std::copy_n(info.begin(), id.size(), id.begin());
  return id;
}

uint32_t Lan::address_of(uint64_t id) {
  uint32_t host = static_cast<uint32_t>((id ^ id >> 24 ^ id >> 48) & 0xFFFFFF);
  if (host == 0 || host == 0xFFFFFF) host = 1;
  return 0x0A000000u | host;
}

Result<std::unique_ptr<Lan>> Lan::open(const Options& options, Handlers handlers) {
  std::unique_ptr<Lan> lan(new Lan(options, std::move(handlers)));
  if (auto r = lan->start(); !r) return r.error();
  return lan;
}

Result<void> Lan::start() {
  id_ = options_.id;
  while (id_ == 0)
    if (getrandom(&id_, sizeof id_, 0) != sizeof id_) return failed("no random numbers");
  next_question_ = static_cast<uint32_t>(id_ >> 32) | 1;

  socket_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  discovery_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  wake_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (socket_ < 0 || discovery_ < 0 || wake_ < 0) return failed("no socket");
  const int on = 1, buffer = 1 << 20;
  ::setsockopt(socket_, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
  ::setsockopt(socket_, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof buffer);
  ::setsockopt(socket_, SOL_SOCKET, SO_SNDBUF, &buffer, sizeof buffer);
  ::setsockopt(discovery_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  ::setsockopt(discovery_, SOL_SOCKET, SO_REUSEPORT, &on, sizeof on);
  sockaddr_in any = at(options_.this_machine ? htonl(INADDR_LOOPBACK) : INADDR_ANY, 0);
  if (::bind(socket_, reinterpret_cast<const sockaddr*>(&any), sizeof any) != 0) return failed("bind");
  any = at(INADDR_ANY, htons(options_.port));
  if (::bind(discovery_, reinterpret_cast<const sockaddr*>(&any), sizeof any) != 0) return failed("bind");

  thread_ = std::thread([this] { run(); });
  return {};
}

Lan::~Lan() {
  stop_ = true;
  if (thread_.joinable()) {
    const uint64_t one = 1;
    (void)!::write(wake_, &one, sizeof one);
    thread_.join();
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    replied_.notify_all();
  }
  for (const int fd : {socket_, discovery_, wake_})
    if (fd >= 0) ::close(fd);
}

void Lan::leave() {
  stop_ = true;
  announce(true);
}

void Lan::run() {
  auto next = Clock::now();
  while (!stop_) {
    const auto now = Clock::now();
    if (now >= next) {
      announce(false);
      next = now + kEvery;
      std::lock_guard<std::mutex> lock(mutex_);
      std::erase_if(known_, [&](const auto& k) { return now - k.second.seen > kGone; });
      std::erase_if(answered_, [&](const auto& a) { return !known_.contains(a.first.first); });
    }
    pollfd fds[] = {{socket_, POLLIN, 0}, {discovery_, POLLIN, 0}, {wake_, POLLIN, 0}};
    const auto left = std::chrono::ceil<milliseconds>(next - Clock::now()).count();
    if (::poll(fds, 3, static_cast<int>(std::clamp<int64_t>(left, 0, kEvery.count()))) <= 0) continue;
    if (fds[0].revents != 0) receive(socket_);
    if (fds[1].revents != 0) receive(discovery_);
    if (fds[2].revents != 0) {
      uint64_t n = 0;
      (void)!::read(wake_, &n, sizeof n);
      next = Clock::now();  // something to tell
    }
  }
  announce(true);
}

std::vector<uint8_t> Lan::beacon(uint8_t type) const {
  Writer w = packet(type, id_);
  w.text(options_.nick);
  w.u8(playing_ ? 1 : 0);
  return std::move(w.out);
}

// To every network this machine is on, and to the games on this one.
void Lan::announce(bool leaving) {
  const std::vector<uint8_t> hello = beacon(leaving ? kBye : kHello);
  const uint32_t group = ::inet_addr(kGroup);
  ifaddrs* all = nullptr;
  if (::getifaddrs(&all) != 0) return;
  for (const ifaddrs* i = all; i != nullptr; i = i->ifa_next) {
    if (i->ifa_addr == nullptr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_UP) == 0) continue;
    const bool local = (i->ifa_flags & IFF_LOOPBACK) != 0;
    if (options_.this_machine && !local) continue;
    ip_mreqn from{};
    from.imr_multiaddr.s_addr = group;
    from.imr_ifindex = static_cast<int>(::if_nametoindex(i->ifa_name));
    // Again each time, for a network that came later; it is an error, and nothing else, when it was already joined.
    ::setsockopt(discovery_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &from, sizeof from);
    if (::setsockopt(socket_, IPPROTO_IP, IP_MULTICAST_IF, &from, sizeof from) == 0)
      send_to({group, htons(options_.port)}, hello);
    if (!local && (i->ifa_flags & IFF_BROADCAST) != 0 && i->ifa_broadaddr != nullptr)
      send_to({reinterpret_cast<const sockaddr_in*>(i->ifa_broadaddr)->sin_addr.s_addr, htons(options_.port)}, hello);
  }
  ::freeifaddrs(all);
}

void Lan::receive(int fd) {
  std::array<uint8_t, 65536> buffer;
  for (int i = 0; i < 256; ++i) {  // then the other socket has its turn
    sockaddr_in from{};
    socklen_t size = sizeof from;
    const ssize_t n = ::recvfrom(fd, buffer.data(), buffer.size(), 0, reinterpret_cast<sockaddr*>(&from), &size);
    if (n < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) return;
      continue;  // a port closed on the other side, told by ICMP
    }
    handle({buffer.data(), static_cast<size_t>(n)}, {from.sin_addr.s_addr, from.sin_port});
  }
}

void Lan::handle(std::span<const uint8_t> data, const Endpoint& from) {
  Reader r{data};
  const auto magic = r.bytes(4);
  if (!r.ok || !std::equal(magic.begin(), magic.end(), kMagic) || r.u8() != kVersion) return;
  const uint8_t type = r.u8();
  const uint64_t who = r.u64();
  if (!r.ok || who == 0 || who == id_) return;

  if (type == kHello || type == kHelloBack || type == kBye) {
    Peer p{who, r.text(), (r.u8() & 1) != 0};
    if (!r.ok) return;
    bool fresh = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (type == kBye) {
        known_.erase(who);
        return;
      }
      auto [it, added] = known_.try_emplace(who);
      Known& k = it->second;
      fresh = added;
      k.peer = std::move(p);
      const auto now = Clock::now();
      for (Path& x : k.paths)
        if (x.at == from) x.seen = now;
      std::erase_if(k.paths, [&](const Path& x) { return now - x.seen > 3 * kEvery; });  // that network is gone
      if (!k.at(from) && k.paths.size() < 4) k.paths.push_back({from, now});
      k.seen = now;
    }
    if (fresh && type == kHello) send_to(from, beacon(kHelloBack));
    return;
  }

  // Anything else only from a game that announced itself from there.
  Peer peer;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = known_.find(who);
    if (it == known_.end() || !it->second.at(from)) return;
    peer = it->second.peer;
  }
  if (type == kData) {
    const uint16_t from_port = r.u16(), to_port = r.u16();
    if (r.ok && handlers_.datagram) handlers_.datagram(address_of(who), from_port, to_port, r.in);
    return;
  }
  const uint32_t question = r.u32();
  if (!r.ok) return;
  if (type == kReply) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto it = waiting_.find(question); it != waiting_.end() && it->second.who == who && !it->second.done) {
      it->second.reply.assign(r.in.begin(), r.in.end());
      it->second.done = true;
      replied_.notify_all();
    }
    return;
  }

  Writer reply = packet(kReply, id_);
  reply.u32(question);
  {
    std::unique_lock<std::mutex> lock(mutex_);
    if (const auto it = answered_.find({who, question}); it != answered_.end()) {  // the reply was lost
      const std::vector<uint8_t> again = it->second;
      lock.unlock();
      send_to(from, again);
      return;
    }
  }
  if (type == kInvite) {
    Invitation v;
    v.from = who;
    v.nick = peer.nick;
    v.owner = r.u64();
    v.owner_nick = r.text();
    const auto session = r.bytes(v.session.size());
    if (!r.ok) return;
    std::copy(session.begin(), session.end(), v.session.begin());
    if (handlers_.invitation) handlers_.invitation(v);
  } else if (type == kAnswer) {
    const bool accepted = r.u8() != 0;
    if (!r.ok) return;
    if (handlers_.answer) handlers_.answer(peer, accepted);
  } else if (type == kEnter || type == kDetails) {
    SessionId session{};
    const auto s = r.bytes(session.size());
    if (!r.ok) return;
    std::copy(s.begin(), s.end(), session.begin());
    if (type == kEnter) {
      reply.u8(static_cast<uint8_t>(handlers_.entry ? handlers_.entry(peer, session) : Entry::Closed));
    } else {
      const auto d = handlers_.details ? handlers_.details(session) : std::nullopt;
      reply.u8(d ? 1 : 0);
      if (d) reply.bytes(*d);
    }
  } else {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    answered_[{who, question}] = reply.out;
    // A question is repeated for seconds; the older ones of the same game are over.
    auto first = answered_.lower_bound({who, 0});
    const auto last = answered_.upper_bound({who, 0xFFFFFFFF});
    for (auto n = std::distance(first, last); n > 64; --n) first = first->first.second == question ? std::next(first) : answered_.erase(first);
  }
  send_to(from, reply.out);
}

void Lan::send_to(const Endpoint& to, std::span<const uint8_t> data) const {
  const sockaddr_in a = at(to.ip, to.port);
  (void)!::sendto(socket_, data.data(), data.size(), MSG_NOSIGNAL, reinterpret_cast<const sockaddr*>(&a), sizeof a);  // lost, like any other
}

bool Lan::send_peer(uint64_t id, std::span<const uint8_t> data) const {
  Endpoint to;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = known_.find(id);
    if (it == known_.end()) return false;
    to = it->second.paths.front().at;
  }
  send_to(to, data);
  return true;
}

std::vector<Peer> Lan::peers() const {
  std::vector<Peer> out;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, k] : known_) out.push_back(k.peer);
  }
  std::sort(out.begin(), out.end(), [](const Peer& a, const Peer& b) { return a.nick != b.nick ? a.nick < b.nick : a.id < b.id; });
  return out;
}

std::optional<Peer> Lan::peer(uint64_t id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = known_.find(id);
  return it == known_.end() ? std::nullopt : std::optional(it->second.peer);
}

std::optional<Peer> Lan::peer_at(uint32_t address) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [id, k] : known_)
    if (address_of(id) == address) return k.peer;
  return std::nullopt;
}

void Lan::set_playing(bool playing) {
  if (playing_.exchange(playing) == playing) return;
  const uint64_t one = 1;
  (void)!::write(wake_, &one, sizeof one);
}

bool Lan::send(uint16_t from_port, uint32_t to, uint16_t to_port, std::span<const uint8_t> data) {
  if (data.size() > kLargest) return false;
  Writer w = packet(kData, id_);
  w.u16(from_port);
  w.u16(to_port);
  w.bytes(data);
  std::vector<Endpoint> ends;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, k] : known_)
      if (to == 0xFFFFFFFF || address_of(id) == to) ends.push_back(k.paths.front().at);
  }
  for (const Endpoint& e : ends) send_to(e, w.out);
  return !ends.empty();
}

// Repeated until the reply comes: a datagram may be lost. The other side answers a repeated question without acting on it again.
std::optional<std::vector<uint8_t>> Lan::ask(uint64_t who, uint8_t type, std::span<const uint8_t> body, milliseconds timeout) {
  std::unique_lock<std::mutex> lock(mutex_);
  const uint32_t question = next_question_++;
  waiting_[question].who = who;
  lock.unlock();
  Writer w = packet(type, id_);
  w.u32(question);
  w.bytes(body);
  const auto until = Clock::now() + timeout;
  bool done = false;
  while (!done && !stop_ && Clock::now() < until) {
    if (!send_peer(who, w.out)) break;
    lock.lock();
    done = replied_.wait_until(lock, std::min(until, Clock::now() + milliseconds(250)), [&] { return waiting_[question].done || stop_; }) && !stop_;
    lock.unlock();
  }
  lock.lock();
  std::optional<std::vector<uint8_t>> reply;
  if (waiting_[question].done) reply = std::move(waiting_[question].reply);
  waiting_.erase(question);
  return reply;
}

bool Lan::invite(uint64_t who, const Invitation& v) {
  Writer w;
  w.u64(v.owner);
  w.text(v.owner_nick);
  w.bytes(v.session);
  return ask(who, kInvite, w.out, std::chrono::seconds(2)).has_value();
}

void Lan::answer(const Invitation& v, bool accepted) {
  const uint8_t yes = accepted ? 1 : 0;
  (void)ask(v.from, kAnswer, {&yes, 1}, std::chrono::seconds(1));
}

Entry Lan::ask_to_enter(const Invitation& v, milliseconds timeout) {
  if (!peer(v.owner)) return Entry::NoAnswer;
  const SessionId session = id_of(v.session);
  const auto reply = ask(v.owner, kEnter, session, timeout);
  if (!reply || reply->size() != 1 || reply->front() > static_cast<uint8_t>(Entry::Closed)) return Entry::NoAnswer;
  return static_cast<Entry>(reply->front());
}

std::optional<std::vector<uint8_t>> Lan::ask_details(uint32_t address, const SessionId& session, milliseconds timeout) {
  const auto p = peer_at(address);
  if (!p) return std::nullopt;
  auto reply = ask(p->id, kDetails, session, timeout);
  if (!reply || reply->empty() || reply->front() == 0) return std::nullopt;
  reply->erase(reply->begin());
  return reply;
}

}  // namespace lr::net
