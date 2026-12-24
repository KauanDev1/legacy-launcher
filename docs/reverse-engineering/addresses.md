# Endereços da imagem TU1 usados pelo XenonRecomp

Imagem: `work/image/default_tu1.xex`, produzida pela etapa `patch` (XenonUtils `XexPatcher` sobre o
`default.xex` do pacote + `default.xexp` do TU1). SHA-256 em `config/minecraft-tu1/game.toml`
(`[hashes] patched_image`). Somente endereços, nomes, tamanhos e contagens; nenhum byte do jogo.

## Layout carregado (XenonUtils `Image::ParseImage`)

`legacyrecomp inspect --sections work/image/default_tu1.xex`:

| Seção | Base | Tamanho | Tipo |
|---|---|---|---|
| `.rdata` | `0x82000400` | `0x001B59F4` | dados |
| `.pdata` | `0x821B5E00` | `0x00046008` | dados |
| `.text` | `0x82200000` | `0x0096428C` | código |
| `.data` | `0x82B70000` | `0x000FEB20` | dados |
| `.XBMOVIE` | `0x82C6EC00` | `0x0000000C` | dados |
| `.NSPCH` | `0x82C6EE00` | `0x00000004` | dados |
| `.idata` | `0x82C70000` | `0x000007E0` | dados |
| `.XBLD` | `0x82C80000` | `0x000001F0` | dados |
| `.reloc` | `0x82C80200` | `0x00098CDC` | dados |

Base `0x82000000`, tamanho `0x032D0000`, entrada `0x82412DD0` (o TU1 muda a entrada; o `default.xex`
sem patch declara `0x822B6EA8`). 459 thunks de importação (`xam.xex` e `xboxkrnl.exe`).

### O que aprendemos sobre `XexPatcher` e `ParseImage`

- `XexPatcher::apply(xex, xexp, out, skipData=false)` devolve um XEX2 completo **sem criptografia e sem
  compressão** (53 309 440 bytes). O resultado é determinístico (mesmo SHA-256 em execuções repetidas),
  e é esse arquivo que `XenonAnalyse`, `XenonRecomp` e `legacyrecomp inspect` consomem.
- `ParseImage` precisa do XEX inteiro (verifica a assinatura `XEX2`; não confere tamanhos). Ele
  reescreve cada thunk de importação com `nop; nop; nop; blr` e cria um símbolo `__imp__<Nome>`
  (ordinais resolvidos pelas tabelas de `xam.xex`/`xboxkrnl.exe`) — o dump de `--dump-image` contém
  essas reescritas.
- Os arquivos `.xex` são criptografados/comprimidos: buscas por padrão de bytes devem rodar no dump da
  imagem carregada, nunca no `.xex`.

## Funções auxiliares e CRT

Ferramentas: `legacyrecomp inspect --dump-image <xex> <dump.bin> > layout.txt` e
`python3 -I tools/find_helpers.py <dump.bin> --layout layout.txt`. O script gera a sequência
**completa** esperada de cada auxiliar (todas as instruções até o `blr`) e conta as referências
`bl`/`b` vindas de fora dela. Conferência manual com `llvm-objdump --triple=powerpc64` sobre o dump
(envolvido em ELF com `llvm-objcopy -I binary`). Ghidra + XEXLoaderWV não estava disponível nesta
máquina: a coluna "Confirmado por" diz exatamente o que foi verificado.

