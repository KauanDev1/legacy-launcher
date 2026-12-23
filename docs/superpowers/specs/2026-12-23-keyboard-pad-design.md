# Controle pelo teclado

- Data: 2026-12-23. Pedido do dono: jogar sem controle, com o teclado fazendo o papel de um. Primeira fatia da entrada do
  M4. Escrito sem rodada de perguntas (preferência do dono); as decisões abaixo são do agente.

## Objetivo

Com o jogo numa janela, as teclas viram um controle do Xbox 360 no índice 0. O remapeamento pela GUI entrou na quarta fatia. O
mouse, o controle físico, a vibração e a caixa de texto entraram na segunda fatia, no mesmo dia (abaixo).

## Abordagens

1. **Controle virtual no kernel** (escolhida): o laço SDL alimenta um estado de controle, e as quatro importações
   `XamInput*` respondem a partir dele. O jogo não sabe a diferença, e um controle físico entra depois pelo mesmo lugar.
2. Criar um dispositivo `uinput` no Linux: exige permissão de root e não funciona em todo sistema.
3. Injetar ações direto no código do jogo: depende de endereços da TU1.

## Desenho

- `src/runtime/kernel/input.{h,cpp}`: `Input` (de `Kernel::input()`), seguro entre threads. Guarda se há controle, os
  elementos apertados, o número do pacote e a fila de eventos do `XamInputGetKeystrokeEx`. Sem SDL: `pad_element_for_key`
  recebe o scancode USB HID, que é o valor de `SDL_Scancode`.
- `exports/input.cpp`: `XamInputGetState`, `GetCapabilities`, `SetState`, `GetKeystrokeEx`, com a semântica do Xenia (só
  referência).
- `main.cpp`: liga o controle quando há janela e repassa teclas; perder o foco solta tudo.
- `--press <swap>:<botão>` (diagnóstico, repetível): aperta um botão por 10 swaps, também sem janela. É como um teste
  passa do "press start".

| Tecla | Controle | Tecla | Controle |
|---|---|---|---|
| W A S D | analógico esquerdo | Espaço, Enter | A |
| I J K L | analógico direito (câmera) | Q, Backspace | B |
| setas | direcional | C | X |
| U / O | LT / RT | E | Y |
| 1 / 2 | LB / RB | Esc | Start |
| V / Shift esquerdo | clique do analógico esquerdo / direito | Tab | Back |

Sem janela e sem `--press` não há controle, como antes, e os testes da tela de título não mudam.

## Segunda fatia: mouse, controle físico e texto

- **Mouse:** clicar na janela prende o ponteiro; Esc o solta (e também aperta Start, que pausa), e perder o foco ou abrir
  uma caixa de mensagem também. Movimento vira analógico direito: `mouse_stick` leva a velocidade dos últimos 50 ms ao
  analógico, começando na borda da zona morta (8689), com resposta em raiz quadrada e o máximo a 1500 px/s.
  Botão esquerdo = RT (minerar), direito = LT (usar), do meio = RS; roda = LB/RB (trocar de item).
- **Controle físico:** o primeiro que o SDL reconhece, somado ao teclado e ao mouse; conectar e desconectar com o jogo
  aberto vale. `XamInputSetState` aciona os motores dele.
- **Texto:** `XamShowKeyboardUI` abre uma caixa do zenity ou do kdialog por `posix_spawn`, na thread do jogo que pediu.
  Sem nenhum dos dois fica o texto padrão, com um aviso no stderr.
- `--remote` ganha `mouse <dx> <dy>`, que `tools/play.sh mouse` usa.

## Terceira fatia: menus e dicas na tela

Pedido do dono depois de jogar: o mouse não funcionava no inventário, e as dicas do rodapé mostravam botões do Xbox.
Tudo acontece no runtime; a ISO não muda.

- **Saber que há um menu:** `Input::set_menu_probe`; em `src/runtime/title_hooks.cpp`, uma palavra do jogo que vale 1 com um
  menu aberto. `PadScreen` separa mundo, lista (menus de botões) e ponteiro (inventários).
- **Ponteiro 1:1:** o jogo move o ponteiro com o analógico, devagar (até 14 px por quadro) e puxando para o meio do espaço.
  `title_hooks.cpp` fica na frente da função que grava a posição e soma o movimento do mouse (`MenuPointer`), dentro dos
  limites do próprio menu. O analógico, se usado, toma o ponteiro de volta.
- **Teclas nos menus:** E e Esc fecham (B), clique = A, direito = X (metade) ou B numa lista, Shift+clique ou meio = Y
  (mover rápido), roda = anda na lista ou troca de aba; R = Y em toda parte. Uma tecla guarda o significado de quando
  desceu.
- **Dicas:** `src/runtime/key_glyphs.{h,cpp}` reconhece as imagens dos botões pelo hash do conteúdo, na carga da textura
  (`TextureOverride`), e desenha a tecla por cima. Os desenhos são nossos; no repositório ficam só os hashes. Mudou a tela,
  as imagens recarregam. Com um controle em uso voltam os botões originais.

## Quarta fatia: remapear

- `src/common/controls.{h,cpp}`, comum ao launcher e ao jogo: ações com nome ("Inventário"), duas teclas e um botão por ação,
  opções e mapeamentos do SDL por GUID; o arquivo é TOML, lido com tolerância (o que não se entende mantém o padrão).
- As teclas valem no mundo; nos menus o mouse, Esc, Enter, Backspace e as setas têm sentido fixo, e a tecla que abriu o
  inventário ou pausou fecha.
- O controle físico passa por `map_gamepad`: um gatilho num gatilho continua analógico, num botão vale a partir de 40%.
- As dicas viram "o que apertar": qualquer tecla (com a letra do layout do teclado), o botão trocado, ou os símbolos do
  PlayStation e as posições de um controle genérico.

Como os endereços e os hashes foram achados: `docs/reverse-engineering/title-hooks.md`.

## Risco

Com um controle o jogo passa do "press start" e entra em código que nunca rodou: importações faltando (saída 3),
saves, perfil. Cada parada é tratada conforme aparece.
