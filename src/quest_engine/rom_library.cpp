#include "quest_engine/rom_library.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef RETROX_HAVE_ZLIB
#include <zlib.h>
#endif

namespace retrox {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool has_ext(const std::string& name, const std::vector<std::string>& exts) {
    const std::string l = lower(name);
    for (const auto& e : exts)
        if (l.size() > e.size() && l.compare(l.size() - e.size(), e.size(), e) == 0) return true;
    return false;
}

bool read_whole(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// ---------------------------------------------------------------- zip
// So o necessario para dumps de ROM: diretorio central, entradas guardadas
// (metodo 0) ou deflate (metodo 8), sem criptografia nem zip64.
struct ZipEntry {
    std::string name;
    uint16_t method = 0;
    uint32_t crc = 0, comp_size = 0, size = 0, local_offset = 0;
};

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }

bool read_at(std::ifstream& f, uint64_t offset, size_t size, std::vector<uint8_t>& out) {
    out.resize(size);
    f.clear();
    f.seekg(static_cast<std::streamoff>(offset));
    f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    return static_cast<size_t>(f.gcount()) == size;
}

// Le so o fim do arquivo (fim do diretorio central) e o diretorio central:
// listar um zip de varios GB custa alguns KB de leitura.
bool zip_list(const fs::path& path, std::vector<ZipEntry>& out) {
    out.clear();
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const uint64_t file_size = static_cast<uint64_t>(f.tellg());
    if (file_size < 22) return false;
    const size_t tail_size = static_cast<size_t>(std::min<uint64_t>(file_size, 0xFFFF + 22));
    std::vector<uint8_t> tail;
    if (!read_at(f, file_size - tail_size, tail_size, tail)) return false;
    size_t eocd = std::string::npos;
    for (size_t i = tail.size() - 22 + 1; i-- > 0;) {
        if (le32(&tail[i]) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string::npos) return false;
    const uint16_t count = le16(&tail[eocd + 10]);
    const uint32_t cd_size = le32(&tail[eocd + 12]), cd_offset = le32(&tail[eocd + 16]);
    if (cd_offset == 0xFFFFFFFFu || static_cast<uint64_t>(cd_offset) + cd_size > file_size) return false;  // zip64
    std::vector<uint8_t> cd;
    if (!read_at(f, cd_offset, cd_size, cd)) return false;
    size_t p = 0;
    for (uint16_t i = 0; i < count; ++i) {
        if (p + 46 > cd.size() || le32(&cd[p]) != 0x02014b50) return false;
        ZipEntry e;
        const uint16_t flags = le16(&cd[p + 8]);
        e.method = le16(&cd[p + 10]);
        e.crc = le32(&cd[p + 16]);
        e.comp_size = le32(&cd[p + 20]);
        e.size = le32(&cd[p + 24]);
        const uint16_t name_len = le16(&cd[p + 28]), extra_len = le16(&cd[p + 30]), comment_len = le16(&cd[p + 32]);
        e.local_offset = le32(&cd[p + 42]);
        if (p + 46 + name_len > cd.size()) return false;
        e.name.assign(reinterpret_cast<const char*>(&cd[p + 46]), name_len);
        if (!(flags & 1)) out.push_back(e);  // criptografado: ignora
        p += 46 + name_len + extra_len + comment_len;
    }
    return true;
}

// Le so a entrada pedida (cabecalho local + dados comprimidos).
bool zip_extract(const fs::path& path, const ZipEntry& e, std::vector<uint8_t>& out, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> local, comp;
    if (!f || !read_at(f, e.local_offset, 30, local) || le32(&local[0]) != 0x04034b50) {
        if (error) *error = "zip corrompido (" + e.name + ")";
        return false;
    }
    const uint64_t data = static_cast<uint64_t>(e.local_offset) + 30 + le16(&local[26]) + le16(&local[28]);
    if (!read_at(f, data, e.comp_size, comp)) {
        if (error) *error = "zip truncado (" + e.name + ")";
        return false;
    }
    if (e.method == 0) {
        out = std::move(comp);
        return out.size() == e.size;
    }
#ifdef RETROX_HAVE_ZLIB
    if (e.method == 8) {
        out.assign(e.size, 0);
        z_stream s{};
        if (inflateInit2(&s, -MAX_WBITS) != Z_OK) return false;
        s.next_in = comp.data();
        s.avail_in = e.comp_size;
        s.next_out = out.data();
        s.avail_out = e.size;
        const int r = inflate(&s, Z_FINISH);
        inflateEnd(&s);
        if (r != Z_STREAM_END || s.total_out != e.size ||
            crc32(0, out.data(), static_cast<uInt>(out.size())) != e.crc) {
            if (error) *error = "falha ao descompactar " + e.name;
            return false;
        }
        return true;
    }
#endif
    if (error) *error = "metodo de compressao " + std::to_string(e.method) + " nao suportado (" + e.name + ")";
    return false;
}

} // namespace

bool RomLibrary::zip_supported() {
#ifdef RETROX_HAVE_ZLIB
    return true;
#else
    return false;
#endif
}

std::vector<std::string> RomLibrary::extensions(SystemType system) {
    switch (system) {
    case SystemType::NES: return {".nes", ".unf", ".unif"};
    case SystemType::SNES: return {".sfc", ".smc", ".swc", ".fig"};
    case SystemType::N64: return {".z64", ".n64", ".v64"};
    case SystemType::DUMMY: return {".dummy"};
    default: return {};
    }
}

bool RomLibrary::read_content(const std::string& location, std::vector<uint8_t>& out, std::string* error) {
    // "arquivo.zip:entrada" (o ':' depois de ".zip"); senao, arquivo solto.
    const std::string l = lower(location);
    const size_t zip = l.find(".zip:");
    if (zip == std::string::npos) {
        if (read_whole(location, out)) return true;
        if (error) *error = "nao consegui abrir " + location;
        return false;
    }
    const std::string zip_path = location.substr(0, zip + 4), entry = location.substr(zip + 5);
    std::vector<ZipEntry> entries;
    if (!zip_list(zip_path, entries)) {
        if (error) *error = "nao consegui ler o zip " + zip_path;
        return false;
    }
    for (const auto& e : entries)
        if (e.name == entry) return zip_extract(zip_path, e, out, error);
    if (error) *error = "entrada " + entry + " nao existe em " + zip_path;
    return false;
}

std::vector<std::string> RomLibrary::roms_in(const fs::path& file, SystemType system) {
    const auto exts = extensions(system);
    const std::string name = file.filename().string();
    if (!has_ext(name, {".zip"})) return has_ext(name, exts) ? std::vector<std::string>{file.string()} : std::vector<std::string>{};
    std::vector<ZipEntry> entries;
    std::vector<std::string> out;
    if (!zip_list(file, entries)) return out;
    for (const auto& e : entries)
        if (has_ext(e.name, exts)) out.push_back(file.string() + ':' + e.name);
    return out;
}

void RomLibrary::load_cache() {
    cache_loaded_ = true;
    if (cache_file_.empty()) return;
    std::ifstream in(cache_file_);
    std::string line;
    while (std::getline(in, line)) {
        // sistema \t local \t tamanho \t mtime \t sha1
        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, '\t')) f.push_back(item);
        if (f.size() != 5) continue;
        cache_[f[0] + '\t' + f[1]] = {std::strtoull(f[2].c_str(), nullptr, 10),
                                      std::strtoll(f[3].c_str(), nullptr, 10), f[4]};
    }
}

