// SPDX-License-Identifier: MIT
// The game's sockets, addresses and sessions over the local network (runtime/kernel/online.h). There is one kernel in a process, so
// the other side is a bare Lan.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_adapters.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <optional>
#include <vector>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include "runtime/be.h"
#include "runtime/kernel/online.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"
#include "runtime/lan_play.h"
#include "support/kernel_fixture.h"

using namespace lr::kernel;
using lr::runtime::be;
using lr::testing::KernelFixture;
namespace net = lr::net;
using namespace std::chrono_literals;

namespace {

uint16_t port() { return static_cast<uint16_t>(40000 + ::getpid() % 20000); }

template <typename F>
bool soon(F f) {
  const auto until = std::chrono::steady_clock::now() + 5s;
  while (!f() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(5ms);
  return f();
}

struct Other {
  std::mutex mutex;
  std::vector<std::string> data;
  std::unique_ptr<net::Lan> lan;
  explicit Other(const std::string& nick) {
    net::Lan::Handlers h;
    h.datagram = [this](uint32_t, uint16_t from, uint16_t to, std::span<const uint8_t> d) {
      std::lock_guard lock(mutex);
      data.push_back(std::to_string(from) + ">" + std::to_string(to) + ":" + std::string(d.begin(), d.end()));
    };
    auto r = net::Lan::open({.nick = nick, .port = port(), .this_machine = true}, std::move(h));
    REQUIRE(r);
    lan = std::move(r.value());
  }
  size_t count() { std::lock_guard lock(mutex); return data.size(); }
  bool sends(uint16_t from, uint32_t to, uint16_t to_port, const std::string& s) {
    return lan->send(from, to, to_port, {reinterpret_cast<const uint8_t*>(s.data()), s.size()});
  }
};

struct Fixture : KernelFixture {
  std::vector<net::Invitation> invitations;
  explicit Fixture(const char* nick = "Dona") {
    REQUIRE(kernel().online().connect({.nick = nick, .port = port(), .this_machine = true},
                                      {[this](const net::Invitation& v) { invitations.push_back(v); }, {}}));
  }
  uint32_t rd(uint32_t a) { return *mem.translate<be<uint32_t>>(a); }
  void wr(uint32_t a, uint32_t v) { *mem.translate<be<uint32_t>>(a) = v; }
  template <class... A>
  uint32_t c(const char* name, A... a) { return static_cast<uint32_t>(call(name, a...)); }
  uint32_t address(uint32_t ip, uint16_t p) {
    const uint32_t a = alloc(16);
    wr(a, 2u << 16 | p);
    wr(a + 4, ip);
    return a;
  }
  uint32_t socket_at(uint16_t p) {
    const uint32_t s = c("NetDll_socket", 1u, 2u, 2u, 17u);
    REQUIRE(s != 0xFFFFFFFF);
    REQUIRE(c("NetDll_bind", 1u, s, address(0, p), 16u) == 0);
    const uint32_t on = alloc(4);
    wr(on, 1);
    REQUIRE(c("NetDll_ioctlsocket", 1u, s, 0x8004667Eu, on) == 0);
    return s;
  }
  std::string text(uint32_t a, uint32_t n) { return {mem.translate<char>(a), n}; }
  uint32_t text(const std::string& s) {
    const uint32_t a = alloc(static_cast<uint32_t>(s.size()) + 1);
    std::memcpy(mem.translate<char>(a), s.data(), s.size());
    return a;
  }
  // As the game's own library makes one. The guest object; `info`: XSESSION_INFO.
  uint32_t session(uint32_t flags, uint32_t info, uint32_t* handle = nullptr) {
    const uint32_t h = alloc(4), o = alloc(4), b = alloc(0x40), nonce = alloc(8);
    REQUIRE(c("XamSessionCreateHandle", h) == 0);
    REQUIRE(c("XamSessionRefObjByHandle", rd(h), o) == 0);
    const uint32_t values[] = {rd(o), flags, 7, 1, 0, info, nonce};
    for (uint32_t i = 0; i < 7; ++i) wr(b + i * 4, values[i]);
    REQUIRE(c("XMsgStartIORequest", 0xFBu, 0x000B0010u, 0u, b, 0x1Cu) == 0);
    if (handle != nullptr) *handle = rd(h);
    return rd(o);
  }
  uint32_t join(uint32_t object, uint64_t xuid, uint32_t message = 0x000B0012) {
    const uint32_t b = alloc(0x40), x = alloc(8), slot = alloc(4);
    *mem.translate<be<uint64_t>>(x) = xuid;
    const uint32_t values[] = {object, 1, xuid != 0 ? x : 0, slot, slot};
    for (uint32_t i = 0; i < 5; ++i) wr(b + i * 4, values[i]);
    return c("XMsgStartIORequest", 0xFBu, message, 0u, b, 0x14u);
  }
  net::SessionInfo info(uint32_t a) {
    net::SessionInfo out{};
    std::memcpy(out.data(), mem.translate<uint8_t>(a), out.size());
    return out;
  }
};

net::Invitation to(Fixture& f, const net::SessionInfo& session) {
  net::Invitation v;
  v.owner = kernel().online().lan().id();
  v.session = session;
  (void)f;
  return v;
}

}  // namespace

TEST_CASE("the local network looks like Xbox LIVE", "[unit][kernel][online]") {
  Fixture f;
  CHECK(f.c("XamUserGetSigninState", 0u) == 2);
  CHECK(f.c("XamUserGetSigninState", 1u) == 0);
  CHECK((f.c("NetDll_XNetGetEthernetLinkStatus", 1u) & 1) == 1);
  const uint32_t a = f.alloc(36), machine = f.alloc(8), ip = f.alloc(4), id = f.alloc(8), back = f.alloc(36);
  CHECK((f.c("NetDll_XNetGetTitleXnAddr", 1u, a) & 0x80) != 0);
  CHECK(f.c("NetDll_XNetXnAddrToMachineId", 1u, a, machine) == 0);
  CHECK(*f.mem.translate<be<uint64_t>>(machine) == kernel().online().lan().id());
  CHECK(f.c("NetDll_XNetXnAddrToInAddr", 1u, a, id, ip) == 0);
  CHECK(f.rd(ip) == kernel().online().lan().address());
  CHECK(f.c("NetDll_XNetInAddrToXnAddr", 1u, f.rd(ip), back, id) == 0);
  CHECK(std::memcmp(f.mem.translate<uint8_t>(a), f.mem.translate<uint8_t>(back), 36) == 0);
  CHECK(f.c("NetDll_XNetInAddrToXnAddr", 1u, 0x0A010203u, back, id) == kWsaEInval);

  const uint32_t listener = f.c("XamNotifyCreateListener", uint64_t{2}, 1u), what = f.alloc(4), param = f.alloc(4);
  CHECK(f.c("XNotifyGetNext", listener, 0u, what, param) == 1);
  CHECK(f.rd(what) == kXnLiveConnectionChanged);
  CHECK(f.rd(param) == kOnlineLogonEstablished);
}

TEST_CASE("the game's datagrams reach another game and come back", "[unit][kernel][online]") {
  Fixture f;
  Other other("Leo");
  const uint32_t us = kernel().online().lan().address(), them = other.lan->address();
  REQUIRE(soon([&] { return other.lan->peers().size() == 1 && kernel().online().lan().peers().size() == 1; }));
  const uint32_t s = f.socket_at(1000), buffer = f.alloc(64), from = f.alloc(16), size = f.alloc(4);
  f.wr(size, 16);

  CHECK(f.c("NetDll_recvfrom", 1u, s, buffer, 64u, 0u, from, size) == 0xFFFFFFFF);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaEWouldBlock);
  CHECK(f.c("NetDll_sendto", 1u, s, f.text("oi"), 2u, 0u, f.address(them, 1001), 16u) == 2);
  CHECK(soon([&] { return other.count() == 1; }));
  CHECK(other.data.front() == "1000>1001:oi");

