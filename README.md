# retrox

Quest Engine narrativo multi-sistema: em vez de escolher ROMs numa lista, o jogador
segue **jornadas temáticas**. Cada etapa começa num momento icônico de um jogo (save
state curado), apresenta contexto em narração e legenda, vigia o objetivo direto na
RAM do sistema emulado e, na vitória, troca para a próxima etapa, que pode ser de
outro console.

Projeto open source, para PC (Studio Mode) e PS5 com jailbreak (homebrew). Os cores de
NES, SNES e N64 vêm do [playtendo](https://github.com/dacolera/playtendo) (Vega, Atlas
e Pandora), que ainda está em desenvolvimento. O motor completo roda sobre um Dummy core
e, quando o playtendo está disponível, sobre o Vega (NES) de verdade.

## Estado atual

| Módulo | Situação |
|---|---|
| `src/core_abi/iretro_core.hpp` | Contrato `IRetroCore`: ciclo de vida, save state, regiões de memória, leitura e escrita de RAM |
| `src/cores/dummy` | Core de teste determinístico (chefe, jogador, arma, pontuação) |
| `src/cores/playtendo` | Ponte para os cores do playtendo: adapter `ICore` → `IRetroCore`, RAM pela extensão `IMemoryMap` e `rom_sha1` pelo `hash_scanner`. Hoje: Vega (NES) |
| `src/quest_engine/memory_watcher` | Regras por quadro com a semântica do rcheevos: comparações, delta/prior, BCD, invert, bits e nibbles, hits, fontes com aritmética, ponteiros, AddHits/SubHits, ResetNextIf, AND/OR_NEXT, grupos alternativos, pausa e locks; não aloca no quadro |
| `src/quest_engine/campaign` | Loader do `campaign.json` com erros que apontam o campo exato |
| `src/quest_engine/quest_director` | Máquina de estados Preload → Briefing → ActivePlay → InstantRetry → VictoryTransition → Complete, com pré-carga da etapa seguinte |
| `quest_run` | Runner headless com script de entradas; acha as ROMs por `rom_sha1` com `--rom-dir` |
| `quest_baker` | Refaz os save states a partir dos replays (`--verify` confere bit a bit) e calcula o `rom_sha1` de uma ROM (`--hash`) |
| `src/quest_engine/rom_library` | Biblioteca de ROMs: pastas do usuário, ROMs soltas ou em `.zip`, com cache em disco |
| `quest_play` | Janela de jogo (SDL2): joga a campanha com briefing, contador de falhas e tempo, reinício instantâneo, dicas, vitória e resumo final |
| `quest_studio` | Studio Mode no PC (SDL2): joga a etapa, aplica os teleportes e grava o save state e o replay, conferidos bit a bit |
| `tools/ra-campaign-generator` | Busca no RA com cache, parser determinístico de MemAddr e leaderboards, filtro de Code Notes, validação por schema |
| Vulkan, mixer de narração, LLM, TTS | Fase 2 |

## Build e testes

```sh
# C++20: GCC 10+, Clang 14+ ou o Zig como toolchain (o mesmo do playtendo).
# Com o playtendo em ../playtendo, os cores reais entram sozinhos; em outro
# lugar, -DRETROX_PLAYTENDO_DIR=/caminho. Sem ele, só o Dummy core.
CXX=~/.local/bin/zig-c++ cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure

./build/quest_run campaigns/pilot_dummy/campaign.json --script tests/data/pilot_dummy.inputs
```

### ROMs, replays e save states

ROMs nunca entram no repositório. A etapa guarda só o `rom_sha1`, e os executáveis procuram nas pastas passadas em `--rom-dir`, inclusive dentro de `.zip`, como na biblioteca do LaunchBox:

- **A busca:** a pasta é varrida recursivamente, e o hash usa a normalização do core (no NES, sem o header iNES). Por isso um dump com ou sem header acha a mesma etapa.
- **O cache:** a primeira varredura guarda os hashes em `~/.cache/retrox/romlib.tsv`, e as seguintes só recalculam o que mudou. Numa biblioteca com cerca de 1.960 ROMs de NES, a primeira busca levou cerca de 5 s e a seguinte, 0,1 s.
- **Zips grandes:** de cada zip, só o diretório central é lido. Uma pasta de PS2 com terabytes não pesa na busca.

