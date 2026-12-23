// SPDX-License-Identifier: MIT
#include "common/graphics.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <span>

#include "common/controls.h"
#include "common/fs_util.h"

namespace lr::graphics {
namespace {

constexpr ItemInfo kInfo[] = {
    {"fps", "FPS"},
    {"frame_time", "Tempo de cada quadro"},
    {"cpu", "Uso do processador"},
    {"ram", "Memória RAM"},
    {"gpu", "Uso da placa de vídeo"},
    {"vram", "Memória de vídeo (VRAM)"},
    {"resolution", "Resolução"},
    {"cpu_name", "Nome do processador"},
    {"gpu_name", "Nome da placa de vídeo"},
};
static_assert(std::size(kInfo) == kItems);

struct Number {
  const char* id;
  int Graphics::* field;
  int low, high;
};
constexpr Number kNumbers[] = {
    {"sharpen", &Graphics::sharpen, 0, 100},
    {"brightness", &Graphics::brightness, kMinColor, kMaxColor},
    {"contrast", &Graphics::contrast, kMinColor, kMaxColor},
    {"saturation", &Graphics::saturation, kMinColor, kMaxColor},
};
struct Switch {
  const char* id;
  bool Graphics::* field;
};
constexpr Switch kSwitches[] = {
    {"vsync", &Graphics::vsync},
    {"sharp_pixels", &Graphics::sharp_pixels},
    {"antialias", &Graphics::antialias},
    {"fullscreen", &Graphics::fullscreen},
    {"fog", &Graphics::fog},
};

std::string_view trim(std::string_view s) {
  constexpr std::string_view kSpace = " \t\r";
  const size_t first = s.find_first_not_of(kSpace);
  if (first == std::string_view::npos) return {};
  return s.substr(first, s.find_last_not_of(kSpace) - first + 1);
}

}  // namespace

const ItemInfo& info(Item item) { return kInfo[static_cast<size_t>(item)]; }

void Graphics::apply(Preset p) {
  if (p == Preset::Custom) return;
  Graphics fresh;  // the defaults are the console's picture: Original
  fresh.fullscreen = fullscreen;
  fresh.fog = fog;
  fresh.overlay = overlay;
  switch (p) {
    case Preset::Performance:
      fresh.fps = 120;
      fresh.vsync = false;
      break;
    case Preset::Balanced:
      fresh.antialias = true;
      fresh.sharpen = 30;
      break;
    case Preset::Beautiful:
      fresh.resolution = 1440;
      fresh.sharpen = 20;
      fresh.saturation = 110;
      break;
    case Preset::Maximum:
      fresh.resolution = 2160;
      fresh.antialias = true;
      fresh.sharpen = 20;
      fresh.saturation = 110;
      break;
    default: break;
  }
  *this = fresh;
}

Preset Graphics::preset() const {
  for (int i = 0; i < kPresets; ++i) {
    Graphics g = *this;
    g.apply(static_cast<Preset>(i));
    if (g == *this) return static_cast<Preset>(i);
  }
  return Preset::Custom;
}

const char* name(Preset preset) {
  switch (preset) {
    case Preset::Original: return "Original";
    case Preset::Performance: return "Desempenho";
    case Preset::Balanced: return "Equilibrado";
    case Preset::Beautiful: return "Bonito";
    case Preset::Maximum: return "Máximo";
    default: return "Personalizado";
  }
}

const char* description(Preset preset) {
  switch (preset) {
    case Preset::Original: return "Como no Xbox 360: 720p, 60 fps e nenhum efeito.";
    case Preset::Performance: return "720p, até 120 fps e sem esperar o monitor.";
    case Preset::Balanced: return "720p com bordas suaves e imagem mais nítida. Leve.";
    case Preset::Beautiful: return "1440p e cores mais vivas. Pede uma placa de vídeo boa.";
    case Preset::Maximum: return "4K e todos os efeitos. Só para placas de vídeo fortes.";
    default: return "Do seu jeito.";
  }
}

std::string write(const Graphics& g) {
  std::string out = "# LegacyRecomp: a imagem do jogo (launcher, Gráficos)\n[picture]\nfps = " + std::to_string(g.fps) + "\n";
  out += "resolution = " + std::to_string(g.resolution) + "\n";
  for (const Number& n : kNumbers) out += std::string(n.id) + " = " + std::to_string(g.*n.field) + "\n";
  for (const Switch& s : kSwitches) out += std::string(s.id) + " = " + (g.*s.field ? "true" : "false") + "\n";
  out += std::string("\n[overlay]\nshow = ") + (g.overlay.show ? "true" : "false") + "\n";
  for (size_t i = 0; i < kItems; ++i)
    out += std::string(kInfo[i].id) + " = " + (g.overlay.items[i] ? "true" : "false") + "\n";
  return out;
}

Graphics parse(std::string_view text) {
  Graphics g;
  std::string section;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    const std::string_view line = trim(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
    if (line.empty() || line.front() == '#') continue;
    if (line.front() == '[' && line.back() == ']') {
      section = line.substr(1, line.size() - 2);
      continue;
    }
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) continue;
    const std::string_view id = trim(line.substr(0, equals));
    const std::string value(trim(line.substr(equals + 1)));
    const bool is_switch = value == "true" || value == "false", on = value == "true";
    char* rest = nullptr;
    const long number = std::strtol(value.c_str(), &rest, 10);
    const bool is_number = rest != value.c_str() && *rest == 0;
    if (section == "picture") {
      if (id == "fps" && is_number) g.fps = number > 60 ? 120 : 60;
      if (id == "resolution" && is_number) {
        const long lines = number <= 3 ? number * 720 : number;  // it was the scale once: 1 to 3
        g.resolution = kResolutions[0];
        for (const int r : kResolutions)
          if (lines >= r) g.resolution = r;
      }
      for (const Number& n : kNumbers)
        if (id == n.id && is_number) g.*n.field = static_cast<int>(std::clamp<long>(number, n.low, n.high));
      for (const Switch& s : kSwitches)
        if (id == s.id && is_switch) g.*s.field = on;
    } else if (section == "overlay" && is_switch) {
      if (id == "show") g.overlay.show = on;
      for (size_t i = 0; i < kItems; ++i)
        if (id == kInfo[i].id) g.overlay.items[i] = on;
    }
  }
  return g;
}

std::filesystem::path file_path(const char* override_path, const char* xdg_config_home, const char* home) {
  if (override_path != nullptr && *override_path != 0) return override_path;
  return controls::file_path(nullptr, xdg_config_home, home).replace_filename("graphics.toml");
}

Graphics load(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return {};
  return parse(std::string(std::istreambuf_iterator<char>(in), {}));
}

Result<void> save(const std::filesystem::path& file, const Graphics& graphics) {
  const std::string text = write(graphics);
  return atomic_write(file, std::as_bytes(std::span(text.data(), text.size())));
}

}  // namespace lr::graphics