  CHECK(other.sends(1001, us, 1000, "tudo bem?"));
  const uint32_t set = f.alloc(4 * 65), wait = f.alloc(8);
  f.wr(set, 1);
  f.wr(set + 4, s);
  f.wr(wait, 5);
  CHECK(f.c("NetDll_select", 1u, 0u, set, 0u, 0u, wait) == 1);
  CHECK(f.c("NetDll___WSAFDIsSet", s, set) == 1);
  CHECK(f.c("NetDll_recvfrom", 1u, s, buffer, 64u, 0u, from, size) == 9);
  CHECK(f.text(buffer, 9) == "tudo bem?");
  CHECK(f.rd(from + 4) == them);
  CHECK((f.rd(from) & 0xFFFF) == 1001);

  // A larger one than there is room for loses its end.
  CHECK(other.sends(1001, us, 1000, "0123456789"));
  CHECK(soon([&] { return kernel().online().sockets().readable(s); }));
  CHECK(f.c("NetDll_recvfrom", 1u, s, buffer, 4u, 0u, 0u, 0u) == 0xFFFFFFFF);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaEMsgSize);
  CHECK_FALSE(kernel().online().sockets().readable(s));

  // To itself.
  CHECK(f.c("NetDll_sendto", 1u, s, f.text("eu"), 2u, 0u, f.address(us, 1000), 16u) == 2);
  CHECK(f.c("NetDll_recv", 1u, s, buffer, 64u, 0u) == 2);

  CHECK(f.c("NetDll_socket", 1u, 2u, 1u, 6u) == 0xFFFFFFFF);  // no streams
  const uint32_t twin = f.c("NetDll_socket", 1u, 2u, 2u, 17u);
  CHECK(f.c("NetDll_bind", 1u, twin, f.address(0, 1000), 16u) == 0xFFFFFFFF);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaEAddrInUse);
  CHECK(f.c("NetDll_closesocket", 1u, s) == 0);
  CHECK(f.c("NetDll_recv", 1u, s, buffer, 64u, 0u) == 0xFFFFFFFF);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaENotSock);
}

