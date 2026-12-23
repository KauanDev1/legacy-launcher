// SPDX-License-Identifier: MIT
// brand::write_png alone, to keep stb_image_write (thirdparty/stb) out of the rest.
#include <span>
#include <string>
#include <vector>

#include "common/fs_util.h"
#include "launcher/gui/brand.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace lr::gui::brand {

Result<void> write_png(const std::filesystem::path& path, const Image& image) {
  std::vector<uint8_t> png;
  const auto append = [](void* out, void* data, int size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    static_cast<std::vector<uint8_t>*>(out)->insert(static_cast<std::vector<uint8_t>*>(out)->end(), bytes, bytes + size);
  };
  if (stbi_write_png_to_func(append, &png, image.width, image.height, 4, image.rgba.data(), image.width * 4) == 0)
    return Error{ErrorCode::IoError, "cannot encode " + path.string() + " as PNG", ""};
  return atomic_write(path, std::as_bytes(std::span(png)));
}

}  // namespace lr::gui::brand