O save state de uma etapa sai de um **replay**: as entradas desde o power-on, mais os `poke` de teleporte, no mesmo formato dos scripts do `quest_run`. Quando o formato de estado de um core muda, o `quest_baker` refaz os estados; com `--verify`, prova que o estado em disco é exatamente o que o replay produz.

O repositório guarda só os replays (`states/*.replay`). Um save state carrega memória do jogo (no NES, até a CHR-RAM copiada da ROM), então os `.state` ficam fora do git e cada um refaz os seus com o `quest_baker`.

```sh
./build/quest_baker --hash "roms/nes/Megaman II (U) [!].zip" --system NES   # rom_sha1 para a campanha
./build/quest_run campanha.json --rom-dir /caminho/das/roms
./build/quest_baker campanha.json --rom-dir /caminho/das/roms --verify

```

### Jogar uma campanha

A `quest_play` joga a campanha inteira numa janela, etapa por etapa:

1. **Briefing:** um cartão com o título e a narração da etapa. Qualquer botão do controle, ou Enter, começa.
2. **Jogo:** no topo aparecem a etapa, as falhas e o tempo que resta. Uma falha recomeça a etapa na hora, do ponto de partida, e depois de 3 falhas aparece a dica da etapa.
3. **Vitória e resumo:** a vitória mostra o texto da etapa e o tempo gasto, e no fim vem o resumo da campanha.

Uma etapa que não pode rodar, por falta de core ou de ROM, mostra o motivo quando a campanha chega nela. As etapas anteriores continuam jogáveis.

```sh
cmake --build build-studio --target quest_play
./build-studio/quest_play campaigns/pilot_nintendo_bosses/campaign.json \
    --rom-dir /caminho/das/roms --fill 50
```

Os controles são os mesmos do Studio. P pausa e Esc sai. No controle, os botões seguem a posição do controle do Super Nintendo, como nos emuladores: o A do NES (no Mega Man, pular) é o botão da direita, e o B (atirar) é o de baixo. O controle funciona mesmo com a janela fora de foco.

### Studio Mode

O `quest_studio` é a janela onde se captura o ponto de partida de cada etapa:

1. Joga-se do power-on até o ponto de partida. Os teleportes da etapa (`studio_teleport_hints`, com F1) encurtam o caminho, e entram no replay como `poke`.
2. Com F5, o Studio refaz o replay num core novo e só grava se o resultado for idêntico, bit a bit, ao estado ao vivo. Um estado que não se reproduz nunca chega à campanha.

Errou ou morreu no caminho? Segure R (ou o gatilho L2) para voltar no tempo, até 10 minutos. O trecho desfeito sai do replay, então o estado continua reproduzível.

O título da janela mostra o quadro e o estado das regras da etapa. Ligadas com F6, elas indicam se o ponto escolhido já conta como vitória ou falha.

```sh
cmake -S . -B build-studio -G Ninja -DRETROX_BUILD_STUDIO=ON   # usa o SDL2 do sistema ou compila o 2.32.10
cmake --build build-studio --target quest_studio
./build-studio/quest_studio campaigns/pilot_nintendo_bosses/campaign.json \
    --stage nes_megaman2_quickman --rom-dir /caminho/das/roms
```

| Tecla | Ação | Tecla | Ação |
|---|---|---|---|
| Setas | Direcional | Z / X | B / A |
| A / S | Y / X | Q / W | L / R |
| Enter / Backspace | Start / Select | Espaço / N | Pausa / avança 1 quadro |
| Tab (segurar) | Acelera 4x | F1 | Aplica os teleportes |
| F5 / F9 | Salva / carrega a etapa | F6 | Liga as regras neste quadro |
| F8 | Volta ao power-on | Esc | Sai |
| R (segurar) | Volta no tempo (L2 no controle) | | |

