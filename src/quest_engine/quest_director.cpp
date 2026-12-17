#include "quest_engine/quest_director.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <numeric>
#include <random>

#include "quest_engine/sha1.hpp"

namespace retrox {

const char* phase_name(Phase phase) {
    switch (phase) {
    case Phase::Idle: return "IDLE";
    case Phase::Preload: return "PRELOAD";
    case Phase::Briefing: return "BRIEFING";
    case Phase::ActivePlay: return "ACTIVE_PLAY";
    case Phase::InstantRetry: return "INSTANT_RETRY";
    case Phase::VictoryTransition: return "VICTORY_TRANSITION";
    case Phase::Complete: return "COMPLETE";
    case Phase::Error: return "ERROR";
    }
    return "?";
}

bool FileContentProvider::read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "nao consegui abrir " + path.string();
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool FileContentProvider::find_rom(SystemType system, const std::string& sha1, const Hasher& hasher,
                                   std::vector<uint8_t>& out, std::string* where, std::string* error) {
    if (!library_ || library_->empty()) return IContentProvider::find_rom(system, sha1, hasher, out, where, error);
    return library_->find(system, sha1, hasher, out, where, error);
}

bool load_stage_content(const Campaign& campaign, const Stage& stage, const CoreRegistry& registry,
                        IContentProvider& content, std::vector<uint8_t>& out, std::string* where, std::string* error) {
    const std::string at = "etapa '" + stage.stage_id + "'";
    auto hasher = [&registry, &stage](std::span<const uint8_t> data) {
        std::string h = registry.content_sha1(stage.system, data);
        // DUMMY nao tem header: o SHA-1 e o do arquivo.
        if (h.empty() && stage.system == SystemType::DUMMY) h = sha1_hex(data);
        return h;
    };
    std::string read_error;
    bool loaded = false;
    if (!stage.rom_file.empty()) {
        const auto path = campaign.base_dir / stage.rom_file;
        loaded = content.read_file(path, out, &read_error);
        if (loaded && where) *where = path.string();
    }
    if (!loaded) {
        if (stage.rom_sha1.empty()) {
            *error = at + ": " + (stage.rom_file.empty() ? std::string("sem rom_file nem rom_sha1") : read_error);
            return false;
        }
        std::string find_error;
        if (!content.find_rom(stage.system, stage.rom_sha1, hasher, out, where, &find_error)) {
            *error = at + ": " + (read_error.empty() ? "" : read_error + "; ") + find_error;
            return false;
        }
        return true;  // a biblioteca ja conferiu o hash
    }
    if (!stage.rom_sha1.empty()) {
        const std::string got = hasher(out);
        if (!got.empty() && got != stage.rom_sha1) {
            *error = at + ": rom_sha1 nao confere (esperado " + stage.rom_sha1 + ", arquivo " + got + ")";
            return false;
        }
    }
    return true;
}

struct QuestDirector::Prepared {
    size_t stage_index = 0;
    std::unique_ptr<IRetroCore> core;
    std::vector<uint8_t> initial_state;
    MemoryWatcher watcher;
    uint32_t time_limit_frames = 0;  // 0 = sem limite
};

namespace {
using Clock = std::chrono::steady_clock;
double micros_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
}

} // namespace

QuestDirector::QuestDirector(const CoreRegistry& registry, IContentProvider& content, IQuestPresenter& presenter,
                             DirectorConfig config)
    : registry_(registry), content_(content), presenter_(presenter), config_(config) {}

QuestDirector::~QuestDirector() = default;

const Stage* QuestDirector::current_stage() const {
    return current_ ? &campaign_.stages[current_->stage_index] : nullptr;
}

IRetroCore* QuestDirector::core() const { return current_ ? current_->core.get() : nullptr; }

void QuestDirector::set_phase(Phase phase) {
    phase_ = phase;
    presenter_.on_phase(phase, current_stage());
}

void QuestDirector::raise_error(const std::string& message) {
    error_ = message;
    phase_ = Phase::Error;
    presenter_.on_error(message);
    presenter_.on_phase(Phase::Error, current_stage());
}

bool QuestDirector::prepare(size_t stage_index, std::unique_ptr<Prepared>& out, std::string* error) {
    const Stage& stage = campaign_.stages[stage_index];
    const std::string where = "etapa '" + stage.stage_id + "'";
    auto p = std::make_unique<Prepared>();
    p->stage_index = stage_index;
    p->core = registry_.create(stage.system);
    if (!p->core) {
        *error = where + ": nenhum core registrado para " + std::string(system_name(stage.system));
        return false;
    }
    std::vector<uint8_t> rom;
    if (!load_stage_content(campaign_, stage, registry_, content_, rom, nullptr, error)) return false;
    if (!p->core->load_content(rom)) {
        *error = where + ": o core recusou o conteudo " + stage.rom_file;
        return false;
    }
    p->core->reset(true);
    p->initial_state.resize(p->core->state_size());
    if (!stage.save_state_file.empty()) {
        std::vector<uint8_t> state;
        if (!content_.read_file(campaign_.base_dir / stage.save_state_file, state, error)) {
            *error = where + ": " + *error;
            return false;
        }
        if (state.size() != p->core->state_size() || !p->core->unserialize(state)) {
            *error = where + ": save state incompativel com esta versao do core (rode o ReplayBaker)";
            return false;
        }
    }
    if (!p->core->serialize(p->initial_state)) {
        *error = where + ": o core nao conseguiu serializar o estado inicial";
        return false;
    }
    std::string rule_error;
    if (!p->watcher.compile(stage.rules, *p->core, &rule_error)) {
        *error = where + ": " + rule_error;
        return false;
    }
    if (stage.rules.time_limit_seconds)
        p->time_limit_frames =
            static_cast<uint32_t>(std::lround(*stage.rules.time_limit_seconds * p->core->av_info().fps));
    out = std::move(p);
    return true;
}

