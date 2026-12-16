import pytest

from ra.memaddr import MemAddrError, parse_leaderboard, parse_trigger, referenced_addresses


def test_sizes():
    t = parse_trigger("0xM0001=1_0xT0002=1_0xL0003=1_0xU0004=1_0xH0005=1_0x0006=1_0x 0007=1_"
                      "0xW0008=1_0xX0009=1_0xK000A=1_0xI000B=1_0xJ000C=1_0xG000D=1")
    sizes = [c.lhs.size for c in t.core]
    assert sizes == ["bit0", "bit7", "lower4", "upper4", "8bit", "16bit", "16bit", "24bit", "32bit",
                     "bitcount", "16bit_be", "24bit_be", "32bit_be"]
    assert [c.lhs.address for c in t.core] == list(range(1, 14))


def test_lowercase_size_and_hex():
    c = parse_trigger("0xhfe10=0x00ab").core[0]
    assert c.lhs.size == "8bit" and c.lhs.address == 0xFE10
    assert c.rhs.size == "16bit" and c.rhs.address == 0xAB


def test_modifiers_and_constants():
    t = parse_trigger("d0xH10>p0xH11_b0xH12=h1A_~0xH13=-1_fF0014=f1.5")
    a, b, c, d = t.core
    assert a.lhs.modifier == "delta" and a.rhs.modifier == "prior" and a.op == ">"
    assert b.lhs.modifier == "bcd" and b.rhs.kind == "value" and b.rhs.value == 0x1A
    assert c.lhs.modifier == "invert" and c.rhs.value == -1
    assert d.lhs.is_float_mem and d.rhs.kind == "float_value" and d.rhs.value == 1.5


def test_flags_and_hits():
    t = parse_trigger("R:0xH01=0_P:0xH02=1_A:0xH03_N:0xH04=1_0xH05=1.30._0xH06=2(7)_T:0xH07=1")
    flags = [c.flag for c in t.core]
    assert flags == ["R", "P", "A", "N", None, None, "T"]
    assert t.core[2].op is None and t.core[2].rhs is None
    assert t.core[4].hits == 30 and t.core[5].hits == 7
    assert t.core[0].text == "R:0xH01=0"


def test_alt_groups_vs_bit6():
    # 0xS e Bit6: nao pode ser confundido com o separador de grupo.
    t = parse_trigger("0xS0001=1S0xH0002=1S0xS0003=0")
    assert t.core[0].lhs.size == "bit6"
    assert len(t.alts) == 2
    assert t.alts[1][0].lhs.size == "bit6" and t.alts[1][0].lhs.address == 3


def test_empty_core_with_alts():
    t = parse_trigger("S0xH01=1S0xH02=1")
    assert t.core == [] and len(t.alts) == 2


def test_recall_and_arith():
    t = parse_trigger("K:0xH01*2_{recall}=4")
    assert t.core[0].flag == "K" and t.core[0].op == "*" and t.core[0].is_arithmetic
    assert t.core[1].lhs.kind == "recall"


def test_errors_have_position():
    with pytest.raises(MemAddrError) as e:
        parse_trigger("0xH01=1_0xZ02=1")
    assert e.value.pos == 10  # aponta para o Z
    with pytest.raises(MemAddrError):
        parse_trigger("0xH01=1.3")
    with pytest.raises(MemAddrError):
        parse_trigger("0xH01=1 0xH02=1")


def test_leaderboard():
    lb = parse_leaderboard("STA:0xH01=1::CAN:0xH02=0::SUB:0xH03=0::VAL:0xH04*1_0xH05*60")
    assert lb.start.core[0].lhs.address == 1
    assert lb.cancel.core[0].lhs.address == 2
    assert lb.submit.core[0].lhs.address == 3
    assert lb.value == "0xH04*1_0xH05*60"
    with pytest.raises(MemAddrError):
        parse_leaderboard("STA:0xH01=1::SUB:0xH03=0::VAL:0")


def test_referenced_addresses():
    t = parse_trigger("0xH01=1_d0xH01=0_0x02=0xH03")
    assert referenced_addresses(t) == [(1, "8bit"), (2, "16bit"), (3, "8bit")]
