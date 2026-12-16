#pragma once
// Eventos do QuestDirector para quem apresenta a experiencia: overlay Vulkan,
// mixer de narracao, ou o console no runner headless. Tudo opcional.
#include <cstdint>
#include <string>

#include "quest_engine/campaign.hpp"

namespace retrox {

enum class Phase {
    Idle,
    Preload,            // carregando conteudo e estado da etapa
    Briefing,           // quadro congelado + cartao de narracao
    ActivePlay,         // jogador no controle, MemoryWatcher a cada quadro
    InstantRetry,       // restaurando o estado inicial apos falha
    VictoryTransition,  // vitoria, segurando antes da proxima etapa
    Complete,
    Error,
};

enum class FailReason { Condition, TimeLimit };

const char* phase_name(Phase phase);

class IQuestPresenter {
public:
    virtual ~IQuestPresenter() = default;
    virtual void on_phase(Phase /*phase*/, const Stage* /*stage*/) {}
    // Inicio do briefing: mostrar titulo/texto e tocar intro_audio. Quando o
    // audio acabar, chamar QuestDirector::narration_finished().
    virtual void on_briefing(const Stage& /*stage*/, size_t /*position*/, size_t /*total*/) {}
    virtual void on_fail(const Stage& /*stage*/, FailReason /*reason*/, uint32_t /*deaths*/) {}
    virtual void on_hint(const Stage& /*stage*/, const std::string& /*hint*/) {}
    virtual void on_retry(const Stage& /*stage*/, double /*restore_micros*/) {}
    virtual void on_victory(const Stage& /*stage*/, uint32_t /*frames*/, uint32_t /*deaths*/) {}
    // Troca para a etapa seguinte ja pre-carregada (tempo de troca em micros).
    virtual void on_transition(const Stage& /*from*/, const Stage& /*to*/, double /*swap_micros*/) {}
    virtual void on_complete(const Campaign& /*campaign*/) {}
    virtual void on_error(const std::string& /*message*/) {}
};

} // namespace retrox
