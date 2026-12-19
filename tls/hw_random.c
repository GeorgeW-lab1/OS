#include "hw_random.h"
#include <cpuid.h>

/* Local policy, independent of BearSSL's built-in system entropy hooks. */
enum { CAP_RDSEED = 1u, CAP_RDRAND = 2u };
enum { RDSEED_ATTEMPTS = 64u, RDRAND_ATTEMPTS = 11u };
enum collect_result { COLLECT_OK, COLLECT_UNAVAILABLE, COLLECT_HEALTH_FAILURE };

static void seed_wipe(uint32_t seed[TLS_HW_SEED_WORDS]) {
    volatile uint32_t *p = seed;
    for (unsigned i = 0; i < TLS_HW_SEED_WORDS; ++i) p[i] = 0;
}

static unsigned cpu_caps(void) {
    unsigned a, b, c, d, caps = 0;
    /* GCC's checked CPUID API also checks CPUID availability on i386. */
    if (__get_cpuid(1, &a, &b, &c, &d) && (c & (1u << 30)))
        caps |= CAP_RDRAND;
    if (__get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1u << 18)))
        caps |= CAP_RDSEED;
    return caps;
}

/* Only invoked for a CPUID-advertised instruction. CF, not the numerical
 * value of the output, establishes whether the instruction succeeded. */
static int cpu_word(enum tls_hw_rng_source source, uint32_t *word) {
    unsigned char ok;
    uint32_t value;
    if (source == TLS_HW_RNG_RDSEED)
        __asm__ volatile("rdseed %0; setc %1" : "=&r"(value), "=qm"(ok) :: "cc");
    else
        __asm__ volatile("rdrand %0; setc %1" : "=&r"(value), "=qm"(ok) :: "cc");
    if (ok) *word = value;
    return ok;
}

typedef int (*word_fn)(enum tls_hw_rng_source, uint32_t *);

static enum collect_result collect(uint32_t seed[TLS_HW_SEED_WORDS],
                                  enum tls_hw_rng_source source,
                                  word_fn next) {
    unsigned limit = source == TLS_HW_RNG_RDSEED ? RDSEED_ATTEMPTS : RDRAND_ATTEMPTS;
    for (unsigned i = 0; i < TLS_HW_SEED_WORDS; ++i) {
        unsigned j;
        for (j = 0; j < limit; ++j) {
            if (next(source, &seed[i])) break;
            __asm__ volatile("pause");
        }
        if (j == limit) {
            seed_wipe(seed);
            return COLLECT_UNAVAILABLE;
        }

        /* Basic stuck/repeating-output check: compare completed 64-bit blocks
         * within this seed (including constant zero or all-one output).
         * An individual successful zero word is valid; this is not an
         * entropy estimate or a comprehensive hardware health test. */
        if ((i & 1u) && i > 1) {
            for (unsigned k = 0; k + 1 < i - 1; k += 2) {
                if (seed[k] == seed[i - 1] && seed[k + 1] == seed[i]) {
                    seed_wipe(seed);
                    return COLLECT_HEALTH_FAILURE;
                }
            }
        }
    }
    return COLLECT_OK;
}

static enum tls_hw_rng_source collect_seed(uint32_t seed[TLS_HW_SEED_WORDS],
                                            unsigned caps, word_fn next) {
    seed_wipe(seed);
    if (caps & CAP_RDSEED) {
        enum collect_result rc = collect(seed, TLS_HW_RNG_RDSEED, next);
        if (rc == COLLECT_OK) return TLS_HW_RNG_RDSEED;
        /* A transient shortage may use the CPU CSPRNG instead; a detected
         * health failure is different and must stop the connection. */
        if (rc == COLLECT_HEALTH_FAILURE) return TLS_HW_RNG_NONE;
    }
    if ((caps & CAP_RDRAND) &&
        collect(seed, TLS_HW_RNG_RDRAND, next) == COLLECT_OK)
        return TLS_HW_RNG_RDRAND;
    return TLS_HW_RNG_NONE;
}

enum tls_hw_rng_source tls_hw_random_seed(uint32_t seed[TLS_HW_SEED_WORDS]) {
    if (!seed) return TLS_HW_RNG_NONE;
    return collect_seed(seed, cpu_caps(), cpu_word);
}
