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
| N64 | RDRAM | `0x000000-0x7FFFFF` | BE | mesmo offset |

Observações:

- **N64:** o RA expõe a RDRAM na ordem de bytes do console. Um `0x` (16 bits sem letra) do RA continua `UINT16_LE` sobre esses bytes; os prefixos `I`/`J`/`G` viram `*_BE`. O conversor mantém a semântica exata do RA, sem "corrigir" endianness.
- **Ponteiros** (`I:` AddAddress, com a máscara `& 0x1fffffff` no N64) ainda não são suportados pela DSL.
- O core Pandora (N64) e o Atlas (SNES) do playtendo ainda não existem; quando existirem, as regiões acima entram por um adapter (`IMemoryMap`), sem mudar o `playtendo::ICore`.
