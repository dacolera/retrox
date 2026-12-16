#!/usr/bin/env python3
"""Etapa 2 (parte deterministica): converte logica do RA em uma etapa do Quest Engine.

Nenhuma IA aqui: o parser converte MemAddr/leaderboard e os modelos Pydantic
validam o resultado. A curadoria e a narracao por LLM entram depois, em cima
desta saida, sem poder mudar endereco nem logica.

Exemplos:
  python scripts/02_convert_rules.py --system SNES --memaddr '0xH079B=11_0x0F8C=0_d0x0F8C>0'
  python scripts/02_convert_rules.py --bundle cache_ra/games/123/bundle.json --achievement 4567
  python scripts/02_convert_rules.py --bundle cache_ra/games/123/bundle.json --leaderboard 89 --out etapa.json

Curadoria deterministica (fica registrada em ra_source.curation):
  --drop-ra TEXTO      tira a condicao logica que contem esse trecho RA exato
                       (ex.: a transicao de tela que nao acontece num save state)
  --extra-fail RA      acrescenta falha escrita em sintaxe RA (ex.: '0x 09c2=0')
Narracao e montagem:
  --intro-title/--intro-text/--victory-text/--hint/--time-limit
  --append-to campanha.json  acrescenta (ou substitui pelo stage_id) a etapa
"""
from __future__ import annotations

import argparse
import json
import re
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
    p.add_argument("--drop-ra", action="append", default=[], metavar="TEXTO")
    p.add_argument("--extra-fail", action="append", default=[], metavar="RA")
    p.add_argument("--intro-title")
    p.add_argument("--intro-text")
    p.add_argument("--victory-text")
    p.add_argument("--hint")
    p.add_argument("--time-limit", type=float)
    p.add_argument("--rom-sha1", help="sha1 da ROM normalizada (quest_baker --hash); acha a ROM pela biblioteca")
    p.add_argument("--state-dir", default="states",
                   help="pasta (relativa a campanha) do save state e do replay da etapa; '' para nao gravar caminhos")
    p.add_argument("--append-to", type=Path, help="campaign.json existente (ou novo) para receber a etapa")
    p.add_argument("--campaign-id", help="com --append-to num arquivo novo")
    p.add_argument("--campaign-title", help="com --append-to num arquivo novo")
    args = p.parse_args(argv)

    notes = []
    ra_source = {}
    title = None
    if args.bundle:
        bundle = json.loads(args.bundle.read_text(encoding="utf-8"))
        system = bundle["system"]
        notes = parse_notes([{"Address": n["address"], "Note": n["note"]} for n in bundle.get("code_notes", [])])
        ra_source = {"game_id": bundle["game"].get("ID"), "game_title": bundle["game"].get("Title")}
        if bundle.get("known_md5"):
            ra_source["rom_md5"] = bundle["known_md5"]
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
        convert = memaddr_to_rules if kind == "achievement" else leaderboard_to_rules
        conv = convert(system, mem, drop=args.drop_ra, extra_fail=args.extra_fail)
    except (MemAddrError, UnsupportedError) as e:
        print(f"nao convertido: {e}", file=sys.stderr)
        return 1

    used = relevant_notes(notes, conv.ra_addresses, include_location=False)
    # Valor exigido pela propria regra (ex.: sala == 11) vira sugestao de teleporte.
    # Condicao depois de ADD_ADDRESS usa offset, nao endereco: nunca vira teleporte.
    # Condicao T: e o desfecho (chefe derrotado), nao um lugar: tambem nao.
    required = {}
    indirect = False
    for c in conv.rules.get("win_conditions", []):
        if (not indirect and c.get("op") == "EQUALS" and "address" in c and "value" in c
                and c.get("type") == "UINT8" and "mod" not in c
                and c["address"] not in conv.outcome_addresses):
            required[c["address"]] = c["value"]
        indirect = c.get("flag") == "ADD_ADDRESS"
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
    if args.drop_ra or args.extra_fail:
        ra_source["curation"] = {"dropped": args.drop_ra, "extra_fail": args.extra_fail}
    narration = {}
    for key, value in (("intro_title", args.intro_title or title), ("intro_text", args.intro_text),
                       ("victory_text", args.victory_text), ("hint_on_3_deaths", args.hint)):
        if value:
            narration[key] = value
    if args.time_limit:
        conv.rules["time_limit_seconds"] = args.time_limit
    stage = build_stage(system, stage_id, conv, narration=narration or None, ra_source=ra_source, teleport_hints=hints)
    # Ordem dos campos como no schema: identificacao, conteudo, depois o resto.
    files = {}
    if args.rom_sha1:
        if not re.fullmatch(r"[0-9a-fA-F]{40}", args.rom_sha1):
            p.error("--rom-sha1: 40 digitos hexadecimais")
        files["rom_sha1"] = args.rom_sha1.lower()
    if args.state_dir:
        files["save_state_file"] = f"{args.state_dir.rstrip('/')}/{stage_id}.state"
        files["replay_backup_file"] = f"{args.state_dir.rstrip('/')}/{stage_id}.replay"
    if files:
        head = {k: stage[k] for k in ("stage_id", "system") if k in stage}
        stage = {**head, **files, **{k: v for k, v in stage.items() if k not in head}}
    campaign = {"campaign_id": stage_id, "title": title or stage_id, "author": "ra-campaign-generator",
                "mode": "SEQUENTIAL", "stages": [stage]}
    Campaign.model_validate(campaign)  # nada sai sem passar pelo schema

    if args.append_to:
        if args.append_to.exists():
            target = json.loads(args.append_to.read_text(encoding="utf-8"))
        else:
            if not (args.campaign_id and args.campaign_title):
                p.error("arquivo novo: informe --campaign-id e --campaign-title")
            target = {"campaign_id": args.campaign_id, "title": args.campaign_title,
                      "author": "ra-campaign-generator", "mode": "SEQUENTIAL", "stages": []}
        stages = [s for s in target["stages"] if s["stage_id"] != stage_id]
        replaced = len(stages) != len(target["stages"])
        index = next((i for i, s in enumerate(target["stages"]) if s["stage_id"] == stage_id), len(stages))
        stages.insert(index, stage)
        target["stages"] = stages
        Campaign.model_validate(target)
        args.append_to.write_text(json.dumps(target, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f"{'substituida' if replaced else 'acrescentada'}: {stage_id} em {args.append_to}")
        for w in conv.warnings:
            print(f"aviso: {w}", file=sys.stderr)
        return 0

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