TEST_CASE("a receive asked for in advance completes when the datagram comes", "[unit][kernel][online]") {
  Fixture f;
  Other other("Leo");
  const uint32_t us = kernel().online().lan().address();
  REQUIRE(soon([&] { return other.lan->peers().size() == 1; }));
  const uint32_t s = f.socket_at(1000), buffer = f.alloc(64), from = f.alloc(16), size = f.alloc(4);
  const uint32_t ov = f.alloc(20), list = f.alloc(8), got = f.alloc(4), flags = f.alloc(4), events = f.alloc(4);
  const uint32_t event = f.c("NetDll_WSACreateEvent");
  REQUIRE(event != 0);
  f.wr(ov + 0x10, event);
  f.wr(events, event);
  f.wr(list, 64);
  f.wr(list + 4, buffer);
  CHECK(f.c("NetDll_WSARecvFrom", 1u, s, list, 1u, got, flags, from, size, ov, 0u) == 0xFFFFFFFF);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaIoPending);
  CHECK(f.c("NetDll_WSAGetOverlappedResult", 1u, s, ov, got, 0u, flags) == 0);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaIoIncomplete);
  // Where the count goes is the caller's stack, somebody else's by the time the datagram comes: only the overlapped has it.
  f.wr(got, 0x71234560);
  CHECK(other.sends(7, us, 1000, "chegou"));
  CHECK(f.c("NetDll_WSAWaitForMultipleEvents", 1u, events, 0u, 5000u, 0u) == 0);
  CHECK(f.rd(got) == 0x71234560);
  CHECK(f.c("NetDll_WSAGetOverlappedResult", 1u, s, ov, got, 0u, flags) == 1);
  CHECK(f.rd(got) == 6);
  CHECK(f.text(buffer, 6) == "chegou");
  CHECK((f.rd(from) & 0xFFFF) == 7);

  CHECK(f.c("NetDll_WSAResetEvent", event) == 1);
  CHECK(f.c("NetDll_WSARecvFrom", 1u, s, list, 1u, got, flags, from, size, ov, 0u) == 0xFFFFFFFF);
  f.wr(got, 0x71234560);
  CHECK(f.c("NetDll_WSACancelOverlappedIO", 1u, s) == 0);
  CHECK(f.rd(got) == 0x71234560);
  CHECK(f.c("NetDll_WSAGetOverlappedResult", 1u, s, ov, got, 0u, flags) == 0);
  CHECK(f.c("NetDll_WSAGetLastError", 1u) == kWsaAborted);

  // One that is there already is received at once, and then the count is told.
  CHECK(other.sends(7, us, 1000, "ja"));
  CHECK(soon([&] { return f.c("NetDll_ioctlsocket", 1u, s, 0x4004667Fu, size) == 0 && f.rd(size) == 2; }));
  CHECK(f.c("NetDll_WSARecvFrom", 1u, s, list, 1u, got, flags, from, size, ov, 0u) == 0);
  CHECK(f.rd(got) == 2);
  CHECK(f.c("NetDll_WSACloseEvent", event) == 1);
}

