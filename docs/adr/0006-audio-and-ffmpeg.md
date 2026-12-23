<!-- SPDX-License-Identifier: MIT -->
# ADR 0006: Áudio, e XMA pelo FFmpeg do sistema

- Data: 2026-12-23
- Estado: aceita (licença do decodificador decidida pelo responsável do projeto; o desenho é do agente)

## Contexto

O jogo mistura o próprio som (XAudio2 e XACT ligados estaticamente no executável) e o entrega ao "driver de
render" do kernel; os sons guardados são XMA2, decodificados no console por hardware dedicado. Sem emular os dois,
o jogo fica mudo.

O projeto é MIT e nunca distribui decodificador. O FFmpeg é LGPL (ou GPL, conforme a compilação de cada
distribuição), e o AppImage não pode exigir que ele esteja instalado. Além disso, o jogo é compilado na máquina do
usuário pelo template, não na máquina que construiu o launcher.

## Decisão

1. **Carregamento em tempo de execução, sem ligação.** `src/runtime/audio/ffmpeg_decoder.cpp` usa só a API pública
   do libavcodec, com todas as funções resolvidas por `dlopen`/`dlsym`. Nada do FFmpeg é ligado, incluído nos
   pacotes ou copiado para o repositório.
2. **Compilado pelo template, na máquina do usuário.** O arquivo vai nos recursos (`runtime/src/`) e o template o
   compila contra os cabeçalhos do FFmpeg daquela máquina, se houver (`-idirafter`, para que a toolchain zig do
   AppImage continue usando os próprios cabeçalhos da libc). Sem cabeçalhos, compila uma versão que só responde
   "indisponível". Assim o layout das estruturas é sempre o da biblioteca instalada e o AppImage não depende do
   FFmpeg.
3. **Versões.** O binário carrega `libavcodec.so.<major dos cabeçalhos>` e confere `avcodec_version()`. Suporta
   libavcodec 58 ou mais novo (o `ch_layout` do libavutil 57.24 quando existe, os campos antigos antes); só o 63
   (FFmpeg 9.0) foi testado. A impressão digital da etapa `build` inclui a major dos cabeçalhos
   (`version_major.h`), então `legacyrecomp install` reconstrói o jogo depois de uma troca de major.
4. **Falta não é erro.** Sem cabeçalhos, sem a biblioteca ou sem o decodificador `wmapro`, o jogo roda com um único
   aviso ("the game's compressed (XMA) sounds are silent: ...") dizendo o que falta. Os contextos XMA continuam
   sendo consumidos (em silêncio), para que o motor de áudio do jogo ande; o que o jogo misturar em PCM continua
   saindo.
5. **Um quadro XMA por vez, pelo decodificador WMA Pro.** O hardware anda pelo fluxo quadro a quadro (posição em
   bits, buffers trocados em voo, laços), e o decodificador `xma2` do FFmpeg trabalha por pacote, com filas
   internas. Um quadro XMA é um quadro WMA Pro de 512 amostras com os `decode_flags` `0x10D6`, e o formato de
   pacote do WMA Pro é público: o nosso código percorre os pacotes XMA (`xma_stream.cpp`), e cada quadro vai num
   pacote WMA Pro próprio (`wmapro_packet.cpp`, `block_align` 4095 para o prefixo de tamanho continuar com 15 bits)
   para o `wmapro`.
6. **Saída pelo SDL2** (já é dependência). Sem janela não há dispositivo; o driver corre igual.

## Consequências

- Conferido com os dados do jogo: faixas de música e efeitos dos wave banks decodificados por este caminho têm
  exatamente o número de amostras que o banco declara e batem com o decodificador `xma2` do próprio FFmpeg (SNR de
  116 dB numa faixa de 260 s); a mistura gravada pelo jogo bate amostra a amostra com a faixa de origem.
- Dependência opcional nova para quem compila: os cabeçalhos do FFmpeg (no Debian/Ubuntu, `libavcodec-dev`; no
  Arch, o pacote `ffmpeg`). Instalar o FFmpeg depois exige `legacyrecomp install` de novo se a major mudou ou se os
  cabeçalhos não existiam.
- O quadro aparado pelo próprio cabeçalho (`trim_start`/`trim_end`), que o `wmapro` aplica e o XMA não, sairia
  curto e é completado com silêncio no fim. Não apareceu nas faixas conferidas.
- Licença: o FFmpeg é usado pela sua ABI pública, instalado pelo usuário; o projeto continua MIT e não
  redistribui nada dele.
- Se o custo estiver errado (uma versão do FFmpeg passar a recusar os pacotes de um quadro), o sintoma é `failed=`
  no resumo `[audio] xma:` e silêncio; a alternativa é alimentar o `xma2` com um quadro por pacote.
