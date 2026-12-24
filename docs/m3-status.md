# Estado do M3 (GPU)

Documento vivo: o que o M3 já entregou, onde está agora, as decisões tomadas pelo caminho e o que ficou em aberto.
O plano é `docs/superpowers/plans/2026-10-19-legacyrecomp-m3.md` (com a emenda do plano B depois da Tarefa 15), o
spec é `docs/superpowers/specs/2026-10-19-legacyrecomp-m3-design.md` e os desvios ficam em
`docs/adr/0005-m3-plan-deviations.md` (M1 a M16). Este arquivo junta o contexto que estava espalhado nos relatórios
de cada tarefa. Para retomar o trabalho (Linux nativo, o que falta, regras do dono), comece por `docs/handoff.md`.

Branch: `feat/m3`, publicada até `e004840` (o PR #1 a juntou em `main`, `e94d5e6`); os commits depois dela são
locais até o dono autorizar o push. Todas as tarefas passaram por revisão independente antes de serem dadas como
concluídas.

## Onde estamos (2026-11-06)

A **Tarefa 22 está concluída**, com revisão limpa (`75d8ee9`..`6245bd6`; 763 testes de unidade, 1 SKIP antigo). A
**Tarefa 23 (WSLg) foi cancelada** pelo dono e passa a ser a conferência visual com janela no Linux nativo. Falta:
essa conferência, três detalhes de documentação da última revisão, a Tarefa 24 (AppImage, licenças, documentação),
a revisão final da branch, o push e o PR. A lista com arquivos e critérios está em `docs/handoff.md`, "O que falta
para fechar o M3".

O jogo real roda sem janela até 600 quadros e **chega à tela de título** pelos critérios objetivos da Tarefa 22
(≥ 64 cores, luminância média entre 0,05 e 0,95, ≥ 2% de bordas, nenhuma mensagem da camada de validação). Os 10
shaders que ele carrega (5 VS, 5 PS) traduzem todos. Números de `frame_stats` no lavapipe:

| Quadro | Antes (`fe68dd6`) | Agora (`d2f0584`) |
|---|---|---|
| N=300 | `colors=4 mean_luminance=0.5913 edge_fraction=0.0073` | `colors=73762 mean_luminance=0.3889 edge_fraction=0.0488` |
| N=600 | `colors=4 mean_luminance=0.5913 edge_fraction=0.0070` | `colors=60108 mean_luminance=0.3691 edge_fraction=0.0490` |
| N=600 com validação | — | `colors=70111 mean_luminance=0.3896 edge_fraction=0.0477`, 0 mensagens `[vulkan]` |

Os números variam um pouco de rodada para rodada (a tela de título é animada). Antes do espelhamento das vistas
físicas (`563485e`) o quadro tinha 1 cor. O teste de integração `real ISO: the game reaches its title screen` confere
esses limites e exige que a camada de validação tenha rodado (sem ela, o teste é pulado); na última rodada, com uma
raiz já instalada, ele passou em 390 s (a anterior, 182 s). A rodada de correção 1
da revisão corrigiu o `XMAReleaseContext` (só libera contextos que entregou), as tabelas logo após o `bctr`
(bytes da tabela lidos como desvio não a encurtam mais; na TU1 nada mudou) e pequenos itens de documentação e
teste. A Tarefa 22 (chegar à tela de título) investigou três causas; a e b tinham a mesma raiz:

| | Problema | Situação |
|---|---|---|
| a | As duas texturas de fonte (`k_8`, 190×170 e 128×128) ficam zeradas na memória do convidado; nenhuma cópia de EDRAM nem shader com memexport escreve nelas | **resolvido** (`563485e`): faltava o espelhamento entre as vistas físicas (ADR 0005 M14). Na ISO, as texturas agora têm dados (2019 e 2773 bytes não nulos na janela vigiada, antes 0) |
| b | O vertex shader `CB7E755E3A72E353` (as duas faixas de triângulos) chega quase todo zerado | **resolvido** pela mesma correção (`563485e`): o `CB7E…` some e o jogo carrega no lugar o `BF9066893FA79ADD` (também 45 dwords, agora com `vfetch`, `tfetch` e exportação de posição; contagens da desmontagem, sem lê-la) |
| c | O vertex shader `E91536F60A69ABF3` (logo e botões) parecia gerar coordenadas de textura erradas com entradas corretas (dados de vértice e constantes c10/c11 conferidos) | **resolvido**: o VS está certo (um teste sintético com a mesma forma de instruções confere no lavapipe); a coordenada chegava `Flat` ao PS `C3B8C62B63E1BB9E`, porque o runtime lia `SQ_INTERPOLATOR_CNTL.param_shade` como máscara flat e o jogo liga o bit 0 nesses desenhos. Agora nada é `Flat`, como no Xenia (ADR 0005 M15) |

O que já foi descartado:
- a hipótese de `dcbz`/`dcbz128` zerando a linha errada (a semântica do Xenon está fixada por teste, `67f20e8`);
- a hipótese de que ninguém escreve nas texturas de fonte (a vigia mostra o jogo escrevendo nelas, só que zeros);
- "aliasing entre as vistas físicas" estava na lista de descartados por engano: a conferência anterior olhava só
  o conteúdo final de B, não o caminho de leitura da textura carregada;
- retângulo de resolve, chaves de render target, visibilidade dos descritores, tamanho e deslocamento do fetch de
  vértice, arquivos faltando e importações falhando.

Ferramentas novas para a investigação (código nosso, commitado):
- `tools/frame_stats.py`: estatísticas do quadro (cores distintas, luminância média, fração de bordas) sem abrir a
  imagem;
- vigia de escrita no convidado (`src/runtime/write_watch.*`, `--watch-guest <end>:<tam>[:rw]`): mostra quem escreve
  (e, com `:rw`, quem lê) num intervalo de memória, separando escritas de zero das de dados e registrando alocações e
  liberações físicas; o resumo sai no relatório de saída;
- `shader load ... at=0x...` no trace da GPU: o endereço convidado de cada microcódigo;
- `tools/func_profile.py`: perfil de uma função do convidado por classe de instrução (cargas, escritas, cache, ponto
  flutuante, desvios, alvos de `bl`), sem imprimir o código.

### Problema a: texturas de fonte (achados da vigia)

Rodadas com `--watch-guest` nas vistas E0 das duas texturas (`0xFD1E7000+0x8000` e `0xFEC74000+0x4000`, as
mesmas em toda rodada), até o swap 300. Linha do tempo, igual para as duas:
1. o carregador de imagens `0x828F08D8` (estilo D3DX: aloca, despacha a conversão de formato em `0x82927E08`) aloca
   uma textura A (`0xFD1B2000+0x40000` e `0xFEC6C000+0x10000`) e a preenche: a de 128×128 por cópia direta
   (`0x82925168` → `memcpy` `0x828AEBB0`, 874 escritas não nulas na janela vigiada); a outra pelo caminho de ponto
   flutuante `0x82925430` → `0x82929C58` (8192 escritas, todas zero na janela);
2. o código do jogo libera A (`0x826529A0` ← `0x82205DC8`);
3. o jogo cria a textura B (`0x826522B0` ← `0x822EB800`), que recebe as mesmas páginas (alocação de cima para baixo),
   e a preenche inteira: 8192 e 24 320 escritas, **todas zero**. É B que a GPU amostra.

Com `:rw` na própria vista `0xE0` de A, ninguém lê A entre o preenchimento e a liberação. Com `:rw` nas vistas
`0xA0` e `0xC0` das mesmas páginas físicas, aparece o leitor: `0x826529A0` (a mesma função que depois libera A) lê
A inteira **pela vista `0xC0`** (24 576 e 64 630 leituras), e nada pela `0xA0`. O jogo preenche pela `0xE0` e lê pela
`0xC0`; no console as vistas são a mesma memória, mas o runtime não espelhava as vistas (decisão do M2, com o `memfd`
previsto como contingência), então a leitura via zeros e a conversão gravava zeros em B.

**Causa raiz e correção:** `GuestMemory::reserve` passou a mapear um `memfd` de 512 MiB nas três vistas (ADR 0005
M14, teste `the physical views alias one physical memory`).

### Problema b: vertex shader `CB7E…`

O trace da GPU mostra que ele chega por `IM_LOAD_IMMEDIATE` (48 dwords, 45 de microcódigo), dentro de uma região de
2 MiB em `0xBFDF0000` alocada por `0x82446808` → `0x82439308` (o buffer de comandos do D3D), logo depois de um
`INVALIDATE_STATE`. O endereço muda a cada rodada (`0xBFFC9334`, `0xBFE854B4`), o hash não: o conteúdo é sempre o
mesmo. Os 45 dwords cabem exatamente em 30 instruções de controle, sem nenhuma ALU nem fetch.

Com o espelhamento das vistas físicas, o jogo passa a carregar `BF9066893FA79ADD` no mesmo lugar (mesmo tamanho), um
shader de verdade: a cópia do microcódigo para o buffer de comandos lia a origem por outra vista, como no problema a.
A causa comum que o controlador supôs existia, mas não era o `dcbz`: era a falta de espelhamento.

## Tarefas

| Tarefa | Conteúdo | Commits |
|---|---|---|
| 1–4 | Recompilador: jump tables relativas, funções só por ponteiro, relatório de chamada indireta sem função, falhas do experimento resolvidas | `8c59895`..`87ec3a5` |
| 5 | Vulkan no contêiner e no build (volk, VMA, Vulkan-Headers, `vk::Device`) | `ec5a3ac`, `fa421eb` |
| 6 | Submódulo XenosRecomp, mecanismo genérico de patches, DXC do sistema (aposentado depois, ver 15.1) | `10e73aa`..`8e067e1` |
| 7–9 | Registradores do Xenos, processador PM4, tradução física→convidado e janela MMIO | `8d556b6`..`5b483cc` |
| 10 | `GpuSystem`: ring buffer, write-back, interrupções e as importações `Vd*` | `2ffff53`, `ac0e9bc` |
| 11 | Áudio mudo, caixa de mensagem no terminal, `XamLoaderLaunchTitle` fatal | `c6b111a` |
| 12 | [ISO] M3a: o jogo alimenta a GPU por 757 quadros | `e5e0851`..`af19927` |
| 13–15 | Fork do XenosRecomp, etapa `shaders`, portão do plano A, **que reprovou** | `0523eda`..`a17bae3` |
| 15.1 | Aposentadoria da tradução na instalação, do XenosRecomp e do DXC | `34647d9` |
| 15.2–15.10 | Tradutor próprio microcódigo → SPIR-V (plano B), com cache em disco | `4f8a91d`..`4030e2e` |
| 15.11 | [ISO] Portão do tradutor: 8 chaves, 0 falhas, 100% de acertos no cache na segunda rodada | `b81d6ca`, `26476f4` |
| 16–20 | Shaders internos (GLSL), apresentador, EDRAM, texturas e amostradores, caminho de desenho | `b8ff0c3`..`498725c` |
| 21 | Jogo falso desenha um quadrado com textura de ponta a ponta | `7fb89df` |
| 22 | [ISO] Até a tela de título | concluída, revisão limpa: `75d8ee9`..`b977fbf` e a rodada de correção 1, `4568791`..`6245bd6` |
| 23 | Conferência visual pelo WSLg (escolha do dono) | **cancelada** pelo dono (2026-11-06); redefinida como conferência com janela no Linux nativo (`docs/handoff.md`) |
| 24 | AppImage, licenças, documentação, fechamento do M3 | pendente |

## Decisões do dono

- A ISO na raiz do repositório é dump do disco do dono, e o uso dela pelo contêiner foi autorizado (2026-10-18).
- ~~A conferência visual em janela de verdade será pelo WSLg (Tarefa 23).~~ Cancelada em 2026-11-06: o dono
  recusou a distro do WSL que o agente instalou (o disco estava quase cheio), e tudo foi removido. O
  desenvolvimento passa para uma máquina Linux nativa, onde a conferência é rodar o jogo numa janela.
- O trabalho dos agentes roda em esforço alto (2026-10-24).
- Exceção pontual (2026-10-25): a desmontagem do vertex shader `E91536F60A69ABF3`, e só dele, pode ser lida para
  depuração. Ela nunca é commitada. **Já foi usada e está encerrada**; outra exceção precisa do dono de novo. A regra
  geral continua valendo: dados do jogo nunca entram no contexto nem no repositório.
- Documentação viva com todo o contexto (2026-10-28); uma branch só, publicada só pela conta KauanDev1, sempre
  perguntando antes do push (2026-10-28).
- Nada de instalar software do sistema, distros ou downloads grandes sem perguntar (2026-11-06).

## Decisões técnicas do caminho (resumo; os detalhes estão na ADR 0005)

- **Plano B** (M7, M8): o portão do plano A mostrou que o jogo carrega microcódigo alterado pelo D3D e microcódigo sem
  contêiner. Por isso nenhum cache feito na instalação cobre 100%. Os shaders passaram a ser traduzidos em tempo de
  execução, por um tradutor próprio, sem DXC.
- **DXC** (M2): os releases oficiais pedem glibc 2.38. O desenvolvimento usou o DXC do sistema até ele ser aposentado
  com o plano B.
- **Fluxo de controle dos shaders**: limite de 2^24 desvios para trás; `return` fora de função não faz nada; o `aL` é
  restaurado ao sair de um laço por salto.
- **Casos extremos do ALU escalar**: decididos pela entrada, para não depender do driver. Números denormais contam como
  zero, supondo que o Xenos descarta denormais; isso não foi conferido.
- **Componentes de vértice ausentes** saem como (0,0,0,1), e não como 0 (o Xenia usa 0).
- **Fila de comandos** (M12): um command buffer por quadro, com submissão e espera nos pontos de sincronização. É
  simples e seguro, mas lento.
- **Listas de retângulos** (M13): o quarto canto sai de um geometry shader, que exige `geometryShader` no dispositivo.
- **Saída ordenada**: SIGTERM, SIGINT e SIGHUP encerram com saída 0, com limite de 5 s; um segundo sinal encerra na
  hora.
- **`--gpu vulkan`** é o padrão, mesmo sem janela (lavapipe no contêiner). `--gpu null` volta à GPU sem desenho.

## Itens em aberto

Herdados pela Tarefa 22 que não apareceram até a tela de título (tratar se aparecerem):
- shader com memexport (15 contêineres de pixel shader no XEX usam). Se o jogo carregar um, é decisão de plano;
- ordem S/T do cubo, formatos de render target não suportados (`k_16_16`, `k_16_16_16_16`, 7e3) e texturas com
  sinal;
- registradores de recorte ou de índice máximo zerados: os desenhos somem, agora com aviso;
- ordem das metades da cor de limpeza de 64 bpp;
- consultas de oclusão (`EVENT_WRITE_ZPD`), registrador de status MMIO, ritmo do vblank sem janela;
- 7 ordinais da XAM pedidos por `XexGetProcedureAddress` falham (0x305, 0x30B, 0x48C, 0xAFF, 0xB00, 0xB0B, 0xB10),
  sem efeito visível até agora;
- thunks de ordinal sem nome ainda não ficam fora da descoberta de funções;
- o significado de `SQ_INTERPOLATOR_CNTL.param_shade` não está confirmado: hoje nada é `Flat` (ADR 0005 M15). Na
  conferência visual da Tarefa 23, procurar geometria que deveria ser de sombreamento flat e sai suave (talvez
  algum bit global de sombreamento flat valha junto com ele).

Estacionados depois da revisão da Tarefa 22 (detalhes em `docs/handoff.md`): as corridas da vigia de memória
(proteção refeita no meio do passo único; relatório sob o spin lock com `:rw`), `MmQuery*` por uma vista que não é a
da alocação respondendo 0, o `func_profile.py` contando `dcbz128` como `dcbz`, o teste instável `a pending APC does
not leak into a thread that reuses the KTHREAD address` (falhou uma vez com a máquina carregada) e o caminho de raiz
nova do teste da tela de título, que nunca rodou (cerca de 30 min de instalação).

Para a conferência visual (Tarefa 23 redefinida): janela, swapchain, redimensionamento e apresentação nunca rodaram,
porque o contêiner não tem tela. Comandos e o que conferir: `docs/handoff.md`.

Para a Tarefa 24:
- a biblioteca `liblr_vulkan.a` e o `legacyrecomp-vkprobe` empacotados nunca foram compilados com o zig/glibc 2.31;
- a flag de teste `--gpu test-stall` deve ficar fora da ajuda do usuário.

Para o M4: as respostas provisórias de hardware (armazenamento, controle, Kinect, voz, rede, privilégios) e o
`XamContentCreateEnumerator` ignorando `device_id`. Tudo o que se sabe do M4 e do M5 está em `docs/handoff.md`.

## Revisão geral (2026-12-22)

Revisão do repositório inteiro antes da conferência visual, já no Linux nativo (branch `fix/review-findings`).
Correções, cada uma com teste:
- a instalação recusa uma raiz com `game/`, `work/generated/` ou `work/build/` de outra pessoa, em vez de apagar a
  pasta (`claim_data_root`, `docs/pipeline.md`);
- um dispositivo Vulkan perdido durante uma espera por fence encerra com saída 5; antes era tratado como parada
  pedida, e o jogo seguia com a imagem congelada;
- o cache de texturas descarta a textura usada há mais tempo quando os 4095 índices de um heap acabam; antes só
  descartava acima de 1 GiB, e muitas texturas pequenas encerravam o jogo com "texture heap full";
- fora do código do jogo: o `git apply` da configuração passou a rodar com `LC_ALL=C` (num sistema em português o CMake
  recusava os patches já aplicados), e `init-submodules.sh` e `container.sh` ganharam permissão de execução.

A suíte de unidade passa inteira no Linux nativo (772 testes, 0 SKIP, numa Intel Iris Xe). Os achados menores ficaram
abertos: a GUI espera o jogo terminar ao fechar, não há trava contra duas instalações na mesma raiz, `run` não confere
se o jogo foi compilado por esta versão, o `.gitignore` não cobre `*.bin`, `*.spv` nem screenshots, e não há CI.

## Conferência no Linux nativo (Tarefa 23 redefinida, 2026-12-23)

Medido numa Intel Iris Xe (ADL GT2), Wayland/KDE, build `release`, até o swap 600:

| Rodada | Resultado |
|---|---|
| sem janela | saída 0; `colors=71610 mean_luminance=0.3801 edge_fraction=0.0491`; 23 a 26 swaps/s |
| sem janela, com validação | saída 0; `colors=75253 mean_luminance=0.3861 edge_fraction=0.0492`; 0 linhas `[vulkan]` |
| com janela e validação | saída 0; `colors=72926 mean_luminance=0.3931 edge_fraction=0.0482`; 0 linhas `[vulkan]`; 24 a 28 swaps/s |
| SIGTERM com a janela aberta | saída 0 em 34 ms |

Janela, swapchain e apresentação rodaram pela primeira vez. A meta de 60 Hz não é atingida (cerca de 215 desenhos por
quadro); o gargalo ainda não foi medido. Os 6 testes de integração passam com a raiz instalada. Falta o que só o dono
confere: o que aparece na tela, redimensionar, minimizar e restaurar, e fechar pela janela.

## Além da tela de título (2026-12-23)

Pedido do dono depois de ver a janela: jogar pelo teclado (`docs/superpowers/specs/2026-12-23-keyboard-pad-design.md`).
Com um controle o jogo sai do "press start". O que apareceu, em ordem:
- parado na tela de título por alguns minutos, o jogo chamava `NetDll_XNetRandom` (saída 3): implementado;
- "perfil offline", `XamShowSigninUI` e a escolha do dispositivo de armazenamento: respondidos (`docs/architecture.md`);
- SIGTRAP no código de mundo: 152 instruções que o XenonRecomp trocava por uma armadilha (`vupkd3d128` e `vpkd3d128`
  de meia precisão, `vcmpbfp`, `blrl`): traduzidas (patch 0011). SIGTRAP e SIGFPE agora saem com 4 e relatório;
- `RtlLeaveCriticalSection` por outra thread era fatal; o jogo passa uma seção assim de propósito (o kernel não confere
  o dono);
- o mundo não aparecia: o D3D limpa o quadro 1x por uma superfície 4x na mesma EDRAM (ADR 0005 M18). Com a
  transferência de posse, o mundo e a interface saem certos;
- saves: `XamContent*` sobre pastas (`src/runtime/kernel/content.h`), com troca atômica. Dois detalhes travavam a lista
  de mundos: a "disposição" vai no tamanho do overlapped, e uma leitura num arquivo assíncrono responde
  `STATUS_PENDING`. Conferido no jogo: cavar, salvar, encerrar, carregar e achar o mesmo buraco e o mesmo inventário;
- as opções do jogo ficam em `user/profile.bin`. As telas do próprio console (conquistas, amigos, loja) falham ao abrir;
- letras estranhas depois dos nomes na lista de mundos: o `memset` do jogo não limpava os 2 ou 3 últimos bytes. O
  XenonRecomp tomava um retorno condicional (`bdzlr`) pelo fim da função e a cortava ali (patch 0012). O mesmo patch faz o
  código que passa do fim de uma função seguir na próxima, em vez de retornar (2 funções do jogo);
- `switch` olhava os 64 bits do registrador, e o console olha 32: com sobra na metade alta nenhum caso valia e o jogo saltava
  para um endereço qualquer (patch 0013);
- miniatura dos saves: era lixo (o mesmo `memset`) e depois preta: retângulos eram descartados como faces traseiras;
- conquistas: o app XGI das mensagens `XMsg*` não existia, e cada conquista abria uma caixa de erro.

### Som (2026-12-23, branch `work/audio`)

O jogo tocava mudo. Desenho em `docs/architecture.md`, "Áudio", e no ADR 0006. O que apareceu, em ordem:
- assim que o callback do driver de render passou a rodar, o jogo chamou `XAudioEnableDucker` (saída 3): as seis
  importações do ducker entraram;
- a biblioteca XMA lê o endereço do vetor de contextos uma vez, na inicialização: o vetor é publicado no
  `init_kernel`;
- um quadro mudo a cada 4 s na música: o jogo reenche o buffer 0 e aponta o contexto de volta, e isso não pode
  recriar o decodificador;
- o jogo congelava quando um som começava durante a decodificação de outro: ordem de locks invertida no nosso
  decodificador, com teste.

Conferido pelo WAV (`--audio-wav`, sem ouvir): a música gravada bate amostra a amostra com a faixa do wave bank; cada
clique de menu aparece 0,14 a 0,18 s depois do botão; passos, pulos e a picareta aparecem só enquanto se anda, pula ou
cava; sem saturação, sem subfluxo. Custo: cerca de um quarto de um núcleo, quase todo na mixagem do próprio jogo;
sem queda de quadros mensurável (a máquina estava carregada: 10 a 14 quadros/s com e sem som).

`legacyrecomp build` refaz a recompilação inteira; para só religar o jogo depois de mudar o runtime,
`legacyrecomp install --iso <arquivo>` aproveita o cache (segundos em vez de minutos).

### Skins do jogador (2026-12-23)

O botão da camiseta no launcher importa PNGs do jogador; o jogo os mostra em **Alterar Skin**, aba **Minhas Skins**, como um
pacote baixável que o runtime gera em `user/content/00000002/` (`docs/reverse-engineering/skin-packs.md`,
`docs/architecture.md`, `docs/gui.md`). Nada da ISO ou dos arquivos do jogo muda.

## Observações de processo

- As sessões e o Docker Desktop caíram várias vezes, e o trabalho foi retomado de onde parou. Agora cada correção é
  commitada assim que os testes passam, antes de qualquer rodada longa com a ISO.
- O limite mensal de gastos da organização interrompeu a Tarefa 22 por dois dias (2026-10-25 a 2026-10-27).
- Os diagnósticos que derivam do jogo ficam fora do repositório, no volume de dados do Docker
  (`/data/scratch/sc-diag-*`, `/data/scratch/probe-cache-15.11`). Podem ser apagados quando convier; ficaram no
  Windows e não precisam ir para a máquina Linux.
- Até 2026-11-06 tudo foi compilado e testado no contêiner Docker de um Windows. Na máquina Linux, a compilação
  nativa do `AGENTS.md` é o padrão, e o contêiner é a alternativa.