TEST_CASE("a world has at most eight players, each with a name of their own", "[unit][kernel][online]") {
  Fixture f;
  const uint32_t info = f.alloc(60);
  CHECK_FALSE(kernel().online().world());
  uint32_t handle = 0;
  const uint32_t object = f.session(1, info, &handle);  // host
  CHECK(f.join(object, 0) == 0);
  REQUIRE(kernel().online().world());
  CHECK(kernel().online().players() == 1);
  const net::Invitation door = to(f, f.info(info));

  Other twin("DONA");
  REQUIRE(soon([&] { return twin.lan->peers().size() == 1 && twin.lan->peers()[0].playing; }));
  CHECK(twin.lan->ask_to_enter(door) == net::Entry::NickInUse);  // the owner's, whatever the case

  std::vector<std::unique_ptr<Other>> guests;
  for (int i = 1; i <= 7; ++i) {
    guests.push_back(std::make_unique<Other>("P" + std::to_string(i)));
    net::Lan& lan = *guests.back()->lan;
    REQUIRE(soon([&] { return lan.peer(door.owner).has_value() && kernel().online().lan().peer(lan.id()).has_value(); }));
    CHECK(lan.ask_to_enter(door) == net::Entry::Welcome);
    if (i % 2 == 0) CHECK(f.join(object, i % 4 == 0 ? Online::online_xuid_of(lan.nick()) : Online::visitor_xuid_of(lan.nick())) == 0);  // the others are still on their way
  }
  Other again("p3"), ninth("P9");
  for (Other* o : {&again, &ninth})
    REQUIRE(soon([&] { return o->lan->peer(door.owner).has_value() && kernel().online().lan().peer(o->lan->id()).has_value(); }));
  CHECK(again.lan->ask_to_enter(door) == net::Entry::NickInUse);
  CHECK(ninth.lan->ask_to_enter(door) == net::Entry::Full);
  CHECK(guests[1]->lan->ask_to_enter(door) == net::Entry::Welcome);  // P2 once more: it has its place
  CHECK(kernel().online().inside("p2"));
  CHECK(f.join(object, Online::visitor_xuid_of("P2"), 0x000B0013) == 0);  // the number the game uses for it
  CHECK_FALSE(kernel().online().inside("P2"));
  CHECK(ninth.lan->ask_to_enter(door) == net::Entry::Welcome);

  net::Invitation other_world = door;
  other_world.session[3] ^= 1;
  CHECK(ninth.lan->ask_to_enter(other_world) == net::Entry::Closed);
  const uint32_t b = f.alloc(0x40);
  f.wr(b, object);
  CHECK(f.c("XMsgStartIORequest", 0xFBu, 0x000B0011u, 0u, b, 4u) == 0);  // over
  CHECK(ninth.lan->ask_to_enter(door) == net::Entry::Closed);
  CHECK_FALSE(kernel().online().world());
  CHECK(f.c("NtClose", handle) == 0);
}

