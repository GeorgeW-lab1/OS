#ifndef RTOS_TLS_CLIENT_H
#define RTOS_TLS_CLIENT_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Keep status values synchronized with drivers.h. */
enum { TLS_OK = 0, TLS_ERR_PROTOCOL = -10, TLS_ERR_CERT = -11,
       TLS_ERR_ENTROPY = -12, TLS_ERR_CLOCK = -13, TLS_ERR_TRANSFER = -14 };
/* Read/write callbacks return a positive number of bytes or -1 on failure.
 * The caller owns the connected TCP stream, clock, and entropy source.
 * Single synchronous request at a time, consistent with the kernel TCP stack.
 */
int tls_get(const char *hostname, const void *request, size_t request_len,
    void *response, size_t capacity, unsigned *got, unsigned *flags,
    uint32_t days, uint32_t seconds, const void *seed, size_t seed_len,
    int (*read_cb)(void *, unsigned char *, size_t),
    int (*write_cb)(void *, const unsigned char *, size_t), void *ctx);
/* BearSSL days since 0000-01-01, not Unix days. Returns 0 for bad input. */
uint32_t tls_date_days(unsigned year, unsigned month, unsigned day);
#ifdef __cplusplus
}
#endif
#endif
