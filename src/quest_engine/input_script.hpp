#pragma once
// Scripts de entrada e replays (mesmo formato).
//
// Uma linha por passo:
//   <quadros> <botoes>     botoes separados por "+" (A, B, X, Y, L, R, Z,
//                          START, SELECT, UP, DOWN, LEFT, RIGHT) ou "-"
//   poke <endereco> <valor> escreve um byte na RAM antes do proximo quadro
//                          (teleporte do Studio Mode; entra no replay para o
//                          estado continuar reproduzivel)
//   repeat N ... end       repete o bloco
//   # comentario
//
// Um replay e um script gravado desde o power-on (load_content + reset(true)):
// tocar o replay de novo leva ao mesmo save state, bit a bit.
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

#include "core_abi/iretro_core.hpp"

namespace retrox {

struct ScriptStep {
    uint32_t frames = 0;   // 0 = poke
    uint32_t buttons = 0;  // porta 0
    uint32_t address = 0;  // so poke
    uint8_t value = 0;     // so poke
    bool is_poke() const { return frames == 0; }
};

bool parse_input_script(std::istream& in, std::vector<ScriptStep>& out, std::string& error);
bool load_input_script(const std::string& path, std::vector<ScriptStep>& out, std::string& error);
bool parse_buttons(const std::string& text, uint32_t& out);
std::string format_buttons(uint32_t buttons);

// Toca um script quadro a quadro. next() aplica os pokes pendentes no core e
// devolve a entrada do quadro; done() quando acabou.
class ScriptPlayer {
public:
    explicit ScriptPlayer(const std::vector<ScriptStep>& steps) : steps_(steps) {}
    InputFrame next(IRetroCore& core);
    bool done() const;
    uint64_t frames_played() const { return played_; }

private:
    const std::vector<ScriptStep>& steps_;
    size_t index_ = 0;
    uint32_t used_ = 0;
    uint64_t played_ = 0;
};

// Grava entradas e pokes com compressao por repeticao (run-length).
class ReplayRecorder {
public:
    void frame(uint32_t buttons);
    void poke(uint32_t address, uint8_t value);
    void clear() { steps_.clear(); frames_ = 0; }
    void assign(const std::vector<ScriptStep>& steps);
    uint64_t frames() const { return frames_; }
    const std::vector<ScriptStep>& steps() const { return steps_; }
    // header: linhas de comentario no topo (sistema, rom_sha1...).
    void write(std::ostream& out, const std::vector<std::string>& header = {}) const;
    bool save(const std::string& path, const std::vector<std::string>& header, std::string& error) const;

private:
    std::vector<ScriptStep> steps_;
    uint64_t frames_ = 0;
};

} // namespace retrox
