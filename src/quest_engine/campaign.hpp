#pragma once
// Campanha: o campaign.json carregado e validado (schema/campaign.schema.json).
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core_abi/iretro_core.hpp"
#include "quest_engine/rules.hpp"

namespace retrox {

struct Narration {
    std::string intro_audio;
    std::string intro_title;
    std::string intro_text;
    std::string victory_audio;
    std::string victory_text;
    std::string hint_on_3_deaths;
};

// Escrita de RAM sugerida para levar o jogo ate a cena no Studio Mode.
struct TeleportHint {
    uint32_t address = 0;
    uint32_t value = 0;
    std::string desc;
};

struct Stage {
    std::string stage_id;
    SystemType system = SystemType::DUMMY;
    std::string rom_file;         // opcional, relativo ao campaign.json
    std::string rom_sha1;         // opcional, em minusculas
    std::string save_state_file;  // opcional; sem ele, o estado inicial e o boot do conteudo
    std::string replay_backup_file;
    Narration narration;
    Rules rules;
    std::vector<TeleportHint> studio_teleport_hints;
};

enum class CampaignMode { SEQUENTIAL, SHUFFLE };

struct Campaign {
    std::string campaign_id;
    std::string title;
    std::string author;
    CampaignMode mode = CampaignMode::SEQUENTIAL;
    std::vector<Stage> stages;
    std::filesystem::path base_dir;  // pasta do campaign.json, para caminhos relativos
};

// Le e valida o texto de um campaign.json. Erros vem com o caminho do campo
// (ex.: "stages[1].rules.win_conditions[0].op: operador desconhecido 'EQUAL'").
bool parse_campaign(const std::string& json_text, Campaign& out, std::string* error);
bool load_campaign_file(const std::filesystem::path& path, Campaign& out, std::string* error);

} // namespace retrox
