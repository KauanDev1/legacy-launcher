# XDBF: os textos que o jogo registra no console

O XEX traz um recurso com o nome do título em hexadecimal (`584111F7`), que o console lia para saber os nomes dos placares, das
conquistas e afins. Lido por `src/runtime/kernel/title_strings.cpp`; quem pede é `XamReadString` (tela Classificações).
Tudo em big-endian. Conferido no recurso deste jogo: 51 entradas, 9 tabelas de texto com 295 textos cada.

| Posição | Tamanho | O que é |
|---|---|---|
| 0 | 4 | `XDBF` |
| 4 | 4 | versão (0x10000) |
| 8 | 4 | entradas que cabem na tabela |
| 12 | 4 | entradas usadas |
| 16 | 4 | blocos livres que cabem |
| 20 | 4 | blocos livres usados |
| 24 | 18 × cabem | entradas: seção (u16), número (u64), posição (u32, contada do fim das tabelas), tamanho (u32) |
| depois | 8 × cabem | blocos livres |

As entradas da seção 3 são as tabelas de texto, e o número é o idioma (o mesmo de `XGetLanguage`: 1 inglês, 9 português).
Cada tabela: `XSTR`, versão (u32), tamanho (u32), quantidade (u16) e, para cada texto, número (u16), tamanho (u16) e os bytes
em UTF-8. Os números não vêm em ordem.
