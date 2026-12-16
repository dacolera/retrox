// Loader do campaign.json: arquivos do repositorio e casos invalidos.
#include <string>
#include <vector>

#include "check.hpp"
#include "quest_engine/campaign.hpp"
#include "quest_engine/memory_watcher.hpp"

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

void test_pointer_forms() {
    Campaign c;
    CHECK(parse_ok(wrap_rules(R"({
        "win_conditions": [
          {"address": "0x40", "type": "UINT32_BE", "flag": "ADD_ADDRESS", "op": "BITWISE_AND", "value": "0x1FFFFFFF"},
          {"address": "0x10", "flag": "ADD_SOURCE", "op": "MULTIPLY", "rhs": {"address": "0x11"}},
          {"address": "0x12", "op": "EQUALS", "value": 3}
        ]})"), c));
    const auto& w = c.stages[0].rules.win_conditions;
    CHECK(w[0].flag == ChainFlag::ADD_ADDRESS && w[0].op == CompareOp::BITWISE_AND);
    CHECK_EQ(w[0].rhs.value, 0x1FFFFFFFu);
    CHECK(w[1].op == CompareOp::MULTIPLY && w[1].rhs.kind == OperandKind::MEM);
    // Aritmetica fora de fonte, comparacao em ADD_ADDRESS e aritmetica sem lado direito.
    CHECK(!parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","op":"MULTIPLY","value":2}]})")).empty());
    CHECK(!parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","flag":"ADD_ADDRESS","op":"EQUALS","value":2},{"address":0,"op":"EQUALS","value":0}]})")).empty());
    CHECK(!parse_error(wrap_rules(R"({"win_conditions":[{"address":"0x10","flag":"ADD_ADDRESS","op":"BITWISE_AND"},{"address":0,"op":"EQUALS","value":0}]})")).empty());
}

// RDRAM de 8 MB na ordem do console (big-endian), como o Pandora vai expor.
struct FakeN64 : IRetroCore {
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x800000, 0);
    MemoryRegion region{"RDRAM", 0x0, 0x800000, Endian::Big};
    SystemType get_system_type() const override { return SystemType::N64; }
    bool load_content(std::span<const uint8_t>) override { return true; }
    void reset(bool) override {}
    void run_frame(const InputFrame&, bool) override {}
    AvInfo av_info() const override { return {}; }
    size_t state_size() const override { return 0; }
    bool serialize(std::span<uint8_t>) const override { return true; }
    bool unserialize(std::span<const uint8_t>) override { return true; }
    std::span<const MemoryRegion> get_memory_regions() const override { return {&region, 1}; }
    uint8_t read_mem8(uint32_t a) const override { return a < ram.size() ? ram[a] : 0; }
    void write_mem8(uint32_t a, uint8_t v) override {
        if (a < ram.size()) ram[a] = v;
    }
    const uint32_t* get_framebuffer(uint32_t& w, uint32_t& h) const override {
        w = h = 0;
        return nullptr;
    }
    std::span<const int16_t> get_audio_samples() const override { return {}; }
    void be32(uint32_t a, uint32_t v) {
        for (int i = 0; i < 4; ++i) ram[a + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
    }
    void be16(uint32_t a, uint16_t v) {
        ram[a] = static_cast<uint8_t>(v >> 8);
        ram[a + 1] = static_cast<uint8_t>(v);
    }
    // Objeto "Power Star" do SM64 (offsets reais da struct Object).
    void star(uint32_t at, uint8_t star_id) {
        ram[at + 0x188] = star_id;     // byte alto de oBehParams
        be32(at + 0x20C, 0x800EEFE4);  // behavior = bhvStar
        be32(at + 0x14C, 0);           // oAction
    }
};

// Conquista real "Hot Bully" (SM64, RA 72259) convertida pelo pipeline Python:
// ponteiros (I:) para o objeto estrela, AddHits (C:) e terminal 0!=0.2.
void test_real_pointer_achievement() {
    Campaign c;
    std::string err;
    CHECK(load_campaign_file(kSource + "/tests/data/ra_pointer_campaign.json", c, &err));
    if (c.stages.empty()) return;
    const Rules& rules = c.stages[0].rules;

    FakeN64 n64;
    n64.ram[0x32DDF9] = 22;  // Lethal Lava Land
    n64.ram[0x33B21E] = 8;   // HP
    MemoryWatcher w;
    CHECK(w.compile(rules, n64, &err));
    w.arm(n64);
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Running);

    n64.be16(0x33B17E, 6436);  // animacao de inicio (hit latched)
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Running);

    n64.star(0x200000, 0);  // estrela do primeiro Big Bully aparece
    n64.be32(0x32DF24, 0x80200000);
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Running);  // 1 de 2
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Running);  // ponteiro parado nao conta de novo

    n64.star(0x210000, 7);  // outra estrela qualquer: nao conta
    n64.be32(0x32DF24, 0x80210000);
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Running);

    n64.star(0x220000, 1);  // estrela do segundo Big Bully
    n64.be32(0x32DF24, 0x80220000);
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Win);

    // Dano no meio do caminho derruba a tentativa.
    w.arm(n64);
    n64.ram[0x33B21E] = 7;
    CHECK(w.step(n64) == MemoryWatcher::Verdict::Fail);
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
    test_pointer_forms();
    test_real_pointer_achievement();
    test_errors();
    return finish("campaign");
}
