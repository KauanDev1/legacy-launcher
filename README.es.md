[English](README.md) · [Português (Brasil)](README.pt-BR.md) · **Español** · [Français](README.fr.md) · [Italiano](README.it.md) · [Deutsch](README.de.md) · [简体中文](README.zh-CN.md)

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">Un launcher que convierte <b>tu propia copia</b> de Minecraft: Xbox 360 Edition en un programa nativo de Linux.</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="Licencia: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-no%20incluida-d95d12" alt="ISO no incluida">
</p>

> [!IMPORTANT]
> **No ofrecemos ISOs ni ningún archivo del juego. Aquí solo está el launcher.** No hay nada de Minecraft en este repositorio, y el launcher no descarga nada de él. Necesitas el disco y una imagen hecha por ti a partir de él. No decimos dónde encontrarla, y las peticiones de ISO se cierran.

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="El launcher con el juego listo para jugar" width="820">
</p>

## Qué es

Minecraft: Xbox 360 Edition solo funciona en una Xbox 360, cuyo procesador es de otro tipo que el de tu PC. LegacyRecomp lee la imagen de tu disco, traduce el código del juego a C++ y lo compila en tu ordenador. El resultado es un programa normal de Linux.

No es un emulador: la traducción se hace una sola vez, al instalar, y no todo el tiempo mientras juegas.

## Qué funciona hoy

Se puede jugar, y sigue en desarrollo. Espera fallos y guarda una copia de los mundos que te importen.

| Parte | Estado |
|---|---|
| Menús, tutorial, crear y jugar mundos | Funciona |
| Guardar y cargar | Funciona |
| Música y sonidos | Funciona; necesita FFmpeg |
| Teclado y ratón | Funciona en el mundo, los menús y los inventarios |
| Mandos de Xbox, PlayStation y genéricos | Compatibles; de momento probados solo con mandos virtuales |
| Velocidad | De 40 a 60 fotogramas por segundo en una Intel Iris Xe, a 1280x720 |
| Jugar juntos en la red local | Funciona, por invitación, hasta 8 jugadores; de momento probado solo con copias en un mismo ordenador |
| Xbox LIVE | No, ni está previsto: nada sale de tu red |

## Primeros pasos

### 1. Qué necesitas

- Tu imagen del disco de Minecraft: Xbox 360 Edition, hecha por ti.
- Linux en un procesador x86-64 con AVX, y un controlador gráfico con Vulkan 1.2.
- Unos 8 GB libres en el disco.

### 2. Descarga el launcher

