import json
import subprocess
import sys

import pytest

from ra.models import Stage
from ra.to_quest import (
    UnsupportedError,
    build_stage,
    leaderboard_to_rules,
    memaddr_to_rules,
    normalize_address,
)


def rules(system, mem):
    conv = memaddr_to_rules(system, mem)
    # Toda saida precisa passar pelo modelo (mesmo schema do C++).
    Stage.model_validate(build_stage(system, "t", conv))
    return conv.rules, conv.warnings


def test_kraid_example_from_spec():
    r, _ = rules("SNES", "0xH079B=11_0x0F8C=0_d0x0F8C>0")
    assert r["win_conditions"] == [
        {"address": "0x7E079B", "type": "UINT8", "op": "EQUALS", "value": 11, "desc": "RA: 0xH079B=11"},
        {"address": "0x7E0F8C", "type": "UINT16_LE", "op": "EQUALS", "value": 0, "desc": "RA: 0x0F8C=0"},
        {"address": "0x7E0F8C", "type": "UINT16_LE", "mod": "delta", "op": "GREATER_THAN", "value": 0,
         "desc": "RA: d0x0F8C>0"},
    ]
    assert "fail_conditions" not in r


def test_address_maps():
    assert normalize_address("NES", 0x00B0) == 0x00B0
    assert normalize_address("NES", 0x08B0) == 0x00B0  # espelho
    assert normalize_address("NES", 0x1FFF) == 0x07FF
    assert normalize_address("NES", 0x6123) == 0x6123  # SRAM
    with pytest.raises(UnsupportedError):
        normalize_address("NES", 0x2002)  # registrador da PPU
    with pytest.raises(UnsupportedError):
        normalize_address("NES", 0x07FF, 2)  # atravessa o fim da RAM
    assert normalize_address("SNES", 0x000DBE) == 0x7E0DBE
    assert normalize_address("SNES", 0x01FFFF) == 0x7FFFFF
    with pytest.raises(UnsupportedError):
        normalize_address("SNES", 0x020000)  # SRAM ainda nao mapeada
    assert normalize_address("N64", 0x32DDFA) == 0x32DDF9  # byte RA A = byte real A ^ 3
    with pytest.raises(UnsupportedError):
        normalize_address("N64", 0x800000)


def test_n64_real_sm64_addresses():
    # Super Mario 64 (US): nivel em 0x8032DDF8 (s16), HP em 0x8033B21E (s16, byte alto = cunhas),
    # moedas do HUD em 0x8033B262 (s16), acao do Mario em 0x8033B17C (u32).
    r, _ = rules("N64", "0xH32ddfa=17_0xH33b21d>0_0x 33b260>=80_0xX33b17c=4866")
    w = r["win_conditions"]
    assert (w[0]["address"], w[0]["type"]) == ("0x0032DDF9", "UINT8")
    assert (w[1]["address"], w[1]["type"]) == ("0x0033B21E", "UINT8")
    assert (w[2]["address"], w[2]["type"]) == ("0x0033B262", "UINT16_BE")
    assert (w[3]["address"], w[3]["type"]) == ("0x0033B17C", "UINT32_BE")


def _ra_read(view, addr, size):
    """Leitura como o rcheevos faz: bytes consecutivos da visao do RA."""
    n = {"8bit": 1, "16bit": 2, "24bit": 3, "32bit": 4, "16bit_be": 2, "24bit_be": 3, "32bit_be": 4}[size]
    b = view[addr:addr + n]
    return int.from_bytes(b, "big" if size.endswith("_be") else "little")


def _quest_read(rdram, addr, qtype):
    n = {"UINT8": 1, "UINT16_BE": 2, "UINT16_LE": 2, "UINT24_BE": 3, "UINT24_LE": 3, "UINT32_BE": 4, "UINT32_LE": 4}[qtype]
    return int.from_bytes(rdram[addr:addr + n], "little" if qtype.endswith("_LE") else "big")


