#pragma once
// Fabrica de cores por SystemType. Cada plataforma registra os cores que tem:
// DUMMY sempre; Vega (NES) e, depois, Atlas e Pandora via ponte do playtendo.
//
// Junto da fabrica vai, opcionalmente, o calculo do SHA-1 do conteudo na
// normalizacao do sistema (sem header de dump, byte order do console). E ele
// que confere o rom_sha1 de uma etapa; sem ele, a conferencia e pulada.
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>

#include "core_abi/iretro_core.hpp"

namespace retrox {

class CoreRegistry {
public:
    using Factory = std::function<std::unique_ptr<IRetroCore>()>;
    using ContentHasher = std::function<std::string(std::span<const uint8_t>)>;  // SHA-1 hex minusculo

    void add(SystemType type, Factory factory, ContentHasher hasher = {}) {
        factories_[type] = std::move(factory);
        if (hasher) hashers_[type] = std::move(hasher);
    }
    bool supports(SystemType type) const { return factories_.count(type) != 0; }

    // Vazio quando o sistema nao tem calculo registrado.
    std::string content_sha1(SystemType type, std::span<const uint8_t> content) const {
        auto it = hashers_.find(type);
        return it == hashers_.end() ? std::string() : it->second(content);
    }

    // nullptr quando o sistema nao tem core registrado.
    std::unique_ptr<IRetroCore> create(SystemType type) const {
        auto it = factories_.find(type);
        return it == factories_.end() ? nullptr : it->second();
    }

private:
    std::map<SystemType, Factory> factories_;
    std::map<SystemType, ContentHasher> hashers_;
};

} // namespace retrox
