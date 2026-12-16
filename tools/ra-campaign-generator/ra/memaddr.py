"""Parser da sintaxe de condicoes do RetroAchievements (MemAddr / rcheevos).

Gera uma AST sem perder nada da string original. A conversao para a DSL do
Quest Engine fica em to_quest.py, que recusa explicitamente o que nao suporta.

Gramatica coberta (docs.retroachievements.org/developer-docs/condition-syntax):
  trigger   := grupo ("S" grupo)*            -- primeiro grupo = nucleo, demais = alt
  grupo     := condicao ("_" condicao)* | vazio
  condicao  := [FLAG ":"] operando [(cmp | arit) operando] [hits]
  hits      := "." N "." | "(" N ")"
  operando  := [d|p|b|~] "0x" [tamanho] HEX   -- memoria
             | [d|p|b|~] "f" [F|B|H|I|M|L] HEX -- memoria float
             | N | "-"N | "h"HEX | "f"N["."N] | "{recall}"
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import List, Optional, Tuple, Union

FLAGS = {
    "P": "PauseIf",
    "R": "ResetIf",
    "Z": "ResetNextIf",
    "A": "AddSource",
    "B": "SubSource",
    "C": "AddHits",
    "D": "SubHits",
    "I": "AddAddress",
    "N": "AndNext",
    "O": "OrNext",
    "M": "Measured",
    "G": "Measured%",
    "Q": "MeasuredIf",
    "T": "Trigger",
    "K": "Remember",
}

# Letra de tamanho depois de "0x" -> nome do tamanho.
MEM_SIZES = {
    "M": "bit0", "N": "bit1", "O": "bit2", "P": "bit3",
    "Q": "bit4", "R": "bit5", "S": "bit6", "T": "bit7",
    "L": "lower4", "U": "upper4",
    "H": "8bit", "W": "24bit", "X": "32bit",
    "K": "bitcount",
    "I": "16bit_be", "J": "24bit_be", "G": "32bit_be",
}
# Letra depois de "f" -> nome do tamanho float.
FLOAT_SIZES = {
    "F": "float", "B": "float_be", "H": "double32", "I": "double32_be",
    "M": "mbf32", "L": "mbf32_le",
}
SIZE_BYTES = {
    "bit0": 1, "bit1": 1, "bit2": 1, "bit3": 1, "bit4": 1, "bit5": 1, "bit6": 1, "bit7": 1,
    "lower4": 1, "upper4": 1, "8bit": 1, "bitcount": 1,
    "16bit": 2, "16bit_be": 2, "24bit": 3, "24bit_be": 3, "32bit": 4, "32bit_be": 4,
    "float": 4, "float_be": 4, "double32": 4, "double32_be": 4, "mbf32": 4, "mbf32_le": 4,
}
MODIFIERS = {"d": "delta", "p": "prior", "b": "bcd", "~": "invert"}
CMP_OPS = ("==", "!=", "<=", ">=", "=", "<", ">")
ARITH_OPS = ("*", "/", "&", "^", "%", "+", "-")
HEX = "0123456789abcdefABCDEF"


class MemAddrError(ValueError):
    """Erro de sintaxe, com a posicao na string original."""

    def __init__(self, text: str, pos: int, message: str):
        self.text = text
        self.pos = pos
        pointer = text + "\n" + " " * pos + "^"
        super().__init__(f"{message} (posicao {pos})\n{pointer}")


@dataclass(frozen=True)
class Operand:
    kind: str                       # "mem", "value", "float_value", "recall"
    size: Optional[str] = None      # para "mem"
    address: Optional[int] = None   # para "mem"
    modifier: Optional[str] = None  # None, "delta", "prior", "bcd", "invert"
    value: Union[int, float, None] = None

    @property
    def is_mem(self) -> bool:
        return self.kind == "mem"

    @property
    def is_float_mem(self) -> bool:
        return self.kind == "mem" and self.size in FLOAT_SIZES.values()


@dataclass(frozen=True)
class Condition:
    flag: Optional[str]          # letra do FLAGS ou None
    lhs: Operand
    op: Optional[str] = None     # comparacao ("=", "!=", ...) ou aritmetica ("*", ...)
    rhs: Optional[Operand] = None
    hits: int = 0
    text: str = ""               # trecho original

    @property
    def is_comparison(self) -> bool:
        return self.op in CMP_OPS

    @property
    def is_arithmetic(self) -> bool:
        return self.op in ARITH_OPS


@dataclass
class Trigger:
    core: List[Condition] = field(default_factory=list)
    alts: List[List[Condition]] = field(default_factory=list)

    def all_conditions(self) -> List[Condition]:
        out = list(self.core)
        for g in self.alts:
            out.extend(g)
        return out


@dataclass
class Leaderboard:
    start: Trigger
    cancel: Trigger
    submit: Trigger
    value: str  # VAL fica como texto; o Quest Engine ainda nao usa placar


class _Parser:
    def __init__(self, text: str):
        self.text = text
        self.pos = 0

    def error(self, message: str, pos: Optional[int] = None) -> MemAddrError:
        return MemAddrError(self.text, self.pos if pos is None else pos, message)

    def peek(self, n: int = 0) -> str:
        i = self.pos + n
        return self.text[i] if i < len(self.text) else ""

    def eof(self) -> bool:
        return self.pos >= len(self.text)

    def read_hex(self) -> int:
        start = self.pos
        while not self.eof() and self.peek() in HEX:
            self.pos += 1
        if start == self.pos:
            raise self.error("esperado numero hexadecimal")
        return int(self.text[start:self.pos], 16)

    def read_dec(self) -> int:
        start = self.pos
        while not self.eof() and self.peek().isdigit():
            self.pos += 1
        if start == self.pos:
            raise self.error("esperado numero decimal")
        return int(self.text[start:self.pos])

    def operand(self) -> Operand:
        start = self.pos
        if self.text.startswith("{recall}", self.pos):
            self.pos += len("{recall}")
            return Operand(kind="recall")
        modifier = None
        c = self.peek()
        nxt = self.text[self.pos + 1:self.pos + 3]
        if c.lower() in ("d", "p", "b") or c == "~":
            if nxt[:2].lower() == "0x" or (nxt[:1].lower() == "f" and nxt[1:2].upper() in FLOAT_SIZES):
                modifier = MODIFIERS[c.lower()]
                self.pos += 1
        if self.text[self.pos:self.pos + 2].lower() == "0x":
            self.pos += 2
            size = "16bit"
            ch = self.peek()
            if ch == " ":
                self.pos += 1
            elif ch.upper() in MEM_SIZES and ch not in HEX:
                size = MEM_SIZES[ch.upper()]
                self.pos += 1
            address = self.read_hex()
            return Operand(kind="mem", size=size, address=address, modifier=modifier)
        if self.peek().lower() == "f" and self.peek(1).upper() in FLOAT_SIZES and self.peek(2) in HEX and self.peek(2) != "":
            size = FLOAT_SIZES[self.peek(1).upper()]
            self.pos += 2
            address = self.read_hex()
            return Operand(kind="mem", size=size, address=address, modifier=modifier)
        if modifier is not None:
            raise self.error("modificador sem endereco de memoria", start)
        if self.peek().lower() == "f":  # constante float: f1.5
            self.pos += 1
            whole = self.read_dec()
            frac = 0.0
            if self.peek() == "." and self.peek(1).isdigit():
                self.pos += 1
                fstart = self.pos
                self.read_dec()
                frac = float("0." + self.text[fstart:self.pos])
            return Operand(kind="float_value", value=whole + frac)
        if self.peek().lower() == "h":
            self.pos += 1
            return Operand(kind="value", value=self.read_hex())
        negative = False
        if self.peek() == "-":
            negative = True
            self.pos += 1
        if not self.peek().isdigit():
            raise self.error("operando invalido", start)
        v = self.read_dec()
        return Operand(kind="value", value=-v if negative else v)

    def condition(self) -> Condition:
        start = self.pos
        flag = None
        if self.peek(1) == ":" and self.peek().upper() in FLAGS:
            flag = self.peek().upper()
            self.pos += 2
        lhs = self.operand()
        op = rhs = None
        for candidate in CMP_OPS + ARITH_OPS:
            if self.text.startswith(candidate, self.pos):
                op = "=" if candidate == "==" else candidate
                self.pos += len(candidate)
                rhs = self.operand()
                break
        hits = 0
        if self.peek() == "." and self.peek(1).isdigit():
            self.pos += 1
            hits = self.read_dec()
            if self.peek() != ".":
                raise self.error("hits precisa terminar com '.'")
            self.pos += 1
        elif self.peek() == "(" and self.peek(1).isdigit():
            self.pos += 1
            hits = self.read_dec()
            if self.peek() != ")":
                raise self.error("hits precisa terminar com ')'")
            self.pos += 1
        return Condition(flag=flag, lhs=lhs, op=op, rhs=rhs, hits=hits, text=self.text[start:self.pos])

    def group(self) -> List[Condition]:
        conds: List[Condition] = []
        if self.eof() or self.peek() in ("S", "s"):
            return conds
        while True:
            conds.append(self.condition())
            if self.peek() == "_":
                self.pos += 1
                continue
            return conds

    def trigger(self) -> Trigger:
        trig = Trigger(core=self.group())
        while not self.eof():
            if self.peek() not in ("S", "s"):
                raise self.error("esperado '_', 'S' ou fim da string")
            self.pos += 1
            trig.alts.append(self.group())
        return trig


def parse_trigger(text: str) -> Trigger:
    """Converte uma string MemAddr de conquista (ou parte de leaderboard) em AST."""
    text = text.strip()
    return _Parser(text).trigger()


def parse_leaderboard(text: str) -> Leaderboard:
    """Leaderboard: 'STA:...::CAN:...::SUB:...::VAL:...' (as quatro partes sao obrigatorias)."""
    parts = {}
    for chunk in text.strip().split("::"):
        key, sep, body = chunk.partition(":")
        key = key.upper()
        if not sep or key not in ("STA", "CAN", "SUB", "VAL", "PRO"):
            raise MemAddrError(text, text.find(chunk), f"parte de leaderboard desconhecida '{chunk[:8]}'")
        parts[key] = body
    missing = [k for k in ("STA", "CAN", "SUB", "VAL") if k not in parts]
    if missing:
        raise MemAddrError(text, 0, "leaderboard sem " + ", ".join(missing))
    return Leaderboard(
        start=parse_trigger(parts["STA"]),
        cancel=parse_trigger(parts["CAN"]),
        submit=parse_trigger(parts["SUB"]),
        value=parts["VAL"],
    )


def referenced_addresses(trigger: Trigger) -> List[Tuple[int, str]]:
    """(endereco, tamanho) de toda memoria lida pelo trigger, sem repeticao."""
    seen = []
    for c in trigger.all_conditions():
        for op in (c.lhs, c.rhs):
            if op is not None and op.is_mem and (op.address, op.size) not in seen:
                seen.append((op.address, op.size))
    return seen
