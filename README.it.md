[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Español](README.es.md) · [Français](README.fr.md) · **Italiano** · [Deutsch](README.de.md) · [简体中文](README.zh-CN.md)

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">Un launcher che trasforma <b>la tua copia</b> di Minecraft: Xbox 360 Edition in un programma nativo per Linux.</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="Licenza: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-non%20inclusa-d95d12" alt="ISO non inclusa">
</p>

> [!IMPORTANT]
> **Non offriamo ISO né alcun file del gioco. Qui c'è solo il launcher.** In questo repository non c'è nulla di Minecraft, e il launcher non ne scarica nulla. Ti servono il disco e un'immagine fatta da te a partire da esso. Non diciamo dove trovarla, e le richieste di ISO vengono chiuse.

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="Il launcher con il gioco pronto" width="820">
</p>

## Che cos'è

Minecraft: Xbox 360 Edition funziona solo su Xbox 360, che ha un processore di tipo diverso da quello del tuo PC. LegacyRecomp legge l'immagine del tuo disco, traduce il codice del gioco in C++ e lo compila sul tuo computer. Il risultato è un normale programma per Linux.

Non è un emulatore: la traduzione avviene una sola volta, durante l'installazione, e non di continuo mentre giochi.

## Che cosa funziona oggi

Si può giocare, ed è ancora in sviluppo. Aspettati difetti e conserva una copia dei mondi a cui tieni.

| Parte | Stato |
|---|---|
| Menu, tutorial, creare mondi e giocarci | Funziona |
| Salvare e caricare | Funziona |
| Musica e suoni | Funziona; serve FFmpeg |
| Tastiera e mouse | Funziona nel mondo, nei menu e negli inventari |
| Controller Xbox, PlayStation e generici | Supportati; per ora provati solo con controller virtuali |
| Velocità | Da 40 a 60 fotogrammi al secondo su una Intel Iris Xe, a 1280x720 |
| Giocare insieme in rete locale | Funziona, su invito, fino a 8 giocatori; per ora provato solo con copie su uno stesso computer |
| Xbox LIVE | No, e non è previsto: nulla esce dalla tua rete |

## Per iniziare

### 1. Che cosa ti serve

- La tua immagine del disco di Minecraft: Xbox 360 Edition, fatta da te.
- Linux su un processore x86-64 con AVX, e un driver grafico con Vulkan 1.2.
- Circa 8 GB liberi su disco.

### 2. Scarica il launcher

