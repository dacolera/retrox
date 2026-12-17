// QuestDirector com o Dummy core e a campanha pilot_dummy.
#include <algorithm>
#include <string>
#include <vector>

#include "check.hpp"
#include "cores/dummy/dummy_core.hpp"
#include "quest_engine/quest_director.hpp"

using namespace retrox;

namespace {

const std::string kSource = RETROX_SOURCE_DIR;

struct Recorder final : IQuestPresenter {
    std::vector<std::string> events;
    void on_phase(Phase p, const Stage*) override { events.push_back(phase_name(p)); }
    void on_fail(const Stage&, FailReason r, uint32_t) override {
        events.push_back(r == FailReason::TimeLimit ? "fail:time" : "fail:cond");
    }
    void on_hint(const Stage&, const std::string&) override { events.push_back("hint"); }
    void on_victory(const Stage& s, uint32_t, uint32_t) override { events.push_back("win:" + s.stage_id); }
    void on_complete(const Campaign&) override { events.push_back("complete"); }
    void on_error(const std::string& m) override { events.push_back("error:" + m); }
    size_t count(const std::string& e) const {
        size_t n = 0;
        for (const auto& x : events) n += x == e;
        return n;
    }
};

CoreRegistry dummy_registry() {
    CoreRegistry r;
    r.add(SystemType::DUMMY, [] { return std::make_unique<dummy::DummyCore>(); });
    return r;
}

Campaign pilot() {
    Campaign c;
    std::string err;
    if (!load_campaign_file(kSource + "/campaigns/pilot_dummy/campaign.json", c, &err))
        std::fprintf(stderr, "%s\n", err.c_str());
    return c;
}

InputFrame press(uint32_t buttons) {
    InputFrame f;
    f.port[0].buttons = buttons;
    return f;
}

// Toca A em quadros alternados ate a fase mudar ou o limite estourar.
void tap_a_until_change(QuestDirector& d, int max_taps) {
    const size_t pos = d.position();
    for (int i = 0; i < max_taps && d.phase() == Phase::ActivePlay && d.position() == pos; ++i) {
        d.tick(press(BTN_A));
        if (d.phase() == Phase::ActivePlay && d.position() == pos) d.tick(press(0));
    }
}

void test_full_run_with_retry_and_hint() {
    auto reg = dummy_registry();
    FileContentProvider content;
    Recorder rec;
    QuestDirector d(reg, content, rec);
    CHECK(d.start(pilot()));
    CHECK(d.phase() == Phase::Briefing);

    // Briefing congelado: o core nao roda.
    d.tick(press(0));
    CHECK(d.phase() == Phase::Briefing);
    CHECK_EQ(d.core()->read_mem8(dummy::addr::kFrameCounter), 0);
    // A pula; o A segurado nao vaza para o jogo.
    d.tick(press(BTN_A));
    CHECK(d.phase() == Phase::ActivePlay);
    d.tick(press(BTN_A));
    CHECK_EQ(d.core()->read_mem8(dummy::addr::kBossHp), 5);

    // Snapshot do estado inicial para comparar depois do retry.
    std::vector<uint8_t> initial(d.core()->state_size()), after(d.core()->state_size());
    // Morre 3 vezes parado.
    for (int death = 0; death < 3; ++death) {
        for (int i = 0; i < 200 && d.deaths() == static_cast<uint32_t>(death); ++i) d.tick(press(0));
        CHECK_EQ(d.deaths(), static_cast<uint32_t>(death + 1));
        CHECK(d.phase() == Phase::ActivePlay);
    }
    CHECK_EQ(rec.count("fail:cond"), 3u);
    CHECK_EQ(rec.count("hint"), 1u);
    CHECK_EQ(rec.count("INSTANT_RETRY"), 3u);
    // Retry devolve o estado inicial bit a bit.
    d.core()->serialize(after);
    dummy::DummyCore fresh;
    std::vector<uint8_t> rom = {'D', 'M', 'Y', '1', 5, 3, 1, 30};
    fresh.load_content(rom);
    fresh.serialize(initial);
    CHECK(after == initial);
    CHECK(d.last_retry_micros() < 1000.0);  // meta do spec: < 1 ms

    tap_a_until_change(d, 10);
    CHECK_EQ(rec.count("win:dummy_boss_basico"), 1u);
    CHECK(d.phase() == Phase::Briefing);
    CHECK_EQ(d.position(), 1u);

    // Etapa 2: arma travada. X nao tira HP.
    d.skip_briefing();
    d.tick(press(0));
    d.tick(press(BTN_X));
    CHECK_EQ(d.core()->read_mem8(dummy::addr::kBossHp), 8);
    CHECK_EQ(d.core()->read_mem8(dummy::addr::kWeaponEnergy), 0);
    d.tick(press(0));
    tap_a_until_change(d, 20);
    CHECK_EQ(rec.count("win:dummy_desafio_puro"), 1u);

    // Etapa 3: qualquer dano reinicia; o chefe precisa de 2 quadros no chao.
    d.skip_briefing();
    d.tick(press(0));
    for (int i = 0; i < 3; ++i) {
        d.tick(press(BTN_A));
        d.tick(press(0));
    }
    CHECK(d.phase() == Phase::Complete || d.phase() == Phase::ActivePlay);
    d.tick(press(0));
    CHECK(d.phase() == Phase::Complete);
    CHECK_EQ(rec.count("complete"), 1u);
}

void test_time_limit() {
    auto reg = dummy_registry();
    FileContentProvider content;
    Recorder rec;
    QuestDirector d(reg, content, rec);
    Campaign c = pilot();
    c.stages.erase(c.stages.begin());  // comeca na etapa 2 (20 s)
    c.stages[0].rules.fail_conditions.clear();
    CHECK(d.start(c));
    d.skip_briefing();
    d.tick(press(0));
    // Segura B (bloqueia o dreno) ate estourar o tempo: 20 s * 60 = 1200 quadros.
    for (int i = 0; i < 1199; ++i) d.tick(press(BTN_B));
    CHECK_EQ(rec.count("fail:time"), 0u);
    d.tick(press(BTN_B));
    CHECK_EQ(rec.count("fail:time"), 1u);
    CHECK_EQ(d.stage_frames(), 0u);
}

void test_shuffle_and_errors() {
    auto reg = dummy_registry();
    FileContentProvider content;
    {
        Recorder rec;
        DirectorConfig cfg;
        cfg.shuffle_seed = 7;
        QuestDirector d(reg, content, rec, cfg);
        Campaign c = pilot();
        c.mode = CampaignMode::SHUFFLE;
        CHECK(d.start(c));
        auto order = d.order();
        CHECK_EQ(order.size(), 3u);
        std::sort(order.begin(), order.end());
        CHECK(order == (std::vector<size_t>{0, 1, 2}));
    }
    {
        Recorder rec;
        QuestDirector d(reg, content, rec);
        Campaign c = pilot();
        c.stages[0].rom_sha1 = std::string(40, '0');
        CHECK(!d.start(c));
        CHECK(d.phase() == Phase::Error);
        CHECK(d.error().find("rom_sha1") != std::string::npos);
    }
    {
        Recorder rec;
        QuestDirector d(reg, content, rec);
        Campaign c = pilot();
        c.stages[0].system = SystemType::SNES;  // sem core registrado
        CHECK(!d.start(c));
        CHECK(d.error().find("SNES") != std::string::npos);
    }
    {
        Recorder rec;
        QuestDirector d(reg, content, rec);
        Campaign c = pilot();
        c.stages[1].rules.win_conditions[0].lhs.address = 0x9000;  // fora da RAM; falha no preload da proxima
        // A etapa atual joga normalmente: o erro da proxima so aparece quando
        // a campanha chega nela.
        CHECK(d.start(c));
        CHECK(d.phase() == Phase::Briefing);
        d.skip_briefing();
        d.tick(press(0));
        CHECK(d.phase() == Phase::ActivePlay);
        tap_a_until_change(d, 10);
        CHECK_EQ(rec.count("win:dummy_boss_basico"), 1u);
        CHECK(d.phase() == Phase::Error);
        CHECK(d.error().find("dummy_desafio_puro") != std::string::npos);
    }
}

} // namespace

int main() {
    test_full_run_with_retry_and_hint();
    test_time_limit();
    test_shuffle_and_errors();
    return finish("quest_director");
}
