[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Español](README.es.md) · [Français](README.fr.md) · [Italiano](README.it.md) · **Deutsch** · [简体中文](README.zh-CN.md)

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">Ein Launcher, der <b>deine eigene Kopie</b> von Minecraft: Xbox 360 Edition in ein natives Linux-Programm verwandelt.</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="Lizenz: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-nicht%20enthalten-d95d12" alt="ISO nicht enthalten">
</p>

> [!IMPORTANT]
> **Wir bieten keine ISOs und keine Spieldateien an. Hier gibt es nur den Launcher.** In diesem Repository ist nichts von Minecraft, und der Launcher lädt auch nichts davon herunter. Du brauchst die Disc und ein Abbild, das du selbst davon gemacht hast. Wir sagen nicht, wo man eines findet, und Anfragen nach ISOs werden geschlossen.

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="Der Launcher, das Spiel ist startklar" width="820">
</p>

## Was es ist

Minecraft: Xbox 360 Edition läuft nur auf einer Xbox 360, deren Prozessor von anderer Art ist als der in deinem PC. LegacyRecomp liest das Abbild deiner Disc, übersetzt den Code des Spiels in C++ und kompiliert ihn auf deinem Computer. Heraus kommt ein gewöhnliches Linux-Programm.

Es ist kein Emulator: Übersetzt wird ein einziges Mal, bei der Installation, und nicht ständig während du spielst.

## Was es hier gibt und was nicht

| Gibt es | Gibt es nicht und wird es nie geben |
|---|---|
| Den Launcher, der das Spiel installiert und startet | ISOs oder Links dorthin |
| Den Übersetzer und den Teil, der das System der Konsole ersetzt | Code, Texturen, Musik oder Töne von Minecraft |
| Das Logo und die Grafik des Launchers, für dieses Projekt gemacht | Eine fertig kompilierte Kopie des Spiels |

Das Programm auf deinem Computer entsteht aus deiner Disc und enthält deshalb das Spiel. Behalte es für dich und gib es nicht weiter.

## Was heute funktioniert

Man kann spielen, und die Entwicklung läuft weiter. Rechne mit Fehlern und sichere Welten, die dir wichtig sind.

| Teil | Stand |
|---|---|
| Menüs, Tutorial, Welten erstellen und spielen | Funktioniert |
| Speichern und Laden | Funktioniert |
| Musik und Töne | Funktioniert; braucht FFmpeg |
| Tastatur und Maus | Funktioniert; im Inventar des Kreativmodus bewegt die Maus den Zeiger noch nicht |
| Controller von Xbox, PlayStation und andere | Unterstützt; bisher nur mit virtuellen Controllern getestet |
| Geschwindigkeit | Etwa 40 bis 60 Bilder pro Sekunde auf einer Intel Iris Xe bei 1280x720 |
| Xbox LIVE und Online-Spiel | Nein, auch nicht geplant: gespielt wird immer offline |

## Erste Schritte

### 1. Was du brauchst

- Dein Abbild der Disc von Minecraft: Xbox 360 Edition, von dir selbst gemacht.
- Linux auf einem x86-64-Prozessor mit AVX und einen Grafiktreiber mit Vulkan 1.2.
- Etwa 8 GB freien Speicherplatz.

### 2. Den Launcher bauen

Einen Download gibt es noch nicht, er wird aus dem Quellcode gebaut. Zuerst die Werkzeuge (FFmpeg ist nur für den Ton):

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

### 3. Das Spiel installieren und spielen

Zieh im Launcher deine ISO auf das Fenster oder klicke auf **Procurar…**, dann auf **Instalar**. Auf einem Prozessor mit 12 Threads dauert es rund 6 Minuten. Danach klickst du auf **Jogar**. Der Launcher ist vorerst auf Portugiesisch.

Wenn dir das Terminal lieber ist:

```sh
build/release/bin/legacyrecomp doctor
build/release/bin/legacyrecomp install --iso ~/minecraft.iso
build/release/bin/legacyrecomp run
```

Wie man eine einzelne Datei baut, die ohne installierte Werkzeuge läuft (AppImage), steht in [docs/packaging.md](docs/packaging.md).