def test_n64_translation_matches_ra_view_for_every_alignment():
    from ra.to_quest import map_operand
    rdram = bytes((i * 37 + 11) & 0xFF for i in range(64))  # RDRAM na ordem do console
    view = b"".join(rdram[i:i + 4][::-1] for i in range(0, 64, 4))  # visao do RA (palavras LE)
    width = {"8bit": 1, "16bit": 2, "16bit_be": 2, "24bit": 3, "24bit_be": 3, "32bit": 4, "32bit_be": 4}
    checked = 0
    for size, n in width.items():
        for addr in range(16, 40):
            try:
                real, qtype = map_operand("N64", addr, size)
            except UnsupportedError:
                # So pode recusar o que de fato cruza a palavra de 32 bits.
                assert addr % 4 + n > 4, (size, addr)
                continue
            assert _quest_read(rdram, real, qtype) == _ra_read(view, addr, size), (size, addr)
            checked += 1
    # Por palavra: 8 bits em 4 posicoes, 16 em 3, 24 em 2, 32 em 1 (6 palavras).
    assert checked == 6 * (4 + 3 * 2 + 2 * 2 + 1 * 2)
    assert map_operand("N64", 0x33B249, "16bit") == (0x33B249, "UINT16_BE")  # caso real (Hand Breaker)
    with pytest.raises(UnsupportedError):
        map_operand("N64", 0x33B263, "16bit")  # cruza palavra
    with pytest.raises(UnsupportedError):
        map_operand("N64", 0x33B262, "32bit")  # cruza palavra


def test_resetif_and_pauseif_routes():
    r, _ = rules("NES", "0xH0012=5_R:0xH00A8=0_P:0xH0050=1")
    assert [c["address"] for c in r["win_conditions"]] == ["0x0012"]
    assert [c["address"] for c in r["fail_conditions"]] == ["0x00A8"]
    assert [c["address"] for c in r["pause_conditions"]] == ["0x0050"]


def test_delta_sugar():
    r, _ = rules("NES", "0xH0010<d0xH0010_0xH0011!=d0xH0011_0xH0012>d0xH0012_0xH0013>d0xH0014")
    ops = [c["op"] for c in r["win_conditions"]]
    assert ops == ["DECREASED", "CHANGED", "INCREASED", "GREATER_THAN"]
    assert "rhs" not in r["win_conditions"][0]
    assert r["win_conditions"][3]["rhs"] == {"address": "0x0014", "type": "UINT8", "mod": "delta"}


def test_fail_on_damage_with_delta():
    # "R: HP < HP anterior" vira "falha se o HP diminuiu".
    r, _ = rules("NES", "0xH00B0=0_R:0xH00A8<d0xH00A8")
    assert r["fail_conditions"][0]["op"] == "DECREASED"


def test_chains_hits_and_sources():
    r, _ = rules("SNES", "A:0xH0001_B:0xH0002_0xH0003=10_N:0xH0004=1_0xH0005=1.60.")
    w = r["win_conditions"]
    assert [c.get("flag") for c in w] == ["ADD_SOURCE", "SUB_SOURCE", None, "AND_NEXT", None]
    assert "op" not in w[0]
    assert w[4]["hits"] == 60
    r, _ = rules("SNES", "0xH0001=1_N:0xH0002=1_R:0xH0003=1")
    assert [c.get("flag") for c in r["fail_conditions"]] == ["AND_NEXT", None]


def test_alt_groups_and_constants():
    r, _ = rules("NES", "1=1_0xH0001=1S0xH0002=1S0=1S0xH0003=2")
    assert len(r["win_conditions"]) == 1  # 1=1 some
    assert [g[0]["address"] for g in r["win_alt_groups"]] == ["0x0002", "0x0003"]  # 0=1 some
    with pytest.raises(UnsupportedError):
        rules("NES", "0=1_0xH0001=1")
    r, _ = rules("NES", "0xH0001=1S1=1")
    assert r["win_alt_groups"][0][0]["lhs_value"] == 1


def test_bcd_invert_bits():
    r, _ = rules("NES", "b0xH0020=99_~0xH0021=255_0xM0022=1_0xU0023=4")
    w = r["win_conditions"]
    assert w[0]["bcd"] is True and w[1]["invert"] is True
    assert w[2]["type"] == "BIT0" and w[3]["type"] == "UPPER4"


@pytest.mark.parametrize("mem", [
    "K:0xH0001_{recall}=1",      # remember
    "fF0010=f1.5",               # float
    "0xH0002=1_0xH0001*2",        # aritmetica em condicao final
    "0xH2002=1",                 # fora do mapa
])
def test_unsupported_is_explicit(mem):
    with pytest.raises(UnsupportedError):
        memaddr_to_rules("NES", mem)


def test_measured_becomes_plain_with_warning():
    r, warnings = rules("NES", "M:0xH0001=10")
    assert r["win_conditions"][0]["op"] == "EQUALS"
    assert warnings and "M" in warnings[0]


