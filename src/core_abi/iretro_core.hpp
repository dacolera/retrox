#pragma once
// Contrato universal entre o Quest Engine e os nucleos de emulacao.
//
// Regras para toda implementacao (as mesmas do playtendo::ICore):
//  - Deterministico: mesmo estado + mesma entrada = mesmo resultado, bit a bit.
//  - Sem alocacao de memoria em run_frame, serialize, unserialize, read_mem* e
//    write_mem8 (Run-Ahead e MemoryWatcher rodam a cada quadro).
//  - Nada de plataforma dentro do core: sem arquivos, threads, relogio ou SO.
//
// Os enderecos de get_memory_regions sao logicos: cada sistema tem um mapa
// canonico (docs/memory_maps.md) que o pipeline do RetroAchievements tambem usa.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace retrox {

enum class SystemType : uint32_t {
    DUMMY,  // core de teste do proprio retrox
    NES, SNES, N64,
    SEGA_SMS, SEGA_MD, SEGA_SATURN, SEGA_DC,
    ARCADE_MODEL1, ARCADE_MODEL2, ARCADE_MODEL3,
    ARCADE_NAOMI1, ARCADE_NAOMI2, ARCADE_ATOMISWAVE,
};

// Nome usado no campaign.json ("NES", "SNES", ...). Vazio se desconhecido.
std::string_view system_name(SystemType type);
// Inverso de system_name. Retorna false se o nome nao existe.
bool system_from_name(std::string_view name, SystemType& out);

enum class Endian : uint8_t { Little, Big };

struct MemoryRegion {
    const char* name;       // Ex.: "WRAM", "RDRAM", "WORK_RAM_LOW", "SH4_RAM"
    uint32_t base_address;  // Endereco logico base
    size_t size;            // Tamanho em bytes
    Endian endian;          // Ordem nativa dos bytes ("UINT16"/"UINT32" sem sufixo seguem esta)
};

// Botoes padronizados (mesmos bits do playtendo::Button). Cada core mapeia
// para o controle do seu console.
enum Button : uint32_t {
    BTN_A      = 1u << 0,
    BTN_B      = 1u << 1,
    BTN_X      = 1u << 2,
    BTN_Y      = 1u << 3,
    BTN_L      = 1u << 4,
    BTN_R      = 1u << 5,
    BTN_Z      = 1u << 6,
    BTN_START  = 1u << 7,
    BTN_SELECT = 1u << 8,
    BTN_UP     = 1u << 9,
    BTN_DOWN   = 1u << 10,
    BTN_LEFT   = 1u << 11,
    BTN_RIGHT  = 1u << 12,
    BTN_TRIGGER = 1u << 13,
    BTN_C_UP    = 1u << 14,
    BTN_C_DOWN  = 1u << 15,
    BTN_C_LEFT  = 1u << 16,
    BTN_C_RIGHT = 1u << 17,
};

struct PadState {
    uint32_t buttons = 0;  // Bitmask de Button
    int16_t analog_x = 0;
    int16_t analog_y = 0;
    int16_t analog_rx = 0;
    int16_t analog_ry = 0;
};

constexpr size_t kMaxPorts = 4;
struct InputFrame {
    std::array<PadState, kMaxPorts> port{};
};

struct AvInfo {
    double fps = 60.0;             // Quadros por segundo do sistema emulado
    uint32_t sample_rate = 48000;  // Taxa de get_audio_samples
};

class IRetroCore {
public:
    virtual ~IRetroCore() = default;

    // Identificacao e ciclo de vida
    virtual SystemType get_system_type() const = 0;
    virtual bool load_content(std::span<const uint8_t> rom_or_image_data) = 0;
    virtual void reset(bool hard_reset) = 0;
    virtual void run_frame(const InputFrame& input, bool render_video) = 0;
    virtual AvInfo av_info() const = 0;

    // Serializacao deterministica (save states). O buffer tem state_size() bytes.
    virtual size_t state_size() const = 0;
    virtual bool serialize(std::span<uint8_t> buffer) const = 0;
    virtual bool unserialize(std::span<const uint8_t> buffer) = 0;

    // Inspecao e manipulacao de memoria para o MemoryWatcher.
    // Enderecos fora das regioes leem 0 e escritas sao ignoradas. Isso e
    // obrigatorio: ponteiros (ADD_ADDRESS) podem apontar para qualquer lugar,
    // inclusive lixo durante transicoes de tela.
    virtual std::span<const MemoryRegion> get_memory_regions() const = 0;
    virtual uint8_t read_mem8(uint32_t address) const = 0;
    virtual void write_mem8(uint32_t address, uint8_t value) = 0;  // Modifiers e restricoes
    // Leituras largas na ordem nativa da regiao. A implementacao padrao monta
    // byte a byte; um core pode sobrescrever por desempenho.
    virtual uint16_t read_mem16(uint32_t address) const;
    virtual uint32_t read_mem32(uint32_t address) const;

    // Video em XRGB8888 (0x00RRGGBB por pixel, linhas contiguas) e audio
    // estereo intercalado (L, R) gerado no ultimo run_frame.
    virtual const uint32_t* get_framebuffer(uint32_t& width, uint32_t& height) const = 0;
    virtual std::span<const int16_t> get_audio_samples() const = 0;

    // Utilitario: regiao que contem [address, address + length). nullptr se
    // o intervalo nao cabe inteiro numa unica regiao.
    const MemoryRegion* find_region(uint32_t address, size_t length = 1) const;
};

} // namespace retrox
