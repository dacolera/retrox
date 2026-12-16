"""Modelos Pydantic do campaign.json (espelho de schema/campaign.schema.json).

Validam tudo o que o pipeline gera antes de gravar: nenhum endereco fora do
mapa do sistema, nenhum campo desconhecido, nenhuma condicao sem comparacao.
"""
from __future__ import annotations

from typing import Dict, List, Literal, Optional, Union

from pydantic import BaseModel, ConfigDict, Field, field_validator, model_validator

from .to_quest import UnsupportedError, normalize_address

ValueType = Literal[
    "UINT8", "UINT16", "UINT16_LE", "UINT16_BE", "UINT24_LE", "UINT24_BE", "UINT32", "UINT32_LE", "UINT32_BE",
    "BIT0", "BIT1", "BIT2", "BIT3", "BIT4", "BIT5", "BIT6", "BIT7", "LOWER4", "UPPER4", "BITCOUNT",
]
Op = Literal[
    "EQUALS", "NOT_EQUALS", "GREATER_THAN", "LESS_THAN", "GREATER_EQ", "LESS_EQ",
    "CHANGED", "INCREASED", "DECREASED", "BIT_SET",
    "MULTIPLY", "DIVIDE", "BITWISE_AND", "BITWISE_XOR", "MODULO", "ADD", "SUBTRACT",
]
ARITH_OPS = {"MULTIPLY", "DIVIDE", "BITWISE_AND", "BITWISE_XOR", "MODULO", "ADD", "SUBTRACT"}
SOURCE_FLAGS = {"ADD_SOURCE", "SUB_SOURCE", "ADD_ADDRESS"}
Flag = Literal["NONE", "ADD_SOURCE", "SUB_SOURCE", "AND_NEXT", "OR_NEXT", "ADD_ADDRESS", "ADD_HITS", "SUB_HITS", "RESET_NEXT_IF"]
System = Literal[
    "DUMMY", "NES", "SNES", "N64", "SEGA_SMS", "SEGA_MD", "SEGA_SATURN", "SEGA_DC",
    "ARCADE_MODEL1", "ARCADE_MODEL2", "ARCADE_MODEL3", "ARCADE_NAOMI1", "ARCADE_NAOMI2", "ARCADE_ATOMISWAVE",
]
U32 = Union[int, str]
TYPE_BYTES = {"UINT16": 2, "UINT16_LE": 2, "UINT16_BE": 2, "UINT24_LE": 3, "UINT24_BE": 3,
              "UINT32": 4, "UINT32_LE": 4, "UINT32_BE": 4}

# Intervalos logicos validos por sistema (o mapa canonico do retrox).
LOGICAL_RANGES = {
    "NES": [(0x0000, 0x07FF), (0x6000, 0x7FFF)],
    "SNES": [(0x7E0000, 0x7FFFFF)],
    "N64": [(0x000000, 0x7FFFFF)],
}


def to_int(v: U32) -> int:
    if isinstance(v, bool):
        raise ValueError("booleano nao e numero")
    if isinstance(v, int):
        n = v
    else:
        s = v.strip()
        n = int(s, 16) if s.lower().startswith("0x") else int(s, 10)
    if not 0 <= n <= 0xFFFFFFFF:
        raise ValueError(f"{v} fora de 32 bits")
    return n


class _Strict(BaseModel):
    model_config = ConfigDict(extra="forbid")


class MemOperand(_Strict):
    address: U32
    type: ValueType = "UINT8"
    mod: Optional[Literal["current", "delta", "prior"]] = None
    bcd: Optional[bool] = None
    invert: Optional[bool] = None

    @field_validator("address")
    @classmethod
    def _addr(cls, v: U32) -> U32:
        to_int(v)
        return v


class ValueOperand(_Strict):
    value: U32


class Condition(_Strict):
    address: Optional[U32] = None
    lhs_value: Optional[U32] = None
    type: Optional[ValueType] = None
    mod: Optional[Literal["current", "delta", "prior"]] = None
    bcd: Optional[bool] = None
    invert: Optional[bool] = None
    op: Optional[Op] = None
    value: Optional[U32] = None
    rhs: Optional[Union[ValueOperand, MemOperand]] = None
    flag: Optional[Flag] = None
    hits: Optional[int] = Field(default=None, ge=0)
    desc: Optional[str] = None

    @model_validator(mode="after")
    def _shape(self) -> "Condition":
        if (self.address is None) == (self.lhs_value is None):
            raise ValueError("use address ou lhs_value (exatamente um)")
        for v in (self.address, self.lhs_value, self.value):
            if v is not None:
                to_int(v)
        if self.value is not None and self.rhs is not None:
            raise ValueError("use value ou rhs, nao os dois")
        source = self.flag in SOURCE_FLAGS
        if not source and self.op is None:
            raise ValueError("condicao sem op")
        if source and self.op is not None and self.op not in ARITH_OPS:
            raise ValueError(f"com flag {self.flag} o op precisa ser aritmetico")
        if not source and self.op in ARITH_OPS:
            raise ValueError("op aritmetico so vale com ADD_SOURCE, SUB_SOURCE ou ADD_ADDRESS")
        if self.op in ARITH_OPS and self.value is None and self.rhs is None:
            raise ValueError("op aritmetico precisa de value ou rhs")
        if self.flag == "ADD_ADDRESS" and self.address is None:
            raise ValueError("ADD_ADDRESS precisa ler memoria (address)")
        if self.op in ("CHANGED", "INCREASED", "DECREASED"):
            if self.address is None:
                raise ValueError(f"{self.op} precisa de address")
        elif not source and self.value is None and self.rhs is None:
            raise ValueError("falta o lado direito (value ou rhs)")
        return self

    def memory_refs(self):
        if self.address is not None:
            yield to_int(self.address), self.type or "UINT8"
        if isinstance(self.rhs, MemOperand):
            yield to_int(self.rhs.address), self.rhs.type