Com `--load`, o Studio abre já no ponto salvo da etapa (como o F9), para continuar uma captura. O replay salvo pode ser um atalho escrito à mão, com `poke`, e o `quest_baker` gera o estado dele. A janela abre centralizada na tela principal. Com `--fill 50`, a altura ocupa 50% da tela, mantendo a proporção da imagem; `--display N` escolhe outra tela.

Detalhes do controle e do áudio:

- **Controle:** um controle de videogame também funciona. Um botão ou eixo só conta depois de ser visto solto uma vez, então um dispositivo com eixo preso no extremo não suja o replay. Com `--pad N|none`, escolhe-se o controle.
- **Áudio e telas:** o SDL2 compilado pelo CMake usa os headers que achar no sistema. Sem `libasound2-dev`, sai sem som. Sem `libxrandr-dev` e `libxinerama-dev`, vê vários monitores como uma tela só e não centraliza a janela. Em ambos os casos o Studio funciona assim mesmo. No Ubuntu 20.04, os quatro pacotes abaixo bastam, sem tocar em outras bibliotecas:

  ```sh
  sudo apt install libasound2-dev libxrandr-dev libxinerama-dev libxcursor-dev libxss-dev
  ```

```sh
# Pipeline Python (3.10+)
cd tools/ra-campaign-generator
python3.10 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/pytest
```

## Regras de uma etapa

As regras ficam no bloco `rules` de cada etapa. O formato está em
[`schema/campaign.schema.json`](schema/campaign.schema.json), que o C++ e o Python seguem.

- `win_conditions`: todas verdadeiras (E). Se houver `win_alt_groups`, pelo menos um grupo inteiro também.
- `fail_conditions`: qualquer uma verdadeira (OU) reinicia a etapa na hora.
- `pause_conditions`: qualquer uma verdadeira congela a avaliação no quadro.
- `memory_locks`: valores reescritos na RAM a cada quadro (restrições de desafio).
- `time_limit_seconds`: tempo esgotado conta como falha.

Uma condição tem forma curta (`address`, `type`, `op`, `value`) e forma estendida:

- `mod`: `delta` (quadro anterior) ou `prior` (último valor diferente);
- `bcd` e `invert`;
- `rhs`: outro endereço do lado direito;
- `lhs_value`: constante do lado esquerdo;
- `hits`: precisa ficar verdadeira por N quadros;
- `flag`: `ADD_SOURCE`, `SUB_SOURCE`, `AND_NEXT`, `OR_NEXT`, `ADD_ADDRESS`, `ADD_HITS`, `SUB_HITS` ou `RESET_NEXT_IF`.

As três famílias de flag seguem a semântica do rcheevos:

- **Ponteiros (`ADD_ADDRESS`):** a condição lê um valor que é somado aos endereços da condição seguinte, que passam a ser offsets. Vários `ADD_ADDRESS` em sequência seguem uma cadeia de ponteiros.
- **Aritmética:** `ADD_SOURCE`, `SUB_SOURCE` e `ADD_ADDRESS` aceitam `op` aritmético (`MULTIPLY`, `DIVIDE`, `BITWISE_AND`, `BITWISE_XOR`, `MODULO`, `ADD`, `SUBTRACT`) com `value` ou `rhs`. É assim que o N64 aplica a máscara `& 0x1FFFFFFF` num ponteiro.
- **Hits somados (`ADD_HITS`, `SUB_HITS`):** somam ou subtraem os hits da condição no total da próxima condição final que tenha `hits`.
- **`RESET_NEXT_IF`:** quando verdadeira, zera os hits da próxima condição e a torna falsa no quadro, sem reiniciar a etapa. O efeito atravessa elos `AND_NEXT`/`OR_NEXT` e para no primeiro `ADD_HITS`/`SUB_HITS` ou na condição final.
- **Hits em qualquer comparação:** inclusive nos elos `AND_NEXT`/`OR_NEXT`, onde `hits: 1` trava o elo em verdadeiro depois do primeiro quadro.
- **Aritmética sem sinal:** a soma de fontes é um inteiro de 32 bits sem sinal, com volta, e a comparação também. Por exemplo, `SUB_SOURCE 131` seguido de `pose <= 1` só vale para as poses 131 e 132.

