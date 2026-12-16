"""Code Notes: limpeza e filtro para mandar so o que importa a cada etapa.

Formato esperado (dorequest.php?r=codenotes2): {"Success": true, "CodeNotes":
[{"User": ..., "Address": "0x00b0", "Note": "..."}]}. Tambem aceita a lista crua.
"""
from __future__ import annotations

import re
from dataclasses import dataclass
from typing import Dict, Iterable, List, Union

# Notas que costumam dizer onde o jogador esta (para studio_teleport_hints).
LOCATION_WORDS = re.compile(
    r"\b(stage|level|room|area|world|map|scene|zone|act|round|fase|sala|mundo|boss|chefe)\b", re.IGNORECASE
)
# "[16-bit]", "[16 bit]", "16bit - ...", "(32-bit)": o tamanho vem da primeira linha.
SIZE_TAG = re.compile(r"(?<![0-9a-z])(8|16|24|32)[\s-]*bits?\b", re.IGNORECASE)


@dataclass(frozen=True)
class CodeNote:
    address: int
    note: str
    size: int  # bytes cobertos (pela etiqueta [16-bit] etc.; 1 se nao houver)

    def covers(self, address: int) -> bool:
        return self.address <= address < self.address + self.size

    @property
    def first_line(self) -> str:
        return self.note.strip().splitlines()[0].strip() if self.note.strip() else ""


def parse_notes(raw: Union[Dict, List]) -> List[CodeNote]:
    items = raw.get("CodeNotes", []) if isinstance(raw, dict) else raw
    notes = []
    for item in items:
        text = (item.get("Note") or "").strip()
        if not text or text == "''":
            continue  # nota apagada
        try:
            address = int(str(item.get("Address")), 16)
        except ValueError:
            continue
        m = SIZE_TAG.search(text.splitlines()[0])
        size = int(m.group(1)) // 8 if m else 1
        notes.append(CodeNote(address=address, note=text, size=size))
    notes.sort(key=lambda n: n.address)
    return notes


def relevant_notes(notes: Iterable[CodeNote], addresses: Iterable[int], include_location: bool = True) -> List[CodeNote]:
    """Notas que cobrem os enderecos usados, mais (opcional) as de localizacao."""
    wanted = list(addresses)
    out = []
    for n in notes:
        if any(n.covers(a) for a in wanted) or (include_location and LOCATION_WORDS.search(n.first_line)):
            out.append(n)
    return out


def location_candidates(notes: Iterable[CodeNote]) -> List[CodeNote]:
    """Notas que parecem fase/sala/chefe: ponto de partida para studio_teleport_hints."""
    return [n for n in notes if LOCATION_WORDS.search(n.first_line)]


def notes_as_text(notes: Iterable[CodeNote], max_chars_per_note: int = 400) -> str:
    """Texto compacto para mandar a um LLM (economiza tokens)."""
    lines = []
    for n in notes:
        body = " ".join(n.note.split())
        if len(body) > max_chars_per_note:
            body = body[: max_chars_per_note - 3] + "..."
        lines.append(f"0x{n.address:06X}: {body}")
    return "\n".join(lines)
