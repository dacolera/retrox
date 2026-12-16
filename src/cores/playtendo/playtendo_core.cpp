#include "cores/playtendo/playtendo_core.hpp"

#include "core_interface/icore.hpp"
#include "core_interface/imemory_map.hpp"
#include "cores/vega/vega_core.hpp"
#include "database/hash_scanner.hpp"

namespace retrox::bridge {

// Os dois lados usam os mesmos bits de botao: a entrada passa sem traducao.
namespace {
constexpr bool same_bits(uint32_t ours, uint32_t theirs) { return ours == theirs; }
} // namespace
static_assert(same_bits(BTN_A, playtendo::BTN_A) && same_bits(BTN_B, playtendo::BTN_B) &&
              same_bits(BTN_X, playtendo::BTN_X) && same_bits(BTN_Y, playtendo::BTN_Y) &&
              same_bits(BTN_L, playtendo::BTN_L) && same_bits(BTN_R, playtendo::BTN_R) &&
              same_bits(BTN_Z, playtendo::BTN_Z) && same_bits(BTN_START, playtendo::BTN_START) &&
              same_bits(BTN_SELECT, playtendo::BTN_SELECT) && same_bits(BTN_UP, playtendo::BTN_UP) &&
              same_bits(BTN_DOWN, playtendo::BTN_DOWN) && same_bits(BTN_LEFT, playtendo::BTN_LEFT) &&
              same_bits(BTN_RIGHT, playtendo::BTN_RIGHT) && same_bits(BTN_TRIGGER, playtendo::BTN_TRIGGER) &&
              same_bits(BTN_C_UP, playtendo::BTN_C_UP) && same_bits(BTN_C_DOWN, playtendo::BTN_C_DOWN) &&
              same_bits(BTN_C_LEFT, playtendo::BTN_C_LEFT) && same_bits(BTN_C_RIGHT, playtendo::BTN_C_RIGHT));
static_assert(kMaxPorts == playtendo::kMaxPorts);

PlaytendoCore::PlaytendoCore(SystemType system, std::unique_ptr<playtendo::ICore> core)
    : system_(system), core_(std::move(core)), map_(dynamic_cast<playtendo::IMemoryMap*>(core_.get())) {}

PlaytendoCore::~PlaytendoCore() = default;

bool PlaytendoCore::load_content(std::span<const uint8_t> rom_or_image_data) {
    regions_.clear();
    if (!core_->load_rom(rom_or_image_data)) return false;
    if (map_) {
        for (const playtendo::MemoryRegion& r : map_->memory_regions())
            regions_.push_back({r.name, r.base, r.size,
                                r.endian == playtendo::MemEndian::Big ? Endian::Big : Endian::Little});
    }
    return true;
}

void PlaytendoCore::reset(bool hard_reset) { core_->reset(hard_reset); }

void PlaytendoCore::run_frame(const InputFrame& input, bool render_video) {
    playtendo::InputFrame in;
    for (size_t i = 0; i < kMaxPorts; ++i) {
        const PadState& p = input.port[i];
        playtendo::InputState& q = in.port[i];
        q.buttons = p.buttons;
        q.analog_x = p.analog_x;
        q.analog_y = p.analog_y;
        q.analog_rx = p.analog_rx;
        q.analog_ry = p.analog_ry;
    }
    core_->run_frame(in, render_video);
}

AvInfo PlaytendoCore::av_info() const {
    const playtendo::AvInfo a = core_->av_info();
    AvInfo out;
    out.fps = a.fps;
    out.sample_rate = a.sample_rate;
    return out;
}

size_t PlaytendoCore::state_size() const { return core_->state_size(); }
bool PlaytendoCore::serialize(std::span<uint8_t> buffer) const { return core_->serialize(buffer); }
bool PlaytendoCore::unserialize(std::span<const uint8_t> buffer) { return core_->unserialize(buffer); }

uint8_t PlaytendoCore::read_mem8(uint32_t address) const { return map_ ? map_->mem_read(address) : 0; }

void PlaytendoCore::write_mem8(uint32_t address, uint8_t value) {
    if (map_) map_->mem_write(address, value);
}

const uint32_t* PlaytendoCore::get_framebuffer(uint32_t& width, uint32_t& height) const {
    return core_->get_framebuffer(width, height);
}

std::span<const int16_t> PlaytendoCore::get_audio_samples() const { return core_->get_audio_samples(); }

bool playtendo_supports(SystemType system) { return system == SystemType::NES; }

std::unique_ptr<IRetroCore> create_playtendo_core(SystemType system) {
    switch (system) {
    case SystemType::NES:
        return std::make_unique<PlaytendoCore>(system, std::make_unique<playtendo::vega::VegaCore>());
    default:
        return nullptr;  // Atlas (SNES) e Pandora (N64) ainda nao existem no playtendo
    }
}

std::string playtendo_rom_sha1(SystemType system, std::span<const uint8_t> rom) {
    playtendo::db::System db = playtendo::db::System::Unknown;
    switch (system) {
    case SystemType::NES: db = playtendo::db::System::NES; break;
    case SystemType::SNES: db = playtendo::db::System::SNES; break;
    case SystemType::N64: db = playtendo::db::System::N64; break;
    default: return {};
    }
    std::vector<uint8_t> scratch;
    if (playtendo::db::normalize_rom(db, rom.data(), rom.size(), scratch).size == 0) return {};
    return playtendo::db::hash_rom(rom.data(), rom.size(), db).sha1_hex();
}

void register_playtendo_cores(CoreRegistry& registry) {
    for (SystemType s : {SystemType::NES, SystemType::SNES, SystemType::N64}) {
        if (!playtendo_supports(s)) continue;
        registry.add(
            s, [s] { return create_playtendo_core(s); },
            [s](std::span<const uint8_t> rom) { return playtendo_rom_sha1(s, rom); });
    }
}

} // namespace retrox::bridge
