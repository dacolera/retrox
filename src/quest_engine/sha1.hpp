#pragma once
// SHA-1 em memoria (identificacao de conteudo, sem uso criptografico).
#include <cstdint>
#include <span>
#include <string>

namespace retrox {

// Retorna o digest em 40 digitos hexadecimais minusculos.
std::string sha1_hex(std::span<const uint8_t> data);

} // namespace retrox
