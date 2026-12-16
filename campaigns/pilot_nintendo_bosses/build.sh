#!/bin/sh
# Monta campaign.json a partir da logica real do RetroAchievements.
#
# Pre-requisito: os bundles em cache (tools/ra-campaign-generator/cache_ra), gerados com
#   RA_API_KEY=... RA_USER=... RA_PASSWORD=... \
#   python scripts/01_fetch_ra_data.py --game-id <id> --system <sys> --code-notes --patch
# para 1451 (Mega Man 2, NES), 236 (Super Metroid, SNES) e 10003 (Super Mario 64, N64).
#
# A curadoria e toda explicita (--drop-ra / --extra-fail) e fica em ra_source.curation.
#
# Cada etapa aponta para states/<stage_id>.state e .replay, capturados no
# quest_studio. O rom_sha1 e o da ROM normalizada (quest_baker --hash): NES
# sem o header iNES, o mesmo dump que o RA reconhece para Mega Man 2 (USA).
# SNES e N64 ganham rom_sha1 quando os cores Atlas e Pandora existirem.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
gen="$here/../../tools/ra-campaign-generator"
py="$gen/.venv/bin/python"
out="$here/campaign.json"
cache="$gen/cache_ra/games"
rm -f "$out"

# NES: Quick Man so com o Mega Buster (conquista 36866).
# Tirada: a transicao de tela 22 -> 23 (entrada na sala do chefe), que nao
# acontece quando a etapa ja comeca num save state dentro da sala.
"$py" "$gen/scripts/02_convert_rules.py" --bundle "$cache/1451/bundle.json" --achievement 36866 \
  --stage-id nes_megaman2_quickman \
  --rom-sha1 2ec08f9341003ded125458df8697ca5ef09d2209 \
  --drop-ra '0xH0020=23.1.' \
  --intro-title "1988: A Velocidade Implacável de Quick Man" \
  --intro-text "Quick Man é o chefe mais rápido de Mega Man 2: salta sem parar e lança bumerangues em arco. Aqui não vale arma especial, nem o Time Stopper que o derruba em segundos. Só o Mega Buster." \
  --victory-text "Quick Man derrotado no braço." \
  --hint "Dica: mantenha-se nos cantos e atire quando ele tocar o chão." \
  --time-limit 90 \
  --append-to "$out" --campaign-id pilot_evolution_of_bosses \
  --campaign-title "A Evolução dos Chefes: Dos 8 aos 64 Bits"

# SNES: Kraid (conquista 1834).
# Tirada: a protecao do RA contra reset (0x0000 = 0x5555), que nao e derrota.
# Acrescentada: energia da Samus zerada (Code Note 0x09C2, 16 bits) como falha.
"$py" "$gen/scripts/02_convert_rules.py" --bundle "$cache/236/bundle.json" --achievement 1834 \
  --stage-id snes_supermetroid_kraid \
  --drop-ra 'R:0x000000=21845' \
  --extra-fail '0x 09c2=0' \
  --intro-title "1994: O Impacto da Escala no Super Nintendo" \
  --intro-text "Quando Kraid se ergue ocupando duas telas inteiras de altura, o Super Nintendo redefine a escala cinematográfica nos consoles. Vença o gigante de Brinstar." \
  --victory-text "Kraid caiu." \
  --hint "Dica: atire na boca quando ela abrir e desvie das garras que ele dispara da barriga." \
  --append-to "$out"

# N64: Bowser no Dark World sem levar dano (conquista 48704).
# Tirada: a exigencia de ter entrado vindo do castelo, que nao acontece num
# save state ja dentro da fase.
"$py" "$gen/scripts/02_convert_rules.py" --bundle "$cache/10003/bundle.json" --achievement 48704 \
  --stage-id n64_mario64_bowser1 \
  --drop-ra 'd0xH32ddfa=6.1.' \
  --intro-title "1996: O Primeiro Duelo com Bowser em 3D" \
  --intro-text "Em Super Mario 64, Mario enfrenta Bowser numa arena flutuante: é preciso correr até a cauda, girar e arremessá-lo contra uma das bombas da borda. O desafio: vencer sem perder nenhum ponto de energia." \
  --victory-text "Bowser arremessado. Primeira chave conquistada." \
  --hint "Dica: dê a volta por trás dele, agarre a cauda e solte quando ele apontar para uma bomba." \
  --append-to "$out"
