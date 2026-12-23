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

## Qué hay aquí y qué no

| Hay | No hay, ni habrá |
|---|---|
| El launcher, que instala y abre el juego | ISOs, ni enlaces a ellas |
| El traductor y la parte que hace de sistema de la consola | Código, texturas, música o sonidos de Minecraft |
| El logo y el arte del launcher, hechos para este proyecto | Una copia del juego ya compilada |

El programa creado en tu ordenador sale de tu disco, así que contiene el juego. Es solo tuyo: no lo compartas.

## Qué funciona hoy

Se puede jugar, y sigue en desarrollo. Espera fallos y guarda una copia de los mundos que te importen.

| Parte | Estado |
|---|---|
| Menús, tutorial, crear y jugar mundos | Funciona |
| Guardar y cargar | Funciona |
| Música y sonidos | Funciona; necesita FFmpeg |
| Teclado y ratón | Funciona; en el inventario del modo Creativo el ratón aún no mueve el puntero |
| Mandos de Xbox, PlayStation y genéricos | Compatibles; de momento probados solo con mandos virtuales |
| Velocidad | De 40 a 60 fotogramas por segundo en una Intel Iris Xe, a 1280x720 |
| Xbox LIVE y juego en línea | No, ni está previsto: siempre se juega sin conexión |

## Primeros pasos

### 1. Qué necesitas

- Tu imagen del disco de Minecraft: Xbox 360 Edition, hecha por ti.
- Linux en un procesador x86-64 con AVX, y un controlador gráfico con Vulkan 1.2.
- Unos 8 GB libres en el disco.

### 2. Compila el launcher

Aún no hay descarga, así que se compila desde el código. Primero las herramientas (FFmpeg es solo para el sonido):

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

### 3. Instala el juego y juega

En el launcher, arrastra tu ISO a la ventana o pulsa **Procurar…**, y después **Instalar**. Tarda unos 6 minutos en un procesador de 12 hilos. Al terminar, pulsa **Jogar**. El launcher está en portugués por ahora.

Si prefieres la terminal:

```sh
build/release/bin/legacyrecomp doctor
build/release/bin/legacyrecomp install --iso ~/minecraft.iso
build/release/bin/legacyrecomp run
```

Para crear un único archivo que funciona sin instalar ninguna herramienta (AppImage), mira [docs/packaging.md](docs/packaging.md).

## Controles

| Acción | Tecla |
|---|---|
| Caminar | `W` `A` `S` `D` |
| Mirar | Ratón (antes haz clic en la ventana) |
| Saltar, agacharse | `Espacio`, `Mayús izquierda` |
| Picar, colocar o usar | Clic izquierdo, clic derecho |
| Inventario, fabricación | `E`, `C` |
| Cambiar de objeto | Rueda del ratón, o `1` y `2` |
| Soltar objeto | `Q` |
| Pausar y liberar el ratón | `Esc` |

Todas se pueden cambiar en **Controles**, tanto en el teclado y el ratón como en el mando. Las indicaciones del juego muestran la tecla que elegiste.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="La pantalla de controles" width="700">
</p>

## Ponlo a tu gusto

**Personalizar** cambia el bloque del logo: hay 18, de la hierba a la obsidiana. Los colores del launcher y el icono lo siguen. En la misma pantalla puedes añadir LegacyRecomp al menú de aplicaciones.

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
