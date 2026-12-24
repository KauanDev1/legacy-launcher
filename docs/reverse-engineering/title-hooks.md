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
| `0x82BBBA38` | u32: o controle em foco antes de um jogador entrar; `+4` é o do jogador 0 | única palavra que seguiu "baixo, baixo, cima, cima" no menu principal |
| `0x82581268` | dá o foco: `r3` = controle, `r4` = jogador (0, ou 0xFF antes de entrar) | pilha de quem grava a palavra acima |
| `0x82372008` | a vez da interface, uma vez por quadro; entrega os botões ao controle em foco | na mesma pilha, contada por segundo |
| `0x82BBBB88` | tabela dos objetos da interface: blocos de 512 × 12 bytes, o objeto na 2ª palavra | busca de quem aponta para o objeto |
| `0x8258E238` | envia uma mensagem: `r3` = controle, `r4` = {0x14, número, 0, tamanho dos dados, dados}; a `0x7D8` com um u32 escolhe a linha de uma lista | mensagens que a lista recebe ao apertar "baixo" |
| `0x823981D0` | mostra uma aba do inventário criativo: `r3` = o menu (primeira palavra `0x8215CF28`), `r4` = a aba, 0 a 7 | argumentos ao apertar LB e RB |
| `0x82398600` | enche a grade do criativo com uma página de uma aba, do último espaço para o primeiro | pilha de quem grava um espaço |
| `0x82654CF8` | põe um item num espaço: `r3` = espaço; `+8` nele é o recipiente, cuja lista (`+0x28`) aponta para os itens, 8 bytes cada | chamada pela rotina acima |
| `+0x0C` → `+0x2E` | no jogador (a parte que `0x82661170` recebe): a entrada dele e, nela, o byte que o botão de agachar inverte | únicos bytes que seguiram o botão; gravar neles agacha e levanta |
| `0x822A2DC8` | liga e desliga a corrida: `r3` = o jogador inteiro (`0x138` antes da parte acima), `r4` = 1 ou 0 | pilha de quem gravou o bit ao empurrar o analógico duas vezes |
| `+0x350` | no jogador: a fome, 0 a 20 | 20 e 5,0 seguidos, como a comida e a saciedade iniciais |
| `0x824308D8` | uma volta da espera do D3D pela GPU, chamada sem parar (cerca de 4 600 vezes por segundo): depois de 20 voltas dormimos 50 µs em cada uma | perfil por thread: na tela de título, 126% de CPU antes e 25% depois |
| `0x826A4638` | um tick de uma conexão (`r3`); +184 conta os ticks sem receber nada e, ao chegar a 1200 (60 s), ela se encerra: com o anfitrião fora da rede há 5 s, pomos 1200 ali | busca de quem compara com 1200; o visitante passava 61 s num mundo parado depois de o anfitrião fechar o jogo |
| `0x82267F58` | refaz um pedaço do mundo que mudou (`r3` = 1) ou não acha nenhum (0); uma thread o chama sem descanso, com a trava `0x82C60960` presa durante a volta: quando a volta não acha nada, soltamos a trava e dormimos 1 ms | perfil por thread, no mesmo mundo salvo e a 60 fps nos dois: ~200% de CPU antes e ~150% depois; dormir até 4 ms não ganhou mais nada |
| `0x825FECB0` | diz se este jogo é o anfitrião (vtable `0x8206D9A0`, +44; bit 30 da palavra em +740): num mundo de outro respondemos sempre não | derrubando o anfitrião com dois visitantes dentro: a rede do jogo promovia um deles, que travava no salvamento automático (`0x823B30F8` esperando um servidor que não existe) ou caía em `0x82281BC0` |
| `0x8280F5A0` | pergunta quem está na festa (party) do console: `r3` = lista; respondemos que não há festa, senão o jogo lê uma lista que ninguém escreveu | pilha da queda ao criar um mundo com jogo online |
| `0x825AC558` | muda o valor de um slider: `r3` = seus dados, `r4` = valor, `r5` = 0 | pilha de quem grava o valor |

