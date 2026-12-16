#pragma once
// Ponte para os cores do playtendo (Vega/NES; Atlas e Pandora quando existirem).
//
// Embrulha um playtendo::ICore como IRetroCore. A memoria vem da extensao
// opcional playtendo::IMemoryMap, descoberta com dynamic_cast: um core sem
// ela roda normalmente, mas nao expoe regioes (e o MemoryWatcher recusa
// regras de memoria com uma mensagem clara).
//
// Sem alocacao por quadro: a conversao de entrada e campo a campo e as
// regioes sao montadas em load_content.
#include <memory>
#include <vector>

#include "core_abi/core_registry.hpp"
#include "core_abi/iretro_core.hpp"

namespace playtendo {
class ICore;
class IMemoryMap;
} // namespace playtendo

namespace retrox::bridge {

class PlaytendoCore final : public IRetroCore {
public:
    PlaytendoCore(SystemType system, std::unique_ptr<playtendo::ICore> core);
    ~PlaytendoCore() override;

    SystemType get_system_type() const override { return system_; }
    bool load_content(std::span<const uint8_t> rom_or_image_data) override;
    void reset(bool hard_reset) override;
    void run_frame(const InputFrame& input, bool render_video) override;
    AvInfo av_info() const override;

    size_t state_size() const override;
    bool serialize(std::span<uint8_t> buffer) const override;
    bool unserialize(std::span<const uint8_t> buffer) override;

    std::span<const MemoryRegion> get_memory_regions() const override { return regions_; }
    uint8_t read_mem8(uint32_t address) const override;
    void write_mem8(uint32_t address, uint8_t value) override;

    const uint32_t* get_framebuffer(uint32_t& width, uint32_t& height) const override;
    std::span<const int16_t> get_audio_samples() const override;

    bool has_memory_map() const { return map_ != nullptr; }

private:
    SystemType system_;
    std::unique_ptr<playtendo::ICore> core_;
    playtendo::IMemoryMap* map_ = nullptr;  // aponta para dentro de core_
    std::vector<MemoryRegion> regions_;
};

// Fabricas por console. nullptr quando o playtendo ainda nao tem o core.
std::unique_ptr<IRetroCore> create_playtendo_core(SystemType system);
bool playtendo_supports(SystemType system);

// SHA-1 (hex minusculo) da ROM normalizada pelo hash_scanner do playtendo,
// a chave do rom_sha1. NES: sem header iNES e sem trainer (dump sem header
// e aceito como ROM pura). Vazio para conteudo vazio ou sistema sem core.
std::string playtendo_rom_sha1(SystemType system, std::span<const uint8_t> rom);

// Registra no CoreRegistry todos os consoles que o playtendo ja tem.
void register_playtendo_cores(CoreRegistry& registry);

} // namespace retrox::bridge
