# Launcher gráfico (`legacyrecomp-gui`)

Interface gráfica (SDL2 + Dear ImGui) para a mesma instalação feita pela CLI `legacyrecomp`: escolha a
ISO do jogo, clique em **Instalar** e, quando todas as etapas estiverem concluídas, em **Jogar**.

![Launcher com a instalação concluída](assets/gui-m1.png)

## Escolher a ISO

- Arraste o arquivo `.iso` para a janela (ignorado enquanto uma instalação está em andamento);
- ou clique em **Procurar…** (ou na área tracejada), que abre o diálogo do `zenity` ou do `kdialog`
  (o botão só aparece se um dos dois estiver instalado);
- ou clique em **Digitar caminho** e digite o caminho completo (Enter confirma, Esc desfaz).

## Personalizar o logo

O logo é um bloco com boca de fogo e o nome cortado nos mesmos materiais; o padrão é a grama. **Personalização**, na engrenagem do topo,
troca o bloco (18). A escolha vale na hora para o launcher, com as cores
dele (fundo e destaque saem do bloco, `brand::palette`), o ícone da janela, o ícone do jogo (da
próxima vez que ele abrir pelo launcher) e o atalho, e fica em `~/.config/legacyrecomp/launcher.toml`.

**Criar atalho no menu** grava `~/.local/share/applications/legacyrecomp.desktop` e o ícone em
`~/.local/share/icons/hicolor/256x256/apps/`. No Wayland é por esse atalho que a janela ganha o ícone. O atalho aponta para o
executável em uso (ou para o AppImage); se ele mudar de lugar, clique de novo.

Os desenhos são gerados por código (`src/launcher/gui/brand.cpp`), sem arquivo de imagem e sem nada do jogo.
`legacyrecomp-gui --export-brand <pasta>` gera `packaging/appimage/legacyrecomp.png` e `docs/assets/banner.svg`.

## Skins

O botão da **camiseta**, ao lado da engrenagem, abre as skins do jogador. A janela fecha em **Concluir**, com Esc ou com um
clique fora dela.

- **Importar skin** abre o diálogo do `zenity` ou do `kdialog` e aceita um PNG de **64x32** ou **64x64** pixels (até 1 MB).
  Um arquivo de outro tamanho, ou que não é PNG, é recusado com o motivo escrito ao lado do botão. Sem `zenity` nem
  `kdialog` o botão fica apagado.
- Cada skin aparece com a vista de frente, o nome (o do arquivo, até 32 caracteres) e **Remover**. **Apagar todas** pede
  confirmação antes; Esc ou **Cancelar** desiste.
- No jogo elas ficam em **Ajuda e Opções → Alterar Skin**, na aba **Minhas Skins**. Com o mouse: clique na aba do lado até chegar
  nela, clique na skin e de novo quando ela estiver no meio. Com as teclas: desça até as abas, mude, suba e confirme. O jogo
  lembra a escolha.
- A lista é lida quando o jogo abre: importar ou remover vale **na próxima vez que ele abrir**.

As skins ficam em `<pasta de dados>/user/skins/`, junto dos mundos: reinstalar ou atualizar não as apaga. Numa skin 64x64, o
jogo (que é do formato antigo, 64x32) recebe a metade de cima, com a segunda camada do corpo, do braço e da perna direitos
pintada por cima; os membros esquerdos são o espelho dos direitos, e os braços finos ("slim", 3 pixels) são alargados para 4.
Apagar a skin que estava em uso faz o jogo voltar à skin padrão.

## Mundos, pasta e nick

O botão do **globo** abre os mundos do jogador, do último jogado para o mais antigo (`app_worlds.cpp`, `pipeline/worlds.h`).

- **Importar mundo** cria sempre um mundo novo, sem trocar nenhum. Aceita um mundo salvo de um Xbox 360 (o pacote `CON` do
  Minecraft: Xbox 360 Edition, com qualquer nome), uma cópia feita aqui (`.lrworld`) ou um `savegame.dat` solto. Zip, rar e 7z têm
  de ser extraídos antes. Com o jogo aberto pelo launcher o botão fica apagado. O jogo é o da atualização 1: mundos salvos por
  versões mais novas podem não abrir.
- **Salvar cópia** grava o mundo, o nome e a imagem num arquivo `.lrworld`, para guardar ou levar a outro computador.
- **Abrir pasta** mostra onde eles ficam: `<pasta de dados>/user/content/00000001/`, uma pasta para cada.

