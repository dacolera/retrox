"""Hashes de ROM: MD5 no padrao do RetroAchievements e SHA-1 no padrao do playtendo.

As duas normalizacoes quase coincidem, mas nao sao iguais:
  - NES:  o RA tira so o header iNES de 16 bytes; o playtendo tira tambem o
          trainer de 512 bytes (bit 2 do byte 6), quando existe.
  - SNES: o RA tira o header de copiadora quando tamanho % 0x2000 == 512; o
          playtendo usa tamanho % 1024 == 512.
  - N64:  os dois convertem .v64 e .n64 para .z64 (big-endian) antes do hash.
Confira o MD5 contra API_GetGameHashes quando o jogo for encontrado.
"""
from __future__ import annotations

import hashlib
from dataclasses import dataclass

N64_Z64 = b"\x80\x37\x12\x40"
N64_V64 = b"\x37\x80\x40\x12"
N64_N64 = b"\x40\x12\x37\x80"


@dataclass(frozen=True)
class RomHashes:
    md5: str   # padrao RetroAchievements
    sha1: str  # padrao playtendo (rom_sha1 do campaign.json)


def n64_to_z64(data: bytes) -> bytes:
    head = data[:4]
    if head == N64_V64:
        b = bytearray(data)
        b[0::2], b[1::2] = data[1::2], data[0::2]
        return bytes(b)
    if head == N64_N64:
        b = bytearray(len(data))
        for i in range(0, len(data) - len(data) % 4, 4):
            b[i:i + 4] = data[i:i + 4][::-1]
        return bytes(b)
    return data


def ra_normalize(system: str, data: bytes) -> bytes:
    if system == "NES":
        return data[16:] if data[:4] == b"NES\x1a" else data
    if system == "SNES":
        return data[512:] if len(data) % 0x2000 == 512 else data
    if system == "N64":
        return n64_to_z64(data)
    return data


def playtendo_normalize(system: str, data: bytes) -> bytes:
    if system == "NES":
        if data[:4] != b"NES\x1a":
            return data
        trainer = 512 if len(data) > 6 and data[6] & 0x04 else 0
        return data[16 + trainer:]
    if system == "SNES":
        return data[512:] if len(data) % 1024 == 512 else data
    if system == "N64":
        return n64_to_z64(data)
    return data


def rom_hashes(system: str, data: bytes) -> RomHashes:
    return RomHashes(
        md5=hashlib.md5(ra_normalize(system, data)).hexdigest(),
        sha1=hashlib.sha1(playtendo_normalize(system, data)).hexdigest(),
    )
