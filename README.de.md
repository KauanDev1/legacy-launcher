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

## Was heute funktioniert

Man kann spielen, und die Entwicklung läuft weiter. Rechne mit Fehlern und sichere Welten, die dir wichtig sind.

| Teil | Stand |
|---|---|
| Menüs, Tutorial, Welten erstellen und spielen | Funktioniert |
| Speichern und Laden | Funktioniert |
| Musik und Töne | Funktioniert; braucht FFmpeg |
| Tastatur und Maus | Funktioniert in der Welt, in den Menüs und in den Inventaren |
| Controller von Xbox, PlayStation und andere | Unterstützt; bisher nur mit virtuellen Controllern getestet |
| Geschwindigkeit | Etwa 40 bis 60 Bilder pro Sekunde auf einer Intel Iris Xe bei 1280x720 |
| Zusammen im lokalen Netzwerk spielen | Funktioniert, auf Einladung, bis zu 8 Spieler; bisher nur mit Kopien auf einem Computer getestet |
| Xbox LIVE | Nein, auch nicht geplant: nichts verlässt dein Netzwerk |

## Erste Schritte

### 1. Was du brauchst

- Dein Abbild der Disc von Minecraft: Xbox 360 Edition, von dir selbst gemacht.
- Linux auf einem x86-64-Prozessor mit AVX und einen Grafiktreiber mit Vulkan 1.2.
- Etwa 8 GB freien Speicherplatz.

### 2. Den Launcher herunterladen

Lade **LegacyRecomp-x86_64.AppImage** von der [Download-Seite auf GitHub](https://github.com/KauanDev1/legacy-launcher/releases/latest) herunter. Es ist eine einzelne Datei mit allem, was zum Bauen des Spiels nötig ist: Ein Compiler muss nicht installiert werden. Das Spiel ist nicht enthalten. Mach sie danach ausführbar und öffne sie:

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

Meldet es ein Problem mit FUSE, öffne es mit `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run`.

Für die Musik und die meisten Töne installierst du FFmpeg, bevor du das Spiel installierst:

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>Oder aus dem Quellcode bauen</summary>

Zuerst die Werkzeuge:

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

Wie man das AppImage selbst baut, steht in [docs/packaging.md](docs/packaging.md).

</details>

### 3. Das Spiel installieren und spielen

Der Launcher ist vorerst auf Portugiesisch: *Procurar* heißt durchsuchen, *Instalar* installieren und *Jogar* spielen.

**Zieh deine ISO auf das Fenster** oder klicke auf **Procurar…** und wähle sie aus. Dann klickst du auf **Instalar**.

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**Warte die sieben Schritte ab.** Auf einem Prozessor mit 12 Threads dauert es rund 6 Minuten. Abbrechen ist möglich: Fertiges bleibt erhalten.

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**Klicke auf Jogar.** Beim nächsten Mal öffnest du nur den Launcher und spielst.

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>Lieber im Terminal?</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## Steuerung

| Aktion | Taste |
|---|---|
| Laufen | `W` `A` `S` `D` |
| Umsehen | Maus (vorher ins Fenster klicken) |
| Springen, schleichen, sprinten | `Leertaste`, `Umschalt links`, `Strg links` |
| Abbauen, platzieren oder benutzen | Linksklick, Rechtsklick |
| Inventar, Herstellung | `E`, `C` |
| Gegenstand wechseln | Mausrad, oder `1` und `2` |
| Gegenstand fallen lassen | `Q` |
| Pause, und die Maus freigeben | `Esc` |
| Spieler im eigenen Netzwerk einladen | `F2` |

Alles lässt sich unter **Controles** ändern, für Tastatur, Maus und Controller. Die Hinweise im Spiel zeigen die Taste, die du gewählt hast.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="Die Steuerungseinstellungen" width="700">
</p>

## Zusammen spielen

Bis zu 8 Personen können sich im selben lokalen Netzwerk eine Welt teilen, jede am eigenen Computer. Niemand braucht ein Konto, und nichts läuft über das Internet.

1. Alle wählen einen eigenen Nick, mit dem ersten Knopf oben im Launcher.
2. Jemand öffnet eine Welt, die mit **Jogo online** erstellt wurde, drückt `F2` und wählt, wer eingeladen wird. Mit dem Controller geht es über die Spielerliste, mit Back.
3. Wer eingeladen ist, nimmt an und bestätigt, um gleich beizutreten.

Was Besucher bei sich haben, wird in der Welt unter ihrem Nick gespeichert. Die Sachen des Erstellers bleiben seine, egal unter welchem Nick.

Alle brauchen dieselbe Version des Launchers. Erscheint niemand, erlaube UDP in der Firewall (Port 36360 und die ab 32768). Die Verbindung ist nicht verschlüsselt: Nutze ein Netzwerk, dem du vertraust.

## Grafik

**Gráficos** hat fertige Einstellungen: **Original** sieht aus wie auf der Xbox 360 (720p, 60 fps), die anderen gehen bis 4K, mit glatteren Kanten und schärferem Bild. Wählbar sind 60 oder 120 fps, Vollbild, Helligkeit, Kontrast und Farben. Auch der Nebel, der die Ferne verdeckt, lässt sich abschalten.

Das Spiel kann oben links die FPS und die Auslastung von Speicher, Prozessor und Grafikkarte anzeigen, und du bestimmst, was erscheint. `F3` blendet die Anzeige ein und aus, `F11` schaltet das Vollbild um.

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="Der Grafikbildschirm" width="700">
</p>

## Nach deinem Geschmack

**Personalização** ändert den Block im Logo: Es gibt 18, von Gras bis Obsidian. Die Farben des Launchers und das Symbol passen sich an. Dort kannst du LegacyRecomp auch ins Anwendungsmenü aufnehmen.

Die anderen Knöpfe oben importieren **Skins** (PNG, 64x32 oder 64x64) und **Welten**, auch auf einer Xbox 360 gespeicherte (noch nicht mit einer Datei von einer echten Konsole getestet), und speichern Kopien deiner Welten.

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
