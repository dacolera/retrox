#pragma once
// Biblioteca de ROMs: acha o conteudo de uma etapa pelo rom_sha1, em pastas
// do usuario (ROMs soltas ou dentro de .zip, como no LaunchBox).
//
// O hash e o da normalizacao do sistema (CoreRegistry::content_sha1), entao
// um dump com ou sem header acha a mesma etapa. A varredura guarda um cache
// em disco (caminho, tamanho, data -> sha1) e so recalcula o que mudou.
// ROMs nunca vao para o repositorio: a campanha guarda so o hash.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "core_abi/iretro_core.hpp"

namespace retrox {

class RomLibrary {
public:
    using Hasher = std::function<std::string(std::span<const uint8_t>)>;

    void add_dir(const std::filesystem::path& dir) { dirs_.push_back(dir); }
    // Vazio: sem cache em disco. Padrao do quest_run: $XDG_CACHE_HOME/retrox.
    void set_cache_file(const std::filesystem::path& file) { cache_file_ = file; }
    bool empty() const { return dirs_.empty(); }

    // Procura nas pastas (recursivo) um arquivo do sistema cujo hash bata.
    // where recebe "arquivo" ou "arquivo.zip:entrada".
    bool find(SystemType system, const std::string& sha1, const Hasher& hasher, std::vector<uint8_t>& out,
              std::string* where, std::string* error);

    // Extensoes de ROM aceitas por sistema (minusculas, com ponto).
    static std::vector<std::string> extensions(SystemType system);
    // Le um arquivo solto ou a entrada de um zip ("x.zip:entrada").
    static bool read_content(const std::string& location, std::vector<uint8_t>& out, std::string* error);
    static bool zip_supported();
    // ROMs do sistema num arquivo: o proprio arquivo, ou as entradas de um zip
    // (no formato "x.zip:entrada" de read_content).
    static std::vector<std::string> roms_in(const std::filesystem::path& file, SystemType system);

private:
    struct CacheEntry {
        uint64_t size = 0;
        int64_t mtime = 0;
        std::string sha1;
    };
    void load_cache();
    void save_cache() const;

    std::vector<std::filesystem::path> dirs_;
    std::filesystem::path cache_file_;
    bool cache_loaded_ = false;
    bool cache_dirty_ = false;
    std::map<std::string, CacheEntry> cache_;  // chave: "SISTEMA\tlocal"
};

// Cache padrao: $XDG_CACHE_HOME/retrox/romlib.tsv (ou ~/.cache/...).
std::filesystem::path default_rom_cache_file();

} // namespace retrox