| Chave (`recomp.toml`) | Endereço | Como foi achado | Confirmado por |
|---|---|---|---|
| `savegprlr_14_address` | `0x828AEB00` | único candidato; sequência completa `std r14..r31,-0x98..-0x10(r1)`, `stw r12,-8(r1)`, `blr` (0x50 bytes) | 13 125 `bl` para dentro dela; disassembly |
| `restgprlr_14_address` | `0x828AEB50` | único candidato; `ld r14..r31`, `lwz r12,-8(r1)`, `mtlr r12`, `blr` (0x54 bytes); começa logo após `savegprlr_14` | 15 374 `b` (chamadas de cauda) para dentro dela |
| `savefpr_14_address` | `0x828AF240` | único candidato; `stfd f14..f31,-0x90..-0x8(r12)`, `blr` | 650 `bl` |
| `restfpr_14_address` | `0x828AF28C` | único candidato; `lfd f14..f31`, `blr`; começa logo após `savefpr_14` | 745 `bl` |
| `savevmx_14_address` | `0x828AF350` | único candidato; pares `li r11,-0x120+16k` / `stvx v14+k,r11,r12` até v31, `blr` | 0 referências (não usada pelo jogo, mas o XenonRecomp exige a chave); layout relativo idêntico ao exemplo do README |
| `savevmx_64_address` | `0x828AF3E4` | único candidato; `li r11,-0x400+16k` / `stvx128 v64+k,r11,r12` até v127, `blr`; = `savevmx_14 + 0x94` | 44 `bl` |
| `restvmx_14_address` | `0x828AF5E8` | único candidato; mesmo formato com `lvx`; = `savevmx_64 + 0x204` | 0 referências (idem `savevmx_14`) |
| `restvmx_64_address` | `0x828AF67C` | único candidato; mesmo formato com `lvx128`; = `restvmx_14 + 0x94` | 44 `bl` |
| `longjmp_address` | `0x828B70F0` | uma das 3 funções que chamam `__imp__RtlUnwind` (`0x82B63FEC`); entrada do `.pdata` (tamanho `0x314`). Lê `jmp_buf` (r3) e o valor (r4, 0 vira 1), restaura f14–f31 de `0..136(r3)`, GPRs, `mtlr` de `308(r3)`, `r1` de `144(r3)`, `mtcr` de `304(r3)`; se `312(r3)` ≠ 0 desenrola com `RtlUnwind` | 23 referências; disassembly |
| `setjmp_address` | `0x828B7410` | logo após `longjmp` (o intervalo `0x828B7404..0x828B740F` é preenchimento), como o README prevê. Grava f14–f31 em `0..136(r3)`, `r1` em `144(r3)`, CR em `304(r3)`, LR em `308(r3)`, zera `312(r3)` e retorna 0 — os mesmos deslocamentos que `longjmp` lê. Folha sem entrada no `.pdata` | 13 `bl` |

As outras duas chamadoras de `RtlUnwind` (`0x828C50A0`, `0x828CA770`) são do tratamento de exceções
C++ (desenrolamento de quadros), não `longjmp`.

## Dados entre funções (`invalid_instructions`)

A análise de lacunas do XenonRecomp (código não coberto pelo `.pdata` nem por alvos de `bl`) tratava como
código os 8 bytes que precedem cada função com `ExceptionFlag` no `.pdata` (endereço do handler + dado do
handler). Em `0x822805F0` isso criou uma "função" falsa sobreposta a `0x822805F8`, cujo fim caía numa tabela
de saltos embutida em `0x822809A4`; a análise dessa tabela como código entrou em laço e o processo foi morto
pelo OOM killer (> 8 GiB, sem saída). Correção: pular essas palavras.

| `data` | `size` | Evidência |
|---|---|---|
| `0x00000000` | 4 | preenchimento entre funções (como no exemplo do README) |
| `0x828B0CD0` | 8 | handler C++ antes de 4 021 das 4 116 funções com `ExceptionFlag` |
| `0x82B62F1C` | 8 | thunk `__imp____C_specific_handler`, antes de 91 funções |
| `0x828C5170` | 8 | handler próprio (função do `.pdata`, `0x28` bytes) antes de `0x828C514C` |

(As outras três funções com `ExceptionFlag` são as próprias auxiliares `restgprlr_14`, `restfpr_14` e
`restvmx_14`, que não têm handler antes delas.)

## Tabelas de salto (`switch`) e funções folha

O `XenonAnalyse` (padrões fixos `lis, addi, rlwinm, lwzx, mtctr, bctr` etc.) **não encontra nenhuma**
tabela neste executável: o compilador agenda as instruções em outra ordem (`lis, slwi, addi, lwzx`) e
insere `nop` entre elas. Sem tabela, o XenonRecomp traduz o `bctr` como chamada indireta, o que falha em
tempo de execução. Por isso a etapa `analyse` roda também `src/pipeline/switch_scan.cpp`:

- Para cada `bctr`, procura para trás a guarda `cmplwi crN, rI, max` + `bgt crN` (ou `bgtlr`), e avalia o
  código linear entre ela e o `bctr` para cada índice `0..max` (lê a tabela da imagem). Independe da
  ordem das instruções e dos `nop`; instruções que não tocam a cadeia (FPU, VMX/VMX128, stores) são
  ignoradas; cópias do índice com `mr` antes da guarda são seguidas.
- Guarda invertida: `cmplwi crN, rI, max` + `ble crN, +8` + `b padrão`, com o bloco da tabela logo após o
  `b`. O rótulo padrão é o alvo do `b`.
- Junções: se algum desvio cai depois do `cmplwi` (até o `bgt`/`ble`; na forma `bgt`, até o `bctr`; na forma
  invertida, no bloco da tabela vindo de outro lugar que não o `ble`), a guarda sozinha não prova nada —
  outro caminho pode trazer um índice não conferido. O sítio vai para a análise de fluxo de dados do item
  seguinte, que decide; se ela não provar o limite, fica "não resolvido". Típico: laço cujo fim confere o
  índice de novo e salta de volta para o bloco da tabela, depois da guarda.
- Sem guarda, aceita um índice limitado por máscara (`clrlwi`/`rlwinm ..., 31`/`andi.`) com `2^k` entradas.
- A avaliação começa antes do `cmplwi`, no início do bloco linear, parando numa instrução que escreva o
  índice ou uma de suas cópias `mr` (ou numa instrução desconhecida), sem nunca passar para antes de um
  alvo de desvio (`b`/`bc`/`bl` relativos: outro caminho poderia trazer outros valores nos registradores)
  nem do início da seção de código: o compilador costuma subir o
  `lis`/`addi` da tabela e a escala do índice (`rlwinm rI, rIdx, 1, 0, 30`) para antes da guarda.
- Tabelas relativas (M3): além de tabelas de palavras absolutas (`lwzx`), resolve tabelas de deslocamentos
  `lhzx rT, rTabela, rI` (índice escalado por 2 com `rlwinm` ou `add rI, rX, rX`) ou `lbzx rT, rTabela,
  rIdx`, opcionalmente `rlwinm rT, rT, s, ...`, seguidas de `add rT, rT, rBase` → `mtctr rT` → `bctr`, com
  `rBase` sendo a própria tabela ou outro endereço montado por `lis`/`addi`; rótulo = `rBase + (entrada <<
  s)`. Mesmos critérios: limite por `cmplwi`/máscara, todo rótulo alinhado a 4 dentro da seção de código,
  no máximo 4096 casos. Sem limite, o sítio continua na lista "sem guarda" abaixo, a menos que um dos próximos
  itens o resolva.
- Tabela logo após o `bctr` (M3, Tarefa 22): sem guarda nem máscara, uma tabela que começa em `bctr + 4` (ou
  depois de 1 a 3 bytes nulos de alinhamento) termina onde o código recomeça: no primeiro rótulo de caso ou alvo
  de desvio depois do `bctr`. O índice é o único registrador cujo carregamento indexado anda junto com ele
  (ambíguo = recusado), avaliado no bloco linear sem passar para antes de um alvo de desvio. Um alvo só conta como
  fim se algum desvio até ele vier de fora de `[bctr + 4, alvo)`: os bytes da própria tabela também são
  decodificados como instruções, e um deles pode parecer um `b`/`bc` para dentro da tabela, o que a encurtaria. Todo
  byte até o fim tem de ser entrada ou um dos menos de 4 bytes nulos de alinhamento; na dúvida, a tabela é recusada.
  Caso típico: o `switch` sobre um `enum` em `0x8235B7AC`, de palavras absolutas. Resíduo conhecido: só os desvios
  perdidos *para frente* são filtrados. Bytes da tabela que se decodifiquem como `b`/`bc` *para trás*, caindo dentro
  dela, ainda a encurtariam, e os índices finais cairiam em `__builtin_unreachable`. É raro: as entradas teriam de
  parecer `0x4A`/`0x4B` seguido de `0xFF 0xFF`, ou um `bc` com `0xFF 0xF?` na segunda metade.
