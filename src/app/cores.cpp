#include "app/cores.hpp"

#include "cores/dummy/dummy_core.hpp"
#ifdef RETROX_WITH_PLAYTENDO
#include "cores/playtendo/playtendo_core.hpp"
#endif

namespace retrox::app {

void register_all_cores(CoreRegistry& registry) {
    registry.add(SystemType::DUMMY, [] { return std::make_unique<dummy::DummyCore>(); });
#ifdef RETROX_WITH_PLAYTENDO
    bridge::register_playtendo_cores(registry);
#endif
}

std::filesystem::path stage_state_path(const Campaign& campaign, const Stage& stage) {
    if (stage.save_state_file.empty()) return {};
    return campaign.base_dir / stage.save_state_file;
}

std::filesystem::path stage_replay_path(const Campaign& campaign, const Stage& stage) {
    if (!stage.replay_backup_file.empty()) return campaign.base_dir / stage.replay_backup_file;
    if (stage.save_state_file.empty()) return {};
    return (campaign.base_dir / stage.save_state_file).replace_extension(".replay");
}

} // namespace retrox::app