O launcher não oferece mundos para baixar nem traz conteúdo do jogo.

O botão da **pasta** abre a pasta de dados inteira (mundos, skins, registros) no gerenciador de arquivos, pelo `xdg-open`.

O botão do **bonequinho**, no topo, mostra o **Nick** e abre a janela para mudar. É o nome do jogador no jogo: até 15 caracteres, letras sem acento, números, espaço, `_` e
`-` (`common/player.h`). Fica em `<pasta de dados>/user/nick.txt` e vale quando o jogo abre; vazio, volta a ser "Player". Mudar
o nick não mexe nos mundos que você cria nem no seu inventário neles. No mundo de outra pessoa é o contrário: o que você tinha lá
fica guardado pelo nick.

## Jogar em rede local

Não há nada a ligar no launcher. Com o jogo aberto em dois ou mais computadores da mesma rede:

1. quem está num mundo criado com **Jogo online** marcado aperta `F2` (ou abre a lista de jogadores do jogo, com Back no controle,
   e escolhe **Convidar Amigos**) e escolhe quem convidar;
2. quem foi convidado aceita, e aceita de novo para entrar na hora.

Cabem 8 por mundo, cada um com um nick diferente (maiúsculas não contam). Todos precisam da mesma versão deste programa. Se os
outros não aparecem, o firewall pode estar barrando: o jogo usa a porta UDP 36360 para achar os outros e mais uma porta UDP
qualquer para jogar. Nada é criptografado: use numa rede de confiança.

## Controles

A engrenagem abre as **Configurações**: uma tela só, com as abas **Gráficos**, **Controles** e **Personalização** no topo. Ela volta
na aba em que ficou; Esc, **Concluir** ou um clique fora fecha.

**Controles**, na engrenagem do topo, troca o que cada tecla, botão do mouse e botão do controle faz. Cada mudança é gravada na hora em
`~/.config/legacyrecomp/controls.toml` (ou no arquivo de `LEGACYRECOMP_CONTROLS`), que o jogo lê ao abrir.

- **Teclado e mouse:** duas teclas por ação. Clique numa e aperte a nova (tecla, botão do mouse ou roda); Esc cancela; clique
  direito esvazia. Uma tecla já usada sai da ação antiga. Há sensibilidade do mouse e inversão vertical.
- **Controle:** Xbox, PlayStation e os demais que o SDL conhece funcionam ao conectar, com os símbolos de cada um. Trocar um
  botão já usado inverte os dois. Dá para trocar os analógicos entre si.
- **Controle desconhecido:** o launcher pede cada botão uma vez, monta o mapeamento do SDL e o guarda pelo GUID do aparelho.
- **Correr** (Ctrl esquerdo) faz correr enquanto está apertada com a de andar para a frente; no controle continua sendo empurrar
  o analógico duas vezes. **Agachar** (Shift esquerdo) vale enquanto está apertada; uma caixa em **Teclado e mouse** volta ao modo do
  console, um toque para agachar e outro para levantar.
- **Zerar** (a seta em volta, no fim de cada linha) deixa a ação sem tecla ou sem botão nenhum.
- **Restaurar padrão** vale só para a página aberta.

Esc, Enter, Backspace e as setas funcionam nos menus do jogo mesmo sem estar em ação nenhuma, para ninguém ficar preso. As
dicas na tela do jogo mostram a tecla ou o botão escolhido (`src/runtime/key_glyphs.h`).

## Gráficos

**Gráficos**, na engrenagem do topo, muda a imagem do jogo e o que ele mostra na tela. Cada mudança é gravada na hora em
`~/.config/legacyrecomp/graphics.toml` (ou no arquivo de `LEGACYRECOMP_GRAPHICS`), que o jogo lê ao abrir.

| Pré-definição | Resolução | FPS | VSync | Efeitos |
|---|---|---|---|---|
| **Original** (padrão) | 720p | 60 | sim | nenhum: como no Xbox 360 |
| **Desempenho** | 720p | 120 | não | nenhum |
| **Equilibrado** | 720p | 60 | sim | serrilhado suavizado, nitidez 30% |
| **Bonito** | 1440p | 60 | sim | nitidez 20%, cores 110% |
| **Máximo** | 4K | 60 | sim | os do Bonito e serrilhado suavizado |

Mudar qualquer valor à mão vira **Personalizado**. Tela cheia, a névoa e o mostrador não fazem parte das pré-definições.
**Tirar a névoa** mostra o que está longe até onde o mundo é desenhado; a de dentro d'água continua. 1080p, 1440p e 4K são
a resolução interna (`--resolution-scale` 1.5, 2 e 3) e pesam em placas integradas.

