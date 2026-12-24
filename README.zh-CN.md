[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Español](README.es.md) · [Français](README.fr.md) · [Italiano](README.it.md) · [Deutsch](README.de.md) · **简体中文**

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">把<b>你自己拥有的</b> Minecraft: Xbox 360 Edition 变成 Linux 原生程序的启动器。</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="许可证: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-%E4%B8%8D%E6%8F%90%E4%BE%9B-d95d12" alt="不提供 ISO">
</p>

> [!IMPORTANT]
> **我们不提供 ISO，也不提供任何游戏文件。这里只有启动器。** 本仓库不含 Minecraft 的任何内容，启动器也不会下载这些内容。你需要拥有游戏光盘，并自己用它制作镜像。我们不会告诉你去哪里找，索要 ISO 的 issue 会被关闭。

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="启动器,游戏已准备就绪" width="820">
</p>

## 这是什么

Minecraft: Xbox 360 Edition 只能在 Xbox 360 上运行，它的处理器与你的电脑不是同一种。LegacyRecomp 读取你的光盘镜像，把游戏的机器码翻译成 C++，并在你的电脑上编译。得到的是一个普通的 Linux 程序。

它不是模拟器：翻译只在安装时进行一次，而不是在你玩的时候一直进行。

## 目前能用的功能

已经可以玩，但仍在开发中。可能会遇到问题，重要的世界请自行备份。

| 部分 | 状态 |
|---|---|
| 菜单、教程、创建和游玩世界 | 可用 |
| 保存和读取 | 可用 |
| 音乐和音效 | 可用；需要 FFmpeg |
| 键盘和鼠标 | 可用，包括世界、菜单和物品栏 |
| Xbox、PlayStation 和通用手柄 | 已支持；目前只用虚拟手柄测试过 |
| 速度 | Intel Iris Xe,1280x720 下约每秒 40 到 60 帧 |
| 局域网联机 | 可用，通过邀请加入，最多 8 人；目前只在同一台电脑上用多个副本测试过 |
| Xbox LIVE | 没有，也没有计划：数据不会离开你的网络 |

## 开始使用

### 1. 你需要

- 你自己制作的 Minecraft: Xbox 360 Edition 光盘镜像。
- 支持 AVX 的 x86-64 处理器上的 Linux，以及支持 Vulkan 1.2 的显卡驱动。
- 约 8 GB 可用磁盘空间。

### 2. 下载启动器

