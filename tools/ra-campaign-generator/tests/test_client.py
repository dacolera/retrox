import json

import pytest

from ra.client import RAClient, RAError


class FakeResponse:
    def __init__(self, data, status=200):
        self._data = data
        self.status_code = status
        self.text = json.dumps(data)

    def json(self):
        return self._data


class FakeSession:
    def __init__(self, routes):
        self.routes = routes
        self.calls = []

    def get(self, url, params=None, headers=None, timeout=None):
        self.calls.append((url, dict(params or {}), headers))
        key = url.rsplit("/", 1)[-1]
        if key == "dorequest.php":
            key = "r=" + params["r"]
        data = self.routes[key]
        return data if isinstance(data, FakeResponse) else FakeResponse(data)


class FakeClock:
    def __init__(self):
        self.now = 1_000_000.0
        self.slept = []

    def __call__(self):
        return self.now

    def sleep(self, s):
        self.slept.append(s)
        self.now += s


def make(tmp_path, routes, **kw):
    clock = FakeClock()
    session = FakeSession(routes)
    client = RAClient(tmp_path, api_key="SEGREDO123", session=session, clock=clock, sleep=clock.sleep, **kw)
    return client, session, clock


GAME_LIST = [{"ID": 10, "Title": "Jogo", "Hashes": ["ABCDEF0123456789ABCDEF0123456789"]}]


def test_lookup_by_md5_and_cache(tmp_path):
    client, session, clock = make(tmp_path, {"API_GetGameList.php": GAME_LIST})
    assert client.find_game_by_md5(3, "abcdef0123456789abcdef0123456789")["ID"] == 10
    assert client.find_game_by_md5(3, "0" * 32) is None
    assert len(session.calls) == 1  # segunda busca veio do cache
    url, params, headers = session.calls[0]
    assert params["i"] == 3 and params["h"] == 1 and params["y"] == "SEGREDO123"
    assert "retrox" in headers["User-Agent"]
    # A chave nunca vai para o disco.
    for f in tmp_path.rglob("*"):
        assert "SEGREDO123" not in f.name
        if f.is_file():
            assert "SEGREDO123" not in f.read_text()


def test_cache_expires(tmp_path):
    client, session, clock = make(tmp_path, {"API_GetGameExtended.php": {"ID": 10}})
    client.game_extended(10)
    clock.now += 2 * 24 * 3600
    client.game_extended(10)
    assert len(session.calls) == 2


def test_refresh_and_min_interval(tmp_path):
    client, session, clock = make(tmp_path, {"API_GetGameExtended.php": {"ID": 10}}, refresh=True, min_interval=1.0)
    client.game_extended(10)
    client.game_extended(10)
    assert len(session.calls) == 2
    assert clock.slept == [1.0]


def test_errors_hide_secrets(tmp_path):
    client, _, _ = make(tmp_path, {"API_GetGameExtended.php": FakeResponse({"e": "?y=SEGREDO123"}, status=401)})
    with pytest.raises(RAError) as e:
        client.game_extended(10)
    assert "SEGREDO123" not in str(e.value)
    nokey = RAClient(tmp_path / "x", api_key=None, session=FakeSession({}))
    with pytest.raises(RAError):
        nokey.game_extended(1)


def test_connect_endpoints(tmp_path):
    client, session, _ = make(tmp_path, {"r=codenotes2": {"Success": True, "CodeNotes": []},
                                         "r=patch": {"Success": False, "Error": "token invalido"}})
    assert client.code_notes(10) == {"Success": True, "CodeNotes": []}
    assert "y" not in session.calls[0][1]  # a chave da API Web nao vai para o dorequest
    with pytest.raises(RAError):
        client.patch(10)  # sem usuario/token
    client.user, client.token = "fulano", "tok"
    with pytest.raises(RAError) as e:
        client.patch(10)
    assert "token invalido" in str(e.value)
