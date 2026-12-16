#pragma once
// DSL de regras de uma etapa (bloco "rules" do campaign.json).
//
// Uma lista de condicoes e lida em sequencia. Condicoes com flag ADD_SOURCE ou
// SUB_SOURCE acumulam valor no lado esquerdo da proxima; AND_NEXT e OR_NEXT
// encadeiam o resultado com a proxima. A primeira condicao sem flag fecha uma
// "condicao logica" (e e nela que valem os hits).
//
//  - win_conditions:   todas as condicoes logicas verdadeiras (E), e, se houver
//                      win_alt_groups, pelo menos um grupo alternativo inteiro.
//  - fail_conditions:  qualquer condicao logica verdadeira (OU).
//  - pause_conditions: qualquer verdadeira congela a avaliacao no quadro.
//  - memory_locks:     valores reescritos na RAM depois de cada quadro.
// Falha e vitoria no mesmo quadro contam como falha (como o CAN do RA ganha do SUB).
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace retrox {

enum class ValueType : uint8_t {
    UINT8,
    UINT16, UINT16_LE, UINT16_BE,  // UINT16 sem sufixo: ordem nativa da regiao
    UINT24_LE, UINT24_BE,
    UINT32, UINT32_LE, UINT32_BE,  // UINT32 sem sufixo: ordem nativa da regiao
    BIT0, BIT1, BIT2, BIT3, BIT4, BIT5, BIT6, BIT7,
    LOWER4, UPPER4,
    BITCOUNT,
};

enum class CompareOp : uint8_t {
    NONE,  // so para ADD_SOURCE / SUB_SOURCE
    EQUALS, NOT_EQUALS,
    GREATER_THAN, LESS_THAN, GREATER_EQ, LESS_EQ,
    CHANGED, INCREASED, DECREASED,  // lado esquerdo contra o proprio valor do quadro anterior
    BIT_SET,                        // (esquerdo & direito) != 0
};

enum class ChainFlag : uint8_t { NONE, ADD_SOURCE, SUB_SOURCE, AND_NEXT, OR_NEXT };

enum class OperandKind : uint8_t {
    VALUE,  // constante
    MEM,    // valor atual na memoria
    DELTA,  // valor do quadro anterior
    PRIOR,  // ultimo valor diferente do atual
};

struct Operand {
    OperandKind kind = OperandKind::VALUE;
    uint32_t address = 0;
    ValueType type = ValueType::UINT8;
    bool bcd = false;     // decodifica BCD depois de ler
    bool invert = false;  // inverte os bits do tamanho lido
    uint32_t value = 0;   // para VALUE
};

struct Condition {
    Operand lhs;
    CompareOp op = CompareOp::EQUALS;
    Operand rhs;
    ChainFlag flag = ChainFlag::NONE;
    uint32_t hits = 0;  // 0: vale no quadro; N: trava verdadeira depois de N quadros verdadeiros
    std::string desc;
};

struct MemoryLock {
    uint32_t address = 0;
    ValueType type = ValueType::UINT8;  // so tamanhos inteiros de byte
    uint32_t value = 0;
    std::string desc;
};

struct Rules {
    std::vector<Condition> win_conditions;
    std::vector<std::vector<Condition>> win_alt_groups;
    std::vector<Condition> fail_conditions;
    std::vector<Condition> pause_conditions;
    std::vector<MemoryLock> memory_locks;
    std::optional<double> time_limit_seconds;
};

// Conversao de nomes do JSON. Retornam false para nomes desconhecidos.
bool value_type_from_name(std::string_view name, ValueType& out);
bool compare_op_from_name(std::string_view name, CompareOp& out);
bool chain_flag_from_name(std::string_view name, ChainFlag& out);
std::string_view value_type_name(ValueType type);
std::string_view compare_op_name(CompareOp op);

// Bytes lidos por um tipo (BITn, LOWER4 etc. leem 1 byte).
uint32_t value_type_bytes(ValueType type);

} // namespace retrox