TEST_CASE("who enters somebody's world is known there by the name; at home always the same", "[unit][kernel][online]") {
  Fixture f("Leo");
  const uint32_t xuid = f.alloc(8);
  const auto offline = [&] {
    CHECK(f.c("XamUserGetXUID", 0u, 1u, xuid) == 0);
    return static_cast<uint64_t>(*f.mem.translate<be<uint64_t>>(xuid));
  };
  const auto online = [&] {
    CHECK(f.c("XamUserGetXUID", 0u, 2u, xuid) == 0);
    return static_cast<uint64_t>(*f.mem.translate<be<uint64_t>>(xuid));
  };
  CHECK(offline() == kLocalXuid);
  const uint32_t mine = f.alloc(60), theirs = f.alloc(60), b = f.alloc(0x40);
  const uint32_t own = f.session(1, mine);
  CHECK(offline() == kLocalXuid);
  f.wr(b, own);
  CHECK(f.c("XMsgStartIORequest", 0xFBu, 0x000B0011u, 0u, b, 4u) == 0);

  *f.mem.translate<uint8_t>(theirs) = 0x81;
  const uint32_t visit = f.session(0, theirs);
  const uint64_t there = offline();
  CHECK(there != kLocalXuid);
  CHECK(kernel().online().in_anothers_world());
  CHECK(online() == Online::online_xuid_of("leo"));
  CHECK((there >> 48) == 0xE001);
  CHECK(f.info(theirs)[0] == 0x81);  // the host's, untouched
  f.wr(b, visit);
  CHECK(f.c("XMsgStartIORequest", 0xFBu, 0x000B0011u, 0u, b, 4u) == 0);
  CHECK(offline() == kLocalXuid);
  CHECK_FALSE(kernel().online().in_anothers_world());
  CHECK(online() == kLocalXuid);  // at home the name tells nothing apart
  CHECK(Online::online_xuid_of("Leo") != Online::online_xuid_of("Lea"));
}

TEST_CASE("a visitor notices that the host is gone", "[unit][kernel][online]") {
  Fixture f("Leo");
  auto host = std::make_unique<Other>("Bia");
  const uint64_t id = host->lan->id();
  REQUIRE(soon([&] { return kernel().online().lan().peer(id).has_value(); }));
  kernel().online().host_wait = 200ms;
  CHECK_FALSE(kernel().online().host_gone());  // in no world
  const uint32_t theirs = f.alloc(60);
  *f.mem.translate<uint8_t>(theirs) = 0x81;
  *f.mem.translate<be<uint64_t>>(theirs + 8 + 0x18) = id;
  f.session(0, theirs);
  CHECK_FALSE(kernel().online().host_gone());
  host.reset();
  REQUIRE(soon([&] { return !kernel().online().lan().peer(id).has_value(); }));
  CHECK_FALSE(kernel().online().host_gone());  // it may come back
  CHECK(soon([&] { return kernel().online().host_gone(); }));
}

TEST_CASE("an accepted invitation is handed to the game", "[unit][kernel][online]") {
  Fixture f("Leo");
  const uint32_t listener = f.c("XamNotifyCreateListener", uint64_t{2}, 1u), what = f.alloc(4), param = f.alloc(4);
  f.c("XNotifyGetNext", listener, 0u, what, param);
  net::Lan::Handlers h;
  h.entry = [](const net::Peer&, const net::SessionId&) { return net::Entry::Welcome; };
  auto host = net::Lan::open({.nick = "Bia", .port = port(), .this_machine = true}, std::move(h));
  REQUIRE(host);
  net::Lan& bia = *host.value();
  const uint64_t us = kernel().online().lan().id();
  REQUIRE(soon([&] { return bia.peer(us).has_value() && kernel().online().lan().peer(bia.id()).has_value(); }));
  net::Invitation v;
  v.owner = bia.id();
  v.owner_nick = "Bia";
  v.session.fill(5);
  REQUIRE(bia.invite(us, v));
  REQUIRE(f.invitations.size() == 1);

  const uint32_t list = f.alloc(0x208), out = f.alloc(0x54), user = f.alloc(4);
  f.wr(list + 0xC, user);
  f.wr(list + 0x1C, out);
  CHECK(f.c("XMsgInProcessCall", 0xFCu, 0x00058023u, 0u, list) != 0);  // none yet
  const uint32_t xuid = f.alloc(8);
  const auto number = [&] {
    CHECK(f.c("XamUserGetXUID", 0u, 7u, xuid) == 0);
    return static_cast<uint64_t>(*f.mem.translate<be<uint64_t>>(xuid));
  };
  CHECK(number() == kLocalXuid);
  CHECK(kernel().online().enter(f.invitations[0]) == net::Entry::Welcome);
  CHECK(number() == Online::visitor_xuid_of("Leo"));  // the game asks before it makes the session
  CHECK(f.c("XNotifyGetNext", listener, 0u, what, param) == 1);
  CHECK(f.rd(what) == kXnLiveInviteAccepted);
  CHECK(f.c("XMsgInProcessCall", 0xFCu, 0x00058023u, 0u, list) == 0);
  CHECK(f.info(out + 0x14) == v.session);
  CHECK(f.rd(out + 0x10) == 0x584111F7);
  f.session(1, f.alloc(60));  // a world of its own after all
  CHECK(number() == kLocalXuid);
}

