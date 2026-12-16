#pragma once
// DSL de regras de uma etapa (bloco "rules" do campaign.json).
//
// Uma lista de condicoes e lida em sequencia. Condicoes com flag ADD_SOURCE ou
// SUB_SOURCE acumulam valor no lado esquerdo da proxima; AND_NEXT e OR_NEXT
// encadeiam o resultado com a proxima. A primeira condicao sem flag fecha uma
// "condicao logica". Hits valem em qualquer condicao que compare, inclusive
// nos elos AND_NEXT/OR_NEXT (o elo conta os proprios hits antes de encadear).
//
// Ponteiros: uma condicao ADD_ADDRESS calcula um valor (com aritmetica opcional,
// ex.: BITWISE_AND 0x1FFFFFFF) que e somado ao endereco de todos os operandos de
// memoria da condicao seguinte, que passam a ser offsets. Varios ADD_ADDRESS em
// sequencia seguem a cadeia (cada um le pelo ponteiro do anterior).
// ADD_SOURCE, SUB_SOURCE e ADD_ADDRESS aceitam "op" aritmetico com value ou rhs.
//
// Hits somados (como o rcheevos): toda condicao conta quantos quadros foi
// verdadeira (ate a propria meta, se tiver). ADD_HITS soma essa contagem num
// acumulador e SUB_HITS subtrai; a proxima condicao terminal COM meta de hits
// e verdadeira quando os proprios hits + acumulador atingem a meta. Terminal
// sem meta ignora o acumulador, que segue para a terminal seguinte (igual ao
// rcheevos). AND_NEXT/OR_NEXT ligam so a condicao seguinte, entao um
// ADD_HITS quebra a cadeia logica.
//
// RESET_NEXT_IF (Z: do RA): quando verdadeira (respeitando os proprios hits),
// zera os hits da proxima condicao e a torna falsa neste quadro. O efeito
// atravessa elos AND_NEXT/OR_NEXT e para no primeiro ADD_HITS/SUB_HITS ou na
// condicao terminal, como no rcheevos. Diferente de fail, nao reinicia a etapa.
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
    // Aritmetica: so em ADD_SOURCE, SUB_SOURCE e ADD_ADDRESS.
    MULTIPLY, DIVIDE, BITWISE_AND, BITWISE_XOR, MODULO, ADD, SUBTRACT,
};

inline bool is_arithmetic(CompareOp op) { return op >= CompareOp::MULTIPLY; }

enum class ChainFlag : uint8_t { NONE, ADD_SOURCE, SUB_SOURCE, AND_NEXT, OR_NEXT, ADD_ADDRESS, ADD_HITS, SUB_HITS,
                                RESET_NEXT_IF };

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
