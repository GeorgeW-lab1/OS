/* Host unit tests exercise the exact production collector with controlled
 * instruction outcomes; this test-only inclusion adds no hooks to the kernel. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../tls/hw_random.c"

enum behavior { GOOD, BUSY, PARTIAL, STUCK, ZERO_FIRST, REPEATED, RETRY_ONCE };
static enum behavior mode[3];
static unsigned calls[3], produced[3];

static int fake_word(enum tls_hw_rng_source source, uint32_t *word) {
    ++calls[source];
    enum behavior b = mode[source];
    if (b == BUSY || (b == PARTIAL && produced[source] >= 3) ||
        (b == RETRY_ONCE && calls[source] == 1)) {
        *word = 0xdeadbeefu; /* failed instruction output must not survive */
        return 0;
    }
    unsigned i = produced[source]++;
    if (b == STUCK) *word = 0xffffffffu;
    else if (b == ZERO_FIRST && i == 0) *word = 0;
    else if (b == REPEATED) *word = i % 2;
    else *word = 1000u * source + i;
    return 1;
}

static void reset(enum behavior rdseed, enum behavior rdrand) {
    mode[TLS_HW_RNG_RDSEED] = rdseed;
    mode[TLS_HW_RNG_RDRAND] = rdrand;
    memset(calls, 0, sizeof calls);
    memset(produced, 0, sizeof produced);
}

static void assert_wiped(const uint32_t *seed) {
    for (unsigned i = 0; i < TLS_HW_SEED_WORDS; ++i) assert(seed[i] == 0);
}
static void assert_from(const uint32_t *seed, enum tls_hw_rng_source source) {
    for (unsigned i = 0; i < TLS_HW_SEED_WORDS; ++i)
        assert(seed[i] == 1000u * source + i);
}

int main(void) {
    uint32_t seed[TLS_HW_SEED_WORDS], second[TLS_HW_SEED_WORDS];
    unsigned both = CAP_RDSEED | CAP_RDRAND;

    memset(seed, 0xa5, sizeof seed);
    reset(GOOD, GOOD);
    assert(collect_seed(seed, 0, fake_word) == TLS_HW_RNG_NONE);
    assert(calls[1] == 0 && calls[2] == 0);
    assert_wiped(seed);

    reset(GOOD, GOOD);
    assert(collect_seed(seed, both, fake_word) == TLS_HW_RNG_RDSEED);
    assert_from(seed, TLS_HW_RNG_RDSEED);
    assert(calls[2] == 0);

    reset(GOOD, GOOD);
    assert(collect_seed(seed, CAP_RDRAND, fake_word) == TLS_HW_RNG_RDRAND);
    assert_from(seed, TLS_HW_RNG_RDRAND);
    assert(calls[1] == 0);

    reset(RETRY_ONCE, GOOD);
    assert(collect_seed(seed, CAP_RDSEED, fake_word) == TLS_HW_RNG_RDSEED);
    assert_from(seed, TLS_HW_RNG_RDSEED);
    assert(calls[1] == TLS_HW_SEED_WORDS + 1 && calls[2] == 0);

    reset(PARTIAL, GOOD);
    assert(collect_seed(seed, both, fake_word) == TLS_HW_RNG_RDRAND);
    assert(calls[1] == 3 + RDSEED_ATTEMPTS);
    assert_from(seed, TLS_HW_RNG_RDRAND);

    reset(BUSY, PARTIAL);
    assert(collect_seed(seed, both, fake_word) == TLS_HW_RNG_NONE);
    assert(calls[1] == RDSEED_ATTEMPTS && calls[2] == 3 + RDRAND_ATTEMPTS);
    assert_wiped(seed);

    reset(PARTIAL, GOOD);
    assert(collect_seed(seed, CAP_RDSEED, fake_word) == TLS_HW_RNG_NONE);
    assert(calls[2] == 0);
    assert_wiped(seed);

    reset(STUCK, GOOD);
    assert(collect_seed(seed, both, fake_word) == TLS_HW_RNG_NONE);
    assert(calls[2] == 0);
    assert_wiped(seed);

    reset(GOOD, REPEATED);
    assert(collect_seed(seed, CAP_RDRAND, fake_word) == TLS_HW_RNG_NONE);
    assert_wiped(seed);

    reset(ZERO_FIRST, GOOD);
    assert(collect_seed(seed, CAP_RDSEED, fake_word) == TLS_HW_RNG_RDSEED);
    assert(seed[0] == 0);
    for (unsigned i = 1; i < TLS_HW_SEED_WORDS; ++i) assert(seed[i] == 1000u + i);

    assert(tls_hw_random_seed(NULL) == TLS_HW_RNG_NONE);
    puts("PASS: CPU gating, source preference, retries, fallback, wiping and health checks");

    /* No raw seed or key material is printed. */
    unsigned caps = cpu_caps();
    if (!caps) {
        assert(tls_hw_random_seed(seed) == TLS_HW_RNG_NONE);
        assert_wiped(seed);
        puts("SKIP: host does not expose CPU hardware RNG instructions");
    } else {
        enum tls_hw_rng_source first = tls_hw_random_seed(seed);
        assert(first != TLS_HW_RNG_NONE);
        assert(tls_hw_random_seed(second) != TLS_HW_RNG_NONE);
        assert(memcmp(seed, second, sizeof seed) != 0);
        seed_wipe(seed);
        seed_wipe(second);
        printf("PASS: host CPU produced fresh seeds (%s, no random bytes logged)\n",
               first == TLS_HW_RNG_RDSEED ? "RDSEED" : "RDRAND");
        if (caps & CAP_RDRAND) {
            assert(collect_seed(seed, CAP_RDRAND, cpu_word) == TLS_HW_RNG_RDRAND);
            seed_wipe(seed);
            puts("PASS: host CPU RDRAND fallback instruction");
        }
    }
    return 0;
}
