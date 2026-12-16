"""Conversao deterministica da AST do RetroAchievements para a DSL do Quest Engine.

Regras de rota (por condicao logica = cadeia de A:/B:/I:/C:/D:/N:/O: + condicao final):
  - sem flag, T:, M:, G:, Q:  -> win_conditions (nucleo) ou win_alt_groups (alt)
  - R: (ResetIf)              -> fail_conditions
  - P: (PauseIf)              -> pause_conditions
Ponteiros (I: AddAddress) viram ADD_ADDRESS; a condicao seguinte usa offsets.
Aritmetica (*, /, &, ^, %, +, -) vale em A:, B: e I:, como no RA. Comparacao
em A:/B:/I: e ignorada, como o rcheevos faz com conjuntos antigos.
C:/D: (AddHits/SubHits) viram ADD_HITS/SUB_HITS; Z: (ResetNextIf) vira
RESET_NEXT_IF (zera hits da proxima condicao, nao e falha).
Nao suportado (erro explicito, nada convertido pela metade): K:/{recall},
floats, aritmetica em condicao final.

Enderecos (mapa canonico do retrox, docs/memory_maps.md):
  - NES:  RA 0x0000-0x1FFF -> RAM interna 0x0000-0x07FF (espelhos dobrados);
          RA 0x6000-0x7FFF -> SRAM do cartucho no mesmo endereco.
  - SNES: RA 0x000000-0x01FFFF -> WRAM 0x7E0000-0x7FFFFF. SRAM (0x020000+) ainda nao.
  - N64:  o RA enxerga a RDRAM em palavras de 32 bits little-endian (como o
          mupen64plus guarda): o byte RA A e o byte real A ^ 3. O retrox usa a
          RDRAM na ordem do console (big-endian), entao cada leitura e
          traduzida: 8 bits em A -> A ^ 3; 16 bits LE em A par -> UINT16_BE em
          A ^ 2; 32 bits LE em A alinhado -> UINT32_BE em A; os prefixos BE do
          RA trocam para LE. Leitura desalinhada que cruza palavra e recusada.
          Conferido com as Code Notes do Super Mario 64 (nivel, HP, moedas e
          estrelas batem com os simbolos conhecidos).
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

from .memaddr import Condition, Operand, Trigger, parse_leaderboard, parse_trigger

RA_CONSOLE_IDS = {"NES": 7, "SNES": 3, "N64": 2}
ADDRESS_WIDTH = {"NES": 4, "SNES": 6, "N64": 8, "DUMMY": 4}

SIZE_TO_TYPE = {
    "8bit": "UINT8",
    "16bit": "UINT16_LE",
    "24bit": "UINT24_LE",
    "32bit": "UINT32_LE",
    "16bit_be": "UINT16_BE",
    "24bit_be": "UINT24_BE",
    "32bit_be": "UINT32_BE",
    "bit0": "BIT0", "bit1": "BIT1", "bit2": "BIT2", "bit3": "BIT3",
    "bit4": "BIT4", "bit5": "BIT5", "bit6": "BIT6", "bit7": "BIT7",
    "lower4": "LOWER4",
    "upper4": "UPPER4",
    "bitcount": "BITCOUNT",
}
SIZE_BYTES = {"16bit": 2, "16bit_be": 2, "24bit": 3, "24bit_be": 3, "32bit": 4, "32bit_be": 4}
CMP_TO_OP = {
    "=": "EQUALS",
    "!=": "NOT_EQUALS",
    "<": "LESS_THAN",
    "<=": "LESS_EQ",
    ">": "GREATER_THAN",
    ">=": "GREATER_EQ",
}
DELTA_SUGAR = {"!=": "CHANGED", ">": "INCREASED", "<": "DECREASED"}
# Forma invertida do RA: "d0xH10>0xH10" = o valor anterior era maior = DECREASED.
DELTA_SUGAR_REVERSED = {"!=": "CHANGED", ">": "DECREASED", "<": "INCREASED"}
CHAIN_FLAGS = {"A": "ADD_SOURCE", "B": "SUB_SOURCE", "N": "AND_NEXT", "O": "OR_NEXT", "I": "ADD_ADDRESS",
               "C": "ADD_HITS", "D": "SUB_HITS", "Z": "RESET_NEXT_IF"}
SOURCE_OUT = {"ADD_SOURCE", "SUB_SOURCE", "ADD_ADDRESS"}
ARITH_TO_OP = {"*": "MULTIPLY", "/": "DIVIDE", "&": "BITWISE_AND", "^": "BITWISE_XOR", "%": "MODULO",
               "+": "ADD", "-": "SUBTRACT"}
WIN_FLAGS = {None, "T", "M", "G", "Q"}
UNSUPPORTED_FLAGS = {
    "K": "Remember/Recall",
}


class UnsupportedError(ValueError):
    """A string e valida no RA, mas usa algo que o Quest Engine ainda nao suporta."""


@dataclass
class Conversion:
    rules: Dict
    warnings: List[str] = field(default_factory=list)
    ra_addresses: List[int] = field(default_factory=list)
    # Enderecos (ja no formato das regras) das condicoes T: (Trigger): o RA
    # marca com T: o momento da conquista (chefe derrotado, fase concluida).
    # E o desfecho da etapa, nunca um ponto de partida para teleporte.
    outcome_addresses: List[str] = field(default_factory=list)


def normalize_address(system: str, address: int, nbytes: int = 1) -> int:
    """Endereco RA -> endereco logico do IRetroCore. UnsupportedError se fora do mapa."""
    end = address + nbytes - 1
    if system == "NES":
        if address < 0x2000:
            folded = address & 0x07FF
            if folded + nbytes > 0x0800:
                raise UnsupportedError(f"NES: leitura de {nbytes} bytes em 0x{address:04X} atravessa o fim da RAM")
            return folded
        if 0x6000 <= address and end < 0x8000:
            return address
        raise UnsupportedError(f"NES: endereco 0x{address:04X} fora da RAM interna e da SRAM")
    if system == "SNES":
        if end < 0x20000:
            return 0x7E0000 + address
        raise UnsupportedError(f"SNES: endereco RA 0x{address:06X} nao e WRAM (SRAM e extras ainda nao mapeados)")
    if system == "N64":
        if end >= 0x800000:
            raise UnsupportedError(f"N64: endereco RA 0x{address:06X} fora da RDRAM de 8 MB")
        if nbytes != 1:
            raise UnsupportedError("N64: use map_operand para leituras de mais de 1 byte")
        return address ^ 3
    if system == "DUMMY":
        return address
    raise UnsupportedError(f"sistema sem mapa de enderecos: {system}")


# Leituras largas no N64: o RA ve cada palavra de 32 bits invertida, entao uma
# leitura de n bytes em A (que nao cruze palavra: A % 4 + n <= 4) e, na RDRAM
# na ordem do console, a leitura de n bytes em (A + n - 1) ^ 3 com a ordem de
# bytes trocada. Tamanho RA -> (bytes, tipo no retrox).
_N64_WIDE = {
    "16bit": (2, "UINT16_BE"),
    "16bit_be": (2, "UINT16_LE"),
    "24bit": (3, "UINT24_BE"),
    "24bit_be": (3, "UINT24_LE"),
    "32bit": (4, "UINT32_BE"),
    "32bit_be": (4, "UINT32_LE"),
}


def _n64_wide(address: int, size: str, what: str):
    nbytes, qtype = _N64_WIDE[size]
    if address % 4 + nbytes > 4:
        raise UnsupportedError(f"N64: {what} 0x{address:X} com {nbytes} bytes cruza palavra de 32 bits")
    return (address + nbytes - 1) ^ 3, qtype


def map_operand(system: str, address: int, size: str):
    """(endereco RA, tamanho RA) -> (endereco logico, tipo do campaign.json)."""
    if size not in SIZE_TO_TYPE:
        raise UnsupportedError(f"tamanho de memoria nao suportado: {size}")
    nbytes = SIZE_BYTES.get(size, 1)
    if system == "N64" and size in _N64_WIDE:
        if address + nbytes - 1 >= 0x800000:
            raise UnsupportedError(f"N64: endereco RA 0x{address:06X} fora da RDRAM de 8 MB")
        return _n64_wide(address, size, "leitura em")
    return normalize_address(system, address, nbytes), SIZE_TO_TYPE[size]


def map_indirect(system: str, offset: int, size: str):
    """Offset depois de um ponteiro (I:) -> (offset logico, tipo).

    O endereco final e ponteiro + offset, calculado em execucao. A traducao do
    offset vale enquanto o ponteiro aponta para o inicio de uma palavra de 32
    bits (no N64, ponteiros de struct sao alinhados), e nao ha checagem de
    faixa: o motor le 0 fora das regioes, como o RA.
    """
    if size not in SIZE_TO_TYPE:
        raise UnsupportedError(f"tamanho de memoria nao suportado: {size}")
    if system == "N64":
        if size in _N64_WIDE:
            return _n64_wide(offset, size, "offset de ponteiro")
        return offset ^ 3, SIZE_TO_TYPE[size]
    if system == "SNES":
        return 0x7E0000 + offset, SIZE_TO_TYPE[size]  # ponteiros do RA sao relativos a WRAM
    return offset, SIZE_TO_TYPE[size]


def format_address(system: str, address: int) -> str:
    return f"0x{address:0{ADDRESS_WIDTH.get(system, 6)}X}"


def _mem_fields(system: str, op: Operand, indirect: bool = False) -> Dict:
    if op.is_float_mem:
        raise UnsupportedError(f"leitura float ({op.size}) nao suportada")
    address, qtype = (map_indirect if indirect else map_operand)(system, op.address, op.size)
    out = {"address": format_address(system, address), "type": qtype}
    if op.modifier == "delta":
        out["mod"] = "delta"
    elif op.modifier == "prior":
        out["mod"] = "prior"
    elif op.modifier == "bcd":
        out["bcd"] = True
    elif op.modifier == "invert":
        out["invert"] = True
    return out


def _const(op: Operand) -> int:
    if op.kind == "float_value":
        raise UnsupportedError("constante float nao suportada")
    if op.kind == "recall":
        raise UnsupportedError("{recall} nao suportado")
    v = int(op.value)
    if v < 0:
        # A DSL compara em 32 bits sem sinal; negativo so faz sentido com SubSource.
        raise UnsupportedError(f"constante negativa ({v}) nao suportada")
    return v


def _is_constant(c: Condition) -> bool:
    return c.flag is None and c.is_comparison and not c.lhs.is_mem and c.rhs is not None and not c.rhs.is_mem


def _constant_result(c: Condition) -> bool:
    a, b = _const(c.lhs), _const(c.rhs)
    return {"=": a == b, "!=": a != b, "<": a < b, "<=": a <= b, ">": a > b, ">=": a >= b}[c.op]


def convert_condition(system: str, c: Condition, flag_out: Optional[str], indirect: bool = False) -> Dict:
    """Uma condicao RA -> objeto de condicao do campaign.json.

    indirect: a condicao anterior foi I: (os enderecos desta sao offsets).
    """
    if c.flag in UNSUPPORTED_FLAGS:
        raise UnsupportedError(f"flag {c.flag}: {UNSUPPORTED_FLAGS[c.flag]} nao suportada ('{c.text}')")
    source = flag_out in SOURCE_OUT
    if c.is_arithmetic and not source:
        raise UnsupportedError(f"aritmetica '{c.op}' em condicao final nao suportada ('{c.text}')")
    out: Dict = {}
    if c.lhs.is_mem:
        out.update(_mem_fields(system, c.lhs, indirect))
    else:
        out["lhs_value"] = _const(c.lhs)

    if source:
        if not c.lhs.is_mem and flag_out == "ADD_ADDRESS":
            raise UnsupportedError(f"AddAddress de constante nao faz sentido ('{c.text}')")
        # Comparacao aqui e resto de conjunto antigo: o rcheevos a descarta
        # (rc_condition.c, "legacy achievements"), e o conversor tambem.
        if c.op is not None and c.is_arithmetic:
            out["op"] = ARITH_TO_OP[c.op]
            if c.rhs.is_mem:
                out["rhs"] = _mem_fields(system, c.rhs, indirect)
            else:
                out["value"] = _const(c.rhs)
    else:
        if not c.is_comparison or c.rhs is None:
            raise UnsupportedError(f"condicao sem comparacao ('{c.text}')")
        rhs = c.rhs
        lhs = c.lhs
        sugar = (
            lhs.is_mem and lhs.modifier is None and rhs.is_mem and rhs.modifier == "delta"
            and rhs.address == lhs.address and rhs.size == lhs.size and c.op in DELTA_SUGAR
        )
        reversed_sugar = (
            lhs.is_mem and lhs.modifier == "delta" and rhs.is_mem and rhs.modifier is None
            and rhs.address == lhs.address and rhs.size == lhs.size and c.op in DELTA_SUGAR_REVERSED
        )
        if sugar:
            out["op"] = DELTA_SUGAR[c.op]
        elif reversed_sugar:
            out.pop("mod", None)  # o lado esquerdo vira o valor atual
            out["op"] = DELTA_SUGAR_REVERSED[c.op]
        else:
            out["op"] = CMP_TO_OP[c.op]
            if rhs.is_mem:
                out["rhs"] = _mem_fields(system, rhs, indirect)
            else:
                out["value"] = _const(rhs)
    if c.hits:
        out["hits"] = c.hits
    if flag_out:
        out["flag"] = flag_out
    out["desc"] = f"RA: {c.text}"
    return out


def _units(group: List[Condition]) -> List[Tuple[List[Condition], Optional[str]]]:
    """Divide o grupo em condicoes logicas: (cadeia, flag da condicao final)."""
    units, pending = [], []
    for c in group:
        if c.flag in CHAIN_FLAGS:
            pending.append(c)
            continue
        units.append((pending + [c], c.flag))
        pending = []
    if pending:
        raise UnsupportedError("grupo termina com uma condicao encadeada sem continuacao")
    return units


def _convert_unit(system: str, chain: List[Condition]) -> List[Dict]:
    out = []
    indirect = False
    for i, c in enumerate(chain):
        last = i == len(chain) - 1
        out.append(convert_condition(system, c, None if last else CHAIN_FLAGS[c.flag], indirect))
        indirect = c.flag == "I"
    return out


def _static_addresses(trig: Trigger) -> List[int]:
    """Enderecos RA fixos (offsets depois de I: ficam de fora: nao sao enderecos)."""
    addrs = set()
    for group in [trig.core] + trig.alts:
        indirect = False
        for c in group:
            if not indirect:
                for op in (c.lhs, c.rhs):
                    if op is not None and op.is_mem:
                        addrs.add(op.address)
            indirect = c.flag == "I"
    return sorted(addrs)


def trigger_to_rules(system: str, trig: Trigger) -> Conversion:
    """Conquista (trigger) -> bloco rules."""
    win: List[Dict] = []
    alts: List[List[Dict]] = []
    fail: List[Dict] = []
    pause: List[Dict] = []
    warnings: List[str] = []
    outcome: List[str] = []

    def route(group: List[Condition], target: List[Dict], is_alt: bool) -> bool:
        """Retorna False se o grupo tem uma constante falsa (nunca dispara)."""
        alive = True
        for chain, flag in _units(group):
            if flag in UNSUPPORTED_FLAGS:
                raise UnsupportedError(f"flag {flag}: {UNSUPPORTED_FLAGS[flag]} nao suportada ('{chain[-1].text}')")
            if len(chain) == 1 and _is_constant(chain[0]):
                if not _constant_result(chain[0]):
                    alive = False
                continue  # constante verdadeira (ex.: 1=1) nao acrescenta nada
            converted = _convert_unit(system, chain)
            if flag == "R":
                warnings.append("ResetIf virou falha; confira se e morte/dano ou so protecao do RA: " + chain[-1].text)
                fail.extend(converted)
            elif flag == "P":
                if is_alt:
                    warnings.append("PauseIf de grupo alternativo virou pausa global: " + chain[-1].text)
                pause.extend(converted)
            else:
                if flag in ("M", "G", "Q"):
                    warnings.append(f"flag {flag}: tratada como condicao comum (progresso ignorado): {chain[-1].text}")
                if flag == "T" and "address" in converted[-1]:
                    outcome.append(converted[-1]["address"])
                target.extend(converted)
        return alive

    if not route(trig.core, win, False):
        raise UnsupportedError("o grupo nucleo tem uma condicao sempre falsa: a conquista nunca dispararia")
    for g in trig.alts:
        group: List[Dict] = []
        if route(g, group, True):
            alts.append(group if group else [{"lhs_value": 1, "op": "EQUALS", "value": 1, "desc": "RA: 1=1"}])
    if trig.alts and not alts:
        raise UnsupportedError("todos os grupos alternativos sao sempre falsos")
    if not win and not alts:
        raise UnsupportedError("sem condicao de vitoria depois da conversao")

    rules: Dict = {"win_conditions": win}
    if alts:
        rules["win_alt_groups"] = alts
    if fail:
        rules["fail_conditions"] = fail
    if pause:
        rules["pause_conditions"] = pause
    return Conversion(rules=rules, warnings=warnings, ra_addresses=_static_addresses(trig),
                      outcome_addresses=sorted(set(outcome)))


def drop_conditions(trig: Trigger, drop: List[str], used: Optional[set] = None) -> Trigger:
    """Curadoria: tira do trigger as condicoes logicas que contem algum texto RA de `drop`.

    A cadeia inteira (A:/B:/N:/O: + condicao final) sai junto, para nao deixar
    encadeamento pela metade. `used` acumula os textos que acharam alvo.
    """
    wanted = set(drop)

    def keep(group: List[Condition]) -> List[Condition]:
        out: List[Condition] = []
        for chain, _flag in _units(group):
            hit = {c.text for c in chain} & wanted
            if hit:
                if used is not None:
                    used.update(hit)
                continue
            out.extend(chain)
        return out

    return Trigger(core=keep(trig.core), alts=[keep(g) for g in trig.alts])


def _check_drops(drop: List[str], used: set) -> None:
    missing = [d for d in drop if d not in used]
    if missing:
        raise UnsupportedError("--drop-ra sem alvo (o texto precisa ser igual ao da condicao RA): " + ", ".join(missing))


def extra_fail_conditions(system: str, texts: List[str]) -> List[Dict]:
    """Curadoria: falhas extras escritas em sintaxe RA (ex.: '0x 09c2=0'), pelo mesmo conversor."""
    out: List[Dict] = []
    for text in texts:
        trig = parse_trigger(text)
        if trig.alts:
            raise UnsupportedError(f"falha extra nao aceita grupos alternativos: {text}")
        for chain, flag in _units(trig.core):
            if flag not in (None, "R"):
                raise UnsupportedError(f"falha extra com flag {flag} nao suportada: {text}")
            converted = _convert_unit(system, chain)
            for c in converted:
                c["desc"] = c["desc"].replace("RA: ", "curadoria: ", 1)
            out.extend(converted)
    return out


def memaddr_to_rules(system: str, memaddr: str, drop: Optional[List[str]] = None,
                     extra_fail: Optional[List[str]] = None) -> Conversion:
    trig = parse_trigger(memaddr)
    if drop:
        used: set = set()
        trig = drop_conditions(trig, drop, used)
        _check_drops(drop, used)
    conv = trigger_to_rules(system, trig)
    if extra_fail:
        conv.rules["fail_conditions"] = conv.rules.get("fail_conditions", []) + extra_fail_conditions(system, extra_fail)
    return conv


def _and_chain(system: str, groups: List[List[Condition]]) -> Optional[List[Dict]]:
    """Grupos em E -> uma unica condicao logica com AND_NEXT. None se sempre falsa."""
    units: List[List[Condition]] = []
    for group in groups:
        for chain, flag in _units(group):
            if flag not in (None, "T"):
                raise UnsupportedError(f"flag {flag} dentro do CAN de leaderboard nao suportada")
            if len(chain) == 1 and _is_constant(chain[0]):
                if not _constant_result(chain[0]):
                    return None
                continue
            units.append(chain)
    if not units:
        return []  # sempre verdadeira
    out: List[Dict] = []
    for i, chain in enumerate(units):
        converted = _convert_unit(system, chain)
        if i < len(units) - 1:
            if converted[-1].get("hits"):
                raise UnsupportedError("hits no meio de um CAN com varias condicoes nao suportado")
            converted[-1]["flag"] = "AND_NEXT"
        out.extend(converted)
    return out


def leaderboard_to_rules(system: str, mem: str, drop: Optional[List[str]] = None,
                         extra_fail: Optional[List[str]] = None) -> Conversion:
    """Leaderboard: SUB vira vitoria, CAN vira falha e STA vai para ra_source (inicio da cena)."""
    lb = parse_leaderboard(mem)
    if drop:
        used: set = set()
        lb.submit = drop_conditions(lb.submit, drop, used)
        lb.cancel = drop_conditions(lb.cancel, drop, used)
        _check_drops(drop, used)
    conv = trigger_to_rules(system, lb.submit)
    fail = list(conv.rules.get("fail_conditions", []))
    can_groups = [lb.cancel.core] if not lb.cancel.alts else [lb.cancel.core + alt for alt in lb.cancel.alts]
    for groups in can_groups:
        chain = _and_chain(system, [groups])
        if chain is None:
            continue
        if not chain:
            raise UnsupportedError("CAN sempre verdadeiro: a etapa falharia no primeiro quadro")
        fail.extend(chain)
    if extra_fail:
        fail.extend(extra_fail_conditions(system, extra_fail))
    if fail:
        conv.rules["fail_conditions"] = fail
    return conv


def build_stage(
    system: str,
    stage_id: str,
    conversion: Conversion,
    narration: Optional[Dict] = None,
    ra_source: Optional[Dict] = None,
    teleport_hints: Optional[List[Dict]] = None,
) -> Dict:
    stage: Dict = {"stage_id": stage_id, "system": system}
    if narration:
        stage["narration"] = narration
    if teleport_hints:
        stage["studio_teleport_hints"] = teleport_hints
    stage["rules"] = conversion.rules
    if ra_source:
        stage["ra_source"] = ra_source
    return stage