def test_resetif_warns_for_curation():
    _, warnings = rules("SNES", "0xM00d829=1_R:0x000000=21845")
    assert any("ResetIf" in w for w in warnings)


def test_leaderboard_cancel_becomes_and_chain():
    conv = leaderboard_to_rules("NES", "STA:0xH0012=5::CAN:0xH0012!=5_0xH00A8=0::SUB:0xH00B0=0::VAL:0xH0020")
    Stage.model_validate(build_stage("NES", "t", conv))
    fail = conv.rules["fail_conditions"]
    assert [c.get("flag") for c in fail] == ["AND_NEXT", None]
    assert conv.rules["win_conditions"][0]["address"] == "0x00B0"


def test_leaderboard_cancel_never_and_alts():
    conv = leaderboard_to_rules("NES", "STA:1=1::CAN:0=1::SUB:0xH00B0=0::VAL:0")
    assert "fail_conditions" not in conv.rules
    conv = leaderboard_to_rules("NES", "STA:1=1::CAN:0xH0001=1S0xH0002=0S0xH0003=0::SUB:0xH00B0=0::VAL:0")
    # nucleo E (alt1 OU alt2) = (nucleo E alt1) OU (nucleo E alt2)
    assert [c["address"] for c in conv.rules["fail_conditions"]] == ["0x0001", "0x0002", "0x0001", "0x0003"]
    with pytest.raises(UnsupportedError):
        leaderboard_to_rules("NES", "STA:1=1::CAN:1=1::SUB:0xH00B0=0::VAL:0")


def test_reversed_delta_sugar():
    r, _ = rules("N64", "R:d0xH33b21d>0xH33b21d_0xH32ddfa=17")
    f = r["fail_conditions"][0]
    assert f["op"] == "DECREASED" and "mod" not in f and "rhs" not in f
    r, _ = rules("NES", "d0xH0010<0xH0010_d0xH0011!=0xH0011")
    assert [c["op"] for c in r["win_conditions"]] == ["INCREASED", "CHANGED"]


def test_curation_drop_and_extra_fail():
    mem = "N:d0xH0020=22_0xH0020=23.1._T:0xH00bd=1_R:0x000000=21845"
    conv = memaddr_to_rules("NES", mem, drop=["0xH0020=23.1."], extra_fail=["0xH00a8=0"])
    w = conv.rules["win_conditions"]
    assert [c["address"] for c in w] == ["0x00BD"]  # a cadeia N: inteira saiu
    fail = conv.rules["fail_conditions"]
    assert fail[-1] == {"address": "0x00A8", "type": "UINT8", "op": "EQUALS", "value": 0, "desc": "curadoria: 0xH00a8=0"}
    with pytest.raises(UnsupportedError):
        memaddr_to_rules("NES", mem, drop=["0xH0020=24.1."])  # texto sem alvo
    with pytest.raises(UnsupportedError):
        memaddr_to_rules("NES", mem, drop=["T:0xH00bd=1", "0xH0020=23.1."])  # nao sobra vitoria
    conv = leaderboard_to_rules("NES", "STA:1=1::CAN:0xH0001=1::SUB:0xH0002=1_0xH0003=1::VAL:0",
                                drop=["0xH0003=1"], extra_fail=["0xH0004=0"])
    assert [c["address"] for c in conv.rules["win_conditions"]] == ["0x0002"]
    assert [c["address"] for c in conv.rules["fail_conditions"]] == ["0x0001", "0x0004"]


def test_pointer_chain_nes():
    r, _ = rules("NES", "I:0xH0010_0xH0004=1")
    w = r["win_conditions"]
    assert w[0] == {"address": "0x0010", "type": "UINT8", "flag": "ADD_ADDRESS", "desc": "RA: I:0xH0010"}
    # O offset nao passa pelo mapa de espelhos nem pela checagem de faixa.
    assert w[1]["address"] == "0x0004" and "flag" not in w[1]


