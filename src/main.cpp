// quest_run: roda uma campanha sem video, com entradas de um script, e imprime
// as transicoes do QuestDirector. Serve para testar campanhas e regras no PC.
//
// Uso: quest_run <campaign.json> [--script arquivo] [--max-frames N]
//                [--briefing-frames N] [--victory-frames N] [--seed N]
//
// Script: uma linha por passo, "<quadros> <botoes>", botoes separados por "+"
// (A, B, X, Y, L, R, Z, START, SELECT, UP, DOWN, LEFT, RIGHT) ou "-" para nenhum.
// "repeat N" ... "end" repete o bloco. "#" comeca comentario. O script so anda
// durante ACTIVE_PLAY; o briefing e pulado depois de --briefing-frames quadros.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "cores/dummy/dummy_core.hpp"
#ifdef RETROX_WITH_PLAYTENDO
#include "cores/playtendo/playtendo_core.hpp"
#endif
#include "quest_engine/quest_director.hpp"

using namespace retrox;

namespace {

struct Step {
    uint32_t frames;
    uint32_t buttons;
};

bool parse_buttons(const std::string& text, uint32_t& out) {
    static const std::map<std::string, uint32_t> names = {
        {"A", BTN_A}, {"B", BTN_B}, {"X", BTN_X}, {"Y", BTN_Y}, {"L", BTN_L}, {"R", BTN_R},
        {"Z", BTN_Z}, {"START", BTN_START}, {"SELECT", BTN_SELECT}, {"UP", BTN_UP},
        {"DOWN", BTN_DOWN}, {"LEFT", BTN_LEFT}, {"RIGHT", BTN_RIGHT},
    };
    out = 0;
    if (text == "-") return true;
    std::stringstream ss(text);
    std::string item;
    while (std::getline(ss, item, '+')) {
        auto it = names.find(item);
        if (it == names.end()) return false;
        out |= it->second;
    }
    return true;
}

// Le linhas ate "end" (ou fim do arquivo) e devolve os passos expandidos.
bool parse_block(std::istream& in, int& line_no, std::vector<Step>& out, bool nested, std::string& error) {
    std::string line;
    while (std::getline(in, line)) {
        ++line_no;
        if (auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::stringstream ss(line);
        std::string first, second;
        if (!(ss >> first)) continue;
        if (first == "end") {
            if (!nested) {
                error = "linha " + std::to_string(line_no) + ": end sem repeat";
                return false;
            }
            return true;
        }
        if (first == "repeat") {
            long n = 0;
            if (!(ss >> n) || n <= 0) {
                error = "linha " + std::to_string(line_no) + ": repeat precisa de um numero positivo";
                return false;
            }
            std::vector<Step> body;
            if (!parse_block(in, line_no, body, true, error)) return false;
            for (long i = 0; i < n; ++i) out.insert(out.end(), body.begin(), body.end());
            continue;
        }
        char* end = nullptr;
        const long frames = std::strtol(first.c_str(), &end, 10);
        uint32_t buttons = 0;
        if (*end != '\0' || frames <= 0 || !(ss >> second) || !parse_buttons(second, buttons)) {
            error = "linha " + std::to_string(line_no) + ": esperado '<quadros> <botoes>'";
            return false;
        }
        out.push_back({static_cast<uint32_t>(frames), buttons});
    }
    if (nested) {
        error = "repeat sem end";
        return false;
    }
    return true;
}

class ConsolePresenter final : public IQuestPresenter {
public:
    explicit ConsolePresenter(const uint64_t& frame) : frame_(frame) {}

    void on_phase(Phase phase, const Stage* stage) override {
        std::printf("[%6llu] %-18s %s\n", static_cast<unsigned long long>(frame_), phase_name(phase),
                    stage ? stage->stage_id.c_str() : "");
    }
    void on_briefing(const Stage& stage, size_t position, size_t total) override {
        std::printf("         etapa %zu/%zu: %s\n", position + 1, total, stage.narration.intro_title.c_str());
        if (!stage.narration.intro_text.empty()) std::printf("         \"%s\"\n", stage.narration.intro_text.c_str());
    }
    void on_fail(const Stage&, FailReason reason, uint32_t deaths) override {
        std::printf("         falha (%s), mortes: %u\n", reason == FailReason::TimeLimit ? "tempo" : "condicao", deaths);
    }
    void on_hint(const Stage&, const std::string& hint) override { std::printf("         dica: %s\n", hint.c_str()); }
    void on_retry(const Stage&, double us) override {
        std::printf("         estado restaurado em %.1f us\n", us);
        if (us > worst_retry_us) worst_retry_us = us;
    }
    void on_victory(const Stage& stage, uint32_t frames, uint32_t deaths) override {
        std::printf("         vitoria em %u quadros, %u morte(s)", frames, deaths);
        if (!stage.narration.victory_text.empty()) std::printf(": %s", stage.narration.victory_text.c_str());
        std::printf("\n");
    }
    void on_transition(const Stage&, const Stage& to, double us) override {
        std::printf("         troca para %s em %.1f us (pre-carregada)\n", to.stage_id.c_str(), us);
    }
    void on_complete(const Campaign& c) override { std::printf("         campanha '%s' concluida\n", c.title.c_str()); }
    void on_error(const std::string& message) override { std::fprintf(stderr, "erro: %s\n", message.c_str()); }

    double worst_retry_us = 0;

private:
    const uint64_t& frame_;
};

int usage() {
    std::fprintf(stderr,
                 "uso: quest_run <campaign.json> [--script arquivo] [--max-frames N]\n"
                 "                [--briefing-frames N] [--victory-frames N] [--seed N]\n");
    return 64;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    std::string campaign_path = argv[1], script_path;
    uint64_t max_frames = 100000;
    uint32_t briefing_frames = 1;
    DirectorConfig config;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (i + 1 >= argc) return usage();
        const std::string val = argv[++i];
        if (arg == "--script") script_path = val;
        else if (arg == "--max-frames") max_frames = std::strtoull(val.c_str(), nullptr, 10);
        else if (arg == "--briefing-frames") briefing_frames = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (arg == "--victory-frames") config.victory_hold_frames = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (arg == "--seed") config.shuffle_seed = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else return usage();
    }

    std::vector<Step> steps;
    if (!script_path.empty()) {
        std::ifstream in(script_path);
        if (!in) {
            std::fprintf(stderr, "erro: nao consegui abrir %s\n", script_path.c_str());
            return 1;
        }
        int line_no = 0;
        std::string error;
        if (!parse_block(in, line_no, steps, false, error)) {
            std::fprintf(stderr, "erro: %s: %s\n", script_path.c_str(), error.c_str());
            return 1;
        }
    }

    Campaign campaign;
    std::string error;
    if (!load_campaign_file(campaign_path, campaign, &error)) {
        std::fprintf(stderr, "erro: %s\n", error.c_str());
        return 1;
    }

    CoreRegistry registry;
    registry.add(SystemType::DUMMY, [] { return std::make_unique<dummy::DummyCore>(); });
#ifdef RETROX_WITH_PLAYTENDO
    bridge::register_playtendo_cores(registry);
#endif
    FileContentProvider content;
    uint64_t frame = 0;
    ConsolePresenter presenter(frame);
    QuestDirector director(registry, content, presenter, config);
    if (!director.start(campaign)) return 1;

    size_t step = 0;
    uint32_t step_used = 0, briefing_wait = 0;
    for (; frame < max_frames; ++frame) {
        const Phase phase = director.phase();
        if (phase == Phase::Complete || phase == Phase::Error) break;
        InputFrame input;
        if (phase == Phase::Briefing) {
            if (++briefing_wait >= briefing_frames) {
                director.skip_briefing();
                briefing_wait = 0;
            }
        } else if (phase == Phase::ActivePlay && step < steps.size()) {
            input.port[0].buttons = steps[step].buttons;
            if (++step_used >= steps[step].frames) {
                ++step;
                step_used = 0;
            }
        }
        director.tick(input);
    }

    std::printf("quadros: %llu, pior retry: %.1f us\n", static_cast<unsigned long long>(frame), presenter.worst_retry_us);
    if (director.phase() == Phase::Complete) return 0;
    if (director.phase() == Phase::Error) return 1;
    std::fprintf(stderr, "campanha nao terminou em %llu quadros (fase %s)\n",
                 static_cast<unsigned long long>(max_frames), phase_name(director.phase()));
    return 2;
}
