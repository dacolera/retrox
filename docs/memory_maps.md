# Mapas de memória canônicos

Os endereços do `campaign.json` são lógicos: cada core expõe as regiões abaixo em
`get_memory_regions()` e o pipeline do RetroAchievements converte para elas.
`UINT16`/`UINT32` sem sufixo seguem a ordem nativa da região.

| Sistema | Região | Endereço lógico | Ordem | Endereço no RetroAchievements |
|---|---|---|---|---|
| DUMMY | WRAM | `0x0000-0x07FF` | LE | (não existe no RA) |
| DUMMY | SRAM | `0x6000-0x60FF` | LE | (não existe no RA) |
| NES | RAM interna | `0x0000-0x07FF` | LE | `0x0000-0x1FFF` (espelhos dobrados com `& 0x7FF`) |
| NES | SRAM do cartucho | `0x6000-0x7FFF` | LE | `0x6000-0x7FFF` |
| SNES | WRAM | `0x7E0000-0x7FFFFF` | LE | `0x000000-0x01FFFF` (soma `0x7E0000`) |
| SNES | SRAM | a definir | LE | `0x020000+` (ainda recusado pelo conversor) |
| N64 | RDRAM | `0x000000-0x7FFFFF` | BE | byte RA `A` = byte real `A ^ 3` (ver abaixo) |

Observações:

- **N64:** o RA enxerga a RDRAM do jeito que o mupen64plus a guarda na memória do PC, em palavras de 32 bits little-endian. Já o retrox usa a ordem do console (big-endian), que é a natural para o Pandora. O conversor traduz cada leitura assim:

  | Leitura no RA | No retrox |
  |---|---|
  | 8 bits, bits ou nibbles em `A` | o mesmo tipo em `A ^ 3` |
  | `0x` (16 bits LE) em `A % 4` de 0 a 2 | `UINT16_BE` em `(A + 1) ^ 3` |
  | `W` (24 bits) em `A % 4` igual a 0 ou 1 | `UINT24_BE` em `(A + 2) ^ 3` |
  | `X` (32 bits LE) em `A` alinhado | `UINT32_BE` em `A` |

  A regra geral: uma leitura de n bytes em `A` vira big-endian em `(A + n - 1) ^ 3`, desde que não cruze a palavra (`A % 4 + n <= 4`). Os prefixos big-endian do RA (`I`, `J`, `G`) trocam para LE nos mesmos endereços, e só a leitura que cruza palavra é recusada. A tradução foi conferida com as Code Notes do Super Mario 64: o nível em `0x8032DDF8`, o HP em `0x8033B21E` e as moedas e estrelas do HUD em `0x8033B262` e `0x8033B264` batem com os símbolos conhecidos. Um teste também compara byte a byte, em todos os alinhamentos, a leitura do RA com a leitura traduzida.
- **Ponteiros** (`I:` AddAddress): o valor lido no endereço do ponteiro é somado ao offset da condição seguinte. No N64 o ponteiro costuma vir mascarado (`& 0x1fffffff`) ou lido com 24 bits (`W`), o que dá o endereço físico na RDRAM. Como as structs do jogo são alinhadas em 4 bytes, `(ponteiro + offset) ^ 3` é igual a `ponteiro + (offset ^ 3)`. Por isso o offset é traduzido com a mesma tabela acima e o ponteiro é somado em execução. Conferido com o objeto estrela do Super Mario 64: o offset RA `+0x18B` vira `+0x188`, o byte alto de `oBehParams` (ID da estrela); `+0x20C` é o ponteiro de comportamento e `+0x14C` é o `oAction`.
- **SNES com ponteiros:** os endereços do RA são relativos à WRAM, então offset depois de `I:` ganha `0x7E0000` como qualquer endereço.
- O core Pandora (N64) e o Atlas (SNES) do playtendo ainda não existem; quando existirem, as regiões acima entram por um adapter (`IMemoryMap`), sem mudar o `playtendo::ICore`.
