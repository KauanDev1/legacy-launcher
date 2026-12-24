**English** · [Português (Brasil)](README.pt-BR.md) · [Español](README.es.md) · [Français](README.fr.md) · [Italiano](README.it.md) · [Deutsch](README.de.md) · [简体中文](README.zh-CN.md)

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">A launcher that turns <b>your own copy</b> of Minecraft: Xbox 360 Edition into a native Linux program.</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-not%20included-d95d12" alt="ISO not included">
</p>

> [!IMPORTANT]
> **We do not offer ISOs or any game file. Only the launcher is here.** Nothing from Minecraft is in this repository, and the launcher downloads nothing from it. You need the disc, and an image you made from it yourself. We do not say where to find one, and issues asking for it are closed.

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="The launcher with the game ready to play" width="820">
</p>

## What it is

Minecraft: Xbox 360 Edition only runs on an Xbox 360, whose processor speaks another language than your PC's. LegacyRecomp reads your disc image, translates the game's machine code into C++ and compiles it on your computer. The result is an ordinary Linux program.

It is not an emulator: the translation happens once, when you install, instead of all the time while you play.

## What works today

It is playable, and still in development. Expect bugs, and keep a copy of worlds you care about.

| Part | State |
|---|---|
| Menus, tutorial, creating and playing worlds | Works |
| Saving and loading | Works |
| Music and sounds | Works; needs FFmpeg |
| Keyboard and mouse | Works, in the world, the menus and the inventories |
| Xbox, PlayStation and generic gamepads | Supported; tested only with virtual ones so far |
| Speed | About 40 to 60 frames per second on an Intel Iris Xe, at 1280x720 |
| Playing together on a local network | Works, by invitation, up to 8 players; tested only with copies on one computer so far |
| Xbox LIVE | No, and not planned: nothing leaves your network |

## Getting started

### 1. What you need

- Your own image of the Minecraft: Xbox 360 Edition disc, made by you.
- Linux on an x86-64 processor with AVX, and a graphics driver with Vulkan 1.2.
- About 8 GB of free disk space.

### 2. Get the launcher