- Limite que o compilador não escreveu (`resolve_trusted_switches`): a tabela é lida enquanto as entradas caem dentro da própria função.
  Toda entrada verdadeira cai, então o que se lê contém a tabela inteira; o que sobrar são casos que nunca acontecem. Sítios:
  `0x82615C18`, `0x8261F07C`, `0x826282C0` (função folha) e `0x82A1A6C4`. O índice é o registrador que a carga usa. Os que restam na
  lista "sem guarda" são chamadas por ponteiro.
- Limite num bloco anterior (`resolve_dominated_switches`, M3): um sítio sem guarda (ou com guarda juntada) dentro de uma função do
  `.pdata` cujo bloco linear só sabe calcular o alvo com um registrador (o índice) é resolvido se uma
  análise de fluxo de dados no grafo da função provar um limite superior sem sinal para esse registrador.
  O limite nasce na saída "dentro da faixa" de `cmplwi crN, rI, max` (o caminho que não salta de `bgt`/
  `bgtlr`, ou o salto de `ble`) e se perde em qualquer escrita no registrador, chamada, instrução
  desconhecida, na entrada da função, em todo desvio vindo de fora dela e nos rótulos de tabelas de fora
  dela ou descartadas; arestas: queda, desvios relativos e rótulos das tabelas já conhecidas. Só refinam o
  limite `cmplwi` (sem sinal) do próprio registrador, no mesmo campo CR do desvio, e o bit `gt` com a
  polaridade certa; `cmpwi`, `blt`/`bge`, outro campo CR ou outro registrador não refinam. Um `bctr` não
  resolvido sem carga indexada nem `lis` no seu bloco linear é tomado como chamada de cauda por ponteiro. A função inteira é recusada se tiver desvio absoluto,
  `bcctr` condicional ou outro salto indexado não resolvido alcançável. Depois de calcular os rótulos, a
  análise roda de novo com as arestas da nova tabela, e o limite tem de se manter (um caso que muda o
  índice e volta ao `switch` é recusado). Rótulos alinhados a 4 e dentro da função. O índice precisa ser o
  único registrador que torna o alvo calculável (ambíguo = recusado). Típico: um segundo
  `switch` sobre o mesmo índice de um primeiro, num bloco que é rótulo do primeiro. Os sítios do
  experimento conferidos com a ISO estão em "Sítios do experimento do M3" abaixo.
- Resultado na imagem TU1: **223 tabelas mantidas** (7 348 rótulos, até 440 casos), todas com rótulos em
  código; 159 delas são relativas (`lhzx`/`lbzx`). No M2 eram 222 encontradas e 221 mantidas (7 298 rótulos).

Funções folha (sem quadro de pilha) não têm entrada no `.pdata`, e a análise do XenonRecomp para no
`bctr` — os rótulos dos casos caíam "fora da função" (1 329 erros `Switch case ... jump outside function`
em 46 tabelas). `fit_switch_functions` deriva a extensão delas: início = alvo de `bl` mais próximo (ou a
primeira palavra não nula após a função anterior do `.pdata`), fim = primeiro alvo de `bl` após o último
rótulo, senão a próxima função do `.pdata` (descontando os 8 bytes de handler e o preenchimento). O
preenchimento também separa funções (M3): uma palavra nula logo após um desvio incondicional, sem desvio
anterior que salte além dela, sobe o início (a última abaixo da tabela) ou encerra a faixa (a primeira após o
último rótulo); a de baixo é ignorada se algum desvio depois dela voltar para antes dela. Sem isso a faixa engolia as funções minúsculas chamadas por ponteiro que vêm depois (ver
`0x82A12650` abaixo). A função de antes (M3, Tarefa 22): a análise do XenonRecomp segue um `b` para a frente
(chamada de cauda) e, partindo do alvo de `bl` logo abaixo da faixa, engoliria o começo dela; por isso essa função
também ganha limite explícito, `[alvo, início da faixa)`, quando termina num desvio incondicional logo antes da
faixa, salta para dentro dela e é uma função só: nenhum desvio incondicional antes do último sem um desvio para a
frente pendente além dele (a regra de fim de `discover_pointer_functions`). Senão o que vem entre as duas é outra
função, chamada por ponteiro, que o limite engoliria. Na TU1 (M2):
**38 funções folha**, gravadas em `work/analysis/functions.toml` e mescladas em `[main] functions` pela
etapa `recompile` (entradas escritas à mão em `recomp.toml` têm prioridade); 31 das 38 começam num alvo de
`bl`.

