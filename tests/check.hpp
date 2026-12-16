#pragma once
// Asserts minimos para os testes de host (sem framework externo).
#include <cstdio>
#include <cstdlib>

inline int g_failures = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::fprintf(stderr, "%s:%d: CHECK falhou: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                                          \
    do {                                                                                        \
        const auto va = (a);                                                                    \
        const auto vb = (b);                                                                    \
        if (!(va == vb)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK_EQ falhou: %s != %s (%lld != %lld)\n", __FILE__, \
                         __LINE__, #a, #b, (long long)va, (long long)vb);                       \
            ++g_failures;                                                                       \
        }                                                                                       \
    } while (0)

inline int finish(const char* name) {
    if (g_failures) {
        std::fprintf(stderr, "%s: %d falha(s)\n", name, g_failures);
        return 1;
    }
    std::printf("%s: ok\n", name);
    return 0;
}
