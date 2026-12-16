#include "cores/dummy/dummy_core.hpp"

#include <algorithm>
#include <cstring>

namespace retrox::dummy {

DummyCore::DummyCore()
    : regions_{{{"WRAM", 0x0000, kWramSize, Endian::Little},
                {"SRAM", addr::kSramBase, kSramSize, Endian::Little}}},
      framebuffer_(kWidth * kHeight, 0),
      audio_(kSamplesPerFrame * 2, 0) {}

bool DummyCore::load_content(std::span<const uint8_t> data) {
    if (data.size() != 8 || std::memcmp(data.data(), "DMY1", 4) != 0) return false;
    if (data[7] == 0) return false;  // drain_period zero nao faz sentido
    std::copy(data.begin() + 4, data.end(), content_.begin());
    loaded_ = true;
    reset(true);
    return true;
}

void DummyCore::reset(bool hard_reset) {
    wram_.fill(0);
    if (hard_reset) sram_.fill(0);
    if (!loaded_) return;
    wram_[addr::kBossHp] = content_[0];
    wram_[addr::kPlayerHp] = content_[1];
    wram_[addr::kRoom] = content_[2];
    wram_[addr::kWeaponEnergy] = 3;
}

uint8_t* DummyCore::ptr(uint32_t address) {
    if (address < kWramSize) return &wram_[address];
    if (address >= addr::kSramBase && address < addr::kSramBase + kSramSize)
        return &sram_[address - addr::kSramBase];
    return nullptr;
}

uint8_t DummyCore::read_mem8(uint32_t address) const {
    const uint8_t* p = const_cast<DummyCore*>(this)->ptr(address);
    return p ? *p : 0;
}

void DummyCore::write_mem8(uint32_t address, uint8_t value) {
    if (uint8_t* p = ptr(address)) *p = value;
}

void DummyCore::run_frame(const InputFrame& input, bool render_video) {
    std::fill(audio_.begin(), audio_.end(), int16_t{0});
    if (!loaded_) return;

    const uint32_t buttons = input.port[0].buttons;
    const uint8_t now = static_cast<uint8_t>((buttons & BTN_A ? 1 : 0) | (buttons & BTN_X ? 2 : 0));
    const uint8_t pressed = static_cast<uint8_t>(now & ~wram_[addr::kPrevButtons]);
    wram_[addr::kPrevButtons] = now;

    uint8_t& boss = wram_[addr::kBossHp];
    uint8_t& player = wram_[addr::kPlayerHp];
    bool hit = false;
    if (boss > 0 && player > 0) {
        if (pressed & 1) {
            --boss;
            hit = true;
            uint16_t score = static_cast<uint16_t>(wram_[addr::kScore] | (wram_[addr::kScore + 1] << 8));
            score = static_cast<uint16_t>(score + 100);
            wram_[addr::kScore] = static_cast<uint8_t>(score);
            wram_[addr::kScore + 1] = static_cast<uint8_t>(score >> 8);
        }
        if ((pressed & 2) && wram_[addr::kWeaponEnergy] > 0) {
            --wram_[addr::kWeaponEnergy];
            boss = static_cast<uint8_t>(boss > 3 ? boss - 3 : 0);
            hit = true;
        }
        if (boss > 0 && ++wram_[addr::kDrainTimer] >= content_[3]) {
            wram_[addr::kDrainTimer] = 0;
            if (!(buttons & BTN_B)) --player;
        }
    }

    uint16_t frames = static_cast<uint16_t>(wram_[addr::kFrameCounter] | (wram_[addr::kFrameCounter + 1] << 8));
    ++frames;
    wram_[addr::kFrameCounter] = static_cast<uint8_t>(frames);
    wram_[addr::kFrameCounter + 1] = static_cast<uint8_t>(frames >> 8);

    if (hit) {  // bipe quadrado de 750 Hz, deterministico
        for (size_t i = 0; i < kSamplesPerFrame; ++i) {
            const int16_t s = ((i / 32) & 1) ? 3000 : -3000;
            audio_[2 * i] = audio_[2 * i + 1] = s;
        }
    }
    if (render_video) render();
}

void DummyCore::render() {
    std::fill(framebuffer_.begin(), framebuffer_.end(), 0x00101020u);
    const auto bar = [&](uint32_t row0, uint32_t value, uint32_t color) {
        const uint32_t len = std::min<uint32_t>(value * 4, kWidth);
        for (uint32_t y = row0; y < row0 + 6; ++y)
            for (uint32_t x = 0; x < len; ++x) framebuffer_[y * kWidth + x] = color;
    };
    bar(1, wram_[addr::kBossHp], 0x00d03030u);
    bar(9, wram_[addr::kPlayerHp], 0x0030c050u);
}

const uint32_t* DummyCore::get_framebuffer(uint32_t& width, uint32_t& height) const {
    width = kWidth;
    height = kHeight;
    return framebuffer_.data();
}

bool DummyCore::serialize(std::span<uint8_t> buffer) const {
    if (buffer.size() != state_size()) return false;
    std::memcpy(buffer.data(), wram_.data(), kWramSize);
    std::memcpy(buffer.data() + kWramSize, sram_.data(), kSramSize);
    return true;
}

bool DummyCore::unserialize(std::span<const uint8_t> buffer) {
    if (buffer.size() != state_size()) return false;
    std::memcpy(wram_.data(), buffer.data(), kWramSize);
    std::memcpy(sram_.data(), buffer.data() + kWramSize, kSramSize);
    return true;
}

} // namespace retrox::dummy