Verificações de segurança (`fit_switch_functions`): uma faixa derivada é rejeitada — e suas tabelas
descartadas — se sobrepõe outra faixa derivada ou uma entrada `functions` escrita à mão, se alguma chamada
(`bl`/`bcl`) cai estritamente dentro dela, ou se algum desvio vindo de fora dela cai no seu interior (sinal
de que engoliu outra função ou um final compartilhado). Na TU1: **0 faixas rejeitadas**. Tabelas cujos
rótulos saem da própria função do `.pdata` também são descartadas (não "consertadas").

Contagem na TU1 no M3, Tarefa 4 (a da Tarefa 22 vem logo abaixo): 224 tabelas encontradas (217 pela
varredura linear, 7 provadas pela
análise de fluxo de dados: `0x8294E434` e seis guardas juntadas por laços em `0x825DEBF4`, `0x825E6D64`,
`0x825E8EEC`, `0x829D94A4`, `0x829EA93C` e `0x829EDD14`, cada uma com o mesmo número de casos da guarda),
**223 mantidas**, 1 descartada (`0x8243C83C`), **41 funções folha** (eram 38: o preenchimento
separou três faixas que juntavam duas funções cada, em `0x82A18A68`, `0x82B14CB8` e `0x82B14FD0`), 0 faixas
rejeitadas, **3 254 funções só por ponteiro** (eram 3 253). Saída do `analyse.log`:

```
jump tables: 0 from XenonAnalyse + 217 from the LegacyRecomp scanner + 7 proven by the dataflow = 224 found: 223 kept (159 relative), 1 dropped, 41 leaf-function boundaries (0 rejected), 1 guarded bctr sites unresolved, 19 unguarded indexed bctr sites
pointer-only functions: 3254
```

Contagem atual na TU1 (M3, Tarefa 22, varredura `switch-scan-18`): 229 tabelas encontradas (222 pela varredura
linear, 7 pela análise de fluxo de dados), **228 mantidas** (159 relativas), 1 descartada, **46
funções folha** (0 rejeitadas), 1 sítio com guarda não resolvido, 14 sítios sem guarda (eram 19: a
regra da tabela logo após o `bctr` resolveu 5), **3 248 funções só por ponteiro** (os thunks de importação
deixaram de ser descobertos como funções). As salvaguardas da rodada de correção da Tarefa 22 (alvos vindos dos
bytes da tabela, janela que para em alvo de desvio, função de antes com uma função só) não mudaram nada na TU1:
`switch_tables.toml` e `functions.toml` saem idênticos aos da `switch-scan-17`. Saída do `analyse.log`:

```
jump tables: 0 from XenonAnalyse + 222 from the LegacyRecomp scanner + 7 proven by the dataflow = 229 found: 228 kept (159 relative), 1 dropped, 46 leaf-function boundaries (0 rejected), 1 guarded bctr sites unresolved, 14 unguarded indexed bctr sites
pointer-only functions: 3248
```

### Sítios do experimento do M3 (Tarefa 4)

Conferidos com a ISO (`install --force analyse`, mapa de funções do XenonRecomp gerado), sem nenhuma entrada
manual em `recomp.toml`:

| Sítio | Forma | Resultado |
|---|---|---|
| `0x82AB1528` (em `sub_82AB0C68`) | guarda invertida `cmplwi cr6, r11, 34` / `ble cr6, +8` / `b 0x82AB9A34`; tabela `lhzx` relativa a `0x82AB152C` | **coberto**: 35 casos, `r11`, padrão `0x82AB9A34` |
| `0x8294E434` (em `sub_8294DF28`) | segundo `switch` sobre `r9`, sem guarda no bloco; `r9` é limitado por `cmplwi cr6, r9, 14` + `bgt` antes do primeiro `switch` (`0x8294E3DC`, tabela `lbzx`), do qual este bloco (`0x8294E410`) é rótulo | **coberto**: 15 casos (`r9` ≤ 14 provado em todos os caminhos). O experimento estimou 17; a tabela de meias palavras em `0x82106F68` tem só 16 posições antes da tabela de bytes do primeiro `switch` (`0x82106F88`), e índices acima de 14 não chegam ao bloco |
| `0x82A12650`–`0x82A127F0` | `0x82A12650` é uma função folha com salto calculado (`0x82A12688`, 42 rótulos) chamada por ~300 `bl`; depois dela, separadas por palavras nulas, `0x82A126E0`, `0x82A126F0`, `0x82A12730`, `0x82A12768` e `0x82A127A8` (comparador passado a uma ordenação: `lis`/`addi` em `0x82A17A3C`). A faixa folha do M2 ia até `0x82A127F0` e engolia as cinco | **coberto**: `0x82A12650` (+`0x8C`) e `0x82A127A8` (+`0x48`, só por ponteiro) em `functions.toml`; as seis estão no mapa de funções do XenonRecomp (as quatro sem referência achada são criadas pela análise de lacunas dele) |

Com o build refeito, `legacyrecomp run -- --headless --trace-imports` continua saindo com **código 3** em
`VdInitializeEngines` (chamado de `0x82446210`), como no fim do M2: nenhuma regressão.

### Pendências para revisão humana (Ghidra + XEXLoaderWV)

Listadas também em `work/logs/analyse.log` a cada execução. Para ver a forma de um sítio:
`python3 -I tools/site_window.py <dump.bin> <endereço> [antes] [depois]` (dump de `legacyrecomp inspect
--dump-image`) imprime no máximo 64 instruções decodificadas em volta do endereço, nunca bytes.

| Endereço do `bctr` | Situação | O que verificar |
|---|---|---|
| `0x8243C83C` | descartada: índice limitado por `clrlwi ..., 26` (64 entradas), mas parte dos rótulos cai na função seguinte (`0x8243C9B0`) | o número real de casos (a tabela de bytes em `0x8202F558` provavelmente tem menos de 64 entradas válidas); depois, `[[switch]]` manual |
| `0x826796FC` | guarda `cmpw` com sinal: muito provavelmente chamada virtual num vetor 2D, não `switch` | confirmar que não é tabela |
| `0x82615C18`, `0x8261F07C`, `0x826282C0`, `0x8265827C`, `0x826582B4`, `0x826A6818`, `0x826A6910`, `0x826F92B4`, `0x82787348`, `0x82787370`, `0x82787398`, `0x82A1A6C4`, `0x82B1AA00`, `0x82B1CA68` (14; `0x8294E434` e `0x82AB1528` saíram da lista no M3; `0x8235B7AC`, `0x82366274`, `0x82366544`, `0x825495A0` e `0x82549798` saíram na Tarefa 22 do M3: a tabela fica logo depois do `bctr` e termina onde o código recomeça, regra "tabela em linha" de `src/pipeline/switch_scan.cpp`; `0x8235B7AC` tem 30 entradas absolutas, de `0x8235B7B0` a `0x8235B827`, e o primeiro caso em `0x8235B828`; a faixa folha da tabela de `0x82366544` começa em `0x82366530` (+`0x10C`), e a função de `0x82366518` (+`0x18`), alvo de `bl` que salta para ela, ganhou limite próprio para que a análise do XenonRecomp não engula o `switch`) | sem guarda nem máscara, com carga indexada de endereço montado por `lis` | separar `switch` sem limite (ex.: `0x8235B7AC` e `0x82A1A6C4`, tabelas de deslocamentos de código) de chamadas por vetor de ponteiros (ex.: `0x82787348`, `0x82B1AA00`); para os `switch`, achar o número de casos e escrever `[[switch]]` manual |

