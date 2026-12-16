"""Cliente da API do RetroAchievements com cache local em JSON.

A doc oficial pede cache agressivo e poucas requisicoes; aqui toda resposta
fica em cache_ra/ com validade por tipo, e ha um intervalo minimo entre
requisicoes. A chave da API nunca vai para nome de arquivo nem para mensagem
de erro.

Endpoints usados:
  - Web API (documentada, chave y=):  API_GetGameList, API_GetGameExtended,
    API_GetGameLeaderboards, API_GetGameHashes.
  - Connect (cliente de emulador, nao documentada na API Web): dorequest.php
    r=codenotes2 (Code Notes, sem login), r=login2 (troca senha por token) e
    r=patch (logica de conquistas e leaderboards, pede usuario + token).
    Vai por POST para senha e token nao aparecerem em URL.

Spike de 16/12/2026 (Super Metroid, id 236): a API Web devolve MemAddr e
RichPresencePatch como hash MD5 em todas as conquistas, e os leaderboards sem
STA/CAN/SUB/VAL. A logica so sai do r=patch.
"""
from __future__ import annotations

import json
import re
import time
from pathlib import Path
from typing import Any, Callable, Dict, Optional

import requests

WEB_API = "https://retroachievements.org/API/"
CONNECT = "https://retroachievements.org/dorequest.php"
USER_AGENT = "retrox-ra-campaign-generator/0.1 (open source)"

DAY = 24 * 3600
TTL = {"game_list": 7 * DAY, "game": DAY, "leaderboards": DAY, "hashes": 7 * DAY, "code_notes": DAY, "patch": DAY}


class RAError(RuntimeError):
    pass


def _scrub(text: str) -> str:
    """Tira chave e token de URLs e mensagens."""
    return re.sub(r"([?&](?:y|t|z|u|p)=)[^&\s]+", r"\1***", text)


class RAClient:
    def __init__(
        self,
        cache_dir: Path,
        api_key: Optional[str] = None,
        user: Optional[str] = None,
        token: Optional[str] = None,
        session: Optional[Any] = None,
        min_interval: float = 1.0,
        refresh: bool = False,
        clock: Callable[[], float] = time.time,
        sleep: Callable[[float], None] = time.sleep,
    ):
        self.cache_dir = Path(cache_dir)
        self.api_key = api_key
        self.user = user
        self.token = token
        self.session = session or requests.Session()
        self.min_interval = min_interval
        self.refresh = refresh
        self.clock = clock
        self.sleep = sleep
        self._last_request = 0.0
        self.requests_made = 0

    # ------------------------------------------------------------------ cache
    def _cache_path(self, key: str) -> Path:
        return self.cache_dir / f"{key}.json"

    def _cached(self, key: str, ttl: float) -> Optional[Any]:
        path = self._cache_path(key)
        if self.refresh or not path.exists():
            return None
        try:
            blob = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return None
        if self.clock() - blob.get("fetched_at", 0) > ttl:
            return None
        return blob.get("data")

    def _store(self, key: str, data: Any) -> None:
        path = self._cache_path(key)
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps({"fetched_at": self.clock(), "data": data}, ensure_ascii=False, indent=1), encoding="utf-8")
        tmp.replace(path)

    # ------------------------------------------------------------------ HTTP
    def _get(self, url: str, params: Dict[str, Any], post: bool = False) -> Any:
        wait = self.min_interval - (self.clock() - self._last_request)
        if wait > 0:
            self.sleep(wait)
        self._last_request = self.clock()
        self.requests_made += 1
        headers = {"User-Agent": USER_AGENT}
        try:
            if post:
                resp = self.session.post(url, data=params, headers=headers, timeout=30)
            else:
                resp = self.session.get(url, params=params, headers=headers, timeout=30)
        except requests.RequestException as e:
            raise RAError(_scrub(f"falha de rede em {url}: {e}")) from None
        if resp.status_code != 200:
            raise RAError(_scrub(f"HTTP {resp.status_code} em {url}: {resp.text[:200]}"))
        try:
            return resp.json()
        except ValueError:
            raise RAError(_scrub(f"resposta nao e JSON em {url}: {resp.text[:200]}")) from None

    def _web(self, endpoint: str, key: str, ttl: float, **params: Any) -> Any:
        cached = self._cached(key, ttl)
        if cached is not None:
            return cached
        if not self.api_key:
            raise RAError("RA_API_KEY nao definida (pegue a chave em retroachievements.org/controlpanel.php)")
        query = dict(params, y=self.api_key)
        if self.user:
            query["z"] = self.user
        data = self._get(WEB_API + endpoint, query)
        self._store(key, data)
        return data

    def _connect(self, key: str, ttl: float, **params: Any) -> Any:
        cached = self._cached(key, ttl)
        if cached is not None:
            return cached
        data = self._get(CONNECT, params, post=True)
        if isinstance(data, dict) and data.get("Success") is False:
            raise RAError(_scrub(f"dorequest {params.get('r')}: {data.get('Error') or data}"))
        self._store(key, data)
        return data

    # ------------------------------------------------------------------ Web API
    def game_list(self, console_id: int) -> Any:
        return self._web("API_GetGameList.php", f"consoles/{console_id}_game_list", TTL["game_list"], i=console_id, h=1, f=1)

    def find_game_by_md5(self, console_id: int, md5: str) -> Optional[Dict]:
        md5 = md5.lower()
        for game in self.game_list(console_id):
            if md5 in [h.lower() for h in game.get("Hashes") or []]:
                return game
        return None

    def game_extended(self, game_id: int) -> Any:
        return self._web("API_GetGameExtended.php", f"games/{game_id}/extended", TTL["game"], i=game_id)

    def game_leaderboards(self, game_id: int) -> Any:
        return self._web("API_GetGameLeaderboards.php", f"games/{game_id}/leaderboards", TTL["leaderboards"], i=game_id, c=500)

    def game_hashes(self, game_id: int) -> Any:
        return self._web("API_GetGameHashes.php", f"games/{game_id}/hashes", TTL["hashes"], i=game_id)

    # ------------------------------------------------------------------ Connect
    def code_notes(self, game_id: int) -> Any:
        return self._connect(f"games/{game_id}/code_notes", TTL["code_notes"], r="codenotes2", g=game_id)

    def login(self, password: str) -> None:
        """Troca a senha por um token de cliente. O token fica so em memoria."""
        if not self.user:
            raise RAError("login precisa de RA_USER")
        data = self._get(CONNECT, {"r": "login2", "u": self.user, "p": password}, post=True)
        if not isinstance(data, dict) or not data.get("Success") or not data.get("Token"):
            raise RAError(_scrub(f"login recusado: {data.get('Error') if isinstance(data, dict) else data}"))
        self.token = data["Token"]

    def patch(self, game_id: int) -> Any:
        if not (self.user and self.token):
            raise RAError("--patch precisa de RA_USER e RA_TOKEN ou RA_PASSWORD")
        return self._connect(f"games/{game_id}/patch", TTL["patch"], r="patch", g=game_id, u=self.user, t=self.token)
