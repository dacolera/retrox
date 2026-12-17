// Janela de jogo sem janela: texto (UTF-8, quebra, rasterizacao) e o
// presenter acompanhando a campanha Dummy do inicio ao fim.
#include <string>
#include <vector>

#include "app/cores.hpp"
#include "check.hpp"
#include "play/play_presenter.hpp"
#include "play/text.hpp"

using namespace retrox;

namespace {

const std::string kSource = RETROX_SOURCE_DIR;

void test_text() {
    using play::decode_utf8;
    CHECK(decode_utf8("Ação já é") == std::u32string(U"A\u00e7\u00e3o j\u00e1 \u00e9"));
    CHECK(decode_utf8("“Só” o Mega’s…") == std::u32string(U"\"S\u00f3\" o Mega's..."));
    CHECK(decode_utf8("漢") == std::u32string(U"?"));  // fora da fonte

    const auto text = decode_utf8("Quick Man é o chefe mais rápido de Mega Man 2: salta sem parar.");
    const auto lines = play::wrap(text, 160);
    CHECK(lines.size() > 1);
    for (const auto& l : lines) CHECK(play::text_width(l) <= 160);
    CHECK(play::wrap(decode_utf8("um\ndois"), 500).size() == 2u);

    const auto img = play::render_lines(lines, 0xFFFFFFFF, true);
    CHECK_EQ(img.height, static_cast<int>(lines.size()) * play::line_height());
    size_t lit = 0;
    for (uint32_t px : img.argb) lit += px != 0;
    CHECK(lit > 100);  // as letras sairam
    CHECK(play::format_time(5409, 60.0988) == "1:30");
}

InputFrame press(uint32_t b) {
    InputFrame f;
    f.port[0].buttons = b;
    return f;
}

void test_presenter_follows_campaign() {
    Campaign c;
    std::string err;
    CHECK(load_campaign_file(kSource + "/campaigns/pilot_dummy/campaign.json", c, &err));
    CoreRegistry reg;
    app::register_all_cores(reg);
    FileContentProvider content;
    play::PlayPresenter p;
    QuestDirector d(reg, content, p);
    CHECK(d.start(c));
    CHECK(p.panel().kind == play::PanelKind::Briefing);
    CHECK(p.panel().heading == "Etapa 1 de 3");
    CHECK(p.panel().title == c.stages[0].narration.intro_title);

    d.tick(press(BTN_A));
    CHECK(p.panel().kind == play::PanelKind::None);
    CHECK(play::hud_line(d).find("Etapa 1/3") == 0);

    // Tres falhas paradas: aviso de falha e, na terceira, a dica.
    for (int i = 0; i < 600 && d.deaths() < 3; ++i) {
        d.tick(press(0));
        p.frame();
    }
    CHECK_EQ(d.deaths(), 3u);
    bool hint = false, fail = false;
    for (const auto& t : p.toasts()) (t.hint ? hint : fail) = true;
    CHECK(hint && fail);
    CHECK(play::hud_line(d).find("Falhas 3") != std::string::npos);

    // Os avisos somem com o tempo.
    for (int i = 0; i < 60 * 9; ++i) p.frame();
    CHECK(p.toasts().empty());

    // Joga ate o fim: vitoria em cada etapa e o resumo no final.
    for (int guard = 0; guard < 2000 && d.phase() != Phase::Complete; ++guard) {
        if (d.phase() == Phase::Briefing) d.skip_briefing();
        d.tick(press(guard % 2 ? BTN_A : 0));
        if (p.panel().kind == play::PanelKind::Victory) CHECK(!p.panel().title.empty());
    }
    CHECK(d.phase() == Phase::Complete);
    CHECK(p.panel().kind == play::PanelKind::Complete);
    CHECK_EQ(p.results().size(), 3u);
    CHECK(p.panel().body.find("3 falhas") != std::string::npos);  // a primeira etapa

    // Erro: aparece no cartao.
    play::PlayPresenter q;
    QuestDirector broken(reg, content, q);
    Campaign bad = c;
    bad.stages[0].system = SystemType::SNES;
    CHECK(!broken.start(bad));
    CHECK(q.panel().kind == play::PanelKind::Error);
    CHECK(q.panel().body.find("SNES") != std::string::npos);
    CHECK(q.panel().body.find("Você venceu") == std::string::npos);  // nada vencido ainda

    // Erro depois de uma vitoria: o cartao lembra o que ja foi vencido.
    play::PlayPresenter r;
    QuestDirector later(reg, content, r);
    Campaign second_broken = c;
    second_broken.stages[1].system = SystemType::SNES;
    CHECK(later.start(second_broken));
    later.skip_briefing();
    for (int i = 0; i < 400 && later.phase() != Phase::Error; ++i) later.tick(press(i % 2 ? BTN_A : 0));
    CHECK(later.phase() == Phase::Error);
    CHECK(r.panel().body.find("Você venceu") != std::string::npos);
    CHECK(r.panel().body.find(c.stages[0].narration.intro_title) != std::string::npos);
}

} // namespace

int main() {
    test_text();
    test_presenter_follows_campaign();
    return finish("play");
}