## Desvios condicionais para fora da função

O XenonRecomp só traduz um desvio para fora da função quando é incondicional (`b` vira chamada + `return`);
um desvio condicional (`bc`, `bdz`, ...) para fora vira `goto loc_X` sem rótulo, e o C++ gerado **não compila**
(a etapa `recompile` não vê isso: só o `build` pega). Na TU1 o primeiro build completo (`ninja -k 0`, todos os
215 arquivos) deu **um único** erro desse tipo:

| Função | `.pdata` | Corrigida | Evidência |
|---|---|---|---|
| `0x82814AE8` | tamanho `0x29C` (até `0x82814D84`, exclusivo) | `0x2A0` em `[main] functions` | `switch` em cadeia de `bdz` (`mtctr` + 7 `bdz`) em `0x82814B3C`–`0x82814B54`; os dois últimos casos (`0x82814B50`, `0x82814B54`) saltam para `0x82814D84`, a palavra nula de preenchimento logo após o `b` final da função e antes de `0x82814D88` (`mflr r12`, início da próxima). É o alvo "inalcançável" que o compilador gera para casos impossíveis. |

Com a função estendida em 4 bytes o XenonRecomp emite o rótulo `loc_82814D84` (a palavra nula não gera
código, e cair nela retorna da função; no hardware seria instrução ilegal). Confirmado pelo build: 0 erros.
Pendência para revisão humana: confirmar no Ghidra que os casos 6 e 7 são de fato impossíveis.

## Resultado do XenonRecomp

Com esta configuração o XenonRecomp termina com código 0 e **nenhuma linha `ERROR:`** (a etapa `recompile`
falha se houver qualquer uma, porque o XenonRecomp sai com 0 mesmo quando gera código errado, p.ex. um caso
de `switch` fora da função vira `return;`): `PPC_IMAGE_BASE 0x82000000`,
`PPC_IMAGE_SIZE 0x32D0000`, `PPC_CODE_BASE 0x82200000`, `PPC_CODE_SIZE 0x96428C`; 219 arquivos
(215 `ppc_recomp.*.cpp`, ~162 MB), 55 343 símbolos (459 importações `__imp__*`), 221 `switch`.

### Instruções que o XenonRecomp não reconhecia (M2, Tarefas 2 a 7)

Contagens de `python3 -I tools/recomp_warnings.py work/logs/recompile.log` (só contagens; endereços apenas
dos sites float16_4). Cada aviso deixava a função afetada incompleta no C++ gerado.

| Momento | "Unrecognized instruction" | Mnemônicos | "Unexpected float16_4 pack" |
|---|---|---|---|
| M1, XenonRecomp `ddd128b` sem patches | 3 279 | `bdzf` 754, `stfsu` 507, `lfsu` 350, `vsel128` 253, `lhzu` 219, `sthu` 211, `eqv` 94, `subfze` 65, `bso` 65, `lfsux` 63, ... | 20 |
| Depois das Tarefas 2 a 5 (patches 0001 a 0003) | 683 | 37 (tabela abaixo) | 20 |
| Depois da Tarefa 7 (patches 0001 a 0010) | **0** | — | **0** |

