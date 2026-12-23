# Controle pelo teclado

- Data: 2026-12-23. Pedido do dono: jogar sem controle, com o teclado fazendo o papel de um. Primeira fatia da entrada do
  M4. Escrito sem rodada de perguntas (preferência do dono); as decisões abaixo são do agente.

## Objetivo

Com o jogo numa janela, as teclas viram um controle do Xbox 360 no índice 0. Fora do escopo: mouse, controle físico pelo
SDL, vibração, teclado virtual do sistema (`XamShowKeyboardUI`), remapear teclas pela GUI.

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

## Risco

Com um controle o jogo passa do "press start" e entra em código que nunca rodou: importações faltando (saída 3),
saves, perfil. Cada parada é tratada conforme aparece.
