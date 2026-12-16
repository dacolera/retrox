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
  | `0x` (16 bits LE) em `A` par | `UINT16_BE` em `A ^ 2` |
  | `X` (32 bits LE) em `A` alinhado | `UINT32_BE` em `A` |
  | `W` (24 bits) em `A % 4` igual a 0 ou 1 | `UINT24_BE` em `(A + 2) ^ 3` |

  Os prefixos big-endian do RA (`I`, `J`, `G`) trocam para LE nos mesmos endereços, e uma leitura desalinhada que cruza palavra é recusada. A tradução foi conferida com as Code Notes do Super Mario 64: o nível em `0x8032DDF8`, o HP em `0x8033B21E` e as moedas e estrelas do HUD em `0x8033B262` e `0x8033B264` batem com os símbolos conhecidos. Um teste também compara byte a byte, em todos os alinhamentos, a leitura do RA com a leitura traduzida.
- **Ponteiros** (`I:` AddAddress, com a máscara `& 0x1fffffff` no N64) ainda não são suportados pela DSL.
- O core Pandora (N64) e o Atlas (SNES) do playtendo ainda não existem; quando existirem, as regiões acima entram por um adapter (`IMemoryMap`), sem mudar o `playtendo::ICore`.
