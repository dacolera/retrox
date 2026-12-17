#include "play/play_presenter.hpp"

#include <algorithm>
#include <cmath>

namespace retrox::play {

std::string format_time(uint32_t frames, double fps) {
    const auto total = static_cast<uint32_t>(std::lround(frames / (fps > 0 ? fps : 60.0)));
    const uint32_t s = total % 60, m = total / 60;
    return std::to_string(m) + (s < 10 ? ":0" : ":") + std::to_string(s);
}

void PlayPresenter::toast(std::string text, uint32_t frames, bool hint) {
    // Um aviso de falha novo substitui o anterior; a dica fica.
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [hint](const Toast& t) { return t.hint == hint; }),
                  toasts_.end());
    toasts_.push_back({std::move(text), frames, hint});
    ++revision_;
}

void PlayPresenter::on_phase(Phase phase, const Stage*) {
    if (phase == Phase::ActivePlay && panel_.kind != PanelKind::None) {
        panel_ = {};
        ++revision_;
    }
}

void PlayPresenter::on_briefing(const Stage& stage, size_t position, size_t total) {
    panel_ = {PanelKind::Briefing,
              "Etapa " + std::to_string(position + 1) + " de " + std::to_string(total),
              stage.narration.intro_title.empty() ? stage.stage_id : stage.narration.intro_title,
              stage.narration.intro_text,
              "Aperte qualquer botão para começar"};
    toasts_.clear();
    ++revision_;
}

void PlayPresenter::on_fail(const Stage&, FailReason reason, uint32_t deaths) {
    std::string text = reason == FailReason::TimeLimit ? "Tempo esgotado!" : "Falhou!";
    text += " Tentativa " + std::to_string(deaths + 1);
    toast(std::move(text), static_cast<uint32_t>(fps_ * 2), false);
}

void PlayPresenter::on_hint(const Stage&, const std::string& hint) {
    toast(hint, static_cast<uint32_t>(fps_ * 8), true);
}

void PlayPresenter::on_victory(const Stage& stage, uint32_t frames, uint32_t deaths) {
    const std::string title = stage.narration.intro_title.empty() ? stage.stage_id : stage.narration.intro_title;
    results_.push_back({title, frames, deaths, fps_});
    std::string stats = "Tempo " + format_time(frames, fps_) + ", ";
    stats += deaths == 0 ? "sem nenhuma falha" : std::to_string(deaths) + (deaths == 1 ? " falha" : " falhas");
    panel_ = {PanelKind::Victory, "Vitória!", stage.narration.victory_text, stats, ""};
    toasts_.clear();
    ++revision_;
}

void PlayPresenter::on_complete(const Campaign& campaign) {
    std::string body;
    for (const auto& r : results_) {
        body += r.title + ": " + format_time(r.frames, r.fps) + ", " + std::to_string(r.deaths) +
                (r.deaths == 1 ? " falha\n" : " falhas\n");
    }
    panel_ = {PanelKind::Complete, "Campanha concluída", campaign.title, body, "Esc para sair"};
    ++revision_;
}

void PlayPresenter::on_error(const std::string& message) {
    // O que ja foi vencido continua valendo: aparece antes do motivo.
    std::string body;
    if (!results_.empty()) {
        body = "Você venceu:\n";
        for (const auto& r : results_) {
            body += r.title + ": " + format_time(r.frames, r.fps) + ", " + std::to_string(r.deaths) +
                    (r.deaths == 1 ? " falha\n" : " falhas\n");
        }
        body += "\n";
    }
    body += "A próxima etapa não pode rodar nesta versão:\n" + message;
    panel_ = {PanelKind::Error, "Fim por enquanto", "Etapa indisponível", body, "Esc para sair"};
    toasts_.clear();
    ++revision_;
}

void PlayPresenter::frame() {
    const size_t before = toasts_.size();
    for (auto& t : toasts_)
        if (t.frames_left) --t.frames_left;
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [](const Toast& t) { return t.frames_left == 0; }),
                  toasts_.end());
    if (toasts_.size() != before) ++revision_;
}

std::string hud_line(const QuestDirector& d) {
    const Stage* stage = d.current_stage();
    if (!stage) return {};
    std::string line = "Etapa " + std::to_string(d.position() + 1) + "/" + std::to_string(d.stage_count());
    line += "   Falhas " + std::to_string(d.deaths());
    const double fps = d.core() ? d.core()->av_info().fps : 60.0;
    if (stage->rules.time_limit_seconds) {
        const auto limit = static_cast<uint32_t>(std::lround(*stage->rules.time_limit_seconds * fps));
        line += "   Tempo " + format_time(limit > d.stage_frames() ? limit - d.stage_frames() : 0, fps);
    } else {
        line += "   Tempo " + format_time(d.stage_frames(), fps);
    }
    return line;
}

} // namespace retrox::play
