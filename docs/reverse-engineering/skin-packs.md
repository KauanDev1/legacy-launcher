<!-- SPDX-License-Identifier: MIT -->
# Pacotes de skins do jogo (conteúdo baixável)

Achados de 2026-12-23, com o jogo (TU1) rodando no runtime e o trace de importações. Só nomes, campos e valores; nenhum
dado do jogo. **(fato)** foi observado; **(palpite)** não foi conferido.

## Como o jogo procura os pacotes

- **(fato)** `XamContentCreateEnumerator(usuário 0, dispositivo 0, tipo 2 = marketplace, …)` ao entrar em **Jogar**, depois
  `XamEnumerate`. Cada item é aberto com `XamContentCreateEx` (modo `OPEN_EXISTING`), lido e fechado.
- **(fato)** O jogo lista a raiz do pacote e lê **todo** arquivo que está nela como um PCK: um arquivo de texto lá dentro
  derrubou o jogo (`SIGSEGV` no convidado). Só o nosso `Skins.pck` vai no pacote, e cada PNG é revalidado antes de entrar.
- **(fato)** O nome de exibição do `XCONTENT_DATA` é o nome da aba na tela **Alterar Skin**.
- **(fato)** Nada de licença por pacote apareceu no trace além de `XamContentGetLicenseMask` no começo; a licença completa
  que o `XamContentCreateEx` já devolvia bastou.
- **(fato)** O executável tem os literais `dlcskin%08d.png`, `DISPLAYNAME`, `THEMENAME`, `FREE`, `CREDIT`, `CAPEPATH`, `BOX`;
  não tem `.pck` nem `XMLVERSION`.

## Formato PCK que o jogo aceitou

Big-endian. `string` = `u32` tamanho em unidades UTF-16, as unidades, `u32` zero.

| Parte | Campos |
|---|---|
| Cabeçalho | `u32` versão = **3** |
| Nomes de propriedades | `u32` quantidade; para cada: `u32` índice, `string` |
| Tabela de arquivos | `u32` quantidade; para cada: `u32` tamanho, `u32` tipo (0 = skin), `string` nome |
| Conteúdo | para cada arquivo, na ordem: `u32` quantidade de propriedades; para cada: `u32` índice do nome, `string` valor; depois os bytes |

Skins: nome `dlcskin%08d.png` (o número é o id que o jogo grava como escolha), PNG 64x32, propriedades `DISPLAYNAME` e
`FREE` = `1`. **(palpite)** `THEMENAME`, `CAPEPATH` e `BOX` servem a tema, capa e peças extras; não são usados.

## Na tela Alterar Skin

- **(fato)** O foco começa na skin (moldura amarela). Para trocar de pacote: baixo (abas), direita/esquerda, **cima** (volta à
  skin) e A. Com o foco nas abas, A não faz nada.
- **(fato)** A escolha é gravada em `profile.bin` e continua depois de reiniciar; a tela abre já no pacote da skin escolhida.
- **(fato)** A skin importada aparece no braço em primeira pessoa e no boneco do inventário, também num mundo aberto sem
  passar pela tela de skins.
- **(fato)** Apagada a skin escolhida, o jogo abre na skin padrão, sem erro.
- **(fato)** O mouse não clica nesta tela (nem nas abas nem na skin): `guest_menu` não a cobre. Teclado e controle funcionam.
