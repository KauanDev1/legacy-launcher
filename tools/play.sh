#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Drives the installed game from the shell, to test it by hand without a person at the keyboard (the game's --remote).
#
#   tools/play.sh start [game args]      headless by default; LR_PLAY_WINDOW=1 opens the window (real 60 Hz vblank)
#   tools/play.sh press <button> [swaps] up down left right start back ls rs lb rb a b x y lt rt, l/r + up down left right
#   tools/play.sh mouse <dx> <dy> [n]    n motions of (dx, dy) pixels, 10 ms apart
#   tools/play.sh point <x> <y>          the mouse to a place of the window (LR_PLAY_WINDOW=1; 1280x720 off screen)
#   tools/play.sh click <x> <y> | drag <x> <y> <x> <y>
#   tools/play.sh key <key> [ms]         e q r c esc space enter click rclick, through the keyboard map
#   tools/play.sh shot <name>            writes $LR_PLAY_DIR/<name>.png (game data: never commit it)
#   tools/play.sh screen <name>          the same, as the window shows it (picture settings, performance display)
#   tools/play.sh frame [n]              writes $LR_PLAY_DIR/frame.txt: the draws of n frames (1) and their state
#   tools/play.sh fps [seconds]          swaps per second
#   tools/play.sh world                  from "start": creates a new world (about 45 s)
#   tools/play.sh load [n]               from "start": loads the n-th save (default 1)
#   tools/play.sh log | running | quit
#
# LR_PLAY_ROOT: data root (default ~/.local/share/legacyrecomp). LR_PLAY_DIR: scratch folder (default
# $LR_PLAY_ROOT/work/play); the saves of these runs go to its user/ folder, never to the player's.
# LR_PLAY_PRELOAD: a library to preload into the game (a profiler).
set -u
root=${LR_PLAY_ROOT:-$HOME/.local/share/legacyrecomp}
dir=${LR_PLAY_DIR:-$root/work/play}
fifo=$dir/remote log=$dir/game.log pidfile=$dir/pid
mkdir -p "$dir"

running() { [ -f "$pidfile" ] && kill -0 "$(cat "$pidfile")" 2>/dev/null; }
send() {
  running || { echo "the game is not running (tools/play.sh log)" >&2; exit 1; }
  timeout 5 bash -c 'echo "$1" > "$2"' _ "$1" "$fifo"
}
press() { send "press $*"; }
wait_log() {  # <pattern> <tenths of a second>
  for _ in $(seq "$2"); do grep -qF -- "$1" "$log" && return 0; running || return 1; sleep 0.1; done
  return 1
}

cmd=${1:-help}
shift || true
case $cmd in
  start)
    running && { echo "already running" >&2; exit 1; }
    rm -f "$fifo"; mkfifo "$fifo"
    mode=--headless; [ -n "${LR_PLAY_WINDOW:-}" ] && mode=
    LD_PRELOAD=${LR_PLAY_PRELOAD:-} setsid "$root/bin/legacyrecomp-game" --image "$root/work/image/default_tu1.xex" \
      --data "$root/game" --user "$dir/user" $mode --shader-cache-dir "$root/work/shaders/runtime" \
      --remote "$fifo" "$@" > "$log" 2>&1 < /dev/null &
    echo $! > "$pidfile"
    ;;
  press) press "$@" ;;
  key)
    case $1 in
      e) k=8 ;; q) k=20 ;; r) k=21 ;; c) k=6 ;; esc) k=41 ;; space) k=44 ;; enter) k=40 ;;
      click) k=0x10001 ;; rclick) k=0x10002 ;; *) k=$1 ;;
    esac
    send "key $k ${2:-}"
    ;;
  mouse)
    running || { echo "the game is not running (tools/play.sh log)" >&2; exit 1; }
    for _ in $(seq "${3:-20}"); do echo "mouse $1 $2"; sleep 0.01; done > "$fifo"
    ;;
  point) send "point $1 $2" ;;
  click) send "point $1 $2"; sleep 0.1; send "button 1"; sleep 0.1; send "button 0" ;;
  drag) send "point $1 $2"; sleep 0.1; send "button 1"; sleep 0.1; send "point $3 $4"; sleep 0.2; send "button 0" ;;
  shot)
    # The log may hold an earlier shot of the same name: wait for one more line.
    before=$(grep -cF "shot $dir/$1.png" "$log")
    rm -f "$dir/$1.png"; send "shot $dir/$1.png"
    for _ in $(seq 100); do
      [ "$(grep -cF "shot $dir/$1.png" "$log")" -gt "$before" ] && [ -s "$dir/$1.png" ] && echo "$dir/$1.png" && exit 0
      running || exit 1
      sleep 0.1
    done
    exit 1
    ;;
  screen) rm -f "$dir/$1.png"; send "screen $dir/$1.png"; sleep 1; echo "$dir/$1.png" ;;
  frame) rm -f "$dir/frame.txt"; send "frame $dir/frame.txt ${1:-1}"; sleep 1.5; echo "$dir/frame.txt" ;;
  fps)
    send swaps; sleep "${1:-5}"; send swaps; sleep 0.3
    grep "remote: swaps" "$log" | tail -2 | awk '{n[NR]=$4; t[NR]=$6} END {printf "%.1f fps\n", (n[2]-n[1])/(t[2]-t[1])}'
    ;;
  world)
    sleep 24; press a; sleep 6; press a; sleep 3
    for _ in 1 2 3 4 5; do press down 3; sleep 0.6; done
    press a; sleep 20
    ;;
  load)
    sleep 24; press a; sleep 7
    for _ in $(seq $((${1:-1} + 1))); do press down 3; sleep 0.7; done  # after "create" and "tutorial"
    press a; sleep 4; press a; sleep 16
    ;;
  log) grep -vE "with no surface|\[gpu\] shot|remote: swaps" "$log" | tail -"${1:-10}"; running && echo "(running)" || echo "(ended)" ;;
  running) running ;;
  quit) send quit; for _ in $(seq 60); do running || exit 0; sleep 0.1; done; exit 1 ;;
  *) sed -n '3,25p' "$0" ;;
esac
