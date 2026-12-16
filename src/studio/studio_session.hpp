#pragma once
// Studio Mode, sem janela: tudo o que o quest_studio faz, testavel headless.
//
// Abre uma etapa de uma campanha (ROM pelo rom_file ou pela biblioteca),
// liga o core do power-on e grava cada quadro de entrada num replay. Os
// teleportes (studio_teleport_hints ou pokes manuais) entram no replay como
// "poke", entao o save state capturado continua reproduzivel.
//
// save_stage(): grava o save state e o replay da etapa nos caminhos da
// campanha e, antes de confirmar, refaz o estado do zero a partir do replay
// num core novo e confere bit a bit. Um estado que nao se reproduz nao e
// aceito (o quest_baker precisa conseguir refaze-lo depois).
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core_abi/core_registry.hpp"
#include "quest_engine/campaign.hpp"
#include "quest_engine/input_script.hpp"
#include "quest_engine/memory_watcher.hpp"
#include "quest_engine/quest_director.hpp"

namespace retrox::studio {

enum class RulesState { Off, Running, Paused, Win, Fail, Invalid };
const char* rules_state_name(RulesState s);

class StudioSession {
public:
    StudioSession(const CoreRegistry& registry, IContentProvider& content) : registry_(registry), content_(content) {}

    // Abre a etapa e liga o core do power-on. As regras compilam aqui (se
    // falharem, a sessao abre assim mesmo e rules_error() explica).
    bool open(const Campaign& campaign, const std::string& stage_id, std::string* error);

    // Um quadro de jogo (ignorado em pausa; use step() para avancar 1).
    void frame(const InputFrame& input);
    void step(const InputFrame& input);
    void set_paused(bool paused) { paused_ = paused; }
    bool paused() const { return paused_; }

    // Volta ao power-on e zera o replay.
    void power_on();
    // Volta no tempo: restaura o retrato anterior (um a cada kRewindStep
    // quadros, ate kRewindDepth retratos) e corta o replay no mesmo ponto,
    // entao o estado continua reproduzivel. Chamado de novo, volta mais.
    bool rewind();
    static constexpr uint64_t kRewindStep = 30;
    static constexpr size_t kRewindDepth = 1200;  // 10 minutos a 60 quadros/s
    // Escreve um byte na RAM e registra no replay.
    void poke(uint32_t address, uint8_t value);
    // Aplica todos os studio_teleport_hints da etapa. Devolve quantos.
    size_t apply_teleport_hints();

    // Liga a avaliacao das regras a partir deste quadro (como no inicio da
    // etapa: hits zerados, delta = valor atual).
    void arm_rules();
    RulesState rules_state() const { return rules_state_; }
    int rules_fail_index() const { return fail_index_; }
    const std::string& rules_error() const { return rules_error_; }

    bool save_stage(std::string* message);
    bool load_stage(std::string* message);

    IRetroCore& core() { return *core_; }
    const Stage& stage() const { return *stage_; }
    const std::string& rom_location() const { return rom_location_; }
    uint64_t frames() const { return replay_.frames(); }
    const ReplayRecorder& replay() const { return replay_; }
    std::filesystem::path state_path() const;
    std::filesystem::path replay_path() const;

private:
    void run(const InputFrame& input);
    void remember();
    struct Snapshot {
        std::vector<uint8_t> state;
        std::vector<ScriptStep> steps;
        uint64_t frames = 0;
    };
    std::deque<Snapshot> history_;
    bool rebuild_from_replay(const std::vector<ScriptStep>& steps, std::vector<uint8_t>& state, std::string* error);
    std::vector<std::string> replay_header() const;

    const CoreRegistry& registry_;
    IContentProvider& content_;
    Campaign campaign_;
    const Stage* stage_ = nullptr;
    std::vector<uint8_t> rom_;
    std::string rom_location_;
    std::unique_ptr<IRetroCore> core_;
    ReplayRecorder replay_;
    MemoryWatcher watcher_;
    bool rules_ok_ = false;
    std::string rules_error_;
    RulesState rules_state_ = RulesState::Off;
    int fail_index_ = -1;
    bool paused_ = false;
};

} // namespace retrox::studio
