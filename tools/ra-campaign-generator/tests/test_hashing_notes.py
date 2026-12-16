import hashlib

from ra.code_notes import location_candidates, notes_as_text, parse_notes, relevant_notes
from ra.hashing import n64_to_z64, playtendo_normalize, ra_normalize, rom_hashes


def test_nes_header_and_trainer():
    prg = bytes(range(256)) * 64
    header = b"NES\x1a" + bytes([1, 1, 0x04]) + bytes(9)  # bit 2 do byte 6 = trainer
    trainer = b"\xee" * 512
    rom = header + trainer + prg
    assert ra_normalize("NES", rom) == trainer + prg     # RA: so o header
    assert playtendo_normalize("NES", rom) == prg        # playtendo: header + trainer
    h = rom_hashes("NES", rom)
    assert h.md5 == hashlib.md5(trainer + prg).hexdigest()
    assert h.sha1 == hashlib.sha1(prg).hexdigest()


def test_snes_copier_header_rules():
    body = b"\x01" * 0x8000
    assert ra_normalize("SNES", b"\x00" * 512 + body) == body
    odd = b"\x02" * (1024 + 512)  # % 1024 == 512, mas % 0x2000 != 512
    assert ra_normalize("SNES", odd) == odd
    assert playtendo_normalize("SNES", odd) == odd[512:]


def test_n64_byte_orders():
    z64 = b"\x80\x37\x12\x40" + bytes(range(60))
    v64 = bytearray(z64)
    v64[0::2], v64[1::2] = z64[1::2], z64[0::2]
    n64 = b"".join(z64[i:i + 4][::-1] for i in range(0, len(z64), 4))
    assert n64_to_z64(bytes(v64)) == z64
    assert n64_to_z64(n64) == z64
    assert rom_hashes("N64", bytes(v64)) == rom_hashes("N64", n64) == rom_hashes("N64", z64)


RAW_NOTES = {
    "Success": True,
    "CodeNotes": [
        {"User": "a", "Address": "0x00079b", "Note": "Room ID\n11 = Kraid"},
        {"User": "a", "Address": "0x000f8c", "Note": "[16-bit] Boss 1 HP"},
        {"User": "a", "Address": "0x0009c2", "Note": "[16-bit] Samus Energy"},
        {"User": "a", "Address": "0x001234", "Note": "''"},
        {"User": "a", "Address": "0x000100", "Note": "Music track"},
    ],
}


def test_notes_parse_and_filter():
    notes = parse_notes(RAW_NOTES)
    assert [n.address for n in notes] == [0x100, 0x79B, 0x9C2, 0xF8C]  # nota apagada some
    assert notes[3].size == 2 and notes[3].covers(0xF8D)
    rel = relevant_notes(notes, [0xF8D], include_location=True)
    assert {n.address for n in rel} == {0x79B, 0xF8C}  # cobre 0xF8D + nota de sala
    assert [n.address for n in location_candidates(notes)] == [0x79B, 0xF8C]  # sala e chefe
    text = notes_as_text(rel)
    assert "0x00079B: Room ID 11 = Kraid" in text


def test_size_tag_variants_seen_in_real_notes():
    raw = [
        {"Address": "0x0009c2", "Note": "16bit - Current Energy"},
        {"Address": "0x000a00", "Note": "[32 bit] Timer"},
        {"Address": "0x000b00", "Note": "(24-bit) Score"},
        {"Address": "0x000c00", "Note": "[8-bit] Flags\r\nBit0=16 bits de algo"},
        {"Address": "0x000d00", "Note": "Lives (max 16)"},
    ]
    sizes = {n.address: n.size for n in parse_notes(raw)}
    assert sizes == {0x9C2: 2, 0xA00: 4, 0xB00: 3, 0xC00: 1, 0xD00: 1}
