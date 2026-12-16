#pragma once
// Dummy core: um "jogo" minimo e deterministico para testar o QuestDirector e o
// MemoryWatcher sem depender dos cores reais (que estao em desenvolvimento).
//
// Conteudo (arquivo .dummy, 8 bytes): "DMY1", boss_hp, player_hp, room, drain_period.
//
// Mapa de memoria:
//   WRAM 0x0000-0x07FF (little-endian)
//     0x0000  room id (vem do conteudo)
//     0x0010  HP do chefe (UINT8)
//     0x0011  HP do jogador (UINT8)
//     0x0012  contador de quadros (UINT16_LE)
//     0x0014  energia da arma especial (UINT8, comeca em 3)
//     0x0015  timer do dreno de HP do jogador (UINT8)
//     0x0016  botoes do quadro anterior (UINT8, para detectar borda)
//     0x0020  pontuacao (UINT16_LE)
//   SRAM 0x6000-0x60FF (little-endian), so para testar regioes multiplas
//
// Regras por quadro, enquanto chefe e jogador estao vivos:
//   - A (borda): chefe perde 1 HP e a pontuacao sobe 100.
//   - X (borda): gasta 1 de energia e o chefe perde ate 3 HP.
//   - A cada drain_period quadros o jogador perde 1 HP, a menos que segure B.
#include <array>
#include <vector>

#include "core_abi/iretro_core.hpp"

namespace retrox::dummy {

namespace addr {
constexpr uint32_t kRoom = 0x0000;
constexpr uint32_t kBossHp = 0x0010;
constexpr uint32_t kPlayerHp = 0x0011;
constexpr uint32_t kFrameCounter = 0x0012;
constexpr uint32_t kWeaponEnergy = 0x0014;
constexpr uint32_t kDrainTimer = 0x0015;
constexpr uint32_t kPrevButtons = 0x0016;
constexpr uint32_t kScore = 0x0020;
constexpr uint32_t kSramBase = 0x6000;
} // namespace addr

class DummyCore final : public IRetroCore {
public:
    static constexpr uint32_t kWidth = 64, kHeight = 16;
    static constexpr size_t kWramSize = 0x800, kSramSize = 0x100;
    static constexpr size_t kSamplesPerFrame = 800;  // 48000 / 60

    DummyCore();

    SystemType get_system_type() const override { return SystemType::DUMMY; }
    bool load_content(std::span<const uint8_t> data) override;
    void reset(bool hard_reset) override;
    void run_frame(const InputFrame& input, bool render_video) override;
    AvInfo av_info() const override { return {}; }

    size_t state_size() const override { return kWramSize + kSramSize; }
    bool serialize(std::span<uint8_t> buffer) const override;
    bool unserialize(std::span<const uint8_t> buffer) override;

    std::span<const MemoryRegion> get_memory_regions() const override { return regions_; }
    uint8_t read_mem8(uint32_t address) const override;
    void write_mem8(uint32_t address, uint8_t value) override;

    const uint32_t* get_framebuffer(uint32_t& width, uint32_t& height) const override;
    std::span<const int16_t> get_audio_samples() const override { return audio_; }

private:
    uint8_t* ptr(uint32_t address);
    void render();

    std::array<MemoryRegion, 2> regions_;
    std::array<uint8_t, kWramSize> wram_{};
    std::array<uint8_t, kSramSize> sram_{};
    std::array<uint8_t, 4> content_{};  // boss_hp, player_hp, room, drain_period
    bool loaded_ = false;
    std::vector<uint32_t> framebuffer_;
    std::vector<int16_t> audio_;
};

} // namespace retrox::dummy
