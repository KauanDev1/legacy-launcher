[English](README.md) · **Português (Brasil)** · [Español](README.es.md) · [Français](README.fr.md) · [Italiano](README.it.md) · [Deutsch](README.de.md) · [简体中文](README.zh-CN.md)

<p align="center">
  <img src="docs/assets/banner.svg" alt="LegacyRecomp" width="820">
</p>

<p align="center">Um launcher que transforma <b>a sua própria cópia</b> do Minecraft: Xbox 360 Edition num programa nativo de Linux.</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-6cb544" alt="Licença: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Linux%20x86--64-8a5f3e" alt="Linux x86-64">
  <img src="https://img.shields.io/badge/C%2B%2B-20-74767b" alt="C++20">
  <img src="https://img.shields.io/badge/ISO-n%C3%A3o%20inclu%C3%ADda-d95d12" alt="ISO não incluída">
</p>

> [!IMPORTANT]
> **Não oferecemos ISOs nem nenhum arquivo do jogo. Aqui só existe o launcher.** Não há nada do Minecraft neste repositório, e o launcher não baixa nada dele. Você precisa do disco e de uma imagem feita por você mesmo a partir dele. Não dizemos onde encontrar, e pedidos de ISO são fechados.

<p align="center">
  <img src="docs/assets/gui-m1.png" alt="O launcher com o jogo pronto para jogar" width="820">
</p>

## O que é

O Minecraft: Xbox 360 Edition só roda no Xbox 360, que tem um processador de outro tipo, diferente do seu PC. O LegacyRecomp lê a imagem do seu disco, traduz o código do jogo para C++ e o compila no seu computador. O resultado é um programa comum de Linux.

Não é um emulador: a tradução acontece uma vez só, na instalação, e não o tempo todo enquanto você joga.

## O que já funciona

Dá para jogar, e ainda está em desenvolvimento. Espere defeitos e guarde uma cópia dos mundos de que você gosta.

| Parte | Situação |
|---|---|
| Menus, tutorial, criar e jogar mundos | Funciona |
| Salvar e carregar | Funciona |
| Música e sons | Funciona; precisa do FFmpeg |
| Teclado e mouse | Funciona no mundo, nos menus e nos inventários |
| Controles de Xbox, PlayStation e genéricos | Suportados; por enquanto testados só com aparelhos virtuais |
| Velocidade | De 40 a 60 quadros por segundo numa Intel Iris Xe, em 1280x720 |
| Jogar junto na rede local | Funciona, por convite, até 8 jogadores; por enquanto testado só com cópias num mesmo computador |
| Xbox LIVE | Não tem e não está nos planos: nada sai da sua rede |

## Como começar

### 1. O que você precisa

- A sua imagem do disco do Minecraft: Xbox 360 Edition, feita por você.
- Linux num processador x86-64 com AVX, e um driver de vídeo com Vulkan 1.2.
- Cerca de 8 GB livres no disco.

### 2. Baixe o launcher