Ponteiros mudam de endereço em tempo de execução. Por isso o MemoryWatcher lê toda a memória numa passada própria a cada quadro, inclusive em pausa, para o delta nunca ficar velho, e só depois avalia as condições. Leitura fora das regiões do core devolve 0.

Falha e vitória no mesmo quadro contam como falha.

## RetroAchievements: o que existe e o que a spec supunha

Verificado em 16/12/2026 na documentação oficial e com requisições reais:

| Necessidade | Onde está | Autenticação |
|---|---|---|
| ID do jogo a partir do MD5 | Não existe endpoint direto. `API_GetGameList?i=<console>&h=1` traz os hashes de cada jogo, e o cliente monta o mapa em cache | chave da API Web |
| Metadados, lista de conquistas, Rich Presence | `API_GetGameExtended` | chave da API Web |
| Lista de leaderboards | `API_GetGameLeaderboards` (só título e formato, sem lógica) | chave da API Web |
| **Code Notes** | `dorequest.php?r=codenotes2&g=<id>` | **nenhuma** (confirmado) |
| **Lógica de conquistas e leaderboards** (MemAddr, STA/CAN/SUB/VAL) | `dorequest.php?r=patch&g=<id>`, única fonte da lógica | **usuário + token** (401 sem login, confirmado); o token sai de `r=login2` com a senha |
| Lógica pela API Web | **Não existe.** `MemAddr` e `RichPresencePatch` vêm como hash MD5 (confirmado no Super Metroid, id 236: 69 de 69 conquistas) | chave da API Web |

Os leaderboards são a fonte mais próxima de uma etapa. O STA marca onde a cena começa (e serve para capturar o save state), o CAN vira falha e o SUB vira vitória.

Conversão (`ra/to_quest.py`):

- **Suportado:**
  - tamanhos inteiros (8, 16, 24 e 32 bits, LE e BE), bits, nibbles e bitcount;
  - `d`, `p`, `b`, `~`;
  - hits;
  - `A:`, `B:`, `N:`, `O:`;
  - `I:` (ponteiros), inclusive em cadeia, e aritmética em `A:`, `B:` e `I:`;
  - `C:` e `D:` (AddHits e SubHits) e `Z:` (ResetNextIf);
  - constante em `A:` e `B:`;
  - comparação em `A:`, `B:` ou `I:`, resto de conjuntos antigos: é descartada, como o rcheevos faz;
  - `R:` vira falha e `P:` vira pausa;
  - `T:` e alt groups;
  - constantes como `1=1` e `0=1`.
- **Viram condição comum, com aviso:** `M:`, `G:` e `Q:`. O progresso é ignorado.
- **Recusado com erro explícito:** `K:`/`{recall}`, floats, aritmética numa condição final e endereços fixos fora do mapa ([docs/memory_maps.md](docs/memory_maps.md)). Offsets depois de `I:` não passam pela checagem de faixa, porque o endereço final só existe em execução.

O MD5 segue a normalização do RA, que difere um pouco da do playtendo: no NES o trainer não é removido, e no SNES o header é detectado por `% 0x2000`. O SHA-1 (`rom_sha1`) segue o playtendo.

Achados do teste com a API real (Super Metroid):

- **Code Notes:** 165 notas, das quais 55 parecem fase, sala ou chefe.
- **Tamanho nas notas:** a comunidade escreve tanto `[16-bit] Room ID` quanto `16bit - Current Energy`, e o filtro reconhece as duas formas.
- **Sala na spec:** o `0x079B` (Room ID) é de 16 bits segundo as notas, mas o exemplo da spec lia esse endereço com `0xH`, de 8 bits. Por isso a lógica precisa vir do `r=patch` e não ser reescrita à mão.
- **Cobertura do conversor com dados reais** (via `--patch`, em 16/12/2026):

  | Jogo | Conquistas | Leaderboards | Principal motivo de recusa |
  |---|---|---|---|
  | Super Metroid (SNES) | 78/79 | 6/6 | aviso de emulador do RA |
  | Mega Man 2 (NES) | 104/105 | sem leaderboards | aviso de emulador do RA |
  | Super Mario 64 (N64) | 165/166 | 8/8 | aviso de emulador do RA |

  A única recusa em cada jogo é a conquista "Warning: Unknown Emulator" (`1=1.300.`), um aviso do próprio RA e não um desafio. Antes dos ponteiros, o Super Mario 64 ficava em 117/166. As 361 etapas convertidas (conquistas e leaderboards dos três jogos) compilam e rodam no MemoryWatcher C++.