Download **LegacyRecomp-x86_64.AppImage** from the [releases page on GitHub](https://github.com/KauanDev1/legacy-launcher/releases/latest). It is a single file with everything it needs to build the game, so there is no compiler to install. It does not contain the game. Then allow it to run and open it:

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

If it complains about FUSE, open it with `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run`.

For the music and most of the sounds, install FFmpeg before installing the game:

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>Or build it from source</summary>

First the tools:

```sh
# Arch, Manjaro
sudo pacman -S --needed clang cmake ninja sdl2 pkgconf glslang git ffmpeg
# Debian, Ubuntu
sudo apt install clang cmake ninja-build libsdl2-dev pkg-config glslang-tools git libavcodec-dev
# Fedora
sudo dnf install clang cmake ninja-build SDL2-devel pkgconf glslang git libavcodec-free-devel
```

```sh
git clone --recursive https://github.com/KauanDev1/legacy-launcher.git legacyrecomp
cd legacyrecomp
cmake --preset release
cmake --build --preset release
build/release/bin/legacyrecomp-gui
```

To pack it into an AppImage yourself, see [docs/packaging.md](docs/packaging.md).

</details>

### 3. Install the game and play

The launcher is in Portuguese for now: *Procurar* is browse, *Instalar* install, and *Jogar* play.

**Drop your ISO on the window**, or press **Procurar…** and choose it. Then press **Instalar**.

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**Wait for the seven steps.** It takes around 6 minutes on a 12-thread processor. You can cancel: the finished steps are kept.

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**Press Jogar.** From the next time on, just open the launcher and play.

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>Prefer the terminal?</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## Controls

| Action | Key |
|---|---|
| Walk | `W` `A` `S` `D` |
| Look | Mouse (click the window first) |
| Jump, sneak, sprint | `Space`, `Left Shift`, `Left Ctrl` |
| Mine, place or use | Left click, right click |
| Inventory, crafting | `E`, `C` |
| Change item | Mouse wheel, or `1` and `2` |
| Drop item | `Q` |
| Pause, and free the mouse | `Esc` |
| Invite players on your network | `F2` |

Every one of them can be changed in **Controles**, for the keyboard, the mouse and the gamepad. The hints in the game show the key you chose.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="The controls screen" width="700">
</p>

## Play together

Up to 8 people can share a world on the same local network, each on their own computer. Nobody needs an account, and nothing goes through the internet.

1. Each player chooses a different nick, with the first button at the top of the launcher.
2. One opens a world created with **Jogo online** on, presses `F2` and picks who to invite. On a gamepad it is in the player list, with Back.
3. Whoever is invited accepts, and confirms to enter right away.

What visitors carry is saved in the world under their nick. The creator's things stay theirs, whatever the nick.

Everyone needs the same version of the launcher. If nobody shows up, let UDP through your firewall (port 36360 and the ones from 32768 up). The connection is not encrypted, so use a network you trust.

## Graphics

**Gráficos** has ready-made settings: **Original** looks as it did on the Xbox 360 (720p, 60 fps), and the others go up to 4K, with smoother edges and a sharper picture. You can choose 60 or 120 fps, full screen, brightness, contrast and colours. You can also remove the distance fog.

The game can show its FPS, memory, processor and graphics card use in the top left corner, and you choose which. `F3` shows and hides it; `F11` fills the screen.

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="The graphics screen" width="700">
</p>

## Make it yours

**Personalização** changes the block of the logo: there are 18, from grass to obsidian. The colours of the launcher and the icon follow. The same screen adds LegacyRecomp to your applications menu.

The other buttons at the top import **skins** (PNG, 64x32 or 64x64) and **worlds**, including ones saved on an Xbox 360 (not tested with a real console save yet), and save copies of your worlds.

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="The screen that changes the logo" width="700">
</p>

## How it works

The installation has seven steps, and each one is kept: if something fails, the next try goes on from there. Everything happens on your computer.

```mermaid
flowchart LR
    iso["Your ISO"] --> extract["Extract and check"] --> patch["Apply the update that is on the disc"] --> recomp["Translate to C++"] --> clang["Compile"] --> game["legacyrecomp-game"]
    runtime["LegacyRecomp runtime"] --> clang
```

## Questions

**Where do I get the ISO?**<br>
From your own disc. We do not provide it or help to find it.

**Can I send the finished game to a friend?**<br>
No. It contains the game. Send them this page: they can build it from their own disc.

**Does it change my ISO?**<br>
No. It is only read.

**Where are my worlds?**<br>
In `~/.local/share/legacyrecomp/user`. The launcher never deletes that folder.

**Does it run on Windows?**<br>
No, only on Linux.

## Taking part

Bug reports and code are welcome, as long as no game file comes with them. [AGENTS.md](AGENTS.md) has the build commands and the rules, [docs/development.md](docs/development.md) the environment, and [docs/](docs/) the technical notes, in Portuguese.

Most of the code, tests and documents were written by Claude Code (Anthropic) under the direction of the maintainer. Commits made by it say so.

## License

The code of this project is free under the [MIT License](LICENSE): use it, change it and share it, keeping the copyright notice. It covers only what is in this repository, not Minecraft. The fonts and libraries keep their own licenses, listed in [docs/adr/0002-license.md](docs/adr/0002-license.md).

LegacyRecomp is not affiliated with or approved by Mojang Studios, Microsoft or 4J Studios. Minecraft is a trademark of Mojang Synergies AB, and Xbox of Microsoft.

## Thanks

- [hedge-dev](https://github.com/hedge-dev), for XenonRecomp, which does the translation, and UnleashedRecomp, our reference.
- [Xenia](https://github.com/xenia-project/xenia) and [free60](https://free60.org), for documenting how the console works.
- [SDL](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [FFmpeg](https://ffmpeg.org), [Catch2](https://github.com/catchorg/Catch2), [toml++](https://github.com/marzer/tomlplusplus), [Inter](https://rsms.me/inter/) and [JetBrains Mono](https://www.jetbrains.com/lp/mono/).
