// SPDX-License-Identifier: MIT
// The games on the local network finding each other, on this machine only (runtime/net/lan.h).
#include <catch2/catch_test_macros.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "runtime/net/lan.h"

using namespace lr::net;
using namespace std::chrono_literals;

namespace {

// A port of this process, so that tests that run at once do not see each other.
uint16_t port() { return static_cast<uint16_t>(20000 + ::getpid() % 20000); }

bool soon(const std::function<bool()>& f, std::chrono::milliseconds limit = 5s) {
  const auto until = std::chrono::steady_clock::now() + limit;
  while (std::chrono::steady_clock::now() < until) {
    if (f()) return true;
    std::this_thread::sleep_for(5ms);
  }
  return f();
}

struct Game {
  std::mutex mutex;
  std::vector<std::string> data;
  std::vector<uint32_t> senders;
  std::vector<Invitation> invitations;
  std::vector<std::pair<std::string, bool>> answers;
  std::vector<std::string> asked;
  Entry entry = Entry::Welcome;
  std::unique_ptr<Lan> lan;

  explicit Game(const std::string& nick) {
    Lan::Handlers h;
    h.datagram = [this](uint32_t from, uint16_t from_port, uint16_t to_port, std::span<const uint8_t> d) {
      std::lock_guard lock(mutex);
      senders.push_back(from);
      data.push_back(std::to_string(from_port) + ">" + std::to_string(to_port) + ":" + std::string(d.begin(), d.end()));
    };
    h.invitation = [this](const Invitation& v) { std::lock_guard lock(mutex); invitations.push_back(v); };
    h.answer = [this](const Peer& p, bool yes) { std::lock_guard lock(mutex); answers.emplace_back(p.nick, yes); };
    h.entry = [this](const Peer& p, const SessionId&) { std::lock_guard lock(mutex); asked.push_back(p.nick); return entry; };
    h.details = [](const SessionId& s) -> std::optional<std::vector<uint8_t>> {
      if (s[0] != 7) return std::nullopt;
      return std::vector<uint8_t>{1, 2, 3};
    };
    auto r = Lan::open({.nick = nick, .port = port(), .this_machine = true}, std::move(h));
    REQUIRE(r);
    lan = std::move(r.value());
  }
  bool sees(size_t n) const { return lan->peers().size() == n; }
  template <typename T>
  size_t count(const T& list) {
    std::lock_guard lock(mutex);
    return list.size();
  }
};

std::span<const uint8_t> bytes(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }

}  // namespace

TEST_CASE("eight games find each other and notice who leaves", "[unit][lan]") {
  std::vector<std::unique_ptr<Game>> games;
  for (int i = 0; i < 8; ++i) games.push_back(std::make_unique<Game>("P" + std::to_string(i)));
  for (const auto& g : games) CHECK(soon([&] { return g->sees(7); }));
  CHECK(games[0]->lan->peers()[0].nick == "P1");
  CHECK((games[0]->lan->address() >> 24) == 10);
  games[1]->lan->set_playing(true);
  CHECK(soon([&] { return games[0]->lan->peer(games[1]->lan->id())->playing; }));
  games.pop_back();
  CHECK(soon([&] { return games[0]->sees(6); }, 2s));  // it says so: no need to wait for the silence
}

TEST_CASE("datagrams go to one game or to all", "[unit][lan]") {
  Game a("A"), b("B"), c("C");
  REQUIRE(soon([&] { return a.sees(2) && b.sees(2) && c.sees(2); }));
  CHECK(a.lan->send(1000, b.lan->address(), 1001, bytes("oi")));
  CHECK(soon([&] { return b.count(b.data) == 1; }));
  CHECK(b.data[0] == "1000>1001:oi");
  CHECK(b.senders[0] == a.lan->address());
  CHECK(a.lan->send(5, 0xFFFFFFFF, 6, bytes(std::string(1400, 'x'))));
  CHECK(soon([&] { return b.count(b.data) == 2 && c.count(c.data) == 1; }));
  CHECK_FALSE(a.lan->send(5, 0x0A000001, 6, bytes("nobody")));
}

TEST_CASE("an invitation is answered and its owner decides who enters", "[unit][lan]") {
  Game owner("Dona"), guest("Leo"), friend_of_the_owner("Bia");
  REQUIRE(soon([&] { return owner.sees(2) && guest.sees(2) && friend_of_the_owner.sees(2); }));
  Invitation v;
  v.owner = owner.lan->id();
  v.owner_nick = "Dona";
  v.session.fill(9);
  CHECK(friend_of_the_owner.lan->invite(guest.lan->id(), v));  // anybody in the world may invite
  REQUIRE(guest.count(guest.invitations) == 1);
  const Invitation got = guest.invitations[0];
  CHECK(got.nick == "Bia");
  CHECK(got.owner_nick == "Dona");
  CHECK(got.session == v.session);
  guest.lan->answer(got, true);
  CHECK(friend_of_the_owner.count(friend_of_the_owner.answers) == 1);
  CHECK(friend_of_the_owner.answers[0] == std::pair<std::string, bool>("Leo", true));
  CHECK(guest.lan->ask_to_enter(got) == Entry::Welcome);
  owner.entry = Entry::NickInUse;
  CHECK(guest.lan->ask_to_enter(got) == Entry::NickInUse);
  CHECK(owner.count(owner.asked) == 2);
  owner.lan.reset();
  CHECK(guest.lan->ask_to_enter(got, 500ms) == Entry::NoAnswer);
}