- **ResetIf nem sempre é morte.** No Super Metroid, por exemplo, há proteções do RA contra reset (`0x0000 = 0x5555`). O conversor avisa sempre que um ResetIf vira falha, para a curadoria conferir.

```sh
export RA_API_KEY=...            # retroachievements.org/controlpanel.php
# para a lógica completa (--patch): export RA_USER=... e RA_TOKEN=... ou RA_PASSWORD=...
# a senha e o token vão por POST e ficam só em memória
.venv/bin/python scripts/01_fetch_ra_data.py --rom jogo.sfc --system SNES --code-notes [--patch]
.venv/bin/python scripts/01_fetch_ra_data.py --game-id 236 --system SNES --code-notes
.venv/bin/python scripts/02_convert_rules.py --bundle cache_ra/games/<id>/bundle.json --achievement <id>
.venv/bin/python scripts/02_convert_rules.py --system SNES --memaddr '0xH079B=11_0x0F8C=0_d0x0F8C>0'
```

### Curadoria

A lógica do RA foi escrita para quem joga desde o começo, e uma etapa começa num save state. Por isso algumas condições precisam sair, e outras precisam entrar:

- **O que sai:** condições como "entrou na sala do chefe" ou "veio do castelo", que nunca acontecem quando a etapa já começa dentro da cena, e proteções do RA contra reset.
- **O que entra:** a morte do jogador, quando a conquista não a trata.

O `02_convert_rules.py` faz isso de forma determinística:

- `--drop-ra '<trecho RA exato>'` remove a condição lógica inteira e dá erro se o trecho não existir;
- `--extra-fail '<condição RA>'` passa pelo mesmo conversor de endereços;
- tudo fica registrado em `ra_source.curation`.

A campanha [`campaigns/pilot_nintendo_bosses`](campaigns/pilot_nintendo_bosses) é gerada por [`build.sh`](campaigns/pilot_nintendo_bosses/build.sh) a partir de três conquistas reais:

| Etapa | Conquista do RA | Curadoria |
|---|---|---|
| Mega Man 2 | Quick Man só com o Mega Buster | tira a entrada na sala |
| Super Metroid | Kraid | tira a proteção contra reset e acrescenta a energia zerada como falha |
| Super Mario 64 | Bowser 1 sem dano | tira "veio do castelo" |

## Fase 2

1. **Ponte com o playtendo:** pronta para o Vega (NES). A extensão `IMemoryMap` está no playtendo, sem mudar o `ICore`. Atlas (SNES) e Pandora (N64) entram registrando o core em `create_playtendo_core` quando existirem.
2. **Overlay Vulkan, mixer de narração com ducking e preload em thread.** A interface `IQuestPresenter` já entrega os eventos.
3. **Curadoria e narração por LLM e TTS** sobre a saída do `02_convert_rules.py`. A IA não altera endereços nem lógica.
4. **Universo Sega:** Saturn (Saton), Model 1, 2 e 3 (Keisho), NAOMI e Dreamcast, pelo mesmo `IRetroCore`.

## Licença

BSD 3-Clause, copyright dacolera. Ver [`LICENSE`](LICENSE). `third_party/nlohmann/json.hpp`: MIT (ver `third_party/nlohmann/LICENSE.MIT`).

A fonte das janelas (`src/play/font_data.hpp`, gerada por `tools/font/gen_font.py`) é derivada da DejaVu Sans, sob a licença Bitstream Vera: veja `third_party/retrox_font/LICENSE`.