bool QuestDirector::start(const Campaign& campaign) {
    campaign_ = campaign;
    order_.resize(campaign_.stages.size());
    std::iota(order_.begin(), order_.end(), size_t{0});
    if (campaign_.mode == CampaignMode::SHUFFLE) {
        std::mt19937 rng(config_.shuffle_seed);
        std::shuffle(order_.begin(), order_.end(), rng);
    }
    position_ = 0;
    current_.reset();
    next_.reset();
    error_.clear();
    if (order_.empty()) {
        raise_error("campanha sem etapas");
        return false;
    }
    set_phase(Phase::Preload);
    std::string err;
    if (!prepare(order_[0], current_, &err)) {
        raise_error(err);
        return false;
    }
    begin_briefing();
    return phase_ != Phase::Error;
}

void QuestDirector::begin_briefing() {
    deaths_ = 0;
    frames_ = 0;
    skip_requested_ = false;
    set_phase(Phase::Briefing);
    presenter_.on_briefing(*current_stage(), position_, order_.size());
    // Pre-carrega a proxima etapa enquanto a narracao toca.
    next_.reset();
    next_error_.clear();
    if (position_ + 1 < order_.size()) {
        if (!prepare(order_[position_ + 1], next_, &next_error_)) next_.reset();
    }
}

void QuestDirector::begin_play() {
    current_->core->unserialize(current_->initial_state);
    current_->watcher.arm(*current_->core);
    frames_ = 0;
    set_phase(Phase::ActivePlay);
}

void QuestDirector::handle_fail(FailReason reason) {
    ++deaths_;
    const Stage& stage = *current_stage();
    presenter_.on_fail(stage, reason, deaths_);
    if (deaths_ == config_.hint_after_deaths && !stage.narration.hint_on_3_deaths.empty())
        presenter_.on_hint(stage, stage.narration.hint_on_3_deaths);

    set_phase(Phase::InstantRetry);
    const auto t0 = Clock::now();
    current_->core->unserialize(current_->initial_state);
    current_->watcher.arm(*current_->core);
    last_retry_us_ = micros_since(t0);
    presenter_.on_retry(stage, last_retry_us_);
    frames_ = 0;
    set_phase(Phase::ActivePlay);
}

void QuestDirector::advance() {
    if (position_ + 1 >= order_.size()) {
        set_phase(Phase::Complete);
        presenter_.on_complete(campaign_);
        return;
    }
    if (!next_) {
        raise_error(next_error_);
        return;
    }
    const Stage& from = *current_stage();
    const auto t0 = Clock::now();
    current_ = std::move(next_);
    ++position_;
    const double swap_us = micros_since(t0);
    presenter_.on_transition(from, *current_stage(), swap_us);
    begin_briefing();
}

void QuestDirector::tick(const InputFrame& input) {
    const uint32_t buttons = input.port[0].buttons;
    const uint32_t pressed = buttons & ~prev_buttons_;
    prev_buttons_ = buttons;
    // Botoes usados para pular o briefing nao vazam para o jogo ate serem soltos.
    suppressed_ &= buttons;

    switch (phase_) {
    case Phase::Briefing:
        if (skip_requested_ || (pressed & BTN_A)) {
            suppressed_ = buttons;
            begin_play();
        }
        break;
    case Phase::ActivePlay: {
        InputFrame game_input = input;
        game_input.port[0].buttons &= ~suppressed_;
        current_->core->run_frame(game_input, true);
        ++frames_;
        const MemoryWatcher::Verdict v = current_->watcher.step(*current_->core);
        if (v == MemoryWatcher::Verdict::Fail) {
            handle_fail(FailReason::Condition);
        } else if (v == MemoryWatcher::Verdict::Win) {
            presenter_.on_victory(*current_stage(), frames_, deaths_);
            hold_ = 0;
            set_phase(Phase::VictoryTransition);
            if (config_.victory_hold_frames == 0) advance();
        } else if (current_->time_limit_frames && frames_ >= current_->time_limit_frames) {
            handle_fail(FailReason::TimeLimit);
        }
        break;
    }
    case Phase::VictoryTransition:
        if (++hold_ >= config_.victory_hold_frames) advance();
        break;
    default:
        break;
    }
}

} // namespace retrox