def test_pointer_n64_mask_and_offsets():
    # Padrao tipico do N64: ponteiro de 32 bits mascarado, offset de struct.
    r, _ = rules("N64", "I:0xX33b1c8&536870911_0x 0004=2_I:0xX33b1c8&536870911_0xH0025=1")
    w = r["win_conditions"]
    p = w[0]
    assert p["flag"] == "ADD_ADDRESS" and p["op"] == "BITWISE_AND" and p["value"] == 0x1FFFFFFF
    assert p["address"] == "0x0033B1C8" and p["type"] == "UINT32_BE"
    # 16 bits LE no offset 4 -> UINT16_BE no offset 6; 8 bits no offset 0x25 -> 0x26.
    assert w[1]["address"] == "0x00000006" and w[1]["type"] == "UINT16_BE"
    assert w[3]["address"] == "0x00000026" and w[3]["type"] == "UINT8"
    with pytest.raises(UnsupportedError):
        rules("N64", "I:0xX33b1c8_0x 0003=1")  # 16 bits cruzando palavra (offset 3)


def test_pointer_chain_two_levels():
    r, _ = rules("SNES", "I:0x 0010_I:0x 0002_0xH0001=9")
    w = r["win_conditions"]
    assert [c.get("flag") for c in w] == ["ADD_ADDRESS", "ADD_ADDRESS", None]
    assert w[0]["address"] == "0x7E0010"  # primeiro elo e endereco fixo
    assert w[1]["address"] == "0x7E0002"  # offsets do SNES tambem sao relativos a WRAM
    assert w[2]["address"] == "0x7E0001"


def test_arithmetic_in_sources():
    r, _ = rules("NES", "A:0xH0001*60_B:0xH0003&0xH0004_0xH0002=125")
    w = r["win_conditions"]
    assert w[0]["op"] == "MULTIPLY" and w[0]["value"] == 60 and w[0]["flag"] == "ADD_SOURCE"
    assert w[1]["op"] == "BITWISE_AND" and w[1]["rhs"]["address"] == "0x0004"


def test_pointer_offsets_not_in_ra_addresses():
    conv = memaddr_to_rules("NES", "I:0xH0010_0xH0004=1_0xH0020=2")
    assert conv.ra_addresses == [0x10, 0x20]


def test_add_hits_and_sub_hits():
    r, _ = rules("NES", "C:0xH0001=1.1._D:0xH0002=1_0=1.3.")
    w = r["win_conditions"]
    assert w[0]["flag"] == "ADD_HITS" and w[0]["hits"] == 1
    assert w[1]["flag"] == "SUB_HITS" and "hits" not in w[1]
    assert w[2] == {"lhs_value": 0, "op": "EQUALS", "value": 1, "hits": 3, "desc": "RA: 0=1.3."}


def test_add_hits_chain_routes_by_terminal():
    # A cadeia C: pertence a condicao final: com R: ela inteira vira falha.
    r, _ = rules("NES", "0xH0005=1_C:0xH0001=1_R:0xH0002=1.2.")
    assert [c.get("flag") for c in r["fail_conditions"]] == ["ADD_HITS", None]


def test_legacy_comparison_on_source_is_ignored():
    # Conjuntos antigos gravavam "=0" em A:/I: (o rcheevos descarta).
    r, _ = rules("NES", "A:0xH0001=0_I:0xH0010=0_0xH0002=3")
    w = r["win_conditions"]
    assert "op" not in w[0] and "value" not in w[0]
    assert "op" not in w[1] and w[1]["flag"] == "ADD_ADDRESS"


def test_teleport_hint_ignores_pointer_offsets(tmp_path):
    """Um offset depois de I: nunca vira teleporte, mesmo coincidindo com uma nota."""
    import json, subprocess, sys
    from conftest import ROOT
    bundle = {
        "system": "NES", "console_id": 7, "game": {"ID": 1, "Title": "Teste"},
        "achievements": [{"id": 1, "title": "a", "description": "", "points": 5,
                          "mem_addr": "0xH0004=7_I:0xH0010_0xH0004=3", "source": "patch"}],
        "leaderboards": [], "rich_presence": "",
        "code_notes": [{"address": "0x0004", "size": 1, "note": "Current Stage [8bit]"},
                       {"address": "0x0010", "size": 1, "note": "Pointer to object [8bit]"}],
    }
    path = tmp_path / "bundle.json"
    path.write_text(json.dumps(bundle), encoding="utf-8")
    out = subprocess.run(
        [sys.executable, str(ROOT / "scripts/02_convert_rules.py"), "--bundle", str(path),
         "--achievement", "1", "--out", "/dev/stdout"],
        capture_output=True, text=True, check=True,
    ).stdout
    stage = json.loads(out[: out.rindex("}") + 1])["stages"][0]
    assert stage["studio_teleport_hints"] == [{"address": "0x0004", "value": 7, "desc": "Current Stage [8bit]"}]


