# Pontos do jogo que o runtime conhece

Endereços da imagem com a TU1 (a etapa `verify` confere o hash dela), usados por `src/runtime/title_hooks.cpp`. Achados
observando o jogo rodando (comparação de memória entre telas e pontos de observação do gdb), sem ler o código dele.

| Endereço | O que é | Como foi achado |
|---|---|---|
| `0x82C659A8` | u32: 1 com um menu do jogador 0 aberto | única palavra 0/1 que separou mundo de inventário, criação e pausa em 9 telas |
| `0x82380380` | rotina de quadro dos menus com ponteiro; `r3` = o objeto do menu | pilha de quem grava a posição do ponteiro |
| `+0x64`, `+0x68`, `+0x6C`, `+0x70` | nesse objeto: x mínimo, x máximo, y mínimo e y máximo do ponteiro (float) | iguais aos limites vistos na tela |
| `0x8257C788` | move um elemento da interface: `r3` = handle, `r4` = 3 floats | escreve a posição mestre |
| `0x82381E1C` | endereço de retorno da chamada acima quando o elemento é o ponteiro | `lr` na chamada |
| `0x82661170` | gira uma entidade: `r3` = entidade, `f1`/`f2` = guinada e inclinação (o jogo soma 0,15° por unidade) | pilha de quem grava o ângulo |
| `0x82258A58` | endereço de retorno da chamada acima quando é a do jogador controlado (uma por tick, 20 por segundo) | `lr` na chamada |
| `+0x88`, `+0x8C`, `+0x90`, `+0x94` | na entidade: guinada, inclinação, e as duas do tick anterior (float, graus) | os valores que mudaram ao virar |
| `0x8224BE58` | desenha um quadro do mundo | na pilha de todos os leitores do ângulo |

O jogo só vira a câmera a cada tick e desenha entre o anterior e o atual: pelo analógico o mouse atrasava uns 100 ms. Agora
o movimento é somado aos dois ângulos logo antes de cada quadro.

`sub_X` é um apelido fraco de `__imp__sub_X` no código do XenonRecomp: definir `sub_X` põe o nosso código na frente.

## Imagens dos botões

A tabela está em `src/runtime/key_glyphs.cpp` (XXH3-64 dos texels já convertidos em RGBA8). Para achar outra: numerar as
texturas pequenas em `TextureCache::Impl::load_into`, registrar o hash de cada número e olhar qual número aparece no lugar
do botão. As dicas do rodapé e as de dentro dos textos são imagens diferentes. Faltam, por nunca terem aparecido: X e Y
apertados ou desativados, direcional, Start e Back.
