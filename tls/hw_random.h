#ifndef RTOS_TLS_HW_RANDOM_H
#define RTOS_TLS_HW_RANDOM_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Fresh 48-byte seed for BearSSL's internal HMAC-DRBG.
 * A nonzero result identifies the CPU source, never the seed itself.
 * On failure the entire output is wiped. No software fallback. */
enum tls_hw_rng_source {
    TLS_HW_RNG_NONE = 0,
    TLS_HW_RNG_RDSEED = 1,
    TLS_HW_RNG_RDRAND = 2
};

#define TLS_HW_SEED_WORDS 12u
#define TLS_HW_SEED_BYTES (TLS_HW_SEED_WORDS * sizeof(uint32_t))

enum tls_hw_rng_source tls_hw_random_seed(uint32_t seed[TLS_HW_SEED_WORDS]);

#ifdef __cplusplus
}
#endif
#endif
