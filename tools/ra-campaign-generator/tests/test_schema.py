"""Mesmo contrato dos dois lados: JSON Schema, Pydantic e o loader C++ (que le
tests/data/ra_generated_campaign.json no teste test_campaign)."""
import json
import subprocess
import sys

import jsonschema
import pytest

from conftest import REPO, ROOT
from ra.models import Campaign

SCHEMA = json.loads((REPO / "schema" / "campaign.schema.json").read_text(encoding="utf-8"))
CAMPAIGNS = sorted((REPO / "campaigns").glob("*/campaign.json")) + [REPO / "tests/data/ra_generated_campaign.json"]


@pytest.mark.parametrize("path", CAMPAIGNS, ids=lambda p: p.parent.name + "/" + p.name)
def test_repo_campaigns_match_schema_and_models(path):
    data = json.loads(path.read_text(encoding="utf-8"))
    jsonschema.validate(data, SCHEMA)
    Campaign.model_validate(data)


def test_schema_and_models_reject_the_same_mistakes():
    base = json.loads((REPO / "campaigns/pilot_dummy/campaign.json").read_text(encoding="utf-8"))
    bad_cases = []
    c = json.loads(json.dumps(base)); c["stages"][0]["rules"]["win_conditions"][0]["op"] = "EQUAL"; bad_cases.append(c)
    c = json.loads(json.dumps(base)); c["stages"][0]["rules"]["win_conditions"][0]["typo"] = 1; bad_cases.append(c)
    c = json.loads(json.dumps(base)); c["stages"][0]["system"] = "GAMEBOY"; bad_cases.append(c)
    c = json.loads(json.dumps(base)); c["stages"][0]["rom_sha1"] = "abc"; bad_cases.append(c)
    for case in bad_cases:
        with pytest.raises(jsonschema.ValidationError):
            jsonschema.validate(case, SCHEMA)
        with pytest.raises(ValueError):
            Campaign.model_validate(case)


def test_models_reject_addresses_outside_system_map():
    stage = {"stage_id": "s", "system": "SNES",
             "rules": {"win_conditions": [{"address": "0x000F8C", "type": "UINT16_LE", "op": "EQUALS", "value": 0}]}}
    with pytest.raises(ValueError):
        Campaign.model_validate({"campaign_id": "c", "title": "t", "stages": [stage]})


def test_generated_fixture_is_current():
    """O fixture lido pelo C++ precisa ser exatamente o que o conversor gera hoje."""
    fixture = REPO / "tests/data/ra_generated_campaign.json"
    out = subprocess.run(
        [sys.executable, str(ROOT / "scripts/02_convert_rules.py"), "--system", "SNES",
         "--memaddr", "0xH079B=11_0x0F8C=0_d0x0F8C>0_R:0x09C2=0", "--stage-id", "snes_supermetroid_kraid",
         "--out", "/dev/stdout"],
        capture_output=True, text=True, check=True,
    ).stdout
    generated = out[: out.rindex("}") + 1]
    assert json.loads(generated) == json.loads(fixture.read_text(encoding="utf-8"))
