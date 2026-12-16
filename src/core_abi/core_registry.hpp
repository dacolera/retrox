#pragma once
// Fabrica de cores por SystemType. Cada plataforma registra os cores que tem
// (no piloto: DUMMY; depois Vega/Atlas/Pandora via adapter do playtendo).
#include <functional>
#include <map>
#include <memory>

#include "core_abi/iretro_core.hpp"

namespace retrox {

class CoreRegistry {
public:
    using Factory = std::function<std::unique_ptr<IRetroCore>()>;

    void add(SystemType type, Factory factory) { factories_[type] = std::move(factory); }
    bool supports(SystemType type) const { return factories_.count(type) != 0; }

    // nullptr quando o sistema nao tem core registrado.
    std::unique_ptr<IRetroCore> create(SystemType type) const {
        auto it = factories_.find(type);
        return it == factories_.end() ? nullptr : it->second();
    }

private:
    std::map<SystemType, Factory> factories_;
};

} // namespace retrox