Scarica **LegacyRecomp-x86_64.AppImage** dalla [pagina dei download su GitHub](https://github.com/KauanDev1/legacy-launcher/releases/latest). È un unico file con tutto il necessario per costruire il gioco: nessun compilatore da installare. Non contiene il gioco. Poi rendilo eseguibile e aprilo:

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

Se segnala un problema con FUSE, aprilo con `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run`.

Per la musica e la maggior parte dei suoni, installa FFmpeg prima di installare il gioco:

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>Oppure compilalo dal codice</summary>

Prima gli strumenti:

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

Per creare tu stesso l'AppImage, vedi [docs/packaging.md](docs/packaging.md).

</details>

### 3. Installa il gioco e gioca

Per ora il launcher è in portoghese: *Procurar* significa sfoglia, *Instalar* installa e *Jogar* gioca.

**Trascina la tua ISO sulla finestra**, oppure premi **Procurar…** e sceglila. Poi premi **Instalar**.

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**Aspetta i sette passi.** Servono circa 6 minuti con un processore a 12 thread. Puoi annullare: ciò che è finito viene conservato.

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**Premi Jogar.** Dalla volta successiva basta aprire il launcher e giocare.

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>Preferisci il terminale?</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## Comandi

| Azione | Tasto |
|---|---|
| Camminare | `W` `A` `S` `D` |
| Guardare | Mouse (prima fai clic sulla finestra) |
| Saltare, abbassarsi, correre | `Spazio`, `Maiusc sinistro`, `Ctrl sinistro` |
| Scavare, piazzare o usare | Clic sinistro, clic destro |
| Inventario, creazione | `E`, `C` |
| Cambiare oggetto | Rotellina, o `1` e `2` |
| Lasciare l'oggetto | `Q` |
| Pausa, e liberare il mouse | `Esc` |
| Invitare giocatori della tua rete | `F2` |

Si possono cambiare tutti in **Controles**, per tastiera, mouse e controller. I suggerimenti nel gioco mostrano il tasto che hai scelto.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="La schermata dei comandi" width="700">
</p>

## Giocare insieme

Fino a 8 persone possono condividere un mondo sulla stessa rete locale, ognuna sul proprio computer. Non serve un account e nulla passa da internet.

1. Ogni giocatore sceglie un nick diverso, con il primo pulsante in alto nel launcher.
2. Uno apre un mondo creato con **Jogo online** attivo, preme `F2` e sceglie chi invitare. Con il controller è nella lista dei giocatori, con Back.
3. Chi è invitato accetta, e conferma per entrare subito.

Ciò che ogni visitatore porta con sé viene salvato nel mondo con il suo nick. Le cose del creatore restano sue, qualunque sia il nick.

Tutti devono avere la stessa versione del launcher. Se non compare nessuno, consenti UDP nel firewall (la porta 36360 e quelle dalla 32768 in su). La connessione non è cifrata: usa una rete di cui ti fidi.

## Grafica

**Gráficos** ha impostazioni pronte: **Original** è come su Xbox 360 (720p, 60 fps), e le altre arrivano al 4K, con bordi più morbidi e immagine più nitida. Puoi scegliere 60 o 120 fps, schermo intero, luminosità, contrasto e colori. Puoi anche togliere la nebbia che nasconde ciò che è lontano.

Il gioco può mostrare in alto a sinistra gli FPS e l'uso di memoria, processore e scheda video, e scegli tu cosa vedere. `F3` mostra e nasconde; `F11` attiva lo schermo intero.

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="La schermata della grafica" width="700">
</p>

## Come piace a te

**Personalização** cambia il blocco del logo: ce ne sono 18, dall'erba all'ossidiana. I colori del launcher e l'icona lo seguono. Dalla stessa schermata puoi aggiungere LegacyRecomp al menu delle applicazioni.

Gli altri pulsanti in alto importano **skin** (PNG, 64x32 o 64x64) e **mondi**, anche quelli salvati su una Xbox 360 (non ancora provato con un file di una console reale), e salvano copie dei tuoi mondi.

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="La schermata che cambia il logo" width="700">
</p>

## Come funziona

L'installazione ha sette passi e ognuno viene conservato: se qualcosa va storto, il tentativo successivo riparte da lì. Avviene tutto sul tuo computer.

```mermaid
flowchart LR
    iso["La tua ISO"] --> extract["Estrarre e verificare"] --> patch["Applicare l'aggiornamento sul disco"] --> recomp["Tradurre in C++"] --> clang["Compilare"] --> game["legacyrecomp-game"]
    runtime["Runtime di LegacyRecomp"] --> clang
```

## Domande

**Dove trovo la ISO?**<br>
Dal tuo disco. Non la forniamo e non aiutiamo a trovarla.

**Posso mandare il gioco finito a un amico?**<br>
No. Contiene il gioco. Mandagli questa pagina: può creare il suo con il proprio disco.

**La mia ISO viene modificata?**<br>
No. Viene solo letta.

**Dove sono i miei mondi?**<br>
In `~/.local/share/legacyrecomp/user`. Il launcher non cancella mai quella cartella.

**Funziona su Windows?**<br>
No, solo su Linux.

## Partecipare

Segnalazioni di difetti e codice sono benvenuti, purché non contengano file del gioco. [AGENTS.md](AGENTS.md) ha i comandi e le regole, [docs/development.md](docs/development.md) l'ambiente, e [docs/](docs/) le note tecniche, in portoghese.

La maggior parte del codice, dei test e dei documenti è stata scritta da Claude Code (Anthropic), sotto la direzione del responsabile del progetto. I suoi commit lo dicono.

## Licenza

Il codice di questo progetto è libero, con [licenza MIT](LICENSE): usalo, modificalo e condividilo mantenendo l'avviso di copyright. Copre solo ciò che è in questo repository, non Minecraft. Font e librerie hanno licenze proprie, elencate in [docs/adr/0002-license.md](docs/adr/0002-license.md).

LegacyRecomp non è affiliato a Mojang Studios, Microsoft o 4J Studios, né approvato da loro. Minecraft è un marchio di Mojang Synergies AB, e Xbox di Microsoft.

## Ringraziamenti

- [hedge-dev](https://github.com/hedge-dev), per XenonRecomp, che fa la traduzione, e UnleashedRecomp, il nostro riferimento.
- [Xenia](https://github.com/xenia-project/xenia) e [free60](https://free60.org), per aver documentato come funziona la console.
- [SDL](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [FFmpeg](https://ffmpeg.org), [Catch2](https://github.com/catchorg/Catch2), [toml++](https://github.com/marzer/tomlplusplus), [Inter](https://rsms.me/inter/) e [JetBrains Mono](https://www.jetbrains.com/lp/mono/).
