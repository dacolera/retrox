// Ponte com o playtendo: Vega (NES) atras do IRetroCore, regras do
// MemoryWatcher na RAM real e uma etapa inteira pelo QuestDirector.
// A ROM e montada aqui (NROM com bateria), sem arquivo externo.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.hpp"
#include "cores/playtendo/playtendo_core.hpp"
#include "quest_engine/memory_watcher.hpp"
#include "quest_engine/quest_director.hpp"
#include "quest_engine/sha1.hpp"

using namespace retrox;

namespace {

// Programa em $8000:
//   LDA #$42 / STA $0010 / STA $6000 / loop: INC $0011 / JMP loop
std::vector<uint8_t> make_rom() {
    std::vector<uint8_t> rom(16 + 16384 + 8192, 0);
    const uint8_t header[16] = {'N', 'E', 'S', 0x1A, 1, 1, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(header, header + 16, rom.begin());
    const uint8_t code[] = {0xA9, 0x42, 0x8D, 0x10, 0x00, 0x8D, 0x00, 0x60,
                            0xEE, 0x11, 0x00, 0x4C, 0x08, 0x80};
    std::copy(code, code + sizeof code, rom.begin() + 16);
    uint8_t* vectors = rom.data() + 16 + 0x3FFA;
    for (int i = 0; i < 3; ++i) {
        vectors[2 * i] = (i == 1) ? 0x00 : 0x08;
        vectors[2 * i + 1] = 0x80;
    }
    return rom;
}

Condition mem_eq(uint32_t address, uint32_t value) {
    Condition c;
    c.lhs.kind = OperandKind::MEM;
    c.lhs.address = address;
    c.lhs.type = ValueType::UINT8;
    c.op = CompareOp::EQUALS;
    c.rhs.kind = OperandKind::VALUE;
    c.rhs.value = value;
    return c;
}

void test_adapter_and_watcher() {
    auto core = bridge::create_playtendo_core(SystemType::NES);
    CHECK(core != nullptr);
    if (!core) return;
    CHECK(bridge::create_playtendo_core(SystemType::N64) == nullptr);  // Pandora ainda nao existe
    CHECK(static_cast<bridge::PlaytendoCore*>(core.get())->has_memory_map());

    const auto rom = make_rom();
    CHECK(core->load_content(rom));
    const auto regions = core->get_memory_regions();
    CHECK_EQ(regions.size(), 2u);
    CHECK(core->find_region(0x07FF, 1) != nullptr);
    CHECK(core->find_region(0x6000, 2) != nullptr);
    CHECK(core->find_region(0x0800, 1) == nullptr);
    CHECK(core->av_info().fps > 59.0 && core->av_info().fps < 61.0);

    // Regra na RAM do Vega + trava no contador que o jogo incrementa.
    Rules r;
    r.win_conditions = {mem_eq(0x0010, 0x42), mem_eq(0x6000, 0x42)};
    r.memory_locks = {{0x0011, ValueType::UINT8, 5, "contador travado"}};
    MemoryWatcher w;
    std::string err;
    CHECK(w.compile(r, *core, &err));
    w.arm(*core);
    CHECK_EQ(core->read_mem8(0x0011), 5);
    InputFrame none;
    core->run_frame(none, false);
    CHECK(w.step(*core) == MemoryWatcher::Verdict::Win);
    CHECK_EQ(core->read_mem8(0x0011), 5);  // trava reaplicada depois do quadro

    // Save state pela ponte: restaura bit a bit.
    std::vector<uint8_t> a(core->state_size()), b(core->state_size());
    CHECK(core->serialize(a));
    core->run_frame(none, false);
    core->write_mem8(0x0010, 0);
    CHECK(core->unserialize(a));
    CHECK_EQ(core->read_mem8(0x0010), 0x42);
    CHECK(core->serialize(b));
    CHECK(a == b);

    // Framebuffer e audio no formato do contrato.
    uint32_t fw = 0, fh = 0;
    core->run_frame(none, true);
    CHECK(core->get_framebuffer(fw, fh) != nullptr);
    CHECK(fw == 256 && fh == 240);
    CHECK(!core->get_audio_samples().empty());
}

struct Recorder final : IQuestPresenter {
    std::vector<std::string> events;
    void on_phase(Phase p, const Stage*) override { events.push_back(phase_name(p)); }
    void on_victory(const Stage& s, uint32_t, uint32_t) override { events.push_back("win:" + s.stage_id); }
    void on_complete(const Campaign&) override { events.push_back("complete"); }
    void on_error(const std::string& m) override { events.push_back("error:" + m); }
};

// Uma etapa NES de ponta a ponta: campaign.json + ROM em disco, QuestDirector.
// rom_sha1 vazio pula a conferencia; certo passa; errado vira erro de preload.
bool run_nes_stage(const std::string& rom_sha1, std::vector<std::string>& events) {
    const auto dir = std::filesystem::temp_directory_path() / "retrox_playtendo_bridge";
    std::filesystem::create_directories(dir);
    const auto rom = make_rom();
    std::ofstream(dir / "nrom.nes", std::ios::binary).write(reinterpret_cast<const char*>(rom.data()),
                                                             static_cast<std::streamsize>(rom.size()));
    std::ofstream(dir / "campaign.json") << R"({
      "campaign_id": "bridge", "title": "Ponte", "mode": "SEQUENTIAL",
      "stages": [{
        "stage_id": "nes_nrom", "system": "NES", "rom_file": "nrom.nes", "rom_sha1": ")"
                                         << rom_sha1 << R"(",
        "narration": {"intro_title": "t", "intro_text": "t", "victory_text": "t"},
        "rules": {"win_conditions": [{"address": "0x0010", "type": "UINT8", "op": "EQUALS", "value": 66},
                                     {"address": "0x6000", "type": "UINT8", "op": "EQUALS", "value": 66}]}
      }]})";

