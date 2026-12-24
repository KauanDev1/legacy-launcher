// SPDX-License-Identifier: MIT
// Playing with others on the local network, for the player: whom to invite, "so-and-so invites you", "enter now?", and what
// went wrong. Questions are message boxes over the game's picture; its own thread waits for the answers.
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "runtime/kernel/kernel.h"
#include "runtime/net/lan.h"

namespace lr::kernel {
class Online;
}

namespace lr::runtime {

class LanPlay {
 public:
  using Ask = std::function<std::optional<uint32_t>(const lr::kernel::MessageBox&)>;
  static constexpr uint32_t kSeconds = 60;  // an invitation nobody looks at goes away

  LanPlay(lr::kernel::Online& online, Ask ask);
  ~LanPlay();
  LanPlay(const LanPlay&) = delete;
  LanPlay& operator=(const LanPlay&) = delete;

  // From any thread; none waits.
  void show_players();  // whom to invite. Once, however often it is asked while open
  void invited(const lr::net::Invitation& invitation);
  void answered(const lr::net::Peer& who, bool accepted);

 private:
  using Task = std::function<void()>;
  void add(Task task);
  void run();
  void players();
  void invitation(const lr::net::Invitation& v);
  std::optional<uint32_t> ask(std::string title, std::string text, std::vector<std::string> buttons, uint32_t seconds = 0);

  lr::kernel::Online& online_;
  const Ask ask_;
  std::mutex mutex_;
  std::condition_variable added_;
  std::deque<Task> tasks_;
  bool stop_ = false, listing_ = false;
  std::map<uint64_t, bool> inviting_;  // by game: whose invitation is being shown
  std::thread thread_;
};

}  // namespace lr::runtime
