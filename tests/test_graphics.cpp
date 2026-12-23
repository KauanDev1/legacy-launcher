// SPDX-License-Identifier: MIT
// The picture settings (common/graphics.h) and the performance display (runtime/overlay.h, runtime/host_stats.h).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <set>
#include <string>

#include "common/graphics.h"
#include "runtime/gpu/title_fog.h"
#include "runtime/host_stats.h"
#include "runtime/overlay.h"
#include "support/temp_dir.h"

using namespace lr::graphics;
using lr::runtime::Stats;

TEST_CASE("the defaults are the console's picture", "[unit][graphics]") {
  const Graphics g;
  CHECK(g.preset() == Preset::Original);
  CHECK(g.fps == 60);
  CHECK(g.vsync);
  CHECK(g.resolution == 720);
  CHECK_FALSE(g.antialias);
  CHECK_FALSE(g.sharp_pixels);
  CHECK(g.fog);
  CHECK(g.sharpen == 0);
  CHECK((g.brightness == 100 && g.contrast == 100 && g.saturation == 100));
}

TEST_CASE("presets are told apart and leave the window and the display alone", "[unit][graphics]") {
  Graphics g;
  g.fullscreen = true;
  g.fog = false;
  g.overlay.show = true;
  g.overlay.items[static_cast<size_t>(Item::Vram)] = false;
  const Overlay overlay = g.overlay;
  std::set<std::string> names;
  for (int i = 0; i < kPresets; ++i) {
    g.brightness = 73;
    CHECK(g.preset() == Preset::Custom);
    g.apply(static_cast<Preset>(i));
    CHECK(g.preset() == static_cast<Preset>(i));
    CHECK(g.fullscreen);
    CHECK_FALSE(g.fog);
    CHECK(g.overlay == overlay);
    CHECK(names.insert(name(static_cast<Preset>(i))).second);
  }
  g.apply(Preset::Original);
  g.fps = 120;
  CHECK(g.preset() == Preset::Custom);
}

TEST_CASE("picture settings survive the file", "[unit][graphics]") {
  Graphics g;
  g.apply(Preset::Maximum);
  g.fps = 120;
  g.contrast = 90;
  g.fullscreen = true;
  g.fog = false;
  g.overlay.show = true;
  for (bool& item : g.overlay.items) item = !item;
  CHECK(parse(write(g)) == g);

  lr::testing::TempDir dir;
  const auto file = dir.path / "new" / "graphics.toml";
  CHECK(load(file) == Graphics{});
  REQUIRE(save(file, g));
  CHECK(load(file) == g);
}

TEST_CASE("the resolution is one of those offered", "[unit][graphics]") {
  const auto read = [](const char* value) { return parse(std::string("[picture]\nresolution = ") + value + "\n").resolution; };
  for (const int r : kResolutions) CHECK(read(std::to_string(r).c_str()) == r);
  // Files from before 1080p have the scale.
  CHECK(read("1") == 720);
  CHECK(read("2") == 1440);
  CHECK(read("3") == 2160);
  CHECK(read("-5") == 720);
  CHECK(read("1200") == 1080);
  CHECK(read("99999") == 2160);
}

TEST_CASE("nonsense in the picture file is survived", "[unit][graphics]") {
  const Graphics g = parse("[picture]\nfps = 97\nresolution = 9\nsharpen = -4\nbrightness = x\nvsync = perhaps\nnew = 1\n"
                           "=\n[overlay\nshow = true\n[overlay]\nram = false\r\nfps = 3\n");
  CHECK(g.fps == 120);
  CHECK(g.resolution == 720);
  CHECK(g.sharpen == 0);
  CHECK(g.brightness == 100);
  CHECK(g.vsync);
  CHECK_FALSE(g.overlay.show);
  CHECK_FALSE(g.overlay.items[static_cast<size_t>(Item::Ram)]);
  CHECK(g.overlay.items[static_cast<size_t>(Item::Fps)]);
}

TEST_CASE("the picture file sits next to the controls", "[unit][graphics]") {
  CHECK(file_path("/x/y", "/cfg", "/home/a") == "/x/y");
  CHECK(file_path("", "/cfg", "/home/a") == "/cfg/legacyrecomp/graphics.toml");
  CHECK(file_path(nullptr, nullptr, "/home/a") == "/home/a/.config/legacyrecomp/graphics.toml");
}

TEST_CASE("process and GPU counters are read from their text", "[unit][graphics]") {
  using namespace lr::runtime;
  // The name may hold spaces and brackets; utime and stime are the 14th and 15th fields.
  CHECK(parse_cpu_ticks("12 (a) b) S 1 2 3 4 5 6 7 8 9 10 250 50 0 0 20") == 300);
  CHECK(parse_cpu_ticks("") == 0);
  CHECK(parse_resident_pages("1000 321 5 1 0 9 0") == 321);
  CHECK(parse_cpu_name("processor\t: 0\nmodel name\t: Some CPU(TM) i7-1 @ 2.80GHz\nmodel name\t: other\n") ==
        "Some CPU(TM) i7-1 @ 2.80GHz");
  const DrmUsage a = parse_drm_fdinfo("pos:\t0\ndrm-driver:\ti915\ndrm-client-id:\t7\ndrm-engine-render:\t1500 ns\n"
                                      "drm-engine-copy:\t20 ns\ndrm-engine-capacity-video:\t2\n");
  CHECK(a.client == 7);
  CHECK(a.busy_ns == 1500);  // the busiest engine
  CHECK_FALSE(parse_drm_fdinfo("pos:\t0\nflags:\t02\n").client);
}

