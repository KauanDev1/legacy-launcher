[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Español](README.es.md) · **Français** · [Italiano](README.it.md) · [Deutsch](README.de.md) · [简体中文](README.zh-CN.md)

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">Un launcher qui transforme <b>votre propre copie</b> de Minecraft: Xbox 360 Edition en programme natif pour Linux.</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="Licence: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-non%20fournie-d95d12" alt="ISO non fournie">
</p>

> [!IMPORTANT]
> **Nous ne fournissons ni ISO ni aucun fichier du jeu. Il n'y a ici que le launcher.** Rien de Minecraft ne se trouve dans ce dépôt, et le launcher n'en télécharge rien. Il vous faut le disque et une image que vous en avez faite vous-même. Nous ne disons pas où en trouver, et les demandes d'ISO sont fermées.

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="Le launcher, le jeu prêt à être lancé" width="820">
</p>

## Ce que c'est

Minecraft: Xbox 360 Edition ne fonctionne que sur une Xbox 360, dont le processeur n'est pas du même type que celui de votre PC. LegacyRecomp lit l'image de votre disque, traduit le code du jeu en C++ et le compile sur votre ordinateur. Le résultat est un programme Linux ordinaire.

Ce n'est pas un émulateur : la traduction se fait une seule fois, à l'installation, et non en permanence pendant que vous jouez.

## Ce qui fonctionne aujourd'hui

On peut y jouer, et le développement continue. Attendez-vous à des défauts et gardez une copie des mondes auxquels vous tenez.

| Élément | État |
|---|---|
| Menus, tutoriel, création de mondes et jeu | Fonctionne |
| Sauvegarde et chargement | Fonctionne |
| Musique et sons | Fonctionne ; nécessite FFmpeg |
| Clavier et souris | Fonctionne dans le monde, les menus et les inventaires |
| Manettes Xbox, PlayStation et génériques | Prises en charge ; testées pour l'instant avec des manettes virtuelles seulement |
| Vitesse | Environ 40 à 60 images par seconde sur une Intel Iris Xe, en 1280x720 |
| Jouer ensemble sur le réseau local | Fonctionne, sur invitation, jusqu'à 8 joueurs ; testé pour l'instant avec des copies sur un seul ordinateur |
| Xbox LIVE | Non, et ce n'est pas prévu : rien ne sort de votre réseau |

## Pour commencer

### 1. Ce qu'il vous faut

- Votre image du disque de Minecraft: Xbox 360 Edition, faite par vous.
- Linux sur un processeur x86-64 avec AVX, et un pilote graphique avec Vulkan 1.2.
- Environ 8 Go d'espace libre.

### 2. Télécharger le launcher

