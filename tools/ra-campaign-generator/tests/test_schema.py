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
CAMPAIGNS = sorted((REPO / "campaigns").glob("*/campaign.json")) + [
    REPO / "tests/data/ra_generated_campaign.json",
    REPO / "tests/data/ra_pointer_campaign.json",
]
# Conquista real "Hot Bully" (Super Mario 64, RA 72259): ponteiros e AddHits.
HOT_BULLY = (
    "R:0xH32ddfa!=22_0x 33b17c=6436.1._N:0xX32df24!=d0xX32df24_I:0xW32df24_N:0xH00018b=0_I:0xW32df24_"
    "N:0xX00020c=2148462564_I:0xW32df24_C:0xX00014c=0.1._N:0xX32df24!=d0xX32df24_I:0xW32df24_N:0xH00018b=1_"
    "I:0xW32df24_N:0xX00020c=2148462564_I:0xW32df24_C:0xX00014c=0.1._T:0!=0.2._R:0xH33b21d<d0xH33b21d_"
    "R:0x 33b17c=1124_R:0x 33b17c=1125_N:0xX33b1d0=0_N:d0xH33b199=0_N:0xH33b199=0_N:0x 33b17c!=d0x 33b17c_"
    "R:0x 33b17c=2224_N:0xX33b1d0=0_N:d0xH33b199=0_N:0xH33b199=0_N:0x 33b17c!=d0x 33b17c_R:0x 33b17c=2225_"
    "P:d0xH33b23a=4_R:0xH33b249=2"
)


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


def _convert(*args):
    out = subprocess.run(
        [sys.executable, str(ROOT / "scripts/02_convert_rules.py"), *args, "--out", "/dev/stdout"],
        capture_output=True, text=True, check=True,
    ).stdout
    return json.loads(out[: out.rindex("}") + 1])


@pytest.mark.parametrize("fixture,args", [
    ("ra_generated_campaign.json",
     ["--system", "SNES", "--memaddr", "0xH079B=11_0x0F8C=0_d0x0F8C>0_R:0x09C2=0", "--stage-id", "snes_supermetroid_kraid"]),
    ("ra_pointer_campaign.json",
     ["--system", "N64", "--memaddr", HOT_BULLY, "--stage-id", "n64_mario64_hot_bully"]),
])
def test_generated_fixture_is_current(fixture, args):
    """Os fixtures lidos pelo C++ precisam ser exatamente o que o conversor gera hoje."""
    expected = json.loads((REPO / "tests/data" / fixture).read_text(encoding="utf-8"))
    assert _convert(*args) == expected