void RomLibrary::save_cache() const {
    if (cache_file_.empty()) return;
    std::error_code ec;
    fs::create_directories(cache_file_.parent_path(), ec);
    const fs::path tmp = cache_file_.string() + ".tmp";
    {
        std::ofstream out(tmp);
        if (!out) return;
        for (const auto& [key, e] : cache_) out << key << '\t' << e.size << '\t' << e.mtime << '\t' << e.sha1 << '\n';
    }
    fs::rename(tmp, cache_file_, ec);
}

bool RomLibrary::find(SystemType system, const std::string& sha1, const Hasher& hasher, std::vector<uint8_t>& out,
                      std::string* where, std::string* error) {
    if (!cache_loaded_) load_cache();
    const auto exts = extensions(system);
    const std::string sys = std::string(system_name(system));
    if (exts.empty() || !hasher) {
        if (error) *error = "sem busca de ROM para " + sys;
        return false;
    }
    bool found = false;
    for (const auto& dir : dirs_) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !found && it != end; it.increment(ec)) {
            if (ec || !it->is_regular_file(ec)) continue;
            const fs::path path = it->path();
            const std::string name = path.filename().string();
            const bool is_zip = zip_supported() && has_ext(name, {".zip"});
            if (!is_zip && !has_ext(name, exts)) continue;
            const uint64_t size = it->file_size(ec);
            const int64_t mtime = static_cast<int64_t>(it->last_write_time(ec).time_since_epoch().count());

            // Locais candidatos: o arquivo, ou cada entrada de ROM do zip.
            std::vector<std::string> locations;
            std::vector<ZipEntry> entries;
            if (is_zip) {
                // Cache por zip: se todas as entradas ja tem hash e o zip nao
                // mudou, nem abre o arquivo.
                const std::string prefix = sys + '\t' + path.string() + ':';
                bool all_cached = false, any_entry = false;
                for (auto c = cache_.lower_bound(prefix); c != cache_.end() && c->first.rfind(prefix, 0) == 0; ++c) {
                    any_entry = true;
                    all_cached = c->second.size == size && c->second.mtime == mtime;
                    if (!all_cached) break;
                    if (c->second.sha1 == sha1) {
                        const std::string loc = c->first.substr(sys.size() + 1);
                        if (read_content(loc, out, error) && hasher(out) == sha1) {
                            if (where) *where = loc;
                            found = true;
                        }
                        break;
                    }
                }
                if (found || (any_entry && all_cached)) continue;
                if (!zip_list(path, entries)) continue;
                for (const auto& e : entries)
                    if (has_ext(e.name, exts)) locations.push_back(path.string() + ':' + e.name);
                if (locations.empty()) {
                    // Zip sem ROM deste sistema: marca para nao reabrir.
                    cache_[prefix] = {size, mtime, "-"};
                    cache_dirty_ = true;
                }
            } else {
                locations.push_back(path.string());
            }

            for (const auto& loc : locations) {
                const std::string key = sys + '\t' + loc;
                auto c = cache_.find(key);
                std::string hash;
                if (c != cache_.end() && c->second.size == size && c->second.mtime == mtime) {
                    hash = c->second.sha1;
                } else {
                    std::vector<uint8_t> data;
                    bool ok = false;
                    if (is_zip) {
                        const std::string entry = loc.substr(path.string().size() + 1);
                        for (const auto& e : entries)
                            if (e.name == entry) ok = zip_extract(path, e, data, nullptr);
                    } else {
                        ok = read_whole(path, data);
                    }
                    hash = ok ? hasher(data) : std::string();
                    if (hash.empty()) hash = "-";
                    cache_[key] = {size, mtime, hash};
                    cache_dirty_ = true;
                    if (hash == sha1) {
                        out = std::move(data);
                        if (where) *where = loc;
                        found = true;
                        break;
                    }
                    continue;
                }
                if (hash == sha1 && read_content(loc, out, error) && hasher(out) == sha1) {
                    if (where) *where = loc;
                    found = true;
                    break;
                }
            }
        }
        if (found) break;
    }
    if (cache_dirty_) {
        save_cache();
        cache_dirty_ = false;
    }
    if (!found && error) *error = "nenhuma ROM de " + sys + " com sha1 " + sha1 + " nas pastas da biblioteca";
    return found;
}

fs::path default_rom_cache_file() {
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) return fs::path(xdg) / "retrox" / "romlib.tsv";
    if (const char* home = std::getenv("HOME"); home && *home) return fs::path(home) / ".cache" / "retrox" / "romlib.tsv";
    return {};
}

} // namespace retrox