TEST_CASE("everybody on the network is a friend, or the game sends the guest away", "[unit][kernel][online]") {
  Fixture f;
  const uint32_t xuids = f.alloc(16), result = f.alloc(4);
  CHECK(f.c("XamUserAreUsersFriends", 0u, xuids, 1u, result, 0u) == 0);
  CHECK(f.rd(result) == 1);
  kernel().online().disconnect();
  CHECK(f.c("XamUserAreUsersFriends", 0u, xuids, 1u, result, 0u) == 0);
  CHECK(f.rd(result) == 0);
}

TEST_CASE("the friends list exists and is empty", "[unit][kernel][online]") {
  Fixture f;
  const uint32_t list = f.alloc(0x208), user = f.alloc(4), first = f.alloc(4), count = f.alloc(4), size = f.alloc(4), handle = f.alloc(4);
  const uint32_t args[] = {user, first, count, size, handle};
  for (uint32_t i = 0; i < 5; ++i) f.wr(list + i * 0x10 + 0xC, args[i]);
  f.wr(count, 100);
  REQUIRE(f.c("XMsgInProcessCall", 0xFCu, 0x00058020u, 0u, list) == 0);
  CHECK(f.rd(size) == 100 * 0xC4);
  REQUIRE(f.rd(handle) != 0);
  const uint32_t got = f.alloc(4), items = f.alloc(0xC4);
  f.wr(got, 7);
  CHECK(f.c("XamEnumerate", f.rd(handle), 0u, items, 0xC4u, got, 0u) == ERROR_NO_MORE_FILES);
  CHECK(f.rd(got) == 0);
}

TEST_CASE("a player is one, by either of their numbers", "[unit][kernel][online]") {
  Fixture f;
  const uint32_t object = f.session(1, f.alloc(60));
  REQUIRE(f.join(object, 0) == 0);
  REQUIRE(f.join(object, Online::visitor_xuid_of("Bia")) == 0);
  REQUIRE(f.join(object, Online::online_xuid_of("Bia")) == 0);
  CHECK(kernel().online().players() == 2);
  REQUIRE(f.join(object, Online::visitor_xuid_of("Bia"), 0x000B0013) == 0);
  CHECK_FALSE(kernel().online().inside("Bia"));
}

TEST_CASE("leaving one's own world may take long before the other one", "[unit][kernel][online]") {
  Fixture f("Leo");
  net::Lan::Handlers h;
  h.entry = [](const net::Peer&, const net::SessionId&) { return net::Entry::Welcome; };
  auto host = net::Lan::open({.nick = "Bia", .port = port(), .this_machine = true}, std::move(h));
  REQUIRE(host);
  const uint64_t us = kernel().online().lan().id();
  REQUIRE(soon([&] { return host.value()->peer(us) && kernel().online().lan().peer(host.value()->id()); }));
  const uint32_t own = f.session(1, f.alloc(60)), b = f.alloc(0x40);
  kernel().online().on_the_way = 300ms;
  net::Invitation v;
  v.owner = host.value()->id();
  REQUIRE(kernel().online().enter(v) == net::Entry::Welcome);
  std::this_thread::sleep_for(400ms);  // saving
  CHECK_FALSE(kernel().online().visiting());
  f.wr(b, own);
  REQUIRE(f.c("XMsgStartIORequest", 0xFBu, 0x000B0011u, 0u, b, 4u) == 0);
  CHECK(kernel().online().visiting());
  std::this_thread::sleep_for(400ms);
  CHECK_FALSE(kernel().online().visiting());  // it never went
}

