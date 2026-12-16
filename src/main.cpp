// quest_run: roda uma campanha sem video, com entradas de um script, e imprime
// as transicoes do QuestDirector. Serve para testar campanhas e regras no PC.
//
// Uso: quest_run <campaign.json> [--script arquivo] [--max-frames N]
//                [--briefing-frames N] [--victory-frames N] [--seed N]
//                [--rom-dir DIR]...
//
// Script: formato de quest_engine/input_script.hpp ("<quadros> <botoes>",
// "poke <endereco> <byte>", "repeat N" ... "end"). O script so anda durante
// ACTIVE_PLAY; o briefing e pulado depois de --briefing-frames quadros.
// --rom-dir procura as ROMs por rom_sha1 (pastas e zips), com cache em disco.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/cores.hpp"
#include "quest_engine/input_script.hpp"
#include "quest_engine/quest_director.hpp"
#include "quest_engine/rom_library.hpp"

using namespace retrox;

namespace {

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
                 "                [--briefing-frames N] [--victory-frames N] [--seed N] [--rom-dir DIR]...\n");
    return 64;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    std::string campaign_path = argv[1], script_path;
    uint64_t max_frames = 100000;
    uint32_t briefing_frames = 1;
    DirectorConfig config;
    RomLibrary library;
    library.set_cache_file(default_rom_cache_file());
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (i + 1 >= argc) return usage();
        const std::string val = argv[++i];
        if (arg == "--script") script_path = val;
        else if (arg == "--max-frames") max_frames = std::strtoull(val.c_str(), nullptr, 10);
        else if (arg == "--briefing-frames") briefing_frames = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (arg == "--victory-frames") config.victory_hold_frames = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (arg == "--seed") config.shuffle_seed = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        else if (arg == "--rom-dir") library.add_dir(val);
        else return usage();
    }

    std::vector<ScriptStep> steps;
    if (!script_path.empty()) {
        std::string error;
        if (!load_input_script(script_path, steps, error)) {
            std::fprintf(stderr, "erro: %s\n", error.c_str());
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
    app::register_all_cores(registry);
    FileContentProvider content(&library);
    uint64_t frame = 0;
    ConsolePresenter presenter(frame);
    QuestDirector director(registry, content, presenter, config);
    if (!director.start(campaign)) return 1;

    ScriptPlayer player(steps);
    uint32_t briefing_wait = 0;
    for (; frame < max_frames; ++frame) {
        const Phase phase = director.phase();
        if (phase == Phase::Complete || phase == Phase::Error) break;
        InputFrame input;
        if (phase == Phase::Briefing) {
            if (++briefing_wait >= briefing_frames) {
                director.skip_briefing();
                briefing_wait = 0;
            }
        } else if (phase == Phase::ActivePlay && !player.done()) {
            input = player.next(*director.core());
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
