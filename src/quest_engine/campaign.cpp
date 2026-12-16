#include "quest_engine/campaign.hpp"

#include <fstream>
#include <set>
#include <sstream>

#include "nlohmann/json.hpp"

namespace retrox {

namespace {

using nlohmann::json;

struct ParseError {
    std::string message;
};

[[noreturn]] void fail(const std::string& where, const std::string& what) { throw ParseError{where + ": " + what}; }

const json* opt(const json& obj, const char* key) {
    auto it = obj.find(key);
    return it == obj.end() || it->is_null() ? nullptr : &*it;
}

std::string get_string(const json& obj, const char* key, const std::string& where, bool required) {
    const json* v = opt(obj, key);
    if (!v) {
        if (required) fail(where + "." + key, "campo obrigatorio ausente");
        return {};
    }
    if (!v->is_string()) fail(where + "." + key, "precisa ser texto");
    return v->get<std::string>();
}

// Aceita numero ou texto "0x1234" / "1234".
uint32_t parse_u32(const json& v, const std::string& where) {
    if (v.is_number_unsigned()) {
        const auto n = v.get<uint64_t>();
        if (n > 0xFFFFFFFFull) fail(where, "valor maior que 32 bits");
        return static_cast<uint32_t>(n);
    }
    if (v.is_number_integer()) {
        const auto n = v.get<int64_t>();
        if (n < 0 || n > 0xFFFFFFFFll) fail(where, "valor fora de 0..0xFFFFFFFF");
        return static_cast<uint32_t>(n);
    }
    if (v.is_string()) {
        const std::string s = v.get<std::string>();
        const bool is_hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
        const std::string digits = is_hex ? s.substr(2) : s;
        if (digits.empty()) fail(where, "numero vazio");
        uint64_t n = 0;
        for (char ch : digits) {
            int d;
            if (ch >= '0' && ch <= '9') d = ch - '0';
            else if (is_hex && ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            else if (is_hex && ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
            else fail(where, "numero invalido '" + s + "'");
            n = n * (is_hex ? 16 : 10) + static_cast<uint64_t>(d);
            if (n > 0xFFFFFFFFull) fail(where, "valor maior que 32 bits");
        }
        return static_cast<uint32_t>(n);
    }
    fail(where, "precisa ser numero ou texto hexadecimal");
}

ValueType parse_type(const json& obj, const std::string& where) {
    const std::string name = get_string(obj, "type", where, false);
    if (name.empty()) return ValueType::UINT8;
    ValueType t;
    if (!value_type_from_name(name, t)) fail(where + ".type", "tipo desconhecido '" + name + "'");
    return t;
}

OperandKind parse_mod(const json& obj, const std::string& where) {
    const std::string m = get_string(obj, "mod", where, false);
    if (m.empty() || m == "current") return OperandKind::MEM;
    if (m == "delta") return OperandKind::DELTA;
    if (m == "prior") return OperandKind::PRIOR;
    fail(where + ".mod", "use current, delta ou prior (veio '" + m + "')");
}

bool parse_bool(const json& obj, const char* key, const std::string& where) {
    const json* v = opt(obj, key);
    if (!v) return false;
    if (!v->is_boolean()) fail(where + "." + key, "precisa ser true ou false");
    return v->get<bool>();
}

// Operando de memoria: address, type, mod, bcd, invert.
Operand parse_mem_operand(const json& obj, const std::string& where) {
    Operand op;
    const json* a = opt(obj, "address");
    if (!a) fail(where + ".address", "campo obrigatorio ausente");
    op.address = parse_u32(*a, where + ".address");
    op.type = parse_type(obj, where);
    op.kind = parse_mod(obj, where);
    op.bcd = parse_bool(obj, "bcd", where);
    op.invert = parse_bool(obj, "invert", where);
    return op;
}

// Lado direito em forma de objeto: {"value": n} ou operando de memoria.
Operand parse_operand_object(const json& obj, const std::string& where) {
    if (!obj.is_object()) fail(where, "precisa ser objeto");
    if (const json* v = opt(obj, "value")) {
        if (opt(obj, "address")) fail(where, "use value ou address, nao os dois");
        Operand op;
        op.kind = OperandKind::VALUE;
        op.value = parse_u32(*v, where + ".value");
        return op;
    }
    return parse_mem_operand(obj, where);
}

Condition parse_condition(const json& obj, const std::string& where) {
    if (!obj.is_object()) fail(where, "condicao precisa ser objeto");
    Condition c;
    c.desc = get_string(obj, "desc", where, false);

    // Lado esquerdo: forma curta (address/type/mod/bcd/invert na raiz) ou lhs_value.
    if (const json* lv = opt(obj, "lhs_value")) {
        if (opt(obj, "address")) fail(where, "use address ou lhs_value, nao os dois");
        c.lhs.kind = OperandKind::VALUE;
        c.lhs.value = parse_u32(*lv, where + ".lhs_value");
    } else {
        c.lhs = parse_mem_operand(obj, where);
    }

    const std::string flag = get_string(obj, "flag", where, false);
    if (!flag.empty() && !chain_flag_from_name(flag, c.flag)) fail(where + ".flag", "flag desconhecida '" + flag + "'");

    const std::string op = get_string(obj, "op", where, false);
    const bool source = c.flag == ChainFlag::ADD_SOURCE || c.flag == ChainFlag::SUB_SOURCE ||
                        c.flag == ChainFlag::ADD_ADDRESS;
    if (op.empty()) {
        if (!source) fail(where + ".op", "campo obrigatorio ausente");
        c.op = CompareOp::NONE;
    } else if (!compare_op_from_name(op, c.op)) {
        fail(where + ".op", "operador desconhecido '" + op + "'");
    }
    if (source && c.op != CompareOp::NONE && !is_arithmetic(c.op))
        fail(where + ".op", "com flag " + flag + " o operador precisa ser aritmetico (MULTIPLY, BITWISE_AND...)");
    if (!source && is_arithmetic(c.op))
        fail(where + ".op", "operador aritmetico so vale com ADD_SOURCE, SUB_SOURCE ou ADD_ADDRESS");

    const bool self_compare = c.op == CompareOp::CHANGED || c.op == CompareOp::INCREASED || c.op == CompareOp::DECREASED;
    const json* rhs = opt(obj, "rhs");
    const json* value = opt(obj, "value");
    if (rhs && value) fail(where, "use value ou rhs, nao os dois");
    if (rhs) {
        c.rhs = parse_operand_object(*rhs, where + ".rhs");
    } else if (value) {
        c.rhs.kind = OperandKind::VALUE;
        c.rhs.value = parse_u32(*value, where + ".value");
    } else if ((!source && !self_compare && c.op != CompareOp::NONE) || is_arithmetic(c.op)) {
        fail(where, "falta o lado direito (value ou rhs)");
    }
    if (const json* h = opt(obj, "hits")) c.hits = parse_u32(*h, where + ".hits");
    return c;
}

std::vector<Condition> parse_conditions(const json& obj, const char* key, const std::string& where) {
    std::vector<Condition> out;
    const json* arr = opt(obj, key);
    if (!arr) return out;
    if (!arr->is_array()) fail(where + "." + key, "precisa ser lista");
    for (size_t i = 0; i < arr->size(); ++i)
        out.push_back(parse_condition((*arr)[i], where + "." + key + "[" + std::to_string(i) + "]"));
    return out;
}

Rules parse_rules(const json& obj, const std::string& where) {
    if (!obj.is_object()) fail(where, "precisa ser objeto");
    Rules r;
    r.win_conditions = parse_conditions(obj, "win_conditions", where);
    r.fail_conditions = parse_conditions(obj, "fail_conditions", where);
    r.pause_conditions = parse_conditions(obj, "pause_conditions", where);
    if (const json* alts = opt(obj, "win_alt_groups")) {
        if (!alts->is_array()) fail(where + ".win_alt_groups", "precisa ser lista de listas");
        for (size_t g = 0; g < alts->size(); ++g) {
            const std::string at = where + ".win_alt_groups[" + std::to_string(g) + "]";
            const json& group = (*alts)[g];
            if (!group.is_array() || group.empty()) fail(at, "precisa ser lista nao vazia");
            std::vector<Condition> conds;
            for (size_t i = 0; i < group.size(); ++i)
                conds.push_back(parse_condition(group[i], at + "[" + std::to_string(i) + "]"));
            r.win_alt_groups.push_back(std::move(conds));
        }
    }
    if (r.win_conditions.empty() && r.win_alt_groups.empty())
        fail(where + ".win_conditions", "a etapa precisa de pelo menos uma condicao de vitoria");
    if (const json* locks = opt(obj, "memory_locks")) {
        if (!locks->is_array()) fail(where + ".memory_locks", "precisa ser lista");
        for (size_t i = 0; i < locks->size(); ++i) {
            const std::string at = where + ".memory_locks[" + std::to_string(i) + "]";
            const json& l = (*locks)[i];
            if (!l.is_object()) fail(at, "precisa ser objeto");
            MemoryLock lock;
            const json* a = opt(l, "address");
            const json* v = opt(l, "value");
            if (!a) fail(at + ".address", "campo obrigatorio ausente");
            if (!v) fail(at + ".value", "campo obrigatorio ausente");
            lock.address = parse_u32(*a, at + ".address");
            lock.value = parse_u32(*v, at + ".value");
            lock.type = parse_type(l, at);
            lock.desc = get_string(l, "desc", at, false);
            r.memory_locks.push_back(lock);
        }
    }
    if (const json* t = opt(obj, "time_limit_seconds")) {
        if (!t->is_number() || t->get<double>() <= 0) fail(where + ".time_limit_seconds", "precisa ser numero positivo");
        r.time_limit_seconds = t->get<double>();
    }
    return r;
}

Stage parse_stage(const json& obj, const std::string& where) {
    if (!obj.is_object()) fail(where, "etapa precisa ser objeto");
    Stage s;
    s.stage_id = get_string(obj, "stage_id", where, true);
    if (s.stage_id.empty()) fail(where + ".stage_id", "nao pode ser vazio");
    const std::string sys = get_string(obj, "system", where, true);
    if (!system_from_name(sys, s.system)) fail(where + ".system", "sistema desconhecido '" + sys + "'");
    s.rom_file = get_string(obj, "rom_file", where, false);
    s.rom_sha1 = get_string(obj, "rom_sha1", where, false);
    for (char& ch : s.rom_sha1)
        if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
    if (!s.rom_sha1.empty()) {
        bool ok = s.rom_sha1.size() == 40;
        for (char ch : s.rom_sha1) ok = ok && ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'));
        if (!ok) fail(where + ".rom_sha1", "precisa ter 40 digitos hexadecimais");
    }
    s.save_state_file = get_string(obj, "save_state_file", where, false);
    s.replay_backup_file = get_string(obj, "replay_backup_file", where, false);
    if (const json* n = opt(obj, "narration")) {
        if (!n->is_object()) fail(where + ".narration", "precisa ser objeto");
        const std::string at = where + ".narration";
        s.narration.intro_audio = get_string(*n, "intro_audio", at, false);
        s.narration.intro_title = get_string(*n, "intro_title", at, false);
        s.narration.intro_text = get_string(*n, "intro_text", at, false);
        s.narration.victory_audio = get_string(*n, "victory_audio", at, false);
        s.narration.victory_text = get_string(*n, "victory_text", at, false);
        s.narration.hint_on_3_deaths = get_string(*n, "hint_on_3_deaths", at, false);
    }
    const json* rules = opt(obj, "rules");
    if (!rules) fail(where + ".rules", "campo obrigatorio ausente");
    s.rules = parse_rules(*rules, where + ".rules");
    if (const json* hints = opt(obj, "studio_teleport_hints")) {
        if (!hints->is_array()) fail(where + ".studio_teleport_hints", "precisa ser lista");
        for (size_t i = 0; i < hints->size(); ++i) {
            const std::string at = where + ".studio_teleport_hints[" + std::to_string(i) + "]";
            const json& h = (*hints)[i];
            if (!h.is_object() || !opt(h, "address") || !opt(h, "value")) fail(at, "precisa de address e value");
            s.studio_teleport_hints.push_back(
                {parse_u32(h["address"], at + ".address"), parse_u32(h["value"], at + ".value"), get_string(h, "desc", at, false)});
        }
    }
    return s;
}

} // namespace

bool parse_campaign(const std::string& json_text, Campaign& out, std::string* error) {
    json doc = json::parse(json_text, nullptr, false);
    if (doc.is_discarded()) {
        if (error) *error = "JSON invalido";
        return false;
    }
    try {
        if (!doc.is_object()) fail("campanha", "a raiz precisa ser objeto");
        Campaign c;
        c.campaign_id = get_string(doc, "campaign_id", "campanha", true);
        c.title = get_string(doc, "title", "campanha", true);
        c.author = get_string(doc, "author", "campanha", false);
        const std::string mode = get_string(doc, "mode", "campanha", false);
        if (mode.empty() || mode == "SEQUENTIAL") c.mode = CampaignMode::SEQUENTIAL;
        else if (mode == "SHUFFLE") c.mode = CampaignMode::SHUFFLE;
        else fail("campanha.mode", "use SEQUENTIAL ou SHUFFLE (veio '" + mode + "')");
        const json* stages = opt(doc, "stages");
        if (!stages || !stages->is_array() || stages->empty()) fail("campanha.stages", "precisa ser lista nao vazia");
        std::set<std::string> ids;
        for (size_t i = 0; i < stages->size(); ++i) {
            Stage s = parse_stage((*stages)[i], "stages[" + std::to_string(i) + "]");
            if (!ids.insert(s.stage_id).second)
                fail("stages[" + std::to_string(i) + "].stage_id", "repetido '" + s.stage_id + "'");
            c.stages.push_back(std::move(s));
        }
        out = std::move(c);
        return true;
    } catch (const ParseError& e) {
        if (error) *error = e.message;
        return false;
    }
}

bool load_campaign_file(const std::filesystem::path& path, Campaign& out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "nao consegui abrir " + path.string();
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!parse_campaign(ss.str(), out, error)) {
        if (error) *error = path.string() + ": " + *error;
        return false;
    }
    out.base_dir = path.parent_path();
    return true;
}

} // namespace retrox
