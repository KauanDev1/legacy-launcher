// SPDX-License-Identifier: MIT
#include "runtime/text_dialog.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <vector>

extern char** environ;

namespace lr::runtime {
namespace {

struct Output {
  int code;
  std::string text;
};

Result<Output> run(const std::vector<std::string>& args) {
  int fds[2];
  if (::pipe2(fds, O_CLOEXEC) != 0) return Error{ErrorCode::IoError, std::string("pipe: ") + std::strerror(errno), ""};
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
  // The game blocks its exit signals in every thread; the dialog must not inherit that.
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_setsigmask(&attr, &none);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK);
  std::vector<char*> argv;
  for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = -1;
  const int rc = ::posix_spawnp(&pid, argv[0], &actions, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  ::close(fds[1]);
  if (rc != 0) {
    ::close(fds[0]);
    return Error{rc == ENOENT ? ErrorCode::ToolMissing : ErrorCode::ToolFailed, args[0] + ": " + std::strerror(rc), ""};
  }
  Output out{-1, {}};
  char buf[512];
  for (;;) {
    const ssize_t n = ::read(fds[0], buf, sizeof buf);
    if (n > 0) out.text.append(buf, static_cast<size_t>(n));
    else if (n == 0 || errno != EINTR) break;
  }
  ::close(fds[0]);
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  out.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  while (!out.text.empty() && (out.text.back() == '\n' || out.text.back() == '\r')) out.text.pop_back();
  return out;
}

}  // namespace

Result<std::optional<std::string>> ask_text(const std::string& title, const std::string& label, const std::string& text) {
  auto r = run({"zenity", "--entry", "--title=" + title, "--text=" + label, "--entry-text=" + text});
  if (!r && r.error().code == ErrorCode::ToolMissing) r = run({"kdialog", "--title", title, "--inputbox", label, text});
  if (!r) {
    if (r.error().code == ErrorCode::ToolMissing)
      return Error{ErrorCode::ToolMissing, "typing text needs zenity or kdialog", "install one of them"};
    return r.error();
  }
  if (r.value().code == 0) return std::optional<std::string>(r.value().text);
  if (r.value().code == 1) return std::optional<std::string>();
  return Error{ErrorCode::ToolFailed, "the text dialog ended with code " + std::to_string(r.value().code), ""};
}

}  // namespace lr::runtime
