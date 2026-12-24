// SPDX-License-Identifier: MIT
// XNet: addresses, session keys and quality of service probes. With no local network connected (runtime/kernel/online.h) there is
// no link and nothing to reach; with it, the other games on it are the consoles there are. Every NetDll_* import takes the calling module (caller) in r3 before its Winsock/XNet arguments (Xenia's
// xam_net.cc; semantic reference only, no code copied). The sockets are in exports/socket.cpp.
// The background download mode (a LIVE marketplace service) is accepted and reads 0, as kernel-imports.md plans.
#include <arpa/inet.h>
#include <sys/random.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/online.h"
#include "runtime/kernel/registry.h"

namespace lr::kernel {
using lr::runtime::be;

namespace {

using U32Ptr = GuestPtr<be<uint32_t>>;

bool on() { return kernel().online().on(); }
Online& online() { return kernel().online(); }
net::SessionId session_at(const uint8_t* p) {
  net::SessionId id{};
  std::memcpy(id.data(), p, id.size());
  return id;
}

// XNQOS: count +0, pending +4, then an XNQOSINFO for each target: flags +0, probes sent +2 and answered +4, data size +6 and
// address +8, round trip least +0xC and usual +0xE (ms), bits per second up +0x10 and down +0x14.
constexpr uint32_t kProbeBytes = 24;
constexpr uint8_t kProbeComplete = 1, kProbeContacted = 2, kProbeData = 8;
struct Target {
  uint32_t ip = 0;
  net::SessionId session{};
};
// The lookups the guest has not released: a thread answers them.
std::mutex g_probes_mutex;
std::map<uint32_t, uint64_t> g_probes;  // each with its own number: the next lookup may get the same memory

void put16(uint8_t* p, uint16_t v) { *reinterpret_cast<be<uint16_t>*>(p) = v; }
void put32(uint8_t* p, uint32_t v) { *reinterpret_cast<be<uint32_t>*>(p) = v; }

void answer_probe(uint32_t qos, uint64_t number, uint32_t index, std::optional<std::vector<uint8_t>> data, uint32_t milliseconds) {
  std::lock_guard<std::mutex> lock(g_probes_mutex);
  if (const auto it = g_probes.find(qos); it == g_probes.end() || it->second != number) return;
  uint8_t* base = kernel().memory().base();
  uint8_t* info = base + qos + 8 + index * kProbeBytes;
  uint8_t flags = kProbeComplete;
  if (data) {
    flags |= kProbeContacted;
    put16(info + 2, 4);
    put16(info + 4, 4);
    put16(info + 0xC, static_cast<uint16_t>(milliseconds));
    put16(info + 0xE, static_cast<uint16_t>(milliseconds));
    put32(info + 0x10, 10'000'000);
    put32(info + 0x14, 10'000'000);
    if (!data->empty())
      if (const uint32_t copy = kernel().pool_alloc(static_cast<uint32_t>(data->size()), 0); copy != 0) {
        std::memcpy(base + copy, data->data(), data->size());
        put16(info + 6, static_cast<uint16_t>(data->size()));
        put32(info + 8, copy);
        flags |= kProbeData;
      }
  }
  std::atomic_thread_fence(std::memory_order_release);
  info[0] = flags;
  put32(base + qos + 4, *reinterpret_cast<be<uint32_t>*>(base + qos + 4) - 1);
}

void set_event(uint32_t handle) {
  const auto obj = kernel().objects().get(handle);
  if (obj && obj->kind() == ObjectKind::Event && obj->guest_header() != 0) kernel().dispatcher().set_event(obj->guest_header());
}

// The XNQOS for `targets`, being answered. 0: out of memory.
uint32_t look_up(std::vector<Target> targets, uint32_t event) {
  const auto count = static_cast<uint32_t>(targets.size());
  const uint32_t qos = kernel().pool_alloc(8 + std::max(count, 1u) * kProbeBytes, 0);
  if (qos == 0) return 0;
  put32(kernel().memory().base() + qos, count);
  put32(kernel().memory().base() + qos + 4, count);
  uint64_t number = 0;
  {
    static uint64_t last = 0;
    std::lock_guard<std::mutex> lock(g_probes_mutex);
    g_probes[qos] = number = ++last;
  }
  std::thread([targets = std::move(targets), qos, number, event] {
    for (uint32_t i = 0; i < targets.size(); ++i) {
      const auto start = std::chrono::steady_clock::now();
      auto data = online().lan().ask_details(targets[i].ip, targets[i].session);
      const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
      answer_probe(qos, number, i, std::move(data), static_cast<uint32_t>(std::max<int64_t>(took, 1)));
      if (event != 0) set_event(event);
    }
  }).detach();
  return qos;
}

}  // namespace

namespace exports {

// NetDll_WSAStartup(caller, version, WSADATA*): 0, filling WSADATA like Xenia's non-Windows path: the requested
// version, empty description/status, 100 sockets, 1024-byte datagrams. X_WSADATA: version +0, version_high +2,
// description[257] +4, system_status[129] +0x105, max_sockets +0x186, max_udpdg +0x188 (vendor_info untouched).
uint32_t NetDll_WSAStartup(GuestCall& c, uint32_t /*caller*/, uint16_t version, GuestPtr<uint8_t> data) {
  if (data.valid_range(0x18A)) {
    uint8_t* p = data.get(c.base);
    *reinterpret_cast<be<uint16_t>*>(p + 0x000) = version;
    *reinterpret_cast<be<uint16_t>*>(p + 0x002) = version;
    std::memset(p + 0x004, 0, 257 + 129);
    *reinterpret_cast<be<uint16_t>*>(p + 0x186) = 100;
    *reinterpret_cast<be<uint16_t>*>(p + 0x188) = 1024;
  }
  return 0;
}

// NetDll_XNetGetTitleXnAddr / NetDll_XNetGetDebugXnAddr(caller, XNADDR*): offline, the 36-byte XNADDR is zeroed
// and the answer is XNET_GET_XNADDR_NONE (1), a final state (PENDING, 0, would make the game poll).
constexpr uint32_t kXnAddrNone = 1;
constexpr uint32_t kXnAddrOnline = 0x80 | 0x40 | 0x20 | 8 | 2;  // on LIVE, with DNS and a gateway, by DHCP, over Ethernet
uint32_t NetDll_XNetGetTitleXnAddr(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> addr) {
  if (on()) {
    if (addr.valid_range(kXnAddrBytes)) std::memcpy(addr.get(c.base), online().address().data(), kXnAddrBytes);
    return kXnAddrOnline;
  }
  if (addr.valid_range(kXnAddrBytes)) std::memset(addr.get(c.base), 0, kXnAddrBytes);
  return kXnAddrNone;
}
uint32_t NetDll_XNetGetDebugXnAddr(GuestCall& c, uint32_t caller, GuestPtr<uint8_t> addr) {
  return NetDll_XNetGetTitleXnAddr(c, caller, addr);
}

// NetDll_XNetRandom(caller, buffer*, length): real randomness; it needs no network. 0 = success.
uint32_t NetDll_XNetRandom(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> buffer, uint32_t length) {
  if (length == 0 || !buffer.valid_range(length)) return 0;
  uint8_t* p = buffer.get(c.base);
  for (uint32_t done = 0; done < length;) {
    const ssize_t n = getrandom(p + done, std::min<uint32_t>(length - done, 256), 0);  // up to 256 bytes never fails
    if (n > 0) done += static_cast<uint32_t>(n);
  }
  return 0;
}

// NetDll_XNetCreateKey(caller, XNKID* (8 bytes), XNKEY* (16 bytes)): a random session key; the top bits of the id's
// first byte are 0 (a system link key).
uint32_t NetDll_XNetCreateKey(GuestCall& c, uint32_t caller, GuestPtr<uint8_t> id, GuestPtr<uint8_t> key) {
  if (!id.valid_range(8) || !key.valid_range(16)) return kWsaEInval;
  NetDll_XNetRandom(c, caller, id, 8);
  NetDll_XNetRandom(c, caller, key, 16);
  *id.get(c.base) &= 0x0F;
  return 0;
}

// NetDll_XNetGetOpt(caller, option, value*, size*): option 1 (XNET_OPTID_STARTUP_PARAMS) is the 13-byte
// XNetStartupParams, the XDK's documented defaults; a short buffer is WSAEMSGSIZE with the size needed.
uint32_t NetDll_XNetGetOpt(GuestCall& c, uint32_t /*caller*/, uint32_t option, GuestPtr<uint8_t> value,
                           GuestPtr<be<uint32_t>> size) {
  constexpr uint8_t kDefaults[13] = {13, 0, 8, 32, 16, 16, 8, 32, 64, 2, 3, 8, 2};
  if (option != 1 || !size.valid_range(4)) return kWsaEInval;
  const uint32_t room = *size.get(c.base);
  *size.get(c.base) = sizeof kDefaults;
  if (room < sizeof kDefaults || !value.valid_range(sizeof kDefaults)) return kWsaEMsgSize;
  std::memcpy(value.get(c.base), kDefaults, sizeof kDefaults);
  return 0;
}

uint32_t NetDll_XNetGetEthernetLinkStatus(uint32_t /*caller*/) { return on() ? 1 | 2 | 8 : 0; }  // active, 100 Mbps, full duplex

// NetDll_XNetRegisterKey(caller, XNKID*, XNKEY*) and its opposite: which sessions this game takes part in. Nothing is encrypted.
uint32_t NetDll_XNetRegisterKey(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> id, uint32_t /*key*/) {
  if (id.valid_range(8)) online().set_key(session_at(id.get(c.base)), true);
  return 0;
}
uint32_t NetDll_XNetUnregisterKey(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> id) {
  if (id.valid_range(8)) online().set_key(session_at(id.get(c.base)), false);
  return 0;
}

// NetDll_XNetXnAddrToInAddr(caller, XNADDR*, XNKID*, IN_ADDR*).
uint32_t NetDll_XNetXnAddrToInAddr(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> addr, GuestPtr<uint8_t> id, U32Ptr out) {
  if (!on() || !addr.valid_range(kXnAddrBytes) || !out.valid_range(4)) return kWsaEInval;
  const uint32_t ip = online().ip_of(addr.get(c.base), id.valid_range(8) ? id.get(c.base) : nullptr);
  *out.get(c.base) = ip;
  return ip != 0 ? 0 : kWsaEInval;
}
// NetDll_XNetInAddrToXnAddr(caller, IN_ADDR (by value), XNADDR*, XNKID*).
uint32_t NetDll_XNetInAddrToXnAddr(GuestCall& c, uint32_t /*caller*/, uint32_t ip, GuestPtr<uint8_t> addr, GuestPtr<uint8_t> id) {
  XnAddr a{};
  net::SessionId session{};
  if (!on() || !online().address_at(ip, a, session)) return kWsaEInval;
  if (addr.valid_range(kXnAddrBytes)) std::memcpy(addr.get(c.base), a.data(), a.size());
  if (id.valid_range(8)) std::memcpy(id.get(c.base), session.data(), session.size());
  return 0;
}
// NetDll_XNetXnAddrToMachineId(caller, XNADDR*, machine id*), XNetLogonGetMachineID(machine id*).
uint32_t NetDll_XNetXnAddrToMachineId(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> addr, GuestPtr<be<uint64_t>> out) {
  if (!addr.valid_range(kXnAddrBytes) || !out.valid_range(8)) return kWsaEInval;
  const uint64_t machine = Online::machine_of(addr.get(c.base));
  *out.get(c.base) = machine;
  return machine != 0 ? 0 : kWsaEInval;
}
uint32_t XNetLogonGetMachineID(GuestCall& c, GuestPtr<be<uint64_t>> out) {
  if (out.valid_range(8)) *out.get(c.base) = on() ? online().lan().id() : 0;
  return on() ? 0 : 0x80151802;  // XONLINE_E_LOGON_NOT_LOGGED_ON
}
// NetDll_XNetGetXnAddrPlatform(caller, XNADDR*, platform*): all are what this one is.
uint32_t NetDll_XNetGetXnAddrPlatform(GuestCall& c, uint32_t /*caller*/, uint32_t /*addr*/, U32Ptr out) {
  if (out.valid_range(4)) *out.get(c.base) = 1;
  return 0;
}
// NetDll_XNetConnect(caller, IN_ADDR), NetDll_XNetGetConnectStatus(caller, IN_ADDR): idle 0, connected 2, lost 3. There is
// nothing to negotiate: whoever is on the network is connected.
uint32_t NetDll_XNetConnect(uint32_t /*caller*/, uint32_t /*ip*/) { return on() ? 0 : kWsaEInval; }
uint32_t NetDll_XNetGetConnectStatus(uint32_t /*caller*/, uint32_t ip) {
  if (!on()) return 0;
  return ip == online().lan().address() || ip == 0x7F000001 || online().lan().peer_at(ip) ? 2 : 3;
}

// NetDll_XNetQosListen(caller, XNKID*, data*, size, bits per second, flags): what to answer to who asks about the session.
uint32_t NetDll_XNetQosListen(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> id, GuestPtr<uint8_t> data, uint32_t size,
                              uint32_t /*bits*/, uint32_t flags) {
  constexpr uint32_t kEnable = 1, kDisable = 2, kSetData = 4, kRelease = 0x10;
  if (!on() || !id.valid_range(8)) return 0;
  const net::SessionId session = session_at(id.get(c.base));
  if ((flags & (kDisable | kRelease)) != 0) online().set_probe_answer(session, std::nullopt);
  else if ((flags & kSetData) != 0 && size <= 1024 && (size == 0 || data.valid_range(size)))
    online().set_probe_answer(session, std::vector<uint8_t>(data.get(c.base), data.get(c.base) + size));
  else if ((flags & kEnable) != 0) online().set_probe_answer(session, std::vector<uint8_t>{});
  return 0;
}

// NetDll_XNetQosLookup(caller, consoles, XNADDR*[], XNKID*[], XNKEY*[], gateways, IN_ADDR[], service ids[], probes, bits per
// second, flags, event, XNQOS**).
uint32_t NetDll_XNetQosLookup(GuestCall& c, uint32_t /*caller*/, uint32_t consoles, U32Ptr addrs, U32Ptr ids, uint32_t /*keys*/,
                              uint32_t gateways, uint32_t /*gateway_addrs*/, uint32_t /*services*/, uint32_t /*probes*/,
                              uint32_t /*bits*/, uint32_t /*flags*/, uint32_t event, U32Ptr out) {
  if (!on()) return kWsaENetDown;
  if (consoles + gateways == 0 || consoles > 64 || gateways > 64 || !out.valid_range(4)) return kWsaEInval;
  if (consoles != 0 && (!addrs.valid_range(consoles * 4) || !ids.valid_range(consoles * 4))) return kWsaEInval;
  std::vector<Target> targets(consoles + gateways);  // a gateway is nobody
  for (uint32_t i = 0; i < consoles; ++i) {
    const GuestPtr<uint8_t> addr{addrs.get(c.base)[i]}, id{ids.get(c.base)[i]};
    if (!addr.valid_range(kXnAddrBytes) || !id.valid_range(8)) return kWsaEInval;
    targets[i] = {online().ip_of(addr.get(c.base), id.get(c.base)), session_at(id.get(c.base))};
  }
  const uint32_t qos = look_up(std::move(targets), event);
  *out.get(c.base) = qos;
  return qos != 0 ? 0 : 10055;  // WSAENOBUFS
}

// NetDll_XNetQosServiceLookup(caller, flags, event, XNQOS**): the servers are not there; the answer comes, and says so.
uint32_t NetDll_XNetQosServiceLookup(GuestCall& c, uint32_t /*caller*/, uint32_t /*flags*/, uint32_t event, U32Ptr out) {
  if (!on()) return kWsaENetDown;
  if (!out.valid_range(4)) return kWsaEInval;
  const uint32_t qos = look_up(std::vector<Target>(1), event);
  *out.get(c.base) = qos;
  return qos != 0 ? 0 : 10055;
}

uint32_t NetDll_XNetQosRelease(GuestCall& c, uint32_t /*caller*/, uint32_t qos) {
  std::lock_guard<std::mutex> lock(g_probes_mutex);
  if (g_probes.erase(qos) == 0) return kWsaEInval;
  const uint32_t count = *U32Ptr{qos}.get(c.base);
  for (uint32_t i = 0; i < count; ++i)
    if (const uint32_t data = *U32Ptr{qos + 8 + i * kProbeBytes + 8}.get(c.base); data != 0) kernel().pool_free(data);
  kernel().pool_free(qos);
  return 0;
}

// NetDll_XNetQosGetListenStats(caller, XNKID*, XNQOSLISTENSTATS*): the size is there already, the counters are nobody's.
uint32_t NetDll_XNetQosGetListenStats(GuestCall& c, uint32_t /*caller*/, uint32_t /*id*/, GuestPtr<uint8_t> stats) {
  if (stats.valid_range(0x24)) std::memset(stats.get(c.base) + 4, 0, 0x20);
  return 0;
}

// NetDll_inet_addr(caller, text*): dotted decimal to a network-order address; INADDR_NONE when it is not one.
uint32_t NetDll_inet_addr(GuestCall& c, uint32_t /*caller*/, GuestPtr<char> text) {
  if (!text.valid_range(16)) return 0xFFFFFFFF;
  char copy[16] = {};
  std::memcpy(copy, text.get(c.base), 15);
  in_addr a{};
  return inet_pton(AF_INET, copy, &a) == 1 ? __builtin_bswap32(a.s_addr) : 0xFFFFFFFF;
}

// XamVoiceCreate(user, ?, voice*): no headset, no voice object (as Xenia): *voice = 0, ERROR_ACCESS_DENIED.
uint32_t XamVoiceCreate(GuestCall& c, uint32_t /*user*/, uint32_t /*unknown*/, GuestPtr<be<uint32_t>> voice) {
  if (voice.valid_range(4)) *voice.get(c.base) = 0;
  return 5;
}

}  // namespace exports

LR_KERNEL(NetDll_XNetRandom);
LR_KERNEL(NetDll_XNetCreateKey);
LR_KERNEL(NetDll_XNetGetOpt);
LR_KERNEL(NetDll_inet_addr);
LR_KERNEL_STUB_FN(XamVoiceCreate);         // no headset, no voice object
LR_KERNEL_STUB(XamVoiceClose, 0);          // nothing was created
LR_KERNEL_STUB(XamVoiceSubmitPacket, 0);   // dropped
LR_KERNEL_STUB(NetDll_XNetReplaceKey, 0);
LR_KERNEL_STUB(NetDll_XNetUnregisterInAddr, 0);
LR_KERNEL_STUB(NetDll_XNetCleanup, 0);
LR_KERNEL_STUB(NetDll_XNetSetOpt, 0);
LR_KERNEL_STUB(NetDll_XNetSetSystemLinkPort, 0);
LR_KERNEL_STUB(NetDll_XNetGetBroadcastVersionStatus, 0);  // no incompatible peer seen
LR_KERNEL_STUB(NetDll_XNetServerToInAddr, 10022);     // no LIVE server
LR_KERNEL_STUB(NetDll_XNetDnsLookup, 10050);          // WSAENETDOWN
LR_KERNEL_STUB(NetDll_XNetDnsRelease, 0);
LR_KERNEL(NetDll_XNetRegisterKey);
LR_KERNEL(NetDll_XNetUnregisterKey);
LR_KERNEL(NetDll_XNetGetEthernetLinkStatus);
LR_KERNEL(NetDll_XNetXnAddrToInAddr);
LR_KERNEL(NetDll_XNetInAddrToXnAddr);
LR_KERNEL(NetDll_XNetXnAddrToMachineId);
LR_KERNEL(NetDll_XNetGetXnAddrPlatform);
LR_KERNEL(XNetLogonGetMachineID);
LR_KERNEL_STUB(XNetLogonGetTitleID, 0x584111F7);  // Minecraft: Xbox 360 Edition
LR_KERNEL(NetDll_XNetConnect);
LR_KERNEL(NetDll_XNetGetConnectStatus);
LR_KERNEL(NetDll_XNetQosListen);
LR_KERNEL(NetDll_XNetQosLookup);
LR_KERNEL(NetDll_XNetQosServiceLookup);
LR_KERNEL(NetDll_XNetQosRelease);
LR_KERNEL(NetDll_XNetQosGetListenStats);
LR_KERNEL_STUB(NetDll_WSACleanup, 0);
LR_KERNEL_STUB(NetDll_XHttpStartup, 0);  // FALSE: no HTTP, the client must not go on to open a session

LR_KERNEL_STUB_FN(NetDll_WSAStartup);                 // Winsock "started": offline, nothing to initialize
LR_KERNEL_STUB(NetDll_XNetStartup, 0);                // XNet "started": offline, nothing to initialize
LR_KERNEL_STUB_FN(NetDll_XNetGetTitleXnAddr);         // offline: zeroed address, XNET_GET_XNADDR_NONE
LR_KERNEL_STUB_FN(NetDll_XNetGetDebugXnAddr);         // same
LR_KERNEL_STUB(XamBackgroundDownloadSetMode, 0);      // offline: no download service, any mode is accepted
LR_KERNEL_STUB(XamBackgroundDownloadGetMode, 0);      // and reads back as 0

}  // namespace lr::kernel