Téléchargez **LegacyRecomp-x86_64.AppImage** depuis la [page de téléchargement sur GitHub](https://github.com/KauanDev1/legacy-launcher/releases/latest). C'est un fichier unique qui contient tout ce qu'il faut pour construire le jeu : aucun compilateur à installer. Il ne contient pas le jeu. Rendez-le ensuite exécutable et ouvrez-le :

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

S'il signale un problème de FUSE, ouvrez-le avec `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run`.

Pour la musique et la plupart des sons, installez FFmpeg avant d'installer le jeu :

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>Ou le compiler à partir du code</summary>

D'abord les outils :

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

Pour créer l'AppImage vous-même, voir [docs/packaging.md](docs/packaging.md).

</details>

### 3. Installer le jeu et jouer

Le launcher est en portugais pour l'instant : *Procurar* veut dire parcourir, *Instalar* installer et *Jogar* jouer.

**Déposez votre ISO sur la fenêtre**, ou cliquez sur **Procurar…** pour la choisir. Cliquez ensuite sur **Instalar**.

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**Attendez les sept étapes.** Comptez environ 6 minutes sur un processeur à 12 threads. Vous pouvez annuler : ce qui est terminé est conservé.

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**Cliquez sur Jogar.** La fois suivante, ouvrez simplement le launcher et jouez.

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>Vous préférez le terminal ?</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## Commandes

| Action | Touche |
|---|---|
| Marcher | `W` `A` `S` `D` (positions d'un clavier US) |
| Regarder | Souris (cliquez d'abord dans la fenêtre) |
| Sauter, s'accroupir, courir | `Espace`, `Maj gauche`, `Ctrl gauche` |
| Miner, placer ou utiliser | Clic gauche, clic droit |
| Inventaire, fabrication | `E`, `C` |
| Changer d'objet | Molette, ou `1` et `2` |
| Jeter l'objet | `Q` |
| Pause, et libérer la souris | `Échap` |
| Inviter des joueurs de votre réseau | `F2` |

Tout se change dans **Controles**, pour le clavier, la souris et la manette. Les indications du jeu montrent la touche que vous avez choisie.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="L'écran des commandes" width="700">
</p>

## Jouer ensemble

Jusqu'à 8 personnes peuvent partager un monde sur le même réseau local, chacune sur son ordinateur. Aucun compte n'est nécessaire, et rien ne passe par internet.

1. Chaque joueur choisit un pseudo différent, avec le premier bouton en haut du launcher.
2. L'un d'eux ouvre un monde créé avec **Jogo online** activé, appuie sur `F2` et choisit qui inviter. À la manette, c'est dans la liste des joueurs, avec Back.
3. La personne invitée accepte, puis confirme pour entrer tout de suite.

Ce que porte chaque visiteur est enregistré dans le monde sous son pseudo. Les affaires du créateur restent les siennes, quel que soit son pseudo.

Tout le monde doit avoir la même version du launcher. Si personne n'apparaît, autorisez l'UDP dans le pare-feu (le port 36360 et ceux à partir de 32768). La connexion n'est pas chiffrée : utilisez un réseau de confiance.

## Graphismes

**Gráficos** propose des réglages prêts à l'emploi : **Original** ressemble à la Xbox 360 (720p, 60 fps), et les autres vont jusqu'à la 4K, avec des bords plus doux et une image plus nette. Vous pouvez choisir 60 ou 120 fps, le plein écran, la luminosité, le contraste et les couleurs. Vous pouvez aussi retirer le brouillard qui cache le lointain.

Le jeu peut afficher en haut à gauche les FPS et l'utilisation de la mémoire, du processeur et de la carte graphique, et vous choisissez quoi. `F3` affiche ou masque ces informations ; `F11` active le plein écran.

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="L'écran des graphismes" width="700">
</p>

## À votre goût

**Personalização** change le bloc du logo : il y en a 18, de l'herbe à l'obsidienne. Les couleurs du launcher et l'icône suivent. Le même écran ajoute LegacyRecomp au menu des applications.

Les autres boutons du haut importent des **skins** (PNG, 64x32 ou 64x64) et des **mondes**, y compris ceux enregistrés sur une Xbox 360 (pas encore testé avec un fichier de vraie console), et gardent des copies de vos mondes.

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="L'écran qui change le logo" width="700">
</p>

## Comment ça marche

L'installation compte sept étapes, et chacune est conservée : en cas d'échec, l'essai suivant repart de là. Tout se passe sur votre ordinateur.

```mermaid
flowchart LR
    iso["Votre ISO"] --> extract["Extraire et vérifier"] --> patch["Appliquer la mise à jour du disque"] --> recomp["Traduire en C++"] --> clang["Compiler"] --> game["legacyrecomp-game"]
    runtime["Runtime de LegacyRecomp"] --> clang
```

## Questions

**Où trouver l'ISO ?**<br>
Sur votre propre disque. Nous ne la fournissons pas et n'aidons pas à la trouver.

**Puis-je envoyer le jeu terminé à un ami ?**<br>
Non. Il contient le jeu. Envoyez-lui cette page : il pourra créer le sien avec son propre disque.

**Mon ISO est-elle modifiée ?**<br>
Non. Elle est seulement lue.

**Où sont mes mondes ?**<br>
Dans `~/.local/share/legacyrecomp/user`. Le launcher ne supprime jamais ce dossier.

**Est-ce que ça marche sous Windows ?**<br>
Non, seulement sous Linux.

## Participer

Les rapports de défauts et le code sont les bienvenus, à condition de ne contenir aucun fichier du jeu. [AGENTS.md](AGENTS.md) donne les commandes et les règles, [docs/development.md](docs/development.md) l'environnement, et [docs/](docs/) les notes techniques, en portugais.

La plus grande partie du code, des tests et des documents a été écrite par Claude Code (Anthropic), sous la direction du responsable du projet. Ses commits l'indiquent.

## Licence

Le code de ce projet est libre, sous [licence MIT](LICENSE) : utilisez-le, modifiez-le et partagez-le en conservant la mention de droit d'auteur. Elle ne couvre que le contenu de ce dépôt, pas Minecraft. Les polices et bibliothèques ont leurs propres licences, listées dans [docs/adr/0002-license.md](docs/adr/0002-license.md).

LegacyRecomp n'est ni affilié à Mojang Studios, Microsoft ou 4J Studios, ni approuvé par eux. Minecraft est une marque de Mojang Synergies AB, et Xbox, de Microsoft.

## Remerciements

- [hedge-dev](https://github.com/hedge-dev), pour XenonRecomp, qui fait la traduction, et UnleashedRecomp, notre référence.
- [Xenia](https://github.com/xenia-project/xenia) et [free60](https://free60.org), pour avoir documenté le fonctionnement de la console.
- [SDL](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [FFmpeg](https://ffmpeg.org), [Catch2](https://github.com/catchorg/Catch2), [toml++](https://github.com/marzer/tomlplusplus), [Inter](https://rsms.me/inter/) et [JetBrains Mono](https://www.jetbrains.com/lp/mono/).
