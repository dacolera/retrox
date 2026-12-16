#pragma once
// Registro de todos os cores que esta build tem (DUMMY sempre; os do
// playtendo quando compilado com RETROX_PLAYTENDO_DIR). Usado pelos
// executaveis (quest_run, quest_baker, quest_studio).
#include <filesystem>

#include "core_abi/core_registry.hpp"
#include "quest_engine/campaign.hpp"

namespace retrox::app {

void register_all_cores(CoreRegistry& registry);

// Replay de uma etapa: replay_backup_file, ou o save_state_file com a
// extensao trocada por ".replay". Vazio se a etapa nao tem save_state_file.
std::filesystem::path stage_replay_path(const Campaign& campaign, const Stage& stage);
std::filesystem::path stage_state_path(const Campaign& campaign, const Stage& stage);

} // namespace retrox::app
