#include "studio/studio_session.hpp"

#include <fstream>
#include <sstream>

#include "app/cores.hpp"

namespace retrox::studio {

const char* rules_state_name(RulesState s) {
    switch (s) {
    case RulesState::Off: return "desligadas";
    case RulesState::Running: return "rodando";
    case RulesState::Paused: return "pausadas";
    case RulesState::Win: return "VITORIA";
    case RulesState::Fail: return "FALHA";
    case RulesState::Invalid: return "invalidas";
    }
    return "?";
}

bool StudioSession::open(const Campaign& campaign, const std::string& stage_id, std::string* error) {
    campaign_ = campaign;
    stage_ = nullptr;
    for (const Stage& s : campaign_.stages)
        if (s.stage_id == stage_id) stage_ = &s;
    if (!stage_) {
        if (error) *error = "etapa '" + stage_id + "' nao existe na campanha";
        return false;
    }
    core_ = registry_.create(stage_->system);
    if (!core_) {
        if (error) *error = "nenhum core registrado para " + std::string(system_name(stage_->system));
        return false;
    }
    if (!load_stage_content(campaign_, *stage_, registry_, content_, rom_, &rom_location_, error)) return false;
    if (!core_->load_content(rom_)) {
        if (error) *error = "o core recusou a ROM " + rom_location_;
        return false;
    }
    rules_error_.clear();
    rules_ok_ = watcher_.compile(stage_->rules, *core_, &rules_error_);
    power_on();
    return true;
}

void StudioSession::power_on() {
    core_->reset(true);
    replay_.clear();
    rules_state_ = rules_ok_ ? RulesState::Off : RulesState::Invalid;
    fail_index_ = -1;
    history_.clear();
    remember();
}

void StudioSession::remember() {
    Snapshot snap;
    snap.state.resize(core_->state_size());
    core_->serialize(snap.state);
    snap.steps = replay_.steps();
    snap.frames = replay_.frames();
    history_.push_back(std::move(snap));
    if (history_.size() > kRewindDepth) history_.pop_front();
}

bool StudioSession::rewind() {
    // O retrato do quadro atual nao volta nada: descarta.
    while (history_.size() > 1 && history_.back().frames >= replay_.frames()) history_.pop_back();
    if (history_.empty() || history_.back().frames > replay_.frames()) return false;
    const Snapshot& snap = history_.back();
    if (snap.frames == replay_.frames()) return false;  // ja no retrato mais antigo
    core_->unserialize(snap.state);
    replay_.assign(snap.steps);
    // O watcher nao volta junto: as regras desligam ate o proximo F6.
    rules_state_ = rules_ok_ ? RulesState::Off : RulesState::Invalid;
    fail_index_ = -1;
    return true;
}

void StudioSession::run(const InputFrame& input) {
    replay_.frame(input.port[0].buttons);
    core_->run_frame(input, true);
    if (replay_.frames() % kRewindStep == 0) remember();
    if (rules_state_ == RulesState::Off || rules_state_ == RulesState::Invalid) return;
    // Vitoria e falha ficam travadas ate o proximo arm_rules(): no Studio o
    // jogo continua livre, so o painel mostra o que a etapa teria decidido.
    if (rules_state_ == RulesState::Win || rules_state_ == RulesState::Fail) return;
    switch (watcher_.step(*core_)) {
    case MemoryWatcher::Verdict::Running: rules_state_ = RulesState::Running; break;
    case MemoryWatcher::Verdict::Paused: rules_state_ = RulesState::Paused; break;
    case MemoryWatcher::Verdict::Win: rules_state_ = RulesState::Win; break;
    case MemoryWatcher::Verdict::Fail:
        rules_state_ = RulesState::Fail;
        fail_index_ = watcher_.last_fail_index();
        break;
    }
}

void StudioSession::frame(const InputFrame& input) {
    if (!paused_) run(input);
}

void StudioSession::step(const InputFrame& input) { run(input); }

void StudioSession::poke(uint32_t address, uint8_t value) {
    core_->write_mem8(address, value);
    replay_.poke(address, value);
}

size_t StudioSession::apply_teleport_hints() {
    for (const TeleportHint& h : stage_->studio_teleport_hints) poke(h.address, static_cast<uint8_t>(h.value));
    return stage_->studio_teleport_hints.size();
}

void StudioSession::arm_rules() {
    if (!rules_ok_) return;
    watcher_.arm(*core_);
    rules_state_ = RulesState::Running;
    fail_index_ = -1;
}

std::filesystem::path StudioSession::state_path() const { return app::stage_state_path(campaign_, *stage_); }
std::filesystem::path StudioSession::replay_path() const { return app::stage_replay_path(campaign_, *stage_); }

std::vector<std::string> StudioSession::replay_header() const {
    std::ostringstream frames;
    frames << replay_.frames();
    return {"retrox replay: etapa " + stage_->stage_id, "sistema " + std::string(system_name(stage_->system)),
            "rom_sha1 " + (stage_->rom_sha1.empty() ? registry_.content_sha1(stage_->system, rom_) : stage_->rom_sha1),
            "quadros " + frames.str() + " desde o power-on"};
}

bool StudioSession::rebuild_from_replay(const std::vector<ScriptStep>& steps, std::vector<uint8_t>& state,
                                        std::string* error) {
    auto fresh = registry_.create(stage_->system);
    if (!fresh || !fresh->load_content(rom_)) {
        if (error) *error = "nao consegui criar um core novo para conferir o replay";
        return false;
    }
    fresh->reset(true);
    ScriptPlayer player(steps);
    while (!player.done()) fresh->run_frame(player.next(*fresh), true);
    state.resize(fresh->state_size());
    return fresh->serialize(state);
}

bool StudioSession::save_stage(std::string* message) {
    const auto state_file = state_path(), replay_file = replay_path();
    if (state_file.empty()) {
        if (message) *message = "a etapa nao tem save_state_file na campanha";
        return false;
    }
    std::vector<uint8_t> state(core_->state_size());
    if (!core_->serialize(state)) {
        if (message) *message = "o core nao serializou o estado";
        return false;
    }
    // Prova de reprodutibilidade antes de gravar.
    std::vector<uint8_t> rebuilt;
    std::string error;
    if (!rebuild_from_replay(replay_.steps(), rebuilt, &error)) {
        if (message) *message = error;
        return false;
    }
    if (rebuilt != state) {
        if (message) *message = "o replay nao reproduz o estado atual (core nao deterministico?); nada gravado";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(state_file.parent_path(), ec);
    {
        std::ofstream out(state_file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(state.data()), static_cast<std::streamsize>(state.size()));
        if (!out) {
            if (message) *message = "nao consegui gravar " + state_file.string();
            return false;
        }
    }
    if (!replay_.save(replay_file.string(), replay_header(), error)) {
        if (message) *message = error;
        return false;
    }
    if (message) {
        std::ostringstream m;
        m << "etapa salva e conferida: " << replay_.frames() << " quadros (" << state_file.filename().string() << ", "
          << replay_file.filename().string() << ")";
        *message = m.str();
    }
    return true;
}

bool StudioSession::load_stage(std::string* message) {
    const auto state_file = state_path(), replay_file = replay_path();
    std::vector<ScriptStep> steps;
    std::string error;
    if (state_file.empty() || !load_input_script(replay_file.string(), steps, error)) {
        if (message) *message = state_file.empty() ? "a etapa nao tem save_state_file" : error;
        return false;
    }
    std::ifstream in(state_file, std::ios::binary);
    std::vector<uint8_t> state((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (state.size() != core_->state_size() || !core_->unserialize(state)) {
        if (message) *message = "estado invalido em " + state_file.string() + " (rode o quest_baker)";
        return false;
    }
    replay_.assign(steps);
    rules_state_ = rules_ok_ ? RulesState::Off : RulesState::Invalid;
    history_.clear();
    remember();
    if (message) *message = "etapa carregada: quadro " + std::to_string(replay_.frames());
    return true;
}

} // namespace retrox::studio