TEST_CASE("the display shows what was chosen, in order", "[unit][graphics]") {
  Overlay o;
  o.show = true;
  Stats s;
  s.fps = 59.6;
  s.frame_ms = 16.78;
  s.cpu_percent = 23.4;
  s.ram_bytes = 1536ull << 20;
  s.gpu_percent = 61;
  s.vram_bytes = 278ull << 20;
  s.width = 2560;
  s.height = 1440;
  s.cpu_name = "CHIP X";
  s.gpu_name = "CARD Y";
  o.items.fill(true);
  // What goes together shares a line, so that the display stays small.
  auto text = [&] {
    std::string out;
    for (const auto& line : lr::runtime::overlay_lines(o, s)) {
      for (const auto& part : line) out += part.label + (part.label.empty() ? "" : " ") + part.value + "  ";
      out += "\n";
    }
    return out;
  };
  CHECK(text() == "FPS 60  16.8MS  2560X1440  \nCPU 23%  RAM 1.5GB  \nGPU 61%  VRAM 278MB  \nCHIP X  CARD Y  \n");

  o.items.fill(false);
  CHECK(text().empty());
  o.items[static_cast<size_t>(Item::Ram)] = true;
  CHECK(text() == "RAM 1.5GB  \n");
  o.show = false;
  CHECK(text().empty());

  // What the driver does not tell is left out instead of shown as 0.
  o.show = true;
  o.items.fill(true);
  s.gpu_percent.reset();
  s.vram_bytes.reset();
  CHECK(text().find("GPU 6") == std::string::npos);
  CHECK(text().find("VRAM") == std::string::npos);
}

TEST_CASE("device names are short on the display", "[unit][graphics]") {
  using lr::runtime::short_name;
  CHECK(short_name("12th Gen Intel(R) Core(TM) i5-1235U") == "i5-1235U");
  CHECK(short_name("Intel(R) Core(TM) i7-9700K CPU @ 3.60GHz") == "i7-9700K");
  CHECK(short_name("AMD Ryzen 7 5800X 8-Core Processor") == "Ryzen 7 5800X");
  CHECK(short_name("Intel(R) Iris(R) Xe Graphics (ADL GT2)") == "Iris Xe");
  CHECK(short_name("NVIDIA GeForce RTX 3060") == "RTX 3060");
  CHECK(short_name("AMD Radeon RX 6600 (RADV NAVI23)") == "Radeon RX 6600");
  CHECK(short_name("Intel(R) Graphics") == "Intel(R) Graphics");  // nothing would be left
}

TEST_CASE("the display is drawn as big as its text", "[unit][graphics]") {
  using namespace lr::runtime;
  CHECK(render_overlay({}, 2).rgba.empty());
  const OverlayImage one = render_overlay({{{"FPS", "60"}}}, 1), two = render_overlay({{{"FPS", "60"}}}, 2);
  const OverlayImage more = render_overlay({{{"FPS", "60"}}, {{"CPU", "9%"}, {"RAM", "1.5GB"}}}, 1);
  CHECK(one.rgba.size() == size_t{one.width} * one.height * 4);
  CHECK(two.width == one.width * 2);
  CHECK(two.height == one.height * 2);
  CHECK(more.height > one.height);
  CHECK(more.width > one.width);
  // Text (opaque) over a translucent box.
  size_t opaque = 0, box = 0;
  for (size_t i = 3; i < one.rgba.size(); i += 4) (one.rgba[i] == 255 ? opaque : box) += one.rgba[i] != 0;
  CHECK(opaque > 20);
  CHECK(box > opaque);
  // Letters keep their size at every window height, and never vanish.
  CHECK(overlay_scale(720) == 2);
  CHECK(overlay_scale(1080) == 3);
  CHECK(overlay_scale(300) == 1);
}

TEST_CASE("the counters of this process make sense", "[unit][graphics]") {
  lr::runtime::HostStats stats;
  stats.sample(0);
  volatile uint64_t sink = 0;
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
  while (std::chrono::steady_clock::now() < until) sink = sink + 1;
  const Stats s = stats.sample(12);
  CHECK(s.fps > 20);
  CHECK(s.fps < 110);
  CHECK(s.frame_ms > 0);
  CHECK(s.cpu_percent > 0);
  CHECK(s.cpu_percent <= 100);
  CHECK(s.ram_bytes > 1u << 20);
  CHECK_FALSE(s.cpu_name.empty());
}

TEST_CASE("only the fog of the distance is taken off", "[unit][graphics]") {
  const auto fog = [](float end, float slope, float on) {
    std::array<uint32_t, 256 * 4> c{};
    c[48] = std::bit_cast<uint32_t>(end);
    c[49] = std::bit_cast<uint32_t>(slope);
    c[50] = std::bit_cast<uint32_t>(on);
    const bool removed = lr::gpu::remove_fog(c);
    CHECK(removed == (std::bit_cast<float>(c[48]) != end));
    CHECK(std::bit_cast<float>(c[49]) == slope);
    // How much of a block 1000 away is seen.
    return removed ? std::clamp((std::bit_cast<float>(c[48]) - 1000) * slope, 0.0f, 1.0f) : -1.0f;
  };
  CHECK(fog(256, 1.0f / 192, 1) == 1);    // the world
  CHECK(fog(204.8f, 1 / 204.8f, 1) < 0);  // the sky
  CHECK(fog(0, 2.08f, 0) < 0);            // no fog
  CHECK(fog(0, 0, 1) < 0);
}
