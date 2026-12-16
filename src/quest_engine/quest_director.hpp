#pragma once
// QuestDirector: a maquina de estados da campanha.
//
//   Preload -> Briefing -> ActivePlay -> (falha: InstantRetry -> ActivePlay)
//           -> VictoryTransition -> Briefing da proxima etapa ... -> Complete
//
// A etapa N+1 e pre-carregada (core criado, conteudo carregado, estado inicial
// pronto, regras compiladas) assim que a etapa N entra no briefing, entao a
// troca e so mover ponteiros. Nesta fase o preload e sincrono; a thread entra
// junto com a camada de plataforma.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core_abi/core_registry.hpp"
#include "quest_engine/campaign.hpp"
#include "quest_engine/memory_watcher.hpp"
#include "quest_engine/presenter.hpp"

namespace retrox {

class IContentProvider {
public:
    virtual ~IContentProvider() = default;
    virtual bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* error) = 0;
};

class FileContentProvider final : public IContentProvider {
public:
    bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* error) override;
};

struct DirectorConfig {
    uint32_t hint_after_deaths = 3;    // mortes ate mostrar hint_on_3_deaths
    uint32_t victory_hold_frames = 0;  // quadros parados na vitoria antes da troca
    uint32_t shuffle_seed = 0;         // ordem das etapas no modo SHUFFLE
};

class QuestDirector {
public:
    QuestDirector(const CoreRegistry& registry, IContentProvider& content, IQuestPresenter& presenter,
                  DirectorConfig config = {});
    ~QuestDirector();

    bool start(const Campaign& campaign);
    // Um quadro do host. No briefing, A (borda) pula a narracao.
    void tick(const InputFrame& input);

    void skip_briefing() { skip_requested_ = true; }
    void narration_finished() { skip_requested_ = true; }

    Phase phase() const { return phase_; }
    size_t position() const { return position_; }  // indice na ordem de jogo
    size_t stage_count() const { return order_.size(); }
    const Stage* current_stage() const;
    IRetroCore* core() const;
    uint32_t deaths() const { return deaths_; }
    uint32_t stage_frames() const { return frames_; }
    double last_retry_micros() const { return last_retry_us_; }
    const std::string& error() const { return error_; }
    const std::vector<size_t>& order() const { return order_; }

private:
    struct Prepared;

    bool prepare(size_t stage_index, std::unique_ptr<Prepared>& out, std::string* error);
    void set_phase(Phase phase);
    void begin_briefing();
    void begin_play();
    void handle_fail(FailReason reason);
    void advance();
    void raise_error(const std::string& message);

    const CoreRegistry& registry_;
    IContentProvider& content_;
    IQuestPresenter& presenter_;
    DirectorConfig config_;

    Campaign campaign_;
    std::vector<size_t> order_;
    size_t position_ = 0;
    std::unique_ptr<Prepared> current_, next_;
    Phase phase_ = Phase::Idle;
    bool skip_requested_ = false;
    uint32_t prev_buttons_ = 0;
    uint32_t suppressed_ = 0;
    uint32_t frames_ = 0, deaths_ = 0, hold_ = 0;
    double last_retry_us_ = 0;
    std::string error_;
};

} // namespace retrox
