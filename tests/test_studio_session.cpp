// StudioSession headless (Dummy core): captura, conferencia e recarga.
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app/cores.hpp"
#include "check.hpp"
#include "cores/dummy/dummy_core.hpp"
#include "studio/studio_session.hpp"

using namespace retrox;
namespace fs = std::filesystem;

namespace {

const std::string kSource = RETROX_SOURCE_DIR;

fs::path make_campaign() {
    const fs::path dir = fs::temp_directory_path() / "retrox_studio_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir / "campaign.json") << R"({
      "campaign_id": "studio", "title": "Studio", "mode": "SEQUENTIAL",
      "stages": [{
        "stage_id": "chefe", "system": "DUMMY",
        "rom_file": ")" << kSource << R"(/campaigns/pilot_dummy/content/stage1.dummy",
        "rom_sha1": "d7d5fe504e9704fefe4051fee1c104dff3de0543",
        "save_state_file": "states/chefe.state",
        "narration": {"intro_title": "t", "intro_text": "t", "victory_text": "t"},
        "rules": {"win_conditions": [{"address": "0x0010", "type": "UINT8", "op": "EQUALS", "value": 0}],
                  "fail_conditions": [{"address": "0x0011", "type": "UINT8", "op": "EQUALS", "value": 0}]},
        "studio_teleport_hints": [{"address": "0x0000", "value": 2, "desc": "Sala do chefe"},
                                  {"address": "0x0010", "value": 2, "desc": "Chefe quase morto"}]
      }]})";
    return dir;
}

InputFrame press(uint32_t b) {
    InputFrame f;
    f.port[0].buttons = b;
    return f;
}

void test_capture_and_reload() {
    const fs::path dir = make_campaign();
    Campaign c;
    std::string err;
    CHECK(load_campaign_file(dir / "campaign.json", c, &err));
    CoreRegistry reg;
    app::register_all_cores(reg);
    FileContentProvider content;

    studio::StudioSession s(reg, content);
    CHECK(!s.open(c, "nao_existe", &err));
    CHECK(s.open(c, "chefe", &err));
    CHECK(s.rules_error().empty());
    CHECK(s.replay_path() == dir / "states/chefe.replay");

    for (int i = 0; i < 10; ++i) s.frame(press(i % 2 ? BTN_B : 0));
    s.set_paused(true);
    s.frame(press(BTN_A));  // ignorado em pausa
    CHECK_EQ(s.frames(), 10u);
    s.step(press(0));  // avanca 1 em pausa
    CHECK_EQ(s.frames(), 11u);
    s.set_paused(false);

    CHECK_EQ(s.apply_teleport_hints(), 2u);
    CHECK_EQ(s.core().read_mem8(dummy::addr::kRoom), 2);
    CHECK_EQ(s.core().read_mem8(dummy::addr::kBossHp), 2);
    s.frame(press(0));

    std::string msg;
    CHECK(s.save_stage(&msg));
    CHECK(msg.find("conferida") != std::string::npos);
    CHECK(fs::exists(dir / "states/chefe.state"));
    std::ifstream replay(dir / "states/chefe.replay");
    const std::string text((std::istreambuf_iterator<char>(replay)), std::istreambuf_iterator<char>());
    CHECK(text.find("poke 0x10 2") != std::string::npos);
    CHECK(text.find("rom_sha1 d7d5fe50") != std::string::npos);

    // Outra sessao carrega e fica exatamente no mesmo ponto.
    std::vector<uint8_t> a(s.core().state_size()), b(s.core().state_size());
    s.core().serialize(a);
    studio::StudioSession other(reg, content);
    CHECK(other.open(c, "chefe", &err));
    CHECK(other.load_stage(&msg));
    other.core().serialize(b);
    CHECK(a == b);
    CHECK_EQ(other.frames(), s.frames());

    // Regras ao vivo: liga, derruba o chefe (A com borda) e trava em VITORIA.
    other.arm_rules();
    CHECK(other.rules_state() == studio::RulesState::Running);
    for (int i = 0; i < 6 && other.rules_state() != studio::RulesState::Win; ++i) {
        other.frame(press(BTN_A));
        other.frame(press(0));
    }
    CHECK(other.rules_state() == studio::RulesState::Win);
    other.frame(press(0));
    CHECK(other.rules_state() == studio::RulesState::Win);  // travada ate o proximo arm

    // Escrita fora do replay: o estado nao se reproduz e nada e gravado.
    const auto before = fs::last_write_time(dir / "states/chefe.state");
    other.core().write_mem8(dummy::addr::kPlayerHp, 9);
    other.frame(press(0));
    CHECK(!other.save_stage(&msg));
    CHECK(msg.find("nao reproduz") != std::string::npos);
    CHECK(fs::last_write_time(dir / "states/chefe.state") == before);

    // Voltar no tempo corta o replay no mesmo ponto: o estado continua
    // reproduzivel e o F5 aceita.
    other.power_on();
    for (int i = 0; i < 100; ++i) other.frame(press(i % 3 ? 0 : BTN_A));
    other.poke(dummy::addr::kRoom, 3);
    for (int i = 0; i < 25; ++i) other.frame(press(BTN_B));
    CHECK_EQ(other.frames(), 125u);
    CHECK(other.rewind());
    CHECK_EQ(other.frames(), 120u);
    CHECK(other.rewind());
    CHECK_EQ(other.frames(), 90u);  // antes do poke
    CHECK(other.core().read_mem8(dummy::addr::kRoom) != 3);
    for (int i = 0; i < 7; ++i) other.frame(press(BTN_A));
    CHECK(other.save_stage(&msg));
    while (other.rewind()) {}
    CHECK_EQ(other.frames(), 0u);  // ate o power-on, e nao passa dele
    CHECK(!other.rewind());

    // Power-on zera o replay.
    other.power_on();
    CHECK_EQ(other.frames(), 0u);
    fs::remove_all(dir);
}

} // namespace

int main() {
    test_capture_and_reload();
    return finish("studio_session");
}