## Steuerung

| Aktion | Taste |
|---|---|
| Laufen | `W` `A` `S` `D` |
| Umsehen | Maus (vorher ins Fenster klicken) |
| Springen, schleichen | `Leertaste`, `Umschalt links` |
| Abbauen, platzieren oder benutzen | Linksklick, Rechtsklick |
| Inventar, Herstellung | `E`, `C` |
| Gegenstand wechseln | Mausrad, oder `1` und `2` |
| Gegenstand fallen lassen | `Q` |
| Pause, und die Maus freigeben | `Esc` |

Alles lässt sich unter **Controles** ändern, für Tastatur, Maus und Controller. Die Hinweise im Spiel zeigen die Taste, die du gewählt hast.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="Die Steuerungseinstellungen" width="700">
</p>

## Nach deinem Geschmack

**Personalizar** ändert den Block im Logo: Es gibt 18, von Gras bis Obsidian. Die Farben des Launchers und das Symbol passen sich an. Dort kannst du LegacyRecomp auch ins Anwendungsmenü aufnehmen.

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="Hier wird das Logo geändert" width="700">
</p>

## So funktioniert es

Die Installation hat sieben Schritte, und jeder bleibt erhalten: Schlägt etwas fehl, geht es beim nächsten Versuch dort weiter. Alles geschieht auf deinem Computer.

```mermaid
flowchart LR
    iso["Deine ISO"] --> extract["Entpacken und prüfen"] --> patch["Update von der Disc anwenden"] --> recomp["In C++ übersetzen"] --> clang["Kompilieren"] --> game["legacyrecomp-game"]
    runtime["LegacyRecomp-Laufzeit"] --> clang
```

## Fragen

**Woher bekomme ich die ISO?**<br>
Von deiner eigenen Disc. Wir stellen sie nicht bereit und helfen nicht bei der Suche.

**Darf ich das fertige Spiel einem Freund schicken?**<br>
Nein. Es enthält das Spiel. Schick ihm diese Seite: Mit der eigenen Disc kann er sich seins bauen.

**Wird meine ISO verändert?**<br>
Nein. Sie wird nur gelesen.

**Wo sind meine Welten?**<br>
In `~/.local/share/legacyrecomp/user`. Der Launcher löscht diesen Ordner nie.

**Läuft es unter Windows?**<br>
Nein, nur unter Linux.

## Mitmachen

Fehlerberichte und Code sind willkommen, solange keine Spieldateien dabei sind. [AGENTS.md](AGENTS.md) enthält die Befehle und Regeln, [docs/development.md](docs/development.md) die Umgebung und [docs/](docs/) die technischen Notizen auf Portugiesisch.

Der größte Teil von Code, Tests und Dokumenten wurde von Claude Code (Anthropic) unter der Leitung des Betreuers geschrieben. In diesen Commits steht das auch.

## Lizenz

Der Code dieses Projekts ist frei unter der [MIT-Lizenz](LICENSE): Du darfst ihn benutzen, ändern und weitergeben, wenn der Urheberrechtshinweis erhalten bleibt. Sie gilt nur für den Inhalt dieses Repositorys, nicht für Minecraft. Schriften und Bibliotheken haben eigene Lizenzen, aufgeführt in [docs/adr/0002-license.md](docs/adr/0002-license.md).

LegacyRecomp steht in keiner Verbindung zu Mojang Studios, Microsoft oder 4J Studios und ist von ihnen nicht genehmigt. Minecraft ist eine Marke von Mojang Synergies AB, Xbox eine von Microsoft.

## Dank

- [hedge-dev](https://github.com/hedge-dev) für XenonRecomp, das übersetzt, und UnleashedRecomp, unser Vorbild.
- [Xenia](https://github.com/xenia-project/xenia) und [free60](https://free60.org) dafür, dass sie dokumentiert haben, wie die Konsole funktioniert.
- [SDL](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [FFmpeg](https://ffmpeg.org), [Catch2](https://github.com/catchorg/Catch2), [toml++](https://github.com/marzer/tomlplusplus), [Inter](https://rsms.me/inter/) und [JetBrains Mono](https://www.jetbrains.com/lp/mono/).