class MemoryLock(_Strict):
    address: U32
    value: U32
    type: Optional[Literal["UINT8", "UINT16", "UINT16_LE", "UINT16_BE", "UINT24_LE", "UINT24_BE", "UINT32", "UINT32_LE", "UINT32_BE"]] = None
    desc: Optional[str] = None


class Rules(_Strict):
    win_conditions: List[Condition] = []
    win_alt_groups: List[List[Condition]] = []
    fail_conditions: List[Condition] = []
    pause_conditions: List[Condition] = []
    memory_locks: List[MemoryLock] = []
    time_limit_seconds: Optional[float] = Field(default=None, gt=0)

    @model_validator(mode="after")
    def _has_win(self) -> "Rules":
        if not self.win_conditions and not self.win_alt_groups:
            raise ValueError("a etapa precisa de pelo menos uma condicao de vitoria")
        if any(not g for g in self.win_alt_groups):
            raise ValueError("win_alt_groups nao aceita grupo vazio")
        return self

    def all_conditions(self) -> List[Condition]:
        out = list(self.win_conditions) + list(self.fail_conditions) + list(self.pause_conditions)
        for g in self.win_alt_groups:
            out.extend(g)
        return out

    def static_refs(self):
        """Leituras de endereco fixo (as que seguem ADD_ADDRESS sao offsets e ficam de fora)."""
        lists = [self.win_conditions, self.fail_conditions, self.pause_conditions] + list(self.win_alt_groups)
        for conds in lists:
            indirect = False
            for c in conds:
                if not indirect:
                    yield from c.memory_refs()
                indirect = c.flag == "ADD_ADDRESS"


class Narration(_Strict):
    intro_audio: Optional[str] = None
    intro_title: Optional[str] = None
    intro_text: Optional[str] = None
    victory_audio: Optional[str] = None
    victory_text: Optional[str] = None
    hint_on_3_deaths: Optional[str] = None


class TeleportHint(_Strict):
    address: U32
    value: U32
    desc: Optional[str] = None


class Stage(_Strict):
    stage_id: str = Field(min_length=1)
    system: System
    rom_file: Optional[str] = None
    rom_sha1: Optional[str] = Field(default=None, pattern=r"^[0-9a-fA-F]{40}$")
    save_state_file: Optional[str] = None
    replay_backup_file: Optional[str] = None
    narration: Optional[Narration] = None
    rules: Rules
    studio_teleport_hints: List[TeleportHint] = []
    ra_source: Optional[Dict] = None

    @model_validator(mode="after")
    def _addresses_in_map(self) -> "Stage":
        ranges = LOGICAL_RANGES.get(self.system)
        if not ranges:
            return self
        refs = list(self.rules.static_refs())
        refs += [(to_int(l.address), l.type or "UINT8") for l in self.rules.memory_locks]
        refs += [(to_int(h.address), "UINT8") for h in self.studio_teleport_hints]
        for addr, t in refs:
            end = addr + TYPE_BYTES.get(t, 1) - 1
            if not any(lo <= addr and end <= hi for lo, hi in ranges):
                raise ValueError(f"{self.system}: endereco 0x{addr:X} ({t}) fora do mapa logico do sistema")
        return self


class Campaign(_Strict):
    campaign_id: str = Field(min_length=1)
    title: str = Field(min_length=1)
    author: Optional[str] = None
    mode: Literal["SEQUENTIAL", "SHUFFLE"] = "SEQUENTIAL"
    stages: List[Stage] = Field(min_length=1)

    @model_validator(mode="after")
    def _unique_ids(self) -> "Campaign":
        ids = [s.stage_id for s in self.stages]
        dup = {i for i in ids if ids.count(i) > 1}
        if dup:
            raise ValueError(f"stage_id repetido: {sorted(dup)}")
        return self


__all__ = ["Campaign", "Stage", "Rules", "Condition", "UnsupportedError", "normalize_address"]