    Campaign c;
    std::string err;
    CHECK(load_campaign_file(dir / "campaign.json", c, &err));
    CoreRegistry reg;
    bridge::register_playtendo_cores(reg);
    FileContentProvider content;
    Recorder rec;
    QuestDirector d(reg, content, rec);
    const bool started = d.start(c);
    if (started) {
        InputFrame a;
        a.port[0].buttons = BTN_A;
        d.tick(a);  // pula o briefing
        InputFrame none;
        for (int i = 0; i < 10 && d.phase() != Phase::Complete; ++i) d.tick(none);
    }
    events = rec.events;
    std::filesystem::remove_all(dir);
    return started && d.phase() == Phase::Complete;
}

void test_director_runs_nes_stage() {
    const auto rom = make_rom();
    // A normalizacao do playtendo tira o header iNES: o SHA-1 e o do resto.
    const std::string expected = sha1_hex(std::span<const uint8_t>(rom).subspan(16));
    CHECK(bridge::playtendo_rom_sha1(SystemType::NES, rom) == expected);
    CHECK(bridge::playtendo_rom_sha1(SystemType::NES, std::vector<uint8_t>()).empty());
    CHECK(bridge::playtendo_rom_sha1(SystemType::DUMMY, rom).empty());

    std::vector<std::string> events;
    CHECK(run_nes_stage("", events));
    CHECK(std::find(events.begin(), events.end(), "win:nes_nrom") != events.end());
    CHECK(run_nes_stage(expected, events));

    const std::string wrong(40, '0');
    CHECK(!run_nes_stage(wrong, events));
    bool mismatch = false;
    for (const auto& e : events) mismatch = mismatch || e.find("rom_sha1 nao confere") != std::string::npos;
    CHECK(mismatch);
}

} // namespace

// O Studio confere o estado capturado refazendo o replay num core novo: o
// mesmo replay tem que dar os mesmos bytes, mesmo com lixo na pilha e
// leituras de RAM no meio (playtendo PR #16).
[[gnu::noinline]] void dirty_stack() {
    volatile uint8_t junk[64 * 1024];
    for (size_t i = 0; i < sizeof junk; ++i) junk[i] = static_cast<uint8_t>(0x5A ^ i);
}

void test_state_is_deterministic() {
    const auto rom = make_rom();
    auto run = [&rom](bool noisy) {
        auto core = bridge::create_playtendo_core(SystemType::NES);
        CHECK(core->load_content(rom));
        if (noisy) {
            dirty_stack();
            (void)core->read_mem8(0x10);
            core->reset(true);
        }
        core->reset(true);
        for (int i = 0; i < 4; ++i) {
            if (noisy) dirty_stack();
            core->run_frame(InputFrame{}, true);
        }
        std::vector<uint8_t> s(core->state_size());
        CHECK(core->serialize(s));
        return s;
    };
    CHECK(run(false) == run(true));
}

int main() {
    test_state_is_deterministic();
    test_adapter_and_watcher();
    test_director_runs_nes_stage();
    return finish("playtendo_bridge");
}
