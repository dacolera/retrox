#include "core_abi/iretro_core.hpp"

namespace retrox {

namespace {
struct SystemNameEntry {
    SystemType type;
    std::string_view name;
};

constexpr SystemNameEntry kSystemNames[] = {
    {SystemType::DUMMY, "DUMMY"},
    {SystemType::NES, "NES"},
    {SystemType::SNES, "SNES"},
    {SystemType::N64, "N64"},
    {SystemType::SEGA_SMS, "SEGA_SMS"},
    {SystemType::SEGA_MD, "SEGA_MD"},
    {SystemType::SEGA_SATURN, "SEGA_SATURN"},
    {SystemType::SEGA_DC, "SEGA_DC"},
    {SystemType::ARCADE_MODEL1, "ARCADE_MODEL1"},
    {SystemType::ARCADE_MODEL2, "ARCADE_MODEL2"},
    {SystemType::ARCADE_MODEL3, "ARCADE_MODEL3"},
    {SystemType::ARCADE_NAOMI1, "ARCADE_NAOMI1"},
    {SystemType::ARCADE_NAOMI2, "ARCADE_NAOMI2"},
    {SystemType::ARCADE_ATOMISWAVE, "ARCADE_ATOMISWAVE"},
};
} // namespace

std::string_view system_name(SystemType type) {
    for (const auto& e : kSystemNames)
        if (e.type == type) return e.name;
    return {};
}

bool system_from_name(std::string_view name, SystemType& out) {
    for (const auto& e : kSystemNames) {
        if (e.name == name) {
            out = e.type;
            return true;
        }
    }
    return false;
}

const MemoryRegion* IRetroCore::find_region(uint32_t address, size_t length) const {
    if (length == 0) return nullptr;
    for (const auto& r : get_memory_regions()) {
        const uint64_t begin = r.base_address;
        const uint64_t end = begin + r.size;
        const uint64_t a = address;
        if (a >= begin && a + length <= end) return &r;
    }
    return nullptr;
}

uint16_t IRetroCore::read_mem16(uint32_t address) const {
    const MemoryRegion* r = find_region(address, 2);
    const uint16_t b0 = read_mem8(address), b1 = read_mem8(address + 1);
    if (r && r->endian == Endian::Big) return static_cast<uint16_t>((b0 << 8) | b1);
    return static_cast<uint16_t>(b0 | (b1 << 8));
}

uint32_t IRetroCore::read_mem32(uint32_t address) const {
    const MemoryRegion* r = find_region(address, 4);
    uint32_t v = 0;
    if (r && r->endian == Endian::Big) {
        for (uint32_t i = 0; i < 4; ++i) v = (v << 8) | read_mem8(address + i);
    } else {
        for (uint32_t i = 0; i < 4; ++i) v |= static_cast<uint32_t>(read_mem8(address + i)) << (8 * i);
    }
    return v;
}

} // namespace retrox
