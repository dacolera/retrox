#pragma once
// O que a janela de jogo mostra por cima do jogo, montado a partir dos
// eventos do QuestDirector. Sem SDL: a janela so desenha o que esta aqui.
#include <cstdint>
#include <string>
#include <vector>

#include "quest_engine/presenter.hpp"
#include "quest_engine/quest_director.hpp"

namespace retrox::play {

enum class PanelKind { None, Briefing, Victory, Complete, Error };

// Cartao no centro da tela (briefing, vitoria, fim, erro).
struct Panel {
    PanelKind kind = PanelKind::None;
    std::string heading;  // linha pequena de cima ("Etapa 1 de 3")
    std::string title;
    std::string body;
    std::string footer;   // instrucao ("A ou Enter para começar")
};

// Aviso temporario na parte de baixo (falha, dica).
struct Toast {
    std::string text;
    uint32_t frames_left = 0;
    bool hint = false;
};

struct StageResult {
    std::string title;
    uint32_t frames = 0, deaths = 0;
    double fps = 60.0;
};

class PlayPresenter final : public IQuestPresenter {
public:
    void on_phase(Phase phase, const Stage* stage) override;
    void on_briefing(const Stage& stage, size_t position, size_t total) override;
    void on_fail(const Stage& stage, FailReason reason, uint32_t deaths) override;
    void on_hint(const Stage& stage, const std::string& hint) override;
    void on_victory(const Stage& stage, uint32_t frames, uint32_t deaths) override;
    void on_complete(const Campaign& campaign) override;
    void on_error(const std::string& message) override;

    // Um quadro da janela: envelhece os avisos.
    void frame();
    void set_fps(double fps) { fps_ = fps; }

    const Panel& panel() const { return panel_; }
    const std::vector<Toast>& toasts() const { return toasts_; }
    const std::vector<StageResult>& results() const { return results_; }
    // Muda quando o que esta na tela muda (para a janela refazer as texturas).
    uint64_t revision() const { return revision_; }

private:
    void toast(std::string text, uint32_t frames, bool hint);

    Panel panel_;
    std::vector<Toast> toasts_;
    std::vector<StageResult> results_;
    std::string campaign_title_;
    double fps_ = 60.0;
    uint64_t revision_ = 0;
};

// Linha de status durante o jogo: etapa, mortes e tempo restante.
std::string hud_line(const QuestDirector& director);
// "1:23" a partir de quadros.
std::string format_time(uint32_t frames, double fps);

} // namespace retrox::play