O jogo só vira a câmera a cada tick e desenha entre o anterior e o atual: pelo analógico o mouse atrasava uns 100 ms. Agora
o movimento é somado aos dois ângulos logo antes de cada quadro.

`sub_X` é um apelido fraco de `__imp__sub_X` no código do XenonRecomp: definir `sub_X` põe o nosso código na frente.

## A árvore da interface

`src/runtime/guest_menu.cpp` a lê para o mouse. Um objeto é uma cadeia de partes, da classe mais específica à base; cada
parte tem a classe em `+0x1C` (o endereço da rotina de mensagens) e os dados em `+0x20`. Classes: elemento `825868A8`,
controle `825868C8`, tela `823723F8`, botão `825868E0`, caixa de marcar e linha de lista `825868E8`, slider `82586980`,
campo de texto `82586988`, linha `82586940` e lista `82586958`. A lista não aceita o foco em outra linha: é preciso mandar
escolher; o índice da linha (`+0x0C` do controle) já conta a rolagem. Nos dados do elemento: largura e altura (`+0x0C`, `+0x10`), primeiro filho (`+0x18`), próximo
irmão (`+0x20`), pai (`+0x28`), escala e posição na tela (`+0xA4`, `+0xB8`, `+0xD4`, `+0xD8`) e visível (`+0xF0`, bit 0).
Nos do controle, o bit 0 de `+0x10` é "ativo". Nos do slider: mínimo, máximo e valor (`+0x10`, `+0x14`, `+0x18`).

A tela atual é a mais externa em volta do foco, sem contar a que contém todas; jogando, o foco fica fora de qualquer uma,
e é assim que se sabe que há um menu aberto, inclusive na abertura. As dicas do rodapé são uma fila de nove botões, dos quais
só alguns aparecem; do último para o primeiro: A, B, X, Y, e o sétimo é RB (os outros não foram vistos e não respondem ao clique).

## Inventários, criação e corrida

- **Ponteiro livre:** o jogo prende o ponteiro ao painel. Com o mouse, os limites passam a ser a tela inteira
  (`pointer_area`). O que o ponteiro do jogo não aperta sozinho (abas do criativo e dicas do rodapé) é achado por
  `pointer_target`: oito ícones iguais em fila são as abas.
- **Grade do criativo:** o jogo enche a página do fim para o começo, e uma aba com menos de 55 itens começava com espaços
  vazios. Depois que ele termina, `fill_from_first_slot` leva o vazio para o fim. Não se sabe se o console original também
  fazia assim.
- **Criar itens:** a tela só anda pelo direcional. `read_crafting` acha as abas (ícones em fila e a figura da aba da frente), a
  moldura do escolhido, os itens e o resultado; o clique vira os toques de LB/RB ou do direcional que levam até lá, e A no
  item escolhido ou no resultado.
- **Alterar Skin:** também só anda pelo direcional. `read_skins` acha os bonecos (o maior é o escolhido) e as três abas (só a do
  meio aceita o foco); clicar num boneco vira os toques até ele, no do meio vale A, e numa aba lateral vira baixo, lado, cima.
- **Agachar e correr:** a cada tick do jogador, `Input::take_stance` diz se a tecla de agachar está apertada (grava o byte) e se
  a de correr está, andando para a frente (chama a rotina da corrida, com fome acima de 6, a regra do jogo).

## Névoa

Os shaders de vértice do mundo recebem a névoa na constante 12: (fim, 1 / (fim − início), 1), em blocos; 256 e 1/192 no
mundo, 204,8 e 1/204,8 no céu. `src/runtime/gpu/title_fog.h` põe o fim muito longe quando o jogador a desliga; a do céu (que
começa no olho) e a de dentro d'água ficam. Para ver as constantes: `tools/play.sh frame`.

## Imagens dos botões

A tabela está em `src/runtime/key_glyphs.cpp` (XXH3-64 dos texels já convertidos em RGBA8). Para achar outra: numerar as
texturas pequenas em `TextureCache::Impl::load_into`, registrar o hash de cada número e olhar qual número aparece no lugar
do botão. As dicas do rodapé e as de dentro dos textos são imagens diferentes. Faltam, por nunca terem aparecido: X e Y
desativados, direcional, Start e Back.