def test_reset_next_if():
    r, _ = rules("NES", "Z:0xH0001=1.2._N:0xH0003=1_0xH0002=1.5.")
    w = r["win_conditions"]
    assert w[0]["flag"] == "RESET_NEXT_IF" and w[0]["hits"] == 2
    assert [c.get("flag") for c in w] == ["RESET_NEXT_IF", "AND_NEXT", None]
    # Z: diante de um R: vai junto para a falha (pertence a mesma condicao logica).
    r, _ = rules("NES", "0xH0009=1_Z:0xH0001=1_R:0xH0002=1.3.")
    assert [c.get("flag") for c in r["fail_conditions"]] == ["RESET_NEXT_IF", None]


def test_constant_source():
    # Caso real (Super Metroid, Wall Jumping Ninja): B:131 com "=0" legado.
    r, _ = rules("SNES", "0xH0001=1_B:131=0_0xH0a1c<=1.1.")
    sub = r["win_conditions"][1]
    assert sub == {"lhs_value": 131, "flag": "SUB_SOURCE", "desc": "RA: B:131=0"}
    with pytest.raises(UnsupportedError):
        rules("NES", "I:16_0xH0001=1")


def test_stage_file_paths_and_rom_sha1(tmp_path):
    from conftest import ROOT

    bundle = {
        "system": "NES", "console_id": 7, "game": {"ID": 1, "Title": "Teste"},
        "achievements": [{"id": 1, "title": "a", "description": "", "points": 5,
                          "mem_addr": "0xH0004=7", "source": "patch"}],
        "leaderboards": [], "rich_presence": "", "code_notes": [],
    }
    path = tmp_path / "bundle.json"
    path.write_text(json.dumps(bundle), encoding="utf-8")

    def convert(*extra):
        return subprocess.run(
            [sys.executable, str(ROOT / "scripts/02_convert_rules.py"), "--bundle", str(path),
             "--achievement", "1", "--stage-id", "chefe", *extra, "--out", "/dev/stdout"],
            capture_output=True, text=True,
        )

    out = convert("--rom-sha1", "2EC08F9341003DED125458DF8697CA5EF09D2209")
    stage = json.loads(out.stdout[: out.stdout.rindex("}") + 1])["stages"][0]
    assert list(stage)[:5] == ["stage_id", "system", "rom_sha1", "save_state_file", "replay_backup_file"]
    assert stage["rom_sha1"] == "2ec08f9341003ded125458df8697ca5ef09d2209"
    assert stage["save_state_file"] == "states/chefe.state"
    assert stage["replay_backup_file"] == "states/chefe.replay"

    out = convert("--state-dir", "")
    stage = json.loads(out.stdout[: out.stdout.rindex("}") + 1])["stages"][0]
    assert "save_state_file" not in stage and "rom_sha1" not in stage

    assert convert("--rom-sha1", "abc").returncode != 0


def test_trigger_condition_is_outcome_not_teleport(tmp_path):
    """Caso real (Mega Man 2): T:0xH00bd=1 e "chefe derrotado"; aplicar como
    teleporte daria a vitoria de graca. A sala exigida continua virando dica."""
    from conftest import ROOT

    conv = memaddr_to_rules("NES", "0xH002a=5_T:0xH00bd=1")
    assert conv.outcome_addresses == ["0x00BD"]
    bundle = {
        "system": "NES", "console_id": 7, "game": {"ID": 1, "Title": "Teste"},
        "achievements": [{"id": 1, "title": "a", "description": "", "points": 5,
                          "mem_addr": "0xH002a=5_T:0xH00bd=1", "source": "patch"}],
        "leaderboards": [], "rich_presence": "",
        "code_notes": [{"address": "0x002A", "size": 1, "note": "Current stage"},
                       {"address": "0x00BD", "size": 1, "note": "Stage complete/boss defeated flag"}],
    }
    path = tmp_path / "bundle.json"
    path.write_text(json.dumps(bundle), encoding="utf-8")
    out = subprocess.run(
        [sys.executable, str(ROOT / "scripts/02_convert_rules.py"), "--bundle", str(path),
         "--achievement", "1", "--out", "/dev/stdout"],
        capture_output=True, text=True, check=True,
    ).stdout
    stage = json.loads(out[: out.rindex("}") + 1])["stages"][0]
    assert stage["studio_teleport_hints"] == [{"address": "0x002A", "value": 5, "desc": "Current stage"}]
