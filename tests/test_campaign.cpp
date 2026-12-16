// Loader do campaign.json: arquivos do repositorio e casos invalidos.
#include <string>

#include "check.hpp"
#include "quest_engine/campaign.hpp"

using namespace retrox;

namespace {

const std::string kSource = RETROX_SOURCE_DIR;

bool parse_ok(const std::string& text, Campaign& c) {
    std::string err;
    const bool ok = parse_campaign(text, c, &err);
    if (!ok) std::fprintf(stderr, "erro inesperado: %s\n", err.c_str());
    return ok;
}

std::string parse_error(const std::string& text) {
    Campaign c;
    std::string err;
    if (parse_campaign(text, c, &err)) return "";
    return err;
}

std::string wrap_rules(const std::string& rules) {
    return R"({"campaign_id":"t","title":"t","stages":[{"stage_id":"s","system":"DUMMY","rules":)" + rules + "}]}";
}

void test_repo_files() {
    Campaign c;
    std::string err;
    CHECK(load_campaign_file(kSource + "/campaigns/pilot_dummy/campaign.json", c, &err));
    CHECK_EQ(c.stages.size(), 3u);
    CHECK(c.stages[1].rules.memory_locks.size() == 1);
    CHECK(c.stages[1].rules.time_limit_seconds && *c.stages[1].rules.time_limit_seconds == 20.0);
    CHECK(c.stages[2].rules.win_conditions[1].hits == 2);
    CHECK(c.stages[2].rules.fail_conditions[0].op == CompareOp::DECREASED);

    Campaign n;
    CHECK(load_campaign_file(kSource + "/campaigns/pilot_nintendo_bosses/campaign.json", n, &err));
    if (!err.empty()) std::fprintf(stderr, "%s\n", err.c_str());
    CHECK_EQ(n.stages.size(), 3u);
    CHECK(n.stages[0].system == SystemType::NES);
    CHECK(n.stages[1].system == SystemType::SNES);
    CHECK(n.stages[2].system == SystemType::N64);
    // Regras reais do RA (build.sh): flag "Kraid derrotado" e energia da Samus.
    CHECK_EQ(n.stages[1].rules.win_conditions[0].lhs.address, 0x7ED829u);
    CHECK(n.stages[1].rules.win_conditions[0].lhs.type == ValueType::BIT0);
    CHECK_EQ(n.stages[1].rules.fail_conditions[0].lhs.address, 0x7E09C2u);
    CHECK(n.stages[2].rules.win_conditions[0].flag == ChainFlag::OR_NEXT);
    CHECK(n.stages[2].rules.win_conditions[2].lhs.type == ValueType::UINT16_BE);

    // Saida do gerador Python (mesmo schema): teste cruzado.
    Campaign g;
    CHECK(load_campaign_file(kSource + "/tests/data/ra_generated_campaign.json", g, &err));
    if (!err.empty()) std::fprintf(stderr, "%s\n", err.c_str());
}

void test_extended_forms() {
    Campaign c;
    CHECK(parse_ok(wrap_rules(R"({
        "win_conditions": [
          {"address": "0x10", "flag": "ADD_SOURCE"},
          {"address": 17, "type": "UINT8", "op": "EQUALS", "rhs": {"address": "0x10", "type": "UINT8", "mod": "delta"}},
          {"lhs_value": 0, "op": "EQUALS", "value": 0}
        ],
        "win_alt_groups": [[{"address": "0x12", "op": "BIT_SET", "value": "0x80", "bcd": true, "invert": true}]],
        "pause_conditions": [{"address": "0x13", "mod": "prior", "op": "NOT_EQUALS", "value": 1}]
      })"), c));
    const Rules& r = c.stages[0].rules;
    CHECK(r.win_conditions[0].flag == ChainFlag::ADD_SOURCE);
    CHECK(r.win_conditions[0].op == CompareOp::NONE);
    CHECK(r.win_conditions[1].rhs.kind == OperandKind::DELTA);
    CHECK(r.win_conditions[2].lhs.kind == OperandKind::VALUE);
    CHECK(r.win_alt_groups[0][0].lhs.bcd && r.win_alt_groups[0][0].lhs.invert);
    CHECK_EQ(r.win_alt_groups[0][0].rhs.value, 0x80u);
    CHECK(r.pause_conditions[0].lhs.kind == OperandKind::PRIOR);
}

void test_errors() {
    CHECK(parse_error("{") == "JSON invalido");
    CHECK(parse_error(R"({"campaign_id":"t","title":"t","stages":[]})").find("stages") != std::string::npos);
    CHECK(parse_error(R"({"campaign_id":"t","title":"t","stages":[{"stage_id":"s","system":"GAMEBOY","rules":{}}]})")
              .find("GAMEBOY") != std::string::npos);
    CHECK(parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","op":"EQUAL","value":0}]})"))
              .find("stages[0].rules.win_conditions[0].op") != std::string::npos);
    CHECK(parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x1G","op":"EQUALS","value":0}]})")).find("0x1G") !=
          std::string::npos);
    CHECK(!parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","op":"EQUALS"}]})")).empty());
    CHECK(!parse_error(wrap_rules(R"({"fail_conditions":[{"address":"0x10","op":"EQUALS","value":0}]})")).empty());
    CHECK(!parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","op":"EQUALS","value":0}],"time_limit_seconds":0})"))
               .empty());
    CHECK(!parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","type":"UINT12","op":"EQUALS","value":0}]})"))
               .empty());
    CHECK(parse_error(R"({"campaign_id":"t","title":"t","stages":[
        {"stage_id":"s","system":"DUMMY","rules":{"win_conditions":[{"address":0,"op":"EQUALS","value":0}]}},
        {"stage_id":"s","system":"DUMMY","rules":{"win_conditions":[{"address":0,"op":"EQUALS","value":0}]}}]})")
              .find("repetido") != std::string::npos);
    CHECK(parse_error(R"({"campaign_id":"t","title":"t","stages":[
        {"stage_id":"s","system":"DUMMY","rom_sha1":"abc","rules":{"win_conditions":[{"address":0,"op":"EQUALS","value":0}]}}]})")
              .find("rom_sha1") != std::string::npos);
}

} // namespace

int main() {
    test_repo_files();
    test_extended_forms();
    test_errors();
    return finish("campaign");
}
