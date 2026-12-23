// SPDX-License-Identifier: MIT
#include "pipeline/pipeline.h"

#include <signal.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <system_error>

#include "common/paths.h"
#include "pipeline/data_root.h"
#include "pipeline/game_config.h"
#include "pipeline/game_exit.h"
#include "pipeline/runner.h"
#include "pipeline/stages/stages.h"
#include "pipeline/state.h"

extern char** environ;

namespace lr::pipeline {

std::vector<std::unique_ptr<Stage>> default_stages(DoctorProbe& probe) {
  std::vector<std::unique_ptr<Stage>> s;
  s.push_back(make_doctor_stage(probe));
  s.push_back(make_extract_stage());
  s.push_back(make_verify_stage());
  s.push_back(make_patch_stage());
  s.push_back(make_analyse_stage());
  s.push_back(make_recompile_stage());
  s.push_back(make_build_stage());
  return s;
}

Result<fs::path> find_resources() {
  std::error_code ec;
  const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
  if (ec) return Error{ErrorCode::IoError, "cannot resolve /proc/self/exe: " + ec.message(), ""};
  return resources_dir(exe, std::getenv("LEGACYRECOMP_RESOURCES"));
}

fs::path data_root(const Options& options) {
  if (!options.root.empty()) return options.root;
  return default_data_root(std::getenv("XDG_DATA_HOME"), std::getenv("HOME"));
}

Result<void> run(const Options& options, ProgressSink& sink) {
  LR_TRY_ASSIGN(resources, find_resources());
  LR_TRY_ASSIGN(game, load_game_config(resources / "config" / "minecraft-tu1"));
  Options opts = options;
  opts.root = data_root(options);
  std::error_code ec;
  fs::create_directories(opts.root, ec);
  if (ec) return Error{ErrorCode::IoError, "cannot create " + opts.root.string() + ": " + ec.message(), ""};

  StageContext ctx{opts, DataPaths::from_root(opts.root), resources, game, sink};
  LR_TRY(claim_data_root(ctx.paths));  // before any stage writes to or deletes from the root
  LR_TRY_ASSIGN(state, StateStore::load(ctx.paths.state_file));
  ctx.state = &state;
  SystemDoctorProbe probe;
  auto owned = default_stages(probe);
  std::vector<Stage*> stages;
  for (auto& s : owned) stages.push_back(s.get());
  return run_stages(stages, ctx, state);
}

Result<int> launch(const Options& options, std::span<const std::string> extra_args, const fs::path& output) {
  const DataPaths p = DataPaths::from_root(data_root(options));
  const fs::path game = p.bin / "legacyrecomp-game";
  const fs::path image = p.image / "default_tu1.xex";
  if (::access(game.c_str(), X_OK) != 0)
    return Error{ErrorCode::NotFound, "game not built: " + game.string(), "run `legacyrecomp install --iso <iso>` first"};
  if (::access(image.c_str(), R_OK) != 0)
    return Error{ErrorCode::NotFound, "patched image missing: " + image.string(),
                 "run `legacyrecomp install --iso <iso>` again"};

  // user/ holds the saves and the cache; the pipeline never deletes it. Creation failure aborts the launch.
  {
    std::error_code ec;
    fs::create_directories(p.user, ec);
    if (ec || !fs::is_directory(p.user))
      return Error{ErrorCode::IoError,
                   "cannot create user data folder " + p.user.string() + ": " + (ec ? ec.message() : "not a directory"),
                   "check the permissions of the data root or choose another one with --root"};
  }

  // --trace-file and --gpu-trace-file always: the game only writes them when --trace-imports / --trace-gpu is among
  // the extra arguments (spec section 11). --shader-cache-dir always: the game keeps its translated shaders there.
  std::vector<std::string> args = {game.string(), "--image", image.string(), "--data", p.game.string(),
                                   "--user", p.user.string(),
                                   "--trace-file", game_trace_file(p.root).string(),
                                   "--gpu-trace-file", gpu_trace_file(p.root).string(),
                                   "--shader-cache-dir", runtime_shader_cache_dir(p.root).string()};
  args.insert(args.end(), extra_args.begin(), extra_args.end());
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);

  // Inherited stdio and process group: Ctrl+C / Ctrl+\ reach the game, while the launcher ignores them until the
  // game exits (so it can report 128 + signal). The child gets default SIGINT/SIGQUIT/SIGPIPE (ignored dispositions
  // survive exec) and an empty signal mask.
  struct sigaction ign{}, old_int{}, old_quit{};
  ign.sa_handler = SIG_IGN;
  sigemptyset(&ign.sa_mask);
  ::sigaction(SIGINT, &ign, &old_int);
  ::sigaction(SIGQUIT, &ign, &old_quit);
  struct RestoreSignals {
    const struct sigaction &i, &q;
    ~RestoreSignals() {
      ::sigaction(SIGINT, &i, nullptr);
      ::sigaction(SIGQUIT, &q, nullptr);
    }
  } restore{old_int, old_quit};

  int log_fd = -1;
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  sigset_t def, mask;
  sigemptyset(&def);
  sigaddset(&def, SIGPIPE);
  sigaddset(&def, SIGINT);
  sigaddset(&def, SIGQUIT);
  sigemptyset(&mask);
  int rc = posix_spawnattr_setsigdefault(&attr, &def);
  if (rc == 0) rc = posix_spawnattr_setsigmask(&attr, &mask);
  if (rc == 0) rc = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  if (!output.empty()) {
    std::error_code ec;  // without a log the game still starts: the file is opened here, not by the child
    fs::create_directories(output.parent_path(), ec);
    fs::path previous = output;
    previous.replace_filename(output.stem().string() + "-previous" + output.extension().string());
    fs::rename(output, previous, ec);
    if (const int fd = ::open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); fd >= 0) {
      log_fd = fd;
      posix_spawn_file_actions_adddup2(&files, fd, STDOUT_FILENO);
      posix_spawn_file_actions_adddup2(&files, fd, STDERR_FILENO);
    }
  }
  pid_t pid = -1;
  if (rc == 0) rc = ::posix_spawn(&pid, game.c_str(), &files, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&files);
  posix_spawnattr_destroy(&attr);
  struct CloseLog {
    int fd;
    ~CloseLog() {
      if (fd >= 0) ::close(fd);
    }
  } close_log{log_fd};
  if (rc != 0) return Error{ErrorCode::IoError, "cannot start " + game.string() + ": " + std::strerror(rc), ""};

  int st = 0;
  while (::waitpid(pid, &st, 0) < 0) {
    if (errno != EINTR) return Error{ErrorCode::IoError, std::string("waitpid: ") + std::strerror(errno), ""};
  }
  // How it ended, after its own last words: a killed game leaves none.
  if (log_fd >= 0) {
    if (WIFSIGNALED(st)) ::dprintf(log_fd, "[launcher] the game was ended by signal %d (%s)\n", WTERMSIG(st), ::strsignal(WTERMSIG(st)));
    else ::dprintf(log_fd, "[launcher] the game exited with code %d\n", WEXITSTATUS(st));
  }
  if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
  return WEXITSTATUS(st);
}

}  // namespace lr::pipeline
