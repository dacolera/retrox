#!/usr/bin/env python3
"""Etapa 1: baixa e guarda em cache os dados do RetroAchievements de uma ROM.

Uso:
  RA_API_KEY=... python scripts/01_fetch_ra_data.py --rom jogo.sfc --system SNES [--code-notes] [--patch]
  RA_API_KEY=... python scripts/01_fetch_ra_data.py --game-id 236 --system SNES --code-notes

A API Web devolve MemAddr como hash (confirmado em 16/12/2026): para ter a
logica das conquistas e dos leaderboards, use --patch.

Variaveis de ambiente:
  RA_API_KEY  chave da API Web (retroachievements.org/controlpanel.php), obrigatoria
  RA_USER     usuario RA (opcional na API Web; obrigatorio com --patch)
  RA_TOKEN    token de login do cliente RA (para --patch), ou
  RA_PASSWORD senha da conta RA: o script faz login e guarda o token so em memoria

Saida: <cache>/games/<id>/bundle.json com metadados, conquistas, leaderboards,
Code Notes e Rich Presence, mais um relatorio do que veio (spike da API).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from ra.client import RAClient, RAError  # noqa: E402
from ra.code_notes import location_candidates, parse_notes  # noqa: E402
from ra.hashing import rom_hashes  # noqa: E402
from ra.to_quest import RA_CONSOLE_IDS  # noqa: E402

HASH_LIKE = re.compile(r"^[0-9a-f]{32}$")


def looks_like_logic(mem: str) -> bool:
    """MemAddr legivel (logica) ou so um hash (como no exemplo da doc da API Web)."""
    return bool(mem) and not HASH_LIKE.match(mem.strip().lower())


def build_bundle(client: RAClient, system: str, game: dict, hashes, want_notes: bool, want_patch: bool) -> dict:
    """hashes pode ser None quando o jogo veio por --game-id sem ROM."""
    game_id = int(game["ID"])
    extended = client.game_extended(game_id)
    leaderboards = client.game_leaderboards(game_id)
    report = []

    achievements = []
    for ach in (extended.get("Achievements") or {}).values():
        achievements.append({
            "id": ach.get("ID"),
            "title": ach.get("Title"),
            "description": ach.get("Description"),
            "points": ach.get("Points"),
            "mem_addr": ach.get("MemAddr") or "",
            "source": "web_api",
        })
    achievements.sort(key=lambda a: a.get("id") or 0)
    logic = sum(looks_like_logic(a["mem_addr"]) for a in achievements)
    report.append(f"API Web: {len(achievements)} conquistas, {logic} com MemAddr legivel")

    lbs = []
    for lb in (leaderboards.get("Results") if isinstance(leaderboards, dict) else leaderboards) or []:
        lbs.append({"id": lb.get("ID"), "title": lb.get("Title"), "description": lb.get("Description"),
                    "format": lb.get("Format"), "mem": None})
    report.append(f"API Web: {len(lbs)} leaderboards (sem STA/CAN/SUB/VAL)")

    if want_patch:
        patch = client.patch(game_id)
        pdata = patch.get("PatchData", patch)
        by_id = {a["id"]: a for a in achievements}
        for pa in pdata.get("Achievements") or []:
            entry = by_id.get(pa.get("ID"))
            if entry is None:
                entry = {"id": pa.get("ID"), "title": pa.get("Title"), "description": pa.get("Description"),
                         "points": pa.get("Points")}
                achievements.append(entry)
            entry["mem_addr"] = pa.get("MemAddr") or ""
            entry["source"] = "patch"
        lb_by_id = {l["id"]: l for l in lbs}
        for pl in pdata.get("Leaderboards") or []:
            entry = lb_by_id.get(pl.get("ID"))
            if entry is None:
                entry = {"id": pl.get("ID"), "title": pl.get("Title"), "description": pl.get("Description"),
                         "format": pl.get("Format")}
                lbs.append(entry)
            entry["mem"] = pl.get("Mem")
        rp = pdata.get("RichPresencePatch")
        report.append(f"patch: logica de {len(pdata.get('Achievements') or [])} conquistas e "
                      f"{len(pdata.get('Leaderboards') or [])} leaderboards")
    else:
        rp = extended.get("RichPresencePatch")

    notes = []
    if want_notes:
        notes = parse_notes(client.code_notes(game_id))
        report.append(f"codenotes2: {len(notes)} notas, {len(location_candidates(notes))} parecem fase/sala/chefe")

    known = [h.get("MD5", "").lower() for h in (client.game_hashes(game_id).get("Results") or [])]
    if hashes is None:
        report.append(f"sem ROM: {len(known)} hash(es) aceito(s) pelo RA")
    elif hashes.md5 not in known:
        report.append("AVISO: o MD5 calculado nao esta em API_GetGameHashes (normalizacao divergente?)")
    if achievements and not any(looks_like_logic(a["mem_addr"]) for a in achievements):
        report.append("a API Web so trouxe hashes de MemAddr: rode com --patch para ter a logica")

    return {
        "system": system,
        "console_id": RA_CONSOLE_IDS[system],
        "game": {k: extended.get(k) for k in ("ID", "Title", "ConsoleName", "Publisher", "Developer", "Genre", "Released")},
        "md5": hashes.md5 if hashes else None,
        "sha1": hashes.sha1 if hashes else None,
        "known_md5": known,
        "achievements": achievements,
        "leaderboards": lbs,
        "code_notes": [{"address": f"0x{n.address:06X}", "size": n.size, "note": n.note} for n in notes],
        "rich_presence": rp if rp and looks_like_logic(rp) else None,
        "report": report,
    }


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--rom", type=Path, help="ROM para achar o jogo pelo MD5 (ou use --game-id)")
    p.add_argument("--system", required=True, choices=sorted(RA_CONSOLE_IDS))
    p.add_argument("--game-id", type=int, help="pula a busca por MD5")
    p.add_argument("--code-notes", action="store_true", help="baixa as Code Notes (dorequest codenotes2)")
    p.add_argument("--patch", action="store_true", help="baixa a logica completa (dorequest patch, pede RA_USER e RA_TOKEN)")
    p.add_argument("--cache-dir", type=Path, default=Path(__file__).resolve().parents[1] / "cache_ra")
    p.add_argument("--refresh", action="store_true", help="ignora o cache")
    args = p.parse_args(argv)

    if not args.rom and not args.game_id:
        p.error("informe --rom ou --game-id")
    hashes = rom_hashes(args.system, args.rom.read_bytes()) if args.rom else None
    if hashes:
        print(f"MD5 (RA): {hashes.md5}\nSHA-1 (playtendo): {hashes.sha1}")
    client = RAClient(
        args.cache_dir,
        api_key=os.environ.get("RA_API_KEY"),
        user=os.environ.get("RA_USER"),
        token=os.environ.get("RA_TOKEN"),
        refresh=args.refresh,
    )
    try:
        if args.patch and not client.token and os.environ.get("RA_PASSWORD"):
            client.login(os.environ["RA_PASSWORD"])
        if args.game_id:
            game = {"ID": args.game_id}
        else:
            game = client.find_game_by_md5(RA_CONSOLE_IDS[args.system], hashes.md5)
            if game is None:
                print("jogo nao encontrado pelo MD5 na lista do RA (use --game-id)", file=sys.stderr)
                return 2
        bundle = build_bundle(client, args.system, game, hashes, args.code_notes, args.patch)
    except RAError as e:
        print(f"erro: {e}", file=sys.stderr)
        return 1

    out = args.cache_dir / "games" / str(game["ID"]) / "bundle.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(bundle, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"{bundle['game'].get('Title')} (id {game['ID']})")
    for line in bundle["report"]:
        print("  " + line)
    print(f"requisicoes feitas: {client.requests_made}\nbundle: {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