从 [GitHub 的下载页面](https://github.com/KauanDev1/legacy-launcher/releases/latest)下载 **LegacyRecomp-x86_64.AppImage**。它是单个文件，包含构建游戏所需的一切，无需安装编译器。其中不包含游戏。然后赋予执行权限并打开：

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

如果提示 FUSE 出错，请用 `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run` 打开。

要有音乐和大部分音效，请在安装游戏之前先安装 FFmpeg：

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>或从源码编译</summary>

先安装工具：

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

要自己制作 AppImage，请参阅 [docs/packaging.md](docs/packaging.md)。

</details>

### 3. 安装游戏并开始玩

启动器目前只有葡萄牙语界面：*Procurar* 是浏览，*Instalar* 是安装，*Jogar* 是开始游戏。

**把你的 ISO 拖到窗口上**，或点击 **Procurar…** 选择文件，然后点击 **Instalar**。

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**等待七个步骤完成。** 在 12 线程的处理器上大约需要 6 分钟。可以中途取消，已完成的步骤会保留。

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**点击 Jogar。** 以后只需打开启动器即可游玩。

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>更喜欢终端？</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## 操作方式

| 动作 | 按键 |
|---|---|
| 行走 | `W` `A` `S` `D` |
| 环顾 | 鼠标（先点击窗口） |
| 跳跃、潜行、疾跑 | `空格`、`左 Shift`、`左 Ctrl` |
| 挖掘、放置或使用 | 左键、右键 |
| 物品栏、合成 | `E`、`C` |
| 切换物品 | 鼠标滚轮，或 `1` 和 `2` |
| 丢弃物品 | `Q` |
| 暂停并释放鼠标 | `Esc` |
| 邀请局域网内的玩家 | `F2` |

所有按键都可以在 **Controles** 中更改，包括键盘、鼠标和手柄。游戏内的提示会显示你选择的按键。

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="操作设置界面" width="700">
</p>

## 一起玩

同一局域网内最多 8 人可以共享一个世界，每人使用自己的电脑。不需要账号，也不经过互联网。

1. 每位玩家用启动器顶部的第一个按钮设置不同的昵称。
2. 其中一人打开创建时启用了 **Jogo online** 的世界，按 `F2` 选择要邀请的人。使用手柄时，按 Back 打开玩家列表即可邀请。
3. 被邀请的人接受邀请，再确认一次即可立即进入。

访客携带的物品会按昵称保存在世界中。无论使用什么昵称，创建者的物品始终属于创建者。

所有人需要使用相同版本的启动器。如果看不到其他人，请在防火墙中放行 UDP（端口 36360 以及 32768 以上的端口）。连接未加密，请在可信的网络中使用。

## 画面

**Gráficos** 里有现成的设置：**Original** 与 Xbox 360 上一样（720p、60 fps），其他设置最高到 4K，边缘更平滑，画面更清晰。可以选择 60 或 120 fps、全屏、亮度、对比度和色彩。还可以去掉遮住远处的雾。

游戏可以在左上角显示 FPS 以及内存、处理器和显卡的使用情况，显示哪些由你决定。`F3` 显示或隐藏，`F11` 切换全屏。

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="画面设置" width="700">
</p>

## 个性化

**Personalização** 可以更换标志上的方块：从草方块到黑曜石共 18 种。启动器的颜色和图标会随之改变。在同一界面还可以把 LegacyRecomp 添加到应用程序菜单。

顶部的其他按钮可以导入**皮肤**（PNG，64x32 或 64x64）和**世界**，包括在 Xbox 360 上保存的世界（尚未用真实主机的存档测试），还可以保存世界的副本。

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="更换标志的界面" width="700">
</p>

## 工作原理

安装分为七个步骤，每一步的结果都会保留：如果中途失败，下次会从那里继续。一切都在你的电脑上完成。

```mermaid
flowchart LR
    iso["你的 ISO"] --> extract["提取并校验"] --> patch["应用光盘上的更新"] --> recomp["翻译成 C++"] --> clang["编译"] --> game["legacyrecomp-game"]
    runtime["LegacyRecomp 运行时"] --> clang
```

## 常见问题

**在哪里可以得到 ISO?**<br>
从你自己的光盘制作。我们不提供，也不帮忙寻找。

**可以把做好的游戏发给朋友吗？**<br>
不可以。其中包含游戏内容。请把本页发给对方，用自己的光盘就能生成。

**我的 ISO 会被修改吗？**<br>
不会，只会读取。

**我的世界存在哪里？**<br>
在 `~/.local/share/legacyrecomp/user`。启动器从不删除这个文件夹。

**能在 Windows 上运行吗？**<br>
不能，仅支持 Linux。

## 参与开发

欢迎报告问题和贡献代码，但请不要附带任何游戏文件。[AGENTS.md](AGENTS.md) 有编译命令和规则，[docs/development.md](docs/development.md) 介绍开发环境，[docs/](docs/) 是葡萄牙语的技术笔记。

大部分代码、测试和文档由 Claude Code（Anthropic）在维护者的指导下编写。由它完成的提交都有注明。

## 许可证

本项目的代码采用 [MIT 许可证](LICENSE):你可以使用、修改和分享，只需保留版权声明。它只适用于本仓库的内容，不适用于 Minecraft。字体和库各有自己的许可证，列于 [docs/adr/0002-license.md](docs/adr/0002-license.md)。

LegacyRecomp 与 Mojang Studios、Microsoft 和 4J Studios 没有关联，也未获得其认可。Minecraft 是 Mojang Synergies AB 的商标，Xbox 是 Microsoft 的商标。

## 致谢

- [hedge-dev](https://github.com/hedge-dev):XenonRecomp 完成翻译工作，UnleashedRecomp 是我们的参考。
- [Xenia](https://github.com/xenia-project/xenia) 和 [free60](https://free60.org):记录了主机的工作原理。
- [SDL](https://www.libsdl.org)、[Dear ImGui](https://github.com/ocornut/imgui)、[FFmpeg](https://ffmpeg.org)、[Catch2](https://github.com/catchorg/Catch2)、[toml++](https://github.com/marzer/tomlplusplus)、[Inter](https://rsms.me/inter/) 和 [JetBrains Mono](https://www.jetbrains.com/lp/mono/)。
