#!/usr/bin/env python3
"""Etapa 2 (parte deterministica): converte logica do RA em uma etapa do Quest Engine.

Nenhuma IA aqui: o parser converte MemAddr/leaderboard e os modelos Pydantic
validam o resultado. A curadoria e a narracao por LLM entram depois, em cima
desta saida, sem poder mudar endereco nem logica.

Exemplos:
  python scripts/02_convert_rules.py --system SNES --memaddr '0xH079B=11_0x0F8C=0_d0x0F8C>0'
  python scripts/02_convert_rules.py --bundle cache_ra/games/123/bundle.json --achievement 4567
  python scripts/02_convert_rules.py --bundle cache_ra/games/123/bundle.json --leaderboard 89 --out etapa.json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from ra.code_notes import location_candidates, notes_as_text, parse_notes, relevant_notes  # noqa: E402
from ra.memaddr import MemAddrError  # noqa: E402
from ra.models import Campaign  # noqa: E402
from ra.to_quest import (  # noqa: E402
    UnsupportedError,
    build_stage,
    format_address,
    leaderboard_to_rules,
    memaddr_to_rules,
    normalize_address,
)


def slug(text: str) -> str:
    out = "".join(ch.lower() if ch.isalnum() else "_" for ch in text)
    return "_".join(filter(None, out.split("_")))[:48] or "etapa"


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--system", choices=["NES", "SNES", "N64"])
    p.add_argument("--memaddr", help="string MemAddr de conquista")
    p.add_argument("--leaderboard-mem", help="string STA/CAN/SUB/VAL de leaderboard")
    p.add_argument("--bundle", type=Path, help="bundle.json do 01_fetch_ra_data.py")
    p.add_argument("--achievement", type=int)
    p.add_argument("--leaderboard", type=int)
    p.add_argument("--stage-id")
    p.add_argument("--out", type=Path, help="grava uma campanha de uma etapa")
    args = p.parse_args(argv)

    notes = []
    ra_source = {}
    title = None
    if args.bundle:
        bundle = json.loads(args.bundle.read_text(encoding="utf-8"))
        system = bundle["system"]
        notes = parse_notes([{"Address": n["address"], "Note": n["note"]} for n in bundle.get("code_notes", [])])
        ra_source = {"game_id": bundle["game"].get("ID"), "game_title": bundle["game"].get("Title")}
        if args.achievement:
            ach = next((a for a in bundle["achievements"] if a["id"] == args.achievement), None)
            if not ach:
                p.error(f"conquista {args.achievement} nao esta no bundle")
            mem, kind, title = ach["mem_addr"], "achievement", ach["title"]
            ra_source.update(achievement_id=ach["id"], achievement_title=ach["title"], mem_addr=mem)
        elif args.leaderboard:
            lb = next((l for l in bundle["leaderboards"] if l["id"] == args.leaderboard), None)
            if not lb or not lb.get("mem"):
                p.error(f"leaderboard {args.leaderboard} sem logica no bundle (rode o 01 com --patch)")
            mem, kind, title = lb["mem"], "leaderboard", lb["title"]
            ra_source.update(leaderboard_id=lb["id"], leaderboard_title=lb["title"], mem=mem)
        else:
            p.error("com --bundle, informe --achievement ou --leaderboard")
    else:
        if not args.system:
            p.error("informe --system (ou --bundle)")
        system = args.system
        if args.memaddr:
            mem, kind = args.memaddr, "achievement"
            ra_source["mem_addr"] = mem
        elif args.leaderboard_mem:
            mem, kind = args.leaderboard_mem, "leaderboard"
            ra_source["mem"] = mem
        else:
            p.error("informe --memaddr ou --leaderboard-mem")

    try:
        conv = memaddr_to_rules(system, mem) if kind == "achievement" else leaderboard_to_rules(system, mem)
    except (MemAddrError, UnsupportedError) as e:
        print(f"nao convertido: {e}", file=sys.stderr)
        return 1

    used = relevant_notes(notes, conv.ra_addresses, include_location=False)
    # Valor exigido pela propria regra (ex.: sala == 11) vira sugestao de teleporte.
    required = {}
    for c in conv.rules.get("win_conditions", []):
        if c.get("op") == "EQUALS" and "address" in c and "value" in c and c.get("type") == "UINT8" and "mod" not in c:
            required[c["address"]] = c["value"]
    hints = []
    for n in location_candidates(notes):
        if n.address not in conv.ra_addresses:
            continue
        try:
            addr = format_address(system, normalize_address(system, n.address))
        except UnsupportedError:
            continue
        if addr in required:
            hints.append({"address": addr, "value": required[addr], "desc": n.first_line})

    stage_id = args.stage_id or f"{system.lower()}_{slug(title or 'etapa')}"
    narration = {"intro_title": title} if title else None
    stage = build_stage(system, stage_id, conv, narration=narration, ra_source=ra_source, teleport_hints=hints)
    campaign = {"campaign_id": stage_id, "title": title or stage_id, "author": "ra-campaign-generator",
                "mode": "SEQUENTIAL", "stages": [stage]}
    Campaign.model_validate(campaign)  # nada sai sem passar pelo schema

    text = json.dumps(campaign if args.out else stage, ensure_ascii=False, indent=2)
    if args.out:
        args.out.write_text(text + "\n", encoding="utf-8")
        print(f"gravado: {args.out}")
    else:
        print(text)
    for w in conv.warnings:
        print(f"aviso: {w}", file=sys.stderr)
    if used:
        print("Code Notes usadas:\n" + notes_as_text(used), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
