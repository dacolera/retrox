#include "quest_engine/rules.hpp"

namespace retrox {

namespace {
template <typename E>
struct NameEntry {
    E value;
    std::string_view name;
};

constexpr NameEntry<ValueType> kTypes[] = {
    {ValueType::UINT8, "UINT8"},
    {ValueType::UINT16, "UINT16"},
    {ValueType::UINT16_LE, "UINT16_LE"},
    {ValueType::UINT16_BE, "UINT16_BE"},
    {ValueType::UINT24_LE, "UINT24_LE"},
    {ValueType::UINT24_BE, "UINT24_BE"},
    {ValueType::UINT32, "UINT32"},
    {ValueType::UINT32_LE, "UINT32_LE"},
    {ValueType::UINT32_BE, "UINT32_BE"},
    {ValueType::BIT0, "BIT0"}, {ValueType::BIT1, "BIT1"}, {ValueType::BIT2, "BIT2"},
    {ValueType::BIT3, "BIT3"}, {ValueType::BIT4, "BIT4"}, {ValueType::BIT5, "BIT5"},
    {ValueType::BIT6, "BIT6"}, {ValueType::BIT7, "BIT7"},
    {ValueType::LOWER4, "LOWER4"},
    {ValueType::UPPER4, "UPPER4"},
    {ValueType::BITCOUNT, "BITCOUNT"},
};

constexpr NameEntry<CompareOp> kOps[] = {
    {CompareOp::NONE, "NONE"},
    {CompareOp::EQUALS, "EQUALS"},
    {CompareOp::NOT_EQUALS, "NOT_EQUALS"},
    {CompareOp::GREATER_THAN, "GREATER_THAN"},
    {CompareOp::LESS_THAN, "LESS_THAN"},
    {CompareOp::GREATER_EQ, "GREATER_EQ"},
    {CompareOp::LESS_EQ, "LESS_EQ"},
    {CompareOp::CHANGED, "CHANGED"},
    {CompareOp::INCREASED, "INCREASED"},
    {CompareOp::DECREASED, "DECREASED"},
    {CompareOp::BIT_SET, "BIT_SET"},
    {CompareOp::MULTIPLY, "MULTIPLY"},
    {CompareOp::DIVIDE, "DIVIDE"},
    {CompareOp::BITWISE_AND, "BITWISE_AND"},
    {CompareOp::BITWISE_XOR, "BITWISE_XOR"},
    {CompareOp::MODULO, "MODULO"},
    {CompareOp::ADD, "ADD"},
    {CompareOp::SUBTRACT, "SUBTRACT"},
};

constexpr NameEntry<ChainFlag> kFlags[] = {
    {ChainFlag::NONE, "NONE"},
    {ChainFlag::ADD_SOURCE, "ADD_SOURCE"},
    {ChainFlag::SUB_SOURCE, "SUB_SOURCE"},
    {ChainFlag::AND_NEXT, "AND_NEXT"},
    {ChainFlag::OR_NEXT, "OR_NEXT"},
    {ChainFlag::ADD_ADDRESS, "ADD_ADDRESS"},
    {ChainFlag::ADD_HITS, "ADD_HITS"},
    {ChainFlag::SUB_HITS, "SUB_HITS"},
    {ChainFlag::RESET_NEXT_IF, "RESET_NEXT_IF"},
};

template <typename E, size_t N>
bool lookup(const NameEntry<E> (&table)[N], std::string_view name, E& out) {
    for (const auto& e : table) {
        if (e.name == name) {
            out = e.value;
            return true;
        }
    }
    return false;
}

template <typename E, size_t N>
std::string_view reverse(const NameEntry<E> (&table)[N], E value) {
    for (const auto& e : table)
        if (e.value == value) return e.name;
    return {};
}
} // namespace

bool value_type_from_name(std::string_view name, ValueType& out) { return lookup(kTypes, name, out); }
bool compare_op_from_name(std::string_view name, CompareOp& out) { return lookup(kOps, name, out); }
bool chain_flag_from_name(std::string_view name, ChainFlag& out) { return lookup(kFlags, name, out); }
std::string_view value_type_name(ValueType type) { return reverse(kTypes, type); }
std::string_view compare_op_name(CompareOp op) { return reverse(kOps, op); }

uint32_t value_type_bytes(ValueType type) {
    switch (type) {
    case ValueType::UINT16:
    case ValueType::UINT16_LE:
    case ValueType::UINT16_BE: return 2;
    case ValueType::UINT24_LE:
    case ValueType::UINT24_BE: return 3;
    case ValueType::UINT32:
    case ValueType::UINT32_LE:
    case ValueType::UINT32_BE: return 4;
    default: return 1;
    }
}

} // namespace retrox