Baixe o **LegacyRecomp-x86_64.AppImage** na [página de downloads do GitHub](https://github.com/KauanDev1/legacy-launcher/releases/latest). É um arquivo único, que já traz tudo para montar o jogo: não precisa instalar compilador nenhum. Ele não contém o jogo. Depois, dê permissão de execução e abra:

```sh
chmod +x LegacyRecomp-x86_64.AppImage
./LegacyRecomp-x86_64.AppImage
```

Se ele reclamar do FUSE, abra com `./LegacyRecomp-x86_64.AppImage --appimage-extract-and-run`.

Para ter a música e a maior parte dos sons, instale o FFmpeg antes de instalar o jogo:

```sh
sudo pacman -S --needed ffmpeg           # Arch, Manjaro
sudo apt install libavcodec-dev          # Debian, Ubuntu
sudo dnf install libavcodec-free-devel   # Fedora
```

<details>
<summary>Ou compile a partir do código</summary>

Primeiro as ferramentas:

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

Para gerar o AppImage você mesmo, veja [docs/packaging.md](docs/packaging.md).

</details>

### 3. Instale o jogo e jogue

**Arraste a sua ISO para a janela**, ou clique em **Procurar…** e escolha o arquivo. Depois clique em **Instalar**.

<p align="center">
  <img src="docs/assets/install-1.png" alt="1/3" width="620">
</p>

**Espere as sete etapas.** Leva uns 6 minutos num processador de 12 threads. Pode cancelar: o que já terminou fica guardado.

<p align="center">
  <img src="docs/assets/install-2.png" alt="2/3" width="620">
</p>

**Clique em Jogar.** Da próxima vez, é só abrir o launcher e jogar.

<p align="center">
  <img src="docs/assets/install-3.png" alt="3/3" width="620">
</p>

<details>
<summary>Prefere o terminal?</summary>

```sh
./LegacyRecomp-x86_64.AppImage doctor
./LegacyRecomp-x86_64.AppImage install --iso ~/minecraft.iso
./LegacyRecomp-x86_64.AppImage run
```

</details>

## Controles

| Ação | Tecla |
|---|---|
| Andar | `W` `A` `S` `D` |
| Olhar | Mouse (clique na janela antes) |
| Pular, agachar, correr | `Espaço`, `Shift esquerdo`, `Ctrl esquerdo` |
| Minerar, colocar ou usar | Clique esquerdo, clique direito |
| Inventário, criação | `E`, `C` |
| Trocar de item | Roda do mouse, ou `1` e `2` |
| Largar item | `Q` |
| Pausar e soltar o mouse | `Esc` |
| Convidar jogadores da sua rede | `F2` |

Todas podem ser trocadas em **Controles**, tanto no teclado e no mouse quanto no controle. As dicas na tela do jogo mostram a tecla que você escolheu.

<p align="center">
  <img src="docs/assets/gui-controls.png" alt="A tela de controles" width="700">
</p>

## Jogar junto

Até 8 pessoas podem dividir um mundo na mesma rede local, cada uma no seu computador. Ninguém precisa de conta, e nada passa pela internet.

1. Cada jogador escolhe um nick diferente, no primeiro botão do topo do launcher.
2. Um deles abre um mundo criado com **Jogo online** ligado, aperta `F2` e escolhe quem convidar. No controle, fica na lista de jogadores, com Back.
3. Quem foi convidado aceita, e confirma para entrar na hora.

O que cada visitante carrega fica salvo no mundo pelo nick. As coisas do criador continuam dele, seja qual for o nick.

Todos precisam da mesma versão do launcher. Se ninguém aparecer, libere UDP no firewall (a porta 36360 e as de 32768 para cima). A conexão não é criptografada: use numa rede de confiança.

## Gráficos

**Gráficos** tem ajustes prontos: o **Original** é como no Xbox 360 (720p, 60 fps), e os outros vão até 4K, com bordas mais suaves e imagem mais nítida. Dá para escolher 60 ou 120 fps, tela cheia, brilho, contraste e cores. Também dá para tirar a névoa que esconde o que está longe.

O jogo pode mostrar no canto superior esquerdo o FPS e o uso de memória, processador e placa de vídeo, e você escolhe o que aparece. `F3` mostra e esconde; `F11` troca a tela cheia.

<p align="center">
  <img src="docs/assets/gui-graphics.png" alt="A tela de gráficos" width="700">
</p>

## Deixe com a sua cara

**Personalização** troca o bloco do logo: são 18, da grama à obsidiana. As cores do launcher e o ícone acompanham. Na mesma tela dá para pôr o LegacyRecomp no menu de aplicativos.

Os outros botões do topo importam **skins** (PNG, 64x32 ou 64x64) e **mundos**, inclusive os salvos num Xbox 360 (ainda sem teste com um arquivo de console real), e guardam cópias dos seus mundos.

<p align="center">
  <img src="docs/assets/gui-customize.png" alt="A tela que troca o logo" width="700">
</p>

## Como funciona

A instalação tem sete etapas, e cada uma fica guardada: se algo falhar, a próxima tentativa continua dali. Tudo acontece no seu computador.

```mermaid
flowchart LR
    iso["Sua ISO"] --> extract["Extrair e conferir"] --> patch["Aplicar a atualização que vem no disco"] --> recomp["Traduzir para C++"] --> clang["Compilar"] --> game["legacyrecomp-game"]
    runtime["Runtime do LegacyRecomp"] --> clang
```

## Perguntas

**Onde consigo a ISO?**<br>
No seu próprio disco. Não fornecemos nem ajudamos a encontrar.

**Posso mandar o jogo pronto para um amigo?**<br>
Não. Ele contém o jogo. Mande esta página: a pessoa gera o dela com o próprio disco.

**A minha ISO é alterada?**<br>
Não. Ela só é lida.

**Onde ficam os meus mundos?**<br>
Em `~/.local/share/legacyrecomp/user`. O launcher nunca apaga essa pasta.

**Roda no Windows?**<br>
Não, só no Linux.

## Participar

Relatos de defeitos e código são bem-vindos, desde que não venha nenhum arquivo do jogo junto. O [AGENTS.md](AGENTS.md) tem os comandos e as regras, o [docs/development.md](docs/development.md) explica o ambiente, e [docs/](docs/) guarda as notas técnicas.

A maior parte do código, dos testes e dos documentos foi escrita pelo Claude Code (Anthropic), sob a direção do mantenedor. Os commits feitos por ele dizem isso.

## Licença

O código deste projeto é livre, sob a [Licença MIT](LICENSE): use, mude e compartilhe, mantendo o aviso de direitos autorais. Ela vale só para o que está neste repositório, não para o Minecraft. As fontes e bibliotecas têm licenças próprias, listadas em [docs/adr/0002-license.md](docs/adr/0002-license.md).

O LegacyRecomp não tem ligação com a Mojang Studios, a Microsoft ou a 4J Studios, nem aprovação delas. Minecraft é marca da Mojang Synergies AB, e Xbox, da Microsoft.

## Agradecimentos

- [hedge-dev](https://github.com/hedge-dev), pelo XenonRecomp, que faz a tradução, e pelo UnleashedRecomp, a nossa referência.
- [Xenia](https://github.com/xenia-project/xenia) e [free60](https://free60.org), por documentarem como o console funciona.
- [SDL](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [FFmpeg](https://ffmpeg.org), [Catch2](https://github.com/catchorg/Catch2), [toml++](https://github.com/marzer/tomlplusplus), [Inter](https://rsms.me/inter/) e [JetBrains Mono](https://www.jetbrains.com/lp/mono/).
