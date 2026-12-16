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
    assert normalize_address("N64", 0x33B400, 4) == 0x33B400
    with pytest.raises(UnsupportedError):
        normalize_address("N64", 0x800000)


def test_n64_keeps_endianness_of_prefix():
    r, _ = rules("N64", "0xG33B400=5_0x33B404=1")
    assert r["win_conditions"][0]["type"] == "UINT32_BE"
    assert r["win_conditions"][0]["address"] == "0x0033B400"
    assert r["win_conditions"][1]["type"] == "UINT16_LE"  # 16 bits sem letra no RA e LE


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
    "I:0xX0010_0xH0004=1",       # ponteiro
    "K:0xH0001_{recall}=1",      # remember
    "C:0xH0001=1_0xH0002=1.5.",  # addhits
    "Z:0xH0001=1_0xH0002=1.5.",  # resetnextif
    "fF0010=f1.5",               # float
    "A:0xH0001*2_0xH0002=4",     # aritmetica
    "0xH2002=1",                 # fora do mapa
])
def test_unsupported_is_explicit(mem):
    with pytest.raises(UnsupportedError):
        memaddr_to_rules("NES", mem)


def test_measured_becomes_plain_with_warning():
    r, warnings = rules("NES", "M:0xH0001=10")
    assert r["win_conditions"][0]["op"] == "EQUALS"
    assert warnings and "M" in warnings[0]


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