Os 683 do início da Tarefa 7, por mnemônico: `vmaxuh` 60, `addc` 48, `addme` 48, `vpkswss128` 48, `vslo128` 48,
`lhzux` 47, `vadduhs` 42, `vcfpuxws128` 40, `vminuh` 40, `vpkuwum128` 35, `sthux` 23, `stfdu` 21, `vsl` 18,
`vpkuwus128` 17, `vcmpequh` 16, `mulhd` 14, `lbzux` 10, `lfdu` 9, `lwzux` 9, `stbux` 9, `vpkuhum128` 8,
`vpkuhus128` 8, `bns` 6, `lfdux` 6, `lhbrx` 6, `stdux` 6, `vctuxs` 6, `vnor128` 5, `vsubuws` 5, `lhau` 4,
`lvehx` 4, `vcmpgtuw` 4, `vslh` 4, `ldux` 3, `vrlw128` 3, `bdnzt` 2, `vavguw` 1. Todos foram implementados
(nenhum ficou de fora da cauda longa); ver ADR 0004, M7.

Sites `vpkd3d128` FLOAT16_4 (classificados por `python3 -I tools/vpkd3d_sites.py <dump> --log
work/logs/recompile.log`, que imprime só os campos decodificados): todos os 20 são `pack=3 shift=0`, em
0x82467584, 0x824675F8, 0x82467624, 0x82467650, 0x8246770C, 0x82467710, 0x82467714, 0x82467728, 0x82467734,
0x824677B0, 0x82467CEC, 0x82467FB4, 0x82467FE0, 0x82467FF0, 0x82468004, 0x8246801C, 0x8246802C, 0x82468058,
0x8246806C e 0x82468110 (todos entre 0x82467584 e 0x82468110). Pela tabela do Xenia, `pack=3` com shift 0 grava `XY` e
`ZW` nas palavras z e w de vD, como `pack=2`; o patch 0010 implementa a tabela inteira. Confirmado por: execução
da ferramenta sobre a imagem carregada (Tarefa 7); revisão no Ghidra não feita.

Com os patches, a recompilação termina sem nenhuma linha de aviso além do contador (`unrecognized
instructions: 0`).

## Texturas de fonte e carregamento de imagens (M3, Tarefa 22)

Achados com a vigia de escrita (`--watch-guest`, `docs/development.md`) e `tools/func_profile.py`; só endereços e
contagens. Nada disso vai para o `recomp.toml`.

| Endereço | Papel provável | Evidência |
|---|---|---|
| `0x828F08D8` | carregador de imagem estilo D3DX: aloca a textura (via `0x82424F08` → `MmAllocatePhysicalMemoryEx`) e converte o formato | vigia: alocações `0xFD1B2000+0x40000` e `0xFEC6C000+0x10000`; perfil: 502 instruções, chama `0x828EB3F0` → `0x82927E08` |
| `0x82927E08` | despacho da conversão de formato | perfil: 106 instruções, 13 chamadas diferentes (uma por formato) |
| `0x82925168` | conversão por cópia direta | chama `memcpy` (`0x828AEBB0`); vigia: 874 escritas não nulas na textura de 128×128 |
| `0x82925430` → `0x82929C58` | conversão por ponto flutuante | perfil de `0x82929C58`: 55 ops de ponto flutuante; vigia: 8192 escritas, todas zero, na outra textura |
| `0x828AEBB0` | `memcpy` da CRT | 1 550 chamadas; perfil: `ld`/`std`, `dcbt`/`dcbtst` |
| `0x826529A0` ← `0x82205DC8` | o jogo lê a textura carregada **pela vista `0xC0`** (ela foi alocada e preenchida pela `0xE0`) e depois a libera | vigia `:rw`: 24 576 e 64 630 leituras na vista `0xC0`, nenhuma na `0xE0`; `host free` das duas alocações. Motivo do espelhamento das vistas (ADR 0005 M14) |
| `0x826522B0` ← `0x822EB800` ← `0x822EB770` | o jogo cria a textura `k_8` final nas mesmas páginas e a preenche | vigia: alocações `0xFEC74000+0x8000` e `0xFD1E7000+0xB000`, depois 8192 e 24 320 escritas, todas zero |
| `0x82446808` → `0x82439308` | aloca a região de 2 MiB em `0xBFDF0000` (buffer de comandos do D3D) | vigia: `host zero`; o vertex shader `CB7E…` chega por `IM_LOAD_IMMEDIATE` dentro dela |