Descarga **LegacyRecomp-x86_64.AppImage** de la [página de descargas de GitHub](https://github.com/KauanDev1/legacy-launcher/releases/latest). Es un único archivo con todo lo necesario para montar el juego: no hay que instalar ningún compilador. No contiene el juego. Después, dale permiso de ejecución y ábrelo:

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

Si se queja de FUSE, ábrelo con `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run`.

Para tener la música y la mayoría de los sonidos, instala FFmpeg antes de instalar el juego:

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>O compílalo desde el código</summary>

Primero las herramientas:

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

Para crear el AppImage por tu cuenta, mira [docs/packaging.md](docs/packaging.md).

</details>

### 3. Instala el juego y juega

El launcher está en portugués por ahora: *Procurar* es buscar y *Jogar*, jugar.

**Arrastra tu ISO a la ventana**, o pulsa **Procurar…** y elígela. Después pulsa **Instalar**.

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**Espera los siete pasos.** Tarda unos 6 minutos en un procesador de 12 hilos. Puedes cancelar: lo terminado se conserva.

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**Pulsa Jogar.** La próxima vez, solo abre el launcher y juega.

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>¿Prefieres la terminal?</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## Controles

| Acción | Tecla |
|---|---|
| Caminar | `W` `A` `S` `D` |
| Mirar | Ratón (antes haz clic en la ventana) |
| Saltar, agacharse, correr | `Espacio`, `Mayús izquierda`, `Ctrl izquierdo` |
| Picar, colocar o usar | Clic izquierdo, clic derecho |
| Inventario, fabricación | `E`, `C` |
| Cambiar de objeto | Rueda del ratón, o `1` y `2` |
| Soltar objeto | `Q` |
| Pausar y liberar el ratón | `Esc` |
| Invitar a jugadores de tu red | `F2` |

Todas se pueden cambiar en **Controles**, tanto en el teclado y el ratón como en el mando. Las indicaciones del juego muestran la tecla que elegiste.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="La pantalla de controles" width="700">
</p>

## Jugar juntos

Hasta 8 personas pueden compartir un mundo en la misma red local, cada una en su ordenador. No hace falta cuenta y nada pasa por internet.

1. Cada jugador elige un nick distinto, con el primer botón de la parte superior del launcher.
2. Uno abre un mundo creado con **Jogo online** activado, pulsa `F2` y elige a quién invitar. Con el mando está en la lista de jugadores, con Back.
3. Quien recibe la invitación la acepta y confirma para entrar en ese momento.

Lo que lleva cada visitante se guarda en el mundo con su nick. Las cosas del creador siguen siendo suyas, sea cual sea su nick.

Todos necesitan la misma versión del launcher. Si no aparece nadie, permite UDP en el cortafuegos (el puerto 36360 y del 32768 en adelante). La conexión no está cifrada: usa una red de confianza.

## Gráficos

**Gráficos** tiene ajustes preparados: **Original** se ve como en la Xbox 360 (720p, 60 fps), y los demás llegan hasta 4K, con bordes más suaves e imagen más nítida. Puedes elegir 60 o 120 fps, pantalla completa, brillo, contraste y colores. También puedes quitar la niebla que oculta lo lejano.

El juego puede mostrar en la esquina superior izquierda los FPS y el uso de memoria, procesador y tarjeta gráfica, y tú eliges qué aparece. `F3` lo muestra y lo oculta; `F11` cambia la pantalla completa.

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="La pantalla de gráficos" width="700">
</p>

## Ponlo a tu gusto

**Personalização** cambia el bloque del logo: hay 18, de la hierba a la obsidiana. Los colores del launcher y el icono lo siguen. En la misma pantalla puedes añadir LegacyRecomp al menú de aplicaciones.

Los demás botones de arriba importan **skins** (PNG, 64x32 o 64x64) y **mundos**, incluidos los guardados en una Xbox 360 (aún sin probar con un archivo de una consola real), y guardan copias de tus mundos.

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="La pantalla que cambia el logo" width="700">
</p>

## Cómo funciona

La instalación tiene siete pasos y cada uno se guarda: si algo falla, el siguiente intento sigue desde ahí. Todo ocurre en tu ordenador.

```mermaid
flowchart LR
    iso["Tu ISO"] --> extract["Extraer y comprobar"] --> patch["Aplicar la actualización del disco"] --> recomp["Traducir a C++"] --> clang["Compilar"] --> game["legacyrecomp-game"]
    runtime["Runtime de LegacyRecomp"] --> clang
```

## Preguntas

**¿Dónde consigo la ISO?**<br>
De tu propio disco. No la damos ni ayudamos a encontrarla.

**¿Puedo enviar el juego terminado a un amigo?**<br>
No. Contiene el juego. Envíale esta página: puede crear el suyo con su propio disco.

**¿Cambia mi ISO?**<br>
No. Solo se lee.

**¿Dónde están mis mundos?**<br>
En `~/.local/share/legacyrecomp/user`. El launcher nunca borra esa carpeta.

**¿Funciona en Windows?**<br>
No, solo en Linux.

## Participar

Los informes de fallos y el código son bienvenidos, siempre que no traigan ningún archivo del juego. [AGENTS.md](AGENTS.md) tiene los comandos y las reglas, [docs/development.md](docs/development.md) el entorno, y [docs/](docs/) las notas técnicas, en portugués.

La mayor parte del código, las pruebas y los documentos la escribió Claude Code (Anthropic) bajo la dirección del responsable del proyecto. Sus commits lo indican.

## Licencia

El código de este proyecto es libre, bajo la [Licencia MIT](LICENSE): úsalo, cámbialo y compártelo, conservando el aviso de derechos de autor. Cubre solo lo que hay en este repositorio, no Minecraft. Las fuentes y bibliotecas tienen sus propias licencias, listadas en [docs/adr/0002-license.md](docs/adr/0002-license.md).

LegacyRecomp no está afiliado a Mojang Studios, Microsoft ni 4J Studios, ni cuenta con su aprobación. Minecraft es una marca de Mojang Synergies AB, y Xbox, de Microsoft.

## Agradecimientos

- [hedge-dev](https://github.com/hedge-dev), por XenonRecomp, que hace la traducción, y UnleashedRecomp, nuestra referencia.
- [Xenia](https://github.com/xenia-project/xenia) y [free60](https://free60.org), por documentar cómo funciona la consola.
- [SDL](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [FFmpeg](https://ffmpeg.org), [Catch2](https://github.com/catchorg/Catch2), [toml++](https://github.com/marzer/tomlplusplus), [Inter](https://rsms.me/inter/) y [JetBrains Mono](https://www.jetbrains.com/lp/mono/).