**120 fps** é um teto: o jogo desenha a cada vblank, e o vblank passa a vir 120 vezes por segundo. Com VSync, a janela usa o
modo que mostra sempre o quadro inteiro mais novo (MAILBOX), para um monitor de 60 Hz não segurar o jogo.
A velocidade do jogo não muda: a lógica dele continua em 20 passos por segundo.

**Mostrador**, no canto superior esquerdo: FPS, tempo de quadro, processador, RAM, placa de vídeo, VRAM, resolução e os nomes
do processador e da placa, cada um ligado ou desligado. Fica pequeno: o que combina divide a linha (`CPU 23% RAM 361MB`) e
os nomes saem curtos (`i5-1235U`). Os números são do jogo, não do computador inteiro, medidos duas vezes
por segundo. O uso da placa vem do driver (`/proc/self/fdinfo`): os que não informam (NVIDIA proprietário) ficam sem essa linha.

No jogo, **F3** mostra e esconde o mostrador e **F11** troca a tela cheia, a não ser que essas teclas estejam em uso nos Controles.

## Registro do jogo

O que o jogo imprime fica em `<pasta de dados>/work/logs/game.log`, e o da vez anterior em `game-previous.log`. Se o jogo parar com
erro, o fim dele aparece em **Registro**. A última linha diz como ele terminou: com que código, ou por qual sinal foi encerrado.
Junto do botão Jogar fica só uma frase curta.

Fechar o launcher não fecha o jogo: a janela some na hora, e o processo fica por trás até o jogo terminar, para guardar o registro.

## Opções de linha de comando

| Opção | Efeito |
|---|---|
| `--root <pasta>` | Pasta de dados. Padrão: `$LEGACYRECOMP_ROOT`, senão `$XDG_DATA_HOME/legacyrecomp` (ou `~/.local/share/legacyrecomp`). |
| `--iso <arquivo>` | Preenche a ISO. |
| `--install` | Começa a instalação ao abrir. |
| `--customize` | Abre na personalização do logo. |
| `--controls` | Abre nos controles. |
| `--graphics` | Abre nos gráficos. |
| `--skins` | Abre nas skins. |
| `--worlds` | Abre nos mundos. |
| `--nick` | Abre no nick. |
| `--events <arquivo>` | Diagnóstico: reproduz eventos, um por linha (`click x y`, `rclick x y`, `wheel n`, `key <scancode>`, `wait ms`, `shot arquivo.bmp`), antes da captura. Com `SDL_VIDEODRIVER=offscreen` testa a interface sem abrir janela. |
| `--export-brand <pasta>` | Gera o ícone e o banner do projeto na pasta e sai. |
| `--screenshot <arquivo.bmp>` | Salva a janela num BMP e fecha (depois da instalação, se `--install` foi dado). Útil para documentação e testes sem mouse. |

Exemplo: `legacyrecomp-gui --iso ~/Jogos/minecraft.iso --install`.

## Variáveis de ambiente

- `LEGACYRECOMP_ROOT`: pasta de dados (como `--root`, que tem precedência).
- `LEGACYRECOMP_UI_SCALE`: escala da interface (0.5 a 4, ex. `1.25`). Sem ela: no Wayland e em telas
  HiDPI o próprio sistema escala a janela, e a escala fica 1; no X11 vale `GDK_SCALE` ou, na falta dele,
  `QT_SCALE_FACTOR` (1 a 4), senão 1. O DPI informado pelo X11 não é usado: é o DPI físico do monitor,
  não a escala da área de trabalho.

A janela abre com 1100×720 vezes a escala, limitada a 90% da área útil da tela.
- `LEGACYRECOMP_RESOURCES`: pasta `share/legacyrecomp` alternativa (ferramentas, template, fontes).

## Fontes

Inter (interface) e JetBrains Mono (registro), licença SIL OFL 1.1, em `assets/fonts/` (origem e SHA-256
em `assets/fonts/fonts.lock`), instaladas em `share/legacyrecomp/fonts/`. Sem elas, a GUI usa a fonte
padrão do ImGui e avisa no terminal.

## Encerrar

Fechar a janela, encerrar a sessão (SIGHUP) ou mandar SIGTERM fecham a GUI do mesmo jeito: uma instalação
em andamento é cancelada e as ferramentas que ela rodava são encerradas antes de o processo sair. As
etapas já concluídas ficam em cache.