TEST_CASE("a host tells of its session", "[unit][lan]") {
  Game a("A"), b("B");
  REQUIRE(soon([&] { return a.sees(1) && b.sees(1); }));
  CHECK(a.lan->ask_details(b.lan->address(), SessionId{7}) == std::vector<uint8_t>{1, 2, 3});
  CHECK(a.lan->ask_details(b.lan->address(), SessionId{8}) == std::nullopt);
  CHECK(a.lan->ask_details(0x0A000001, SessionId{7}) == std::nullopt);
}

TEST_CASE("garbage and strangers on the network are ignored", "[unit][lan]") {
  Game a("A"), b("B");
  REQUIRE(soon([&] { return a.sees(1) && b.sees(1); }));
  const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  to.sin_port = htons(port());
  const auto throw_at_it = [&](const std::string& p) { (void)!::sendto(s, p.data(), p.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to); };
  uint32_t seed = 1;
  for (int i = 0; i < 2000; ++i) {
    std::string p("LRLN\x01", 5);
    p += static_cast<char>(i % 12);
    for (uint32_t n = 0; n < (seed >> 8) % 90; ++n) p += static_cast<char>((seed = seed * 1103515245 + 12345) >> 16);
    seed = seed * 1103515245 + 12345;
    throw_at_it(p);
    throw_at_it(p.substr(0, i % 14));
  }
  // As if from B, but not from where B is.
  std::string fake("LRLN\x01\x04", 6);
  const uint64_t id = b.lan->id();
  fake.append(reinterpret_cast<const char*>(&id), 8);
  fake += std::string("\x01\x00\x02\x00hey", 7);
  throw_at_it(fake);
  ::close(s);
  std::this_thread::sleep_for(100ms);
  CHECK(a.count(a.data) == 0);
  CHECK(b.count(b.data) == 0);
  CHECK(a.count(a.invitations) == 0);
  CHECK(a.lan->peer(b.lan->id()).has_value());
}

namespace {

// A game made by hand, to say what ours would not.
struct Raw {
  int s = ::socket(AF_INET, SOCK_DGRAM, 0);
  uint64_t id;
  explicit Raw(uint64_t i) : id(i) {
    const timeval wait{0, 300'000};
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
  }
  Raw(const Raw&) = delete;
  Raw& operator=(const Raw&) = delete;
  ~Raw() { ::close(s); }
  void says(char type, const std::string& body) const {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(port());
    std::string p("LRLN\x01", 5);
    p += type;
    p.append(reinterpret_cast<const char*>(&id), 8);
    p += body;
    (void)!::sendto(s, p.data(), p.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
  }
  void hello(const std::string& nick) const { says(1, static_cast<char>(nick.size()) + nick + '\0'); }
  // What comes after the header of the next packet of `type`; empty: none came.
  std::string hears(char type) const {
    for (;;) {
      char b[2048];
      const ssize_t n = ::recv(s, b, sizeof b, 0);
      if (n < 0) return {};
      if (n > 14 && b[5] == type) return {b + 14, static_cast<size_t>(n) - 14};
    }
  }
};

}  // namespace

TEST_CASE("a nick no launcher would keep is not let in", "[unit][lan]") {
  Game a("A");
  uint64_t id = 100;
  std::vector<std::unique_ptr<Raw>> raws;
  for (const char* nick : {"", "Ana ", " Ana", "\xFF\xFE", "a\nb", "Zo\xC3\xA9", "a name that is far too long for one"}) {
    raws.push_back(std::make_unique<Raw>(id++));
    raws.back()->hello(nick);
  }
  Raw good(id);
  good.hello("Ana");
  REQUIRE(soon([&] { return !a.sees(0); }));
  std::this_thread::sleep_for(50ms);
  REQUIRE(a.sees(1));
  CHECK(a.lan->peers()[0].nick == "Ana");
}

TEST_CASE("a game that moved to another network is found there", "[unit][lan]") {
  Game a("A");
  Raw before(77), after(77);
  before.hello("Ana");
  REQUIRE(soon([&] { return a.sees(1); }));
  for (int i = 0; i < 9; ++i) {  // always heard, never again from the first
    after.hello("Ana");
    std::this_thread::sleep_for(500ms);
  }
  REQUIRE(a.lan->send(1, Lan::address_of(77), 2, bytes("hey")));
  CHECK(after.hears(4).ends_with("hey"));
  CHECK(before.hears(4).empty());
}

TEST_CASE("only who was asked can answer", "[unit][lan]") {
  Game a("A");
  Raw asked(5), other(6);
  asked.hello("Bia");
  other.hello("Caio");
  REQUIRE(soon([&] { return a.sees(2); }));
  std::thread meddler([&] {
    const std::string question = asked.hears(5);
    if (question.size() >= 4) other.says(9, question.substr(0, 4));
  });
  CHECK_FALSE(a.lan->invite(5, Invitation{}));
  meddler.join();
}

TEST_CASE("a game that closes says so while it still exists", "[unit][lan]") {
  Game a("A"), b("B");
  REQUIRE(soon([&] { return a.sees(1) && b.sees(1); }));
  b.lan->leave();
  CHECK(soon([&] { return a.sees(0); }, 1500ms));
}
