// SPDX-License-Identifier: MIT
// XamContent*: one storage device (id 1, the host disk) holding packages (runtime/kernel/content.h), and the full
// licence. Without a user folder there is no device. Argument orders and codes follow Xenia's xam_content.cc and
// xam_content_device.cc (semantic reference only, no code copied).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "runtime/kernel/content.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"

namespace lr::kernel {
namespace {

using U32Ptr = GuestPtr<be<uint32_t>>;

constexpr uint32_t kDeviceId = 1;
constexpr uint32_t kDeviceHdd = 1;
constexpr uint32_t kFullLicense = 0xFFFFFFFF;
constexpr char16_t kDeviceName[] = u"LegacyRecomp";

struct XCONTENT_DATA {
  be<uint32_t> device_id;          // 0x000
  be<uint32_t> content_type;       // 0x004 (1 = saved game)
  be<uint16_t> display_name[128];  // 0x008
  char file_name[42];              // 0x108
  uint8_t padding[2];              // 0x132
};
static_assert(sizeof(XCONTENT_DATA) == 0x134);
static_assert(offsetof(XCONTENT_DATA, file_name) == 0x108);

struct X_CONTENT_DEVICE_DATA {
  be<uint32_t> device_id;    // 0x00
  be<uint32_t> device_type;  // 0x04
  be<uint64_t> total_bytes;  // 0x08
  be<uint64_t> free_bytes;   // 0x10
  be<uint16_t> name[28];     // 0x18
};
static_assert(sizeof(X_CONTENT_DEVICE_DATA) == 0x50);

// XCONTENTFLAG_*: the low 4 bits of XamContentCreateEx's flags.
enum : uint32_t { kCreateNew = 1, kCreateAlways = 2, kOpenExisting = 3, kOpenAlways = 4, kTruncateExisting = 5 };
constexpr uint32_t kDispositionCreated = 1, kDispositionOpened = 2;

ContentStore& store() { return kernel().content(); }
bool has_device(uint32_t id) { return store().available() && id == kDeviceId; }

ContentId id_of(const XCONTENT_DATA& d) {
  return {d.content_type, std::string(d.file_name, ::strnlen(d.file_name, sizeof d.file_name))};
}

std::string root_name(const GuestCall& c, GuestPtr<char> root) {
  if (!root.valid_range(1)) return {};
  const char* p = root.get(c.base);
  return std::string(p, ::strnlen(p, 64));
}

uint32_t win32_error(const Error& e) {
  switch (e.code) {
    case ErrorCode::NotFound: return ERROR_PATH_NOT_FOUND;
    case ErrorCode::Internal: return ERROR_ALREADY_EXISTS;  // a name or package in use
    default: return ERROR_FUNCTION_FAILED;
  }
}
uint32_t win32_result(const Result<void>& r) { return r ? ERROR_SUCCESS : win32_error(r.error()); }

X_CONTENT_DEVICE_DATA device_data() {
  X_CONTENT_DEVICE_DATA d{};
  d.device_id = kDeviceId;
  d.device_type = kDeviceHdd;
  // The console's disk sizes: some titles keep them in 32-bit units.
  constexpr uint64_t kCap = uint64_t{120} << 30;
  d.total_bytes = kCap;
  d.free_bytes = std::min(store().free_bytes(), kCap);
  for (size_t i = 0; kDeviceName[i] != 0; ++i) d.name[i] = static_cast<uint16_t>(kDeviceName[i]);
  return d;
}

template <class T>
std::vector<uint8_t> bytes_of(const T& v) {
  const auto* p = reinterpret_cast<const uint8_t*>(&v);
  return std::vector<uint8_t>(p, p + sizeof v);
}

// An enumerator over `items` (each item_size bytes) and the buffer size one XamEnumerate call needs.
uint32_t enumerate(const GuestCall& c, uint32_t item_size, uint32_t per, std::vector<uint8_t> items, U32Ptr buffer_size,
                   U32Ptr handle_out) {
  if (!handle_out.valid_range(4)) return ERROR_INVALID_PARAMETER;
  if (buffer_size.valid_range(4)) *buffer_size.get(c.base) = item_size * per;
  auto r = create_enumerator(item_size, per, std::move(items));
  if (!r) return ERROR_FUNCTION_FAILED;
  *handle_out.get(c.base) = r.value();
  return ERROR_SUCCESS;
}

}  // namespace

namespace exports {

// --- The device ---------------------------------------------------------------------------------------------------

uint32_t XamContentGetDeviceState(uint32_t device_id, uint32_t overlapped) {
  return finish_overlapped(overlapped, has_device(device_id) ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED);
}

uint32_t XamContentGetDeviceData(GuestCall& c, uint32_t device_id, GuestPtr<X_CONTENT_DEVICE_DATA> data) {
  if (!has_device(device_id)) return ERROR_DEVICE_NOT_CONNECTED;
  if (!data.valid_range(sizeof(X_CONTENT_DEVICE_DATA))) return ERROR_INVALID_PARAMETER;
  *data.get(c.base) = device_data();
  return ERROR_SUCCESS;
}

// XamContentGetDeviceName(device_id, name* (UTF-16), capacity in characters).
uint32_t XamContentGetDeviceName(GuestCall& c, uint32_t device_id, GuestPtr<be<uint16_t>> name, uint32_t capacity) {
  if (!has_device(device_id)) return ERROR_DEVICE_NOT_CONNECTED;
  constexpr uint32_t kChars = sizeof kDeviceName / 2;
  if (capacity < kChars) return ERROR_INSUFFICIENT_BUFFER;
  if (!name.valid_range(kChars * 2)) return ERROR_INVALID_PARAMETER;
  for (uint32_t i = 0; i < kChars; ++i) name.get(c.base)[i] = static_cast<uint16_t>(kDeviceName[i]);
  return ERROR_SUCCESS;
}

// XamContentCreateDeviceEnumerator(content_type, content_flags, max_count, buffer_size*, handle*).
uint32_t XamContentCreateDeviceEnumerator(GuestCall& c, uint32_t /*content_type*/, uint32_t /*content_flags*/,
                                          uint32_t max_count, U32Ptr buffer_size, U32Ptr handle_out) {
  return enumerate(c, sizeof(X_CONTENT_DEVICE_DATA), max_count,
                   store().available() ? bytes_of(device_data()) : std::vector<uint8_t>{}, buffer_size, handle_out);
}

// XamShowDeviceSelectorUI(user, content_type, content_flags, bytes (64-bit), device_id*, overlapped*): the only device
// is chosen without asking; without one the player "cancelled".
uint32_t XamShowDeviceSelectorUI(GuestCall& c, uint32_t /*user*/, uint32_t /*content_type*/, uint32_t /*flags*/,
                                 uint64_t /*bytes*/, U32Ptr device_id, uint32_t overlapped) {
  const bool have = store().available();
  if (device_id.valid_range(4)) *device_id.get(c.base) = have ? kDeviceId : 0;
  return finish_overlapped(overlapped, have ? ERROR_SUCCESS : ERROR_CANCELLED);
}

// --- Packages -----------------------------------------------------------------------------------------------------

// XamContentCreateEnumerator(user, device_id (0 = any), content_type, content_flags, max_count, buffer_size*, handle*).
uint32_t XamContentCreateEnumerator(GuestCall& c, uint32_t /*user*/, uint32_t device_id, uint32_t content_type,
                                    uint32_t /*content_flags*/, uint32_t max_count, U32Ptr buffer_size,
                                    U32Ptr handle_out) {
  std::vector<uint8_t> items;
  if (device_id == 0 || has_device(device_id)) {
    for (std::vector<uint8_t>& header : store().list(content_type)) {
      if (header.size() != sizeof(XCONTENT_DATA)) continue;
      reinterpret_cast<XCONTENT_DATA*>(header.data())->device_id = kDeviceId;
      items.insert(items.end(), header.begin(), header.end());
    }
  }
  return enumerate(c, sizeof(XCONTENT_DATA), max_count, std::move(items), buffer_size, handle_out);
}

// XamContentCreateEx(user, root*, XCONTENT_DATA*, flags, disposition*, license_mask*, cache_size, content_size (64-bit),
// overlapped*): opens the package as "<root>:". With an overlapped the caller reads the disposition from its length
// (XamGetOverlappedResult), not through the pointer.
uint32_t XamContentCreateEx(GuestCall& c, uint32_t /*user*/, GuestPtr<char> root, GuestPtr<XCONTENT_DATA> data,
                            uint32_t flags, U32Ptr disposition, U32Ptr license_mask, uint32_t /*cache_size*/,
                            uint64_t /*content_size*/, uint32_t overlapped) {
  const std::string name = root_name(c, root);
  if (name.empty() || !data.valid_range(sizeof(XCONTENT_DATA))) return ERROR_INVALID_PARAMETER;
  const XCONTENT_DATA content = *data.get(c.base);
  const ContentId id = id_of(content);
  const uint32_t mode = flags & 0xF;
  if (mode < kCreateNew || mode > kTruncateExisting || id.file_name.empty()) return ERROR_INVALID_PARAMETER;
  if (!store().available()) return finish_overlapped(overlapped, ERROR_DEVICE_NOT_CONNECTED);
  const bool found = store().exists(id);
  if (found && mode == kCreateNew) return finish_overlapped(overlapped, ERROR_ALREADY_EXISTS);
  const bool fresh = mode == kCreateAlways || mode == kTruncateExisting;
  const bool create = mode == kCreateNew || mode == kCreateAlways || mode == kOpenAlways;
  const auto r = store().open(name, id, create, fresh, bytes_of(content));
  const uint32_t did = found && mode != kCreateAlways ? kDispositionOpened : kDispositionCreated;
  if (r) {
    if (disposition.valid_range(4)) *disposition.get(c.base) = did;
    if (license_mask.valid_range(4)) *license_mask.get(c.base) = kFullLicense;
  } else if (r.error().code != ErrorCode::NotFound) {
    std::fprintf(stderr, "[game] cannot open the save \"%s\": %s\n", id.file_name.c_str(), r.error().message.c_str());
  }
  return finish_overlapped(overlapped, win32_result(r), r ? did : 0);
}

// XamContentClose(root*, overlapped*) / XamContentFlush(root*, overlapped*): the changes become the package.
uint32_t XamContentClose(GuestCall& c, GuestPtr<char> root, uint32_t overlapped) {
  const auto r = store().close(root_name(c, root));
  if (!r && r.error().code == ErrorCode::IoError)
    std::fprintf(stderr, "[game] save failed: %s\n", r.error().message.c_str());
  return finish_overlapped(overlapped, win32_result(r));
}
uint32_t XamContentFlush(GuestCall& c, GuestPtr<char> root, uint32_t overlapped) {
  return finish_overlapped(overlapped, win32_result(store().flush(root_name(c, root))));
}

// XamContentDelete(user, XCONTENT_DATA*, overlapped*).
uint32_t XamContentDelete(GuestCall& c, uint32_t /*user*/, GuestPtr<XCONTENT_DATA> data, uint32_t overlapped) {
  if (!data.valid_range(sizeof(XCONTENT_DATA))) return ERROR_INVALID_PARAMETER;
  return finish_overlapped(overlapped, win32_result(store().remove(id_of(*data.get(c.base)))));
}

// XamContentGetCreator(user, XCONTENT_DATA*, is_creator*, creator_xuid* (64-bit), overlapped*): always the local user.
uint32_t XamContentGetCreator(GuestCall& c, uint32_t /*user*/, GuestPtr<XCONTENT_DATA> data, U32Ptr is_creator,
                              GuestPtr<be<uint64_t>> creator, uint32_t overlapped) {
  if (!data.valid_range(sizeof(XCONTENT_DATA)) || !is_creator.valid_range(4)) return ERROR_INVALID_PARAMETER;
  if (!store().exists(id_of(*data.get(c.base)))) return finish_overlapped(overlapped, ERROR_PATH_NOT_FOUND);
  *is_creator.get(c.base) = 1;
  if (creator.valid_range(8)) *creator.get(c.base) = kLocalXuid;
  return finish_overlapped(overlapped, ERROR_SUCCESS);
}

// XamContentSetThumbnail(user, XCONTENT_DATA*, png*, size, overlapped*).
uint32_t XamContentSetThumbnail(GuestCall& c, uint32_t /*user*/, GuestPtr<XCONTENT_DATA> data, GuestPtr<uint8_t> png,
                                uint32_t size, uint32_t overlapped) {
  constexpr uint32_t kMax = 1u << 20;
  if (!data.valid_range(sizeof(XCONTENT_DATA)) || size > kMax || (size != 0 && !png.valid_range(size)))
    return ERROR_INVALID_PARAMETER;
  const uint8_t* p = png.get(c.base);
  return finish_overlapped(overlapped, win32_result(store().set_thumbnail(
                                           id_of(*data.get(c.base)), size == 0 ? std::vector<uint8_t>{}
                                                                              : std::vector<uint8_t>(p, p + size))));
}

// XamContentGetThumbnail(user, XCONTENT_DATA*, buffer* (null: only the size), size*, overlapped*).
uint32_t XamContentGetThumbnail(GuestCall& c, uint32_t /*user*/, GuestPtr<XCONTENT_DATA> data, GuestPtr<uint8_t> buffer,
                                U32Ptr size, uint32_t overlapped) {
  if (!data.valid_range(sizeof(XCONTENT_DATA)) || !size.valid_range(4)) return ERROR_INVALID_PARAMETER;
  const auto png = store().thumbnail(id_of(*data.get(c.base)));
  if (!png) return finish_overlapped(overlapped, ERROR_FILE_NOT_FOUND);
  const uint32_t room = *size.get(c.base), need = static_cast<uint32_t>(png->size());
  *size.get(c.base) = need;
  if (!buffer) return finish_overlapped(overlapped, ERROR_SUCCESS);
  if (room < need) return finish_overlapped(overlapped, ERROR_INSUFFICIENT_BUFFER);
  if (!buffer.valid_range(need)) return ERROR_INVALID_PARAMETER;
  std::memcpy(buffer.get(c.base), png->data(), need);
  return finish_overlapped(overlapped, ERROR_SUCCESS);
}

// XamContentGetLicenseMask(mask*, overlapped*): the full game (all license bits).
uint32_t XamContentGetLicenseMask(GuestCall& c, U32Ptr mask, uint32_t overlapped) {
  if (mask.valid_range(4)) *mask.get(c.base) = kFullLicense;
  return finish_overlapped(overlapped, ERROR_SUCCESS);
}

}  // namespace exports

LR_KERNEL(XamContentGetDeviceState);
LR_KERNEL(XamContentGetDeviceData);
LR_KERNEL(XamContentGetDeviceName);
LR_KERNEL(XamContentCreateDeviceEnumerator);
LR_KERNEL(XamShowDeviceSelectorUI);
LR_KERNEL(XamContentCreateEnumerator);
LR_KERNEL(XamContentCreateEx);
LR_KERNEL(XamContentClose);
LR_KERNEL(XamContentFlush);
LR_KERNEL(XamContentDelete);
LR_KERNEL(XamContentGetCreator);
LR_KERNEL(XamContentSetThumbnail);
LR_KERNEL(XamContentGetThumbnail);
LR_KERNEL(XamContentGetLicenseMask);

}  // namespace lr::kernel
