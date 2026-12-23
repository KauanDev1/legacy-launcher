// SPDX-License-Identifier: MIT
// Network startup probes: M2 is offline, the network libraries only need their startup calls to succeed and to see
// no link. Every NetDll_* import takes the calling module (caller) in r3 before its Winsock/XNet arguments (Xenia's
// xam_net.cc; semantic reference only, no code copied). Sockets fail with the network
// down and session keys succeed (a local game registers one); the rest of NetDll_* stays missing until the trace shows it.
// The background download mode (a LIVE marketplace service) is accepted and reads 0, as kernel-imports.md plans.
#include <arpa/inet.h>
#include <sys/random.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "runtime/be.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/registry.h"

namespace lr::kernel {
using lr::runtime::be;

namespace {
constexpr uint32_t kWsaEInval = 10022;
constexpr uint32_t kWsaEMsgSize = 10040;
constexpr uint32_t kWsaENetDown = 10050;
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

// NetDll_XNetGetTitleXnAddr / NetDll_XNetGetDebugXnAddr(caller, XNADDR*): offline, so the 36-byte XNADDR is zeroed
// and the answer is XNET_GET_XNADDR_NONE (1), a final state (PENDING, 0, would make the game poll).
constexpr uint32_t kXnAddrBytes = 36;
constexpr uint32_t kXnAddrNone = 1;
uint32_t NetDll_XNetGetTitleXnAddr(GuestCall& c, uint32_t /*caller*/, GuestPtr<uint8_t> addr) {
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

// NetDll_WSAGetLastError(caller) / NetDll_WSASetLastError(caller, error): per thread. Every socket call fails with the
// network down, so that is the error until the guest sets another.
thread_local uint32_t t_wsa_error = kWsaENetDown;
uint32_t NetDll_WSAGetLastError(uint32_t /*caller*/) { return t_wsa_error; }
void NetDll_WSASetLastError(uint32_t /*caller*/, uint32_t error) { t_wsa_error = error; }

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
LR_KERNEL(NetDll_WSAGetLastError);
LR_KERNEL(NetDll_WSASetLastError);
LR_KERNEL(NetDll_inet_addr);
LR_KERNEL_STUB_FN(XamVoiceCreate);         // no headset, no voice object
LR_KERNEL_STUB(XamVoiceClose, 0);          // nothing was created
LR_KERNEL_STUB(XamVoiceSubmitPacket, 0);   // dropped
// Session keys: there is no peer to use them, so registering one only has to succeed.
LR_KERNEL_STUB(NetDll_XNetRegisterKey, 0);
LR_KERNEL_STUB(NetDll_XNetUnregisterKey, 0);
LR_KERNEL_STUB(NetDll_XNetReplaceKey, 0);
LR_KERNEL_STUB(NetDll_XNetUnregisterInAddr, 0);
LR_KERNEL_STUB(NetDll_XNetCleanup, 0);
LR_KERNEL_STUB(NetDll_XNetSetOpt, 0);
LR_KERNEL_STUB(NetDll_XNetSetSystemLinkPort, 0);
LR_KERNEL_STUB(NetDll_XNetQosListen, 0);              // listening for nobody
LR_KERNEL_STUB(NetDll_XNetQosRelease, 0);
LR_KERNEL_STUB(NetDll_XNetGetConnectStatus, 0);       // XNET_CONNECT_STATUS_IDLE
LR_KERNEL_STUB(NetDll_XNetGetBroadcastVersionStatus, 0);  // no incompatible peer seen
LR_KERNEL_STUB(NetDll_XNetXnAddrToInAddr, 10022);     // WSAEINVAL: no peer has an address
LR_KERNEL_STUB(NetDll_XNetInAddrToXnAddr, 10022);     // same
LR_KERNEL_STUB(NetDll_XNetConnect, 10022);            // same
LR_KERNEL_STUB(NetDll_XNetServerToInAddr, 10022);     // no LIVE server
LR_KERNEL_STUB(NetDll_XNetQosLookup, 10050);          // WSAENETDOWN
LR_KERNEL_STUB(NetDll_XNetQosServiceLookup, 10050);   // WSAENETDOWN
LR_KERNEL_STUB(NetDll_XNetDnsLookup, 10050);          // WSAENETDOWN
LR_KERNEL_STUB(NetDll_XNetDnsRelease, 0);
// Sockets: the network is down (WSAGetLastError 10050), so none can be created and every call on one fails.
LR_KERNEL_STUB(NetDll_WSACleanup, 0);
LR_KERNEL_STUB(NetDll_socket, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_closesocket, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_shutdown, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_ioctlsocket, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_setsockopt, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_getsockopt, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_getsockname, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_getpeername, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_bind, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_connect, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_listen, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_accept, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_select, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_recv, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_recvfrom, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_send, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_sendto, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_WSARecv, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_WSARecvFrom, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_WSASend, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_WSASendTo, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll_WSAEventSelect, 0xFFFFFFFF);
LR_KERNEL_STUB(NetDll___WSAFDIsSet, 0);
LR_KERNEL_STUB(NetDll_XHttpStartup, 0);  // FALSE: no HTTP, the client must not go on to open a session

LR_KERNEL_STUB_FN(NetDll_WSAStartup);                 // Winsock "started": offline, nothing to initialize
LR_KERNEL_STUB(NetDll_XNetStartup, 0);                // XNet "started": offline, nothing to initialize
LR_KERNEL_STUB(NetDll_XNetGetEthernetLinkStatus, 0);  // 0 = no Ethernet link: M2 is offline
LR_KERNEL_STUB_FN(NetDll_XNetGetTitleXnAddr);         // offline: zeroed address, XNET_GET_XNADDR_NONE
LR_KERNEL_STUB_FN(NetDll_XNetGetDebugXnAddr);         // same
LR_KERNEL_STUB(XamBackgroundDownloadSetMode, 0);      // offline: no download service, any mode is accepted
LR_KERNEL_STUB(XamBackgroundDownloadGetMode, 0);      // and reads back as 0

}  // namespace lr::kernel
