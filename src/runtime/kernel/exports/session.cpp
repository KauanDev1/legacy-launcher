// SPDX-License-Identifier: MIT
// XSession over the local network (runtime/kernel/online.h): the XamSession* objects, the messages of the game's own library to the
// XGI app about them, and those to the LIVE app. With no network there are no sessions and LIVE is not there. Message
// numbers and layouts follow Xenia's netplay work (xgi_app.cc, xlivebase_app.cc, xnet.h; reference only, no code copied).
#include "runtime/kernel/exports/session.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/online.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"

namespace lr::kernel {
using lr::runtime::be;

namespace {

using U32Ptr = GuestPtr<be<uint32_t>>;
using U64Ptr = GuestPtr<be<uint64_t>>;
using BytePtr = GuestPtr<uint8_t>;

constexpr uint32_t kTitleId = 0x584111F7;
constexpr uint32_t kOk = 0, kFail = 0x80004005;
constexpr uint32_t kSessionNotFound = 0x80155200, kNotLoggedOn = 0x80151802, kServiceNotFound = 0x80151100;

Online& online() { return kernel().online(); }

uint32_t get(const GuestCall& c, uint32_t p) { return *U32Ptr{p}.get(c.base); }
void put(const GuestCall& c, uint32_t p, uint32_t v) {
  if (U32Ptr{p}.valid_range(4)) *U32Ptr{p}.get(c.base) = v;
}
void put64(const GuestCall& c, uint32_t p, uint64_t v) {
  if (U64Ptr{p}.valid_range(8)) *U64Ptr{p}.get(c.base) = v;
}
void put_info(const GuestCall& c, uint32_t p, const net::SessionInfo& info) {
  if (BytePtr{p}.valid_range(info.size())) std::memcpy(c.base + p, info.data(), info.size());
}

// XGI_SESSION_CREATE: object +0, flags +4, public slots +8, private +0xC, user +0x10, XSESSION_INFO* +0x14, nonce* +0x18.
uint32_t create(const GuestCall& c, Session& s, uint32_t b) {
  constexpr uint32_t kHost = 1;
  const uint32_t flags = get(c, b + 4), info = get(c, b + 0x14);
  if (!BytePtr{info}.valid_range(60)) return X_E_INVALIDARG;
  const bool host = (flags & kHost) != 0;
  net::SessionInfo given{};
  std::memcpy(given.data(), c.base + info, given.size());
  online().create(s, host, flags, get(c, b + 8), get(c, b + 0xC), host ? nullptr : &given);
  put_info(c, info, s.info);
  put64(c, get(c, b + 0x18), s.nonce);
  return kOk;
}

// XGI_SESSION_MANAGE: object +0, count +4, XUIDs* +8 (none: the local users), user indices* +0xC, private slots* +0x10.
uint32_t manage(const GuestCall& c, Session& s, uint32_t b, bool joins) {
  const uint32_t count = get(c, b + 4), xuids = get(c, b + 8), users = get(c, b + 0xC), slots = get(c, b + 0x10);
  if (count == 0 || count > 64) return X_E_INVALIDARG;
  if (xuids != 0 && !U64Ptr{xuids}.valid_range(count * 8)) return X_E_INVALIDARG;
  for (uint32_t i = 0; i < count; ++i) {
    const uint64_t xuid = xuids != 0 ? static_cast<uint64_t>(U64Ptr{xuids}.get(c.base)[i]) : 0;
    const uint32_t user = xuids == 0 && U32Ptr{users}.valid_range(count * 4) ? get(c, users + i * 4) : 0;
    if (joins) online().join(s, xuid, user, U32Ptr{slots}.valid_range(count * 4) && get(c, slots + i * 4) != 0);
    else online().leave(s, xuid);
  }
  return kOk;
}

// XGI_SESSION_DETAILS: object +0, size of the buffer +4, XSESSION_LOCAL_DETAILS* +8, and its members after it.
uint32_t details(const GuestCall& c, Session& s, uint32_t b) {
  constexpr uint32_t kDetails = 0x80, kMember = 0x10;
  const uint32_t size = get(c, b + 4), out = get(c, b + 8);
  const auto members = online().members(s);
  if (size < kDetails || !BytePtr{out}.valid_range(size)) return X_E_INVALIDARG;
  std::memset(c.base + out, 0, size);
  const auto shown = std::min(static_cast<uint32_t>(members.size()), (size - kDetails) / kMember);
  const auto hidden = static_cast<uint32_t>(std::count_if(members.begin(), members.end(), [](const auto& m) { return m.in_private_slot; }));
  const uint32_t open = static_cast<uint32_t>(members.size()) - hidden;
  put(c, out + 0x0C, s.flags);
  put(c, out + 0x10, s.public_slots);
  put(c, out + 0x14, s.private_slots);
  put(c, out + 0x18, s.public_slots - std::min(s.public_slots, open));
  put(c, out + 0x1C, s.private_slots - std::min(s.private_slots, hidden));
  put(c, out + 0x20, static_cast<uint32_t>(members.size()));
  put(c, out + 0x24, shown);
  put(c, out + 0x28, s.state);
  put64(c, out + 0x30, s.nonce);
  put_info(c, out + 0x38, s.info);
  put(c, out + 0x7C, out + kDetails);
  for (uint32_t i = 0; i < shown; ++i) {
    const uint32_t m = out + kDetails + i * kMember;
    put64(c, m, members[i].xuid);
    put(c, m + 8, members[i].user);
    put(c, m + 0xC, members[i].in_private_slot ? 1 : 0);
  }
  return kOk;
}

// A search: only the world the player was let into is ever found, by its number. The header {count, results*} comes first in the
// buffer, then each XSESSION_SEARCHRESULT.
uint32_t found(const GuestCall& c, uint32_t size, uint32_t out, const net::SessionId* wanted, uint32_t count) {
  constexpr uint32_t kHeader = 8, kResult = 0x5C;
  if (size < kHeader || !BytePtr{out}.valid_range(size)) return ERROR_INSUFFICIENT_BUFFER;
  std::memset(c.base + out, 0, size);
  put(c, out + 4, out + kHeader);
  const auto world = online().accepted();
  uint32_t n = 0;
  for (uint32_t i = 0; world && i < count && kHeader + (n + 1) * kResult <= size; ++i) {
    if (wanted[i] != net::id_of(world->session)) continue;
    const uint32_t r = out + kHeader + n++ * kResult;
    put_info(c, r, world->session);
    put(c, r + 0x3C, kMostPlayers - 1);
    put(c, r + 0x44, 1);
  }
  put(c, out, n);
  return kOk;
}

// The pointer in argument `i` of a LIVE call's list ({size, 64-bit pointer} each).
uint32_t argument(const GuestCall& c, uint32_t list, uint32_t i) { return get(c, list + i * 0x10 + 0xC); }

}  // namespace

uint32_t session_message(const GuestCall& c, uint32_t message, uint32_t b) {
  if (!online().on()) return kFail;
  if (!BytePtr{b}.valid_range(0x34)) return X_E_INVALIDARG;
  const auto s = online().session(get(c, b));
  switch (message) {
    case 0x000B0010: return s ? create(c, *s, b) : X_E_INVALIDARG;
    case 0x000B0011:
      if (s) online().end(*s);
      return s ? kOk : X_E_INVALIDARG;
    case 0x000B0012: return s ? manage(c, *s, b, true) : X_E_INVALIDARG;
    case 0x000B0013: return s ? manage(c, *s, b, false) : X_E_INVALIDARG;
    case 0x000B0014: case 0x000B0015:  // start, end
      if (s) s->state = message == 0x000B0014 ? 2 : 3;
      return s ? kOk : X_E_INVALIDARG;
    case 0x000B0018:  // modify: flags, slots
      if (!s) return X_E_INVALIDARG;
      s->flags = get(c, b + 4);
      s->public_slots = get(c, b + 8);
      s->private_slots = get(c, b + 0xC);
      return kOk;
    case 0x000B001D: return s ? details(c, *s, b) : X_E_INVALIDARG;
    case 0x000B0016: return found(c, get(c, b + 0x18), get(c, b + 0x1C), nullptr, 0);
    case 0x000B001C: return found(c, get(c, b + 0x18), get(c, b + 0x1C), nullptr, 0);
    case 0x000B0065: return found(c, get(c, b + 0x24), get(c, b + 0x28), nullptr, 0);
    case 0x000B001B: {
      net::SessionId id{};
      std::memcpy(id.data(), c.base + b + 4, id.size());
      return found(c, get(c, b + 0xC), get(c, b + 0x10), &id, 1);
    }
    case 0x000B0060: {
      const uint32_t count = get(c, b + 4), ids = get(c, b + 8);
      if (count == 0 || count > 100 || !BytePtr{ids}.valid_range(count * 8)) return X_E_INVALIDARG;
      std::vector<net::SessionId> wanted(count);
      std::memcpy(wanted.data(), c.base + ids, count * 8);
      return found(c, get(c, b + 0xC), get(c, b + 0x10), wanted.data(), count);
    }
    case 0x000B0019: {  // XSessionGetInvitationData: user, XSESSION_INFO*
      const auto v = online().accepted();
      if (v) put_info(c, get(c, b + 4), v->session);
      return v ? kOk : kSessionNotFound;
    }
    case 0x000B0025: case 0x000B0026: case 0x000B0020: return kOk;  // statistics: nowhere to keep them
    default: return kFail;
  }
}

uint32_t live_message(const GuestCall& c, uint32_t message, uint32_t b, uint32_t list) {
  if (!online().on()) return kNotLoggedOn;
  switch (message) {
    case 0x00058003: return kOnlineLogonEstablished;
    case 0x00058004: case 0x00058006: put(c, b, 1); return kOk;  // the logon's number; the kind of NAT: open
    case 0x00058037: case 0x00058046: case 0x00058056:           // presence: nobody to tell about
    case 0x0005801E: case 0x0005801F: case 0x00058044: case 0x0005800C: case 0x0005800D: return kOk;
    case 0x0005800E: put(c, get(c, b + 0xC), 0); return kOk;     // XUserMuteListQuery: nobody is
    case 0x00058020: {  // XFriendsCreateEnumerator: user*, first*, count*, buffer size*, handle*. Nobody: worlds are by invitation
      constexpr uint32_t kFriendSize = 0xC4;  // X_ONLINE_FRIEND
      if (!BytePtr{list}.valid_range(0x58)) return X_E_INVALIDARG;
      const uint32_t count = get(c, argument(c, list, 2)), size = argument(c, list, 3), handle = argument(c, list, 4);
      if (count == 0 || count > 100 || !BytePtr{size}.valid_range(4) || !BytePtr{handle}.valid_range(4)) return X_E_INVALIDARG;
      auto e = create_enumerator(kFriendSize, count, {});
      if (!e) return kFail;
      put(c, size, count * kFriendSize);
      put(c, handle, e.value());
      return kOk;
    }
    case 0x00058023: {  // XInviteGetAcceptedInfo: user*, XINVITE_INFO* {invited, inviter, title, XSESSION_INFO, from a game}
      if (!BytePtr{list}.valid_range(0x20)) return X_E_INVALIDARG;
      const uint32_t out = argument(c, list, 1);
      const auto v = online().accepted();
      if (!v) return kSessionNotFound;
      if (!BytePtr{out}.valid_range(0x54)) return X_E_INVALIDARG;
      std::memset(c.base + out, 0, 0x54);
      put64(c, out, online().online_xuid());
      put64(c, out + 8, Online::online_xuid_of(v->nick));
      put(c, out + 0x10, kTitleId);
      put_info(c, out + 0x14, v->session);
      put(c, out + 0x50, 1);
      return kOk;
    }
    default: return kServiceNotFound;
  }
}

namespace exports {

// XamSessionCreateHandle(handle*): the object of a session that XGI's create message fills in.
uint32_t XamSessionCreateHandle(GuestCall& c, U32Ptr handle_out) {
  if (handle_out.valid_range(4)) *handle_out.get(c.base) = 0u;
  if (!online().on() || !handle_out.valid_range(4)) return ERROR_FUNCTION_FAILED;
  uint32_t handle = 0;
  if (online().new_session(handle) == nullptr) return ERROR_FUNCTION_FAILED;
  *handle_out.get(c.base) = handle;
  return ERROR_SUCCESS;
}

// XamSessionRefObjByHandle(handle, object*): with a reference ObDereferenceObject gives back.
uint32_t XamSessionRefObjByHandle(GuestCall& c, uint32_t handle, U32Ptr object_out) {
  if (object_out.valid_range(4)) *object_out.get(c.base) = 0u;
  const auto obj = kernel().objects().get(handle);
  const auto s = obj == nullptr ? nullptr : online().session(obj->guest_body());
  if (s == nullptr || !object_out.valid_range(4)) return ERROR_FUNCTION_FAILED;
  kernel().objects().add_kernel_ref(s);
  *object_out.get(c.base) = s->guest_body();
  return ERROR_SUCCESS;
}

}  // namespace exports

LR_KERNEL(XamSessionCreateHandle);
LR_KERNEL(XamSessionRefObjByHandle);

}  // namespace lr::kernel