TEST_CASE("the answers to a lookup that was let go do not reach the next one", "[unit][kernel][online]") {
  Fixture f;
  // There, and never answers.
  const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  to.sin_port = htons(port());
  const std::string hello("LRLN\x01\x01\x4D\0\0\0\0\0\0\0\x03" "Bia\0", 19);
  (void)!::sendto(s, hello.data(), hello.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
  REQUIRE(soon([&] { return kernel().online().lan().peers().size() == 1; }));
  const uint32_t addr = f.alloc(36), id = f.alloc(8), addrs = f.alloc(4), ids = f.alloc(4), out = f.alloc(4);
  *f.mem.translate<be<uint64_t>>(addr + 0x18) = 0x4D;
  f.wr(addrs, addr);
  f.wr(ids, id);
  const auto look = [&] {
    REQUIRE(f.c("NetDll_XNetQosLookup", 1u, 1u, addrs, ids, 0u, 0u, 0u, 0u, 4u, 0u, 0u, 0u, out) == 0);
    return f.rd(out);
  };
  const uint32_t first = look();
  CHECK(f.c("NetDll_XNetQosRelease", 1u, first) == 0);
  std::this_thread::sleep_for(1s);
  const uint32_t second = look();
  REQUIRE(second == first);  // the same memory again
  std::this_thread::sleep_for(1300ms);
  CHECK(f.rd(second + 4) == 1);
  CHECK(soon([&] { return f.rd(second + 4) == 0; }));
  CHECK(f.c("NetDll_XNetQosRelease", 1u, second) == 0);
  ::close(s);
}

TEST_CASE("quality of service probes reach the host", "[unit][kernel][online]") {
  Fixture f;
  net::Lan::Handlers h;
  h.details = [](const net::SessionId& s) -> std::optional<std::vector<uint8_t>> {
    return s[0] == 7 ? std::optional(std::vector<uint8_t>{1, 2, 3}) : std::nullopt;
  };
  auto host = net::Lan::open({.nick = "Bia", .port = port(), .this_machine = true}, std::move(h));
  REQUIRE(host);
  REQUIRE(soon([&] { return kernel().online().lan().peers().size() == 1; }));
  // Its address, as an invitation brings it.
  const uint32_t addr = f.alloc(36), id = f.alloc(8), addrs = f.alloc(4), ids = f.alloc(4), out = f.alloc(4), events = f.alloc(4);
  *f.mem.translate<be<uint64_t>>(addr + 0x18) = host.value()->id();
  *f.mem.translate<uint8_t>(id) = 7;
  f.wr(addrs, addr);
  f.wr(ids, id);
  const uint32_t event = f.c("NetDll_WSACreateEvent");
  f.wr(events, event);
  CHECK(f.c("NetDll_XNetQosLookup", 1u, 1u, addrs, ids, 0u, 0u, 0u, 0u, 4u, 0u, 0u, event, out) == 0);
  CHECK(f.c("NetDll_WSAWaitForMultipleEvents", 1u, events, 0u, 5000u, 0u) == 0);
  const uint32_t qos = f.rd(out);
  CHECK(f.rd(qos) == 1);
  CHECK(f.rd(qos + 4) == 0);
  CHECK((f.rd(qos + 8) >> 24) == (1 | 2 | 8));
  CHECK((f.rd(qos + 8 + 4) & 0xFFFF) == 3);
  CHECK(f.text(f.rd(qos + 8 + 8), 3) == "\x01\x02\x03");
  CHECK(f.c("NetDll_XNetQosRelease", 1u, qos) == 0);
  CHECK(f.c("NetDll_XNetQosRelease", 1u, qos) == kWsaEInval);
}

namespace {

// Answers LanPlay's boxes in order, by the button's text; what is not expected is closed.
struct Answers {
  std::mutex mutex;
  std::vector<MessageBox> shown;
  std::vector<std::string> replies;
  std::optional<uint32_t> operator()(const MessageBox& box) {
    std::lock_guard lock(mutex);
    shown.push_back(box);
    if (shown.size() > replies.size()) return std::nullopt;
    for (uint32_t i = 0; i < box.buttons.size(); ++i)
      if (box.buttons[i] == replies[shown.size() - 1]) return i;
    return std::nullopt;
  }
  size_t count() { std::lock_guard lock(mutex); return shown.size(); }
};

}  // namespace

TEST_CASE("an invitation asks twice before entering", "[unit][kernel][online]") {
  Fixture f;
  std::atomic<int> refused{0}, accepted{0};
  net::Entry verdict = net::Entry::Welcome;
  net::Lan::Handlers h;
  h.answer = [&](const net::Peer&, bool yes) { ++(yes ? accepted : refused); };
  h.entry = [&](const net::Peer&, const net::SessionId&) { return verdict; };
  auto host = net::Lan::open({.nick = "Bia", .port = port(), .this_machine = true}, std::move(h));
  REQUIRE(host);
  REQUIRE(soon([&] { return kernel().online().lan().peers().size() == 1 && host.value()->peers().size() == 1; }));
  net::Invitation v;
  v.from = v.owner = host.value()->id();
  v.nick = v.owner_nick = "Bia";
  v.session.fill(5);
  Answers a;
  lr::runtime::LanPlay play(kernel().online(), [&](const MessageBox& b) { return a(b); });

  SECTION("no to the first") {
    a.replies = {"Recusar"};
    play.invited(v);
    CHECK(soon([&] { return refused == 1; }));
    CHECK(a.count() == 1);
    CHECK(a.shown[0].title == "Convite de Bia");
    CHECK(a.shown[0].seconds == lr::runtime::LanPlay::kSeconds);
    CHECK_FALSE(kernel().online().accepted());
  }
  SECTION("not now to the second") {
    a.replies = {"Aceitar", "Agora não"};
    play.invited(v);
    CHECK(soon([&] { return refused == 1; }));
    CHECK(a.count() == 2);
    CHECK_FALSE(kernel().online().accepted());
  }
  SECTION("yes twice") {
    a.replies = {"Aceitar", "Entrar"};
    play.invited(v);
    CHECK(soon([&] { return kernel().online().accepted().has_value(); }));
    CHECK(soon([&] { return accepted == 1; }));
  }
  SECTION("the owner says no") {
    const auto [why, title] = GENERATE(table<net::Entry, const char*>({{net::Entry::Full, "Mundo cheio"},
                                                                        {net::Entry::NickInUse, "Nick em uso"},
                                                                        {net::Entry::Closed, "Mundo fechado"}}));
    verdict = why;
    a.replies = {"Aceitar", "Entrar", "OK"};
    play.invited(v);
    REQUIRE(soon([&] { return a.count() == 3; }));
    CHECK(a.shown[2].title == title);
    CHECK_FALSE(kernel().online().accepted());
  }
}

TEST_CASE("the players' list invites several without closing", "[unit][kernel][online]") {
  Fixture f;
  std::atomic<int> got{0};
  std::vector<std::unique_ptr<net::Lan>> others;
  for (const char* nick : {"Bia", "Caio"}) {
    net::Lan::Handlers h;
    h.invitation = [&](const net::Invitation& v) { got += v.nick == "Dona"; };
    auto r = net::Lan::open({.nick = nick, .port = port(), .this_machine = true}, std::move(h));
    REQUIRE(r);
    others.push_back(std::move(r.value()));
  }
  REQUIRE(soon([&] { return kernel().online().lan().peers().size() == 2; }));
  Answers a;
  lr::runtime::LanPlay play(kernel().online(), [&](const MessageBox& b) { return a(b); });
  SECTION("outside a world there is nothing to invite to") {
    a.replies = {"OK"};
    play.show_players();
    REQUIRE(soon([&] { return a.count() == 1; }));
    CHECK(a.shown[0].title == "Jogar em rede");
  }
  SECTION("in a world") {
    const uint32_t s = f.session(1 | 0x20, f.alloc(60));
    REQUIRE(f.join(s, 0) == 0);
    a.replies = {"Bia", "Caio", "Fechar"};
    play.show_players();
    REQUIRE(soon([&] { return a.count() == 3 && got == 2; }));
    CHECK(a.shown[1].buttons[0] == "Bia (convidado)");
    CHECK(a.shown[1].text.starts_with("Convite enviado para Bia."));
    CHECK(a.shown[2].buttons[1] == "Caio (convidado)");
  }
}
