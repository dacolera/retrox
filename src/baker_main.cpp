// quest_baker: reconstroi os save states das etapas a partir dos replays.
//
// O save state de uma etapa depende do formato de estado do core; o replay
// (entradas desde o power-on, mais os pokes de teleporte) nao. Quando um core
// muda, o baker refaz os estados. Com --verify, so confere que o estado em
// disco e exatamente o que o replay produz (prova de reprodutibilidade).
//
// Uso: quest_baker <campaign.json> [--stage ID] [--verify] [--rom-dir DIR]...
//      quest_baker --hash <rom|zip> --system NES   (imprime o rom_sha1)
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "app/cores.hpp"
#include "quest_engine/input_script.hpp"
#include "quest_engine/quest_director.hpp"
#include "quest_engine/rom_library.hpp"

using namespace retrox;

namespace {

int usage() {
    std::fprintf(stderr,
                 "uso: quest_baker <campaign.json> [--stage ID] [--verify] [--rom-dir DIR]...\n"
                 "     quest_baker --hash <rom|zip> --system <NES|SNES|N64|DUMMY>\n");
    return 64;
}

int hash_rom(const CoreRegistry& registry, const std::string& path, const std::string& system_text) {
    SystemType system;
    if (!system_from_name(system_text, system)) return usage();
    const auto roms = RomLibrary::roms_in(path, system);
    if (roms.empty()) {
        std::fprintf(stderr, "erro: nenhuma ROM de %s em %s\n", system_text.c_str(), path.c_str());
        return 1;
    }
    for (const auto& location : roms) {
        std::vector<uint8_t> data;
        std::string error;
        if (!RomLibrary::read_content(location, data, &error)) {
            std::fprintf(stderr, "erro: %s\n", error.c_str());
            return 1;
        }
        const std::string sha1 = registry.content_sha1(system, data);
        if (sha1.empty()) {
            std::fprintf(stderr, "erro: sem calculo de hash para %s nesta build\n", system_text.c_str());
            return 1;
        }
        std::printf("%s  %s\n", sha1.c_str(), location.c_str());
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    CoreRegistry registry;
    app::register_all_cores(registry);

    std::string campaign_path, only_stage, hash_path, hash_system;
    bool verify = false;
    RomLibrary library;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&](std::string& out) {
            if (i + 1 >= argc) return false;
            out = argv[++i];
            return true;
        };
        std::string v;
        if (arg == "--verify") verify = true;
        else if (arg == "--stage" && value(only_stage)) {}
        else if (arg == "--rom-dir" && value(v)) library.add_dir(v);
        else if (arg == "--hash" && value(hash_path)) {}
        else if (arg == "--system" && value(hash_system)) {}
        else if (!arg.empty() && arg[0] != '-' && campaign_path.empty()) campaign_path = arg;
        else return usage();
    }
    if (!hash_path.empty()) return hash_rom(registry, hash_path, hash_system);
    if (campaign_path.empty()) return usage();

    library.set_cache_file(default_rom_cache_file());
    Campaign campaign;
    std::string error;
    if (!load_campaign_file(campaign_path, campaign, &error)) {
        std::fprintf(stderr, "erro: %s\n", error.c_str());
        return 1;
    }
    FileContentProvider content(&library);
    int done = 0, failed = 0;
    for (const Stage& stage : campaign.stages) {
        if (!only_stage.empty() && stage.stage_id != only_stage) continue;
        const auto state_path = app::stage_state_path(campaign, stage);
        const auto replay_path = app::stage_replay_path(campaign, stage);
        if (state_path.empty()) {
            std::printf("%-28s sem save_state_file: pulada\n", stage.stage_id.c_str());
            continue;
        }
        std::vector<ScriptStep> replay;
        if (!load_input_script(replay_path.string(), replay, error)) {
            std::printf("%-28s sem replay (%s): pulada\n", stage.stage_id.c_str(), error.c_str());
            continue;
        }
        auto core = registry.create(stage.system);
        std::vector<uint8_t> rom;
        std::string where;
        if (!core) {
            std::printf("%-28s ERRO: nenhum core para %s\n", stage.stage_id.c_str(), std::string(system_name(stage.system)).c_str());
            ++failed;
            continue;
        }
        if (!load_stage_content(campaign, stage, registry, content, rom, &where, &error) || !core->load_content(rom)) {
            std::printf("%-28s ERRO: %s\n", stage.stage_id.c_str(), error.empty() ? "core recusou a ROM" : error.c_str());
            ++failed;
            continue;
        }
        core->reset(true);
        ScriptPlayer player(replay);
        while (!player.done()) core->run_frame(player.next(*core), true);
        std::vector<uint8_t> state(core->state_size());
        core->serialize(state);

        if (verify) {
            std::vector<uint8_t> disk;
            std::ifstream in(state_path, std::ios::binary);
            disk.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            const bool same = disk == state;
            std::printf("%-28s %s (%llu quadros)\n", stage.stage_id.c_str(),
                        same ? "ok: estado reproduzido bit a bit" : "DIVERGE do estado em disco",
                        static_cast<unsigned long long>(player.frames_played()));
            same ? ++done : ++failed;
        } else {
            std::error_code ec;
            std::filesystem::create_directories(state_path.parent_path(), ec);
            std::ofstream out(state_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(state.data()), static_cast<std::streamsize>(state.size()));
            std::printf("%-28s gravado %s (%llu quadros)\n", stage.stage_id.c_str(), state_path.string().c_str(),
                        static_cast<unsigned long long>(player.frames_played()));
            out ? ++done : ++failed;
        }
    }
    return failed ? 1 : 0;
}
