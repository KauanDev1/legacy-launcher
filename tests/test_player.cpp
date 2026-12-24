// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

#include "common/player.h"
#include "support/temp_dir.h"

using namespace lr::player;

TEST_CASE("a nick is what the game can show", "[unit][player]") {
  CHECK(clean_nick("Kauan_10") == "Kauan_10");
  CHECK(clean_nick("  o  rei  ") == "o rei");
  CHECK(clean_nick("João\n!") == "Joo");
  CHECK(clean_nick("abcdefghijklmnopqrst") == "abcdefghijklmno");
  CHECK(clean_nick("abcdefghijklmn op") == "abcdefghijklmn");
  CHECK(clean_nick("ção").size() == 1);
}

TEST_CASE("the nick is kept, and goes back to the default", "[unit][player]") {
  lr::testing::TempDir dir;
  CHECK(load_nick(dir.path) == kDefaultNick);
  REQUIRE(save_nick(dir.path, " Steve 2 ").ok());
  CHECK(load_nick(dir.path) == "Steve 2");
  REQUIRE(save_nick(dir.path, "!!").ok());
  CHECK(load_nick(dir.path) == kDefaultNick);
  CHECK(save_nick(dir.path, "").ok());
}
