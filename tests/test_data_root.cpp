// SPDX-License-Identifier: MIT
// The data root guard: the pipeline deletes <root>/game, <root>/work/generated and <root>/work/build, so it must
// refuse a root where those folders belong to someone else.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "common/paths.h"
#include "pipeline/data_root.h"
#include "pipeline/pipeline.h"
#include "support/temp_dir.h"

using namespace lr;
using namespace lr::pipeline;
namespace fs = std::filesystem;

namespace {

void write(const fs::path& p) {
  fs::create_directories(p.parent_path());
  std::ofstream(p) << "mine";
}

struct NullSink : ProgressSink {
  void on_progress(const Progress&) override {}
  void on_log(std::string_view) override {}
  bool cancelled() const override { return false; }
};

}  // namespace

TEST_CASE("a data root with someone else's folder is refused", "[unit]") {
  const std::string folder = GENERATE("game", "work/generated", "work/build");
  INFO(folder);
  testing::TempDir tmp("lr_data_root");
  write(tmp.path / folder / "mine.txt");
  auto r = claim_data_root(DataPaths::from_root(tmp.path));
  REQUIRE_FALSE(r);
  CHECK(r.error().message.find((tmp.path / folder).string()) != std::string::npos);
  CHECK(r.error().hint.find("--root") != std::string::npos);
  CHECK(fs::exists(tmp.path / folder / "mine.txt"));
  CHECK_FALSE(claim_data_root(DataPaths::from_root(tmp.path)));  // refusing leaves no trace that accepts it later
}

TEST_CASE("a fresh data root is claimed for good", "[unit]") {
  testing::TempDir tmp("lr_data_root");
  const DataPaths p = DataPaths::from_root(tmp.path);
  write(tmp.path / "notes.txt");  // unrelated files do not matter: the pipeline never deletes them
  fs::create_directories(p.game);  // empty: nothing to lose
  REQUIRE(claim_data_root(p));
  // An extraction interrupted halfway, then state.toml deleted to start over (docs/pipeline.md suggests it).
  write(p.game / "partial.bin");
  CHECK(claim_data_root(p));
}

TEST_CASE("a data root of an earlier version is accepted", "[unit]") {
  const std::string proof = GENERATE("work/state.toml", "game/.extracted");
  INFO(proof);
  testing::TempDir tmp("lr_data_root");
  const DataPaths p = DataPaths::from_root(tmp.path);
  write(p.game / "data.bin");
  write(p.generated / "ppc_config.h");
  write(tmp.path / proof);
  CHECK(claim_data_root(p));
}

TEST_CASE("install refuses a foreign data root before touching it", "[unit]") {
  testing::TempDir tmp("lr_data_root");
  write(tmp.path / "game" / "mine.txt");
  ::setenv("LEGACYRECOMP_RESOURCES", LR_RESOURCES_DIR, 1);
  Options o;
  o.root = tmp.path;
  o.iso = tmp.path / "missing.iso";
  NullSink sink;
  auto r = run(o, sink);
  ::unsetenv("LEGACYRECOMP_RESOURCES");
  REQUIRE_FALSE(r);
  INFO(r.error().message);
  CHECK(r.error().message.find((tmp.path / "game").string()) != std::string::npos);
  CHECK_FALSE(fs::exists(tmp.path / "work"));
  CHECK(fs::exists(tmp.path / "game" / "mine.txt"));
}
