#include "tls_client.h"
#include "bearssl.h"
#include "http_framing.h"
#ifndef TLS_TRUST_HEADER
#define TLS_TRUST_HEADER "trust_anchors.h"
#endif
#include TLS_TRUST_HEADER

static br_ssl_client_context client;
static br_x509_minimal_context x509;
static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];

static void wipe(void *p, size_t n) {
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}
static int leap(unsigned y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }
uint32_t tls_date_days(unsigned y, unsigned m, unsigned d) {
    static const unsigned md[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (y < 2000 || y > 2099 || m < 1 || m > 12 || d < 1 ||
        d > md[m-1] + (m == 2 && leap(y))) return 0;
    unsigned days = 365*y + (y+3)/4 - (y+99)/100 + (y+399)/400;
    for (unsigned k=1; k<m; ++k) days += md[k-1] + (k==2 && leap(y));
    return days + d-1;
}

static int tls_error(int phase) {
    int err = br_ssl_engine_last_error(&client.eng);
    if (err >= BR_ERR_X509_INVALID_VALUE && err <= BR_ERR_X509_NOT_TRUSTED)
        return TLS_ERR_CERT;
    return phase ? TLS_ERR_TRANSFER : TLS_ERR_PROTOCOL;
}

int tls_get(const char *hostname, const void *request, size_t request_len,
    void *response, size_t capacity, unsigned *got, unsigned *flags,
    uint32_t days, uint32_t seconds, const void *seed, size_t seed_len,
    int (*read_cb)(void *, unsigned char *, size_t),
    int (*write_cb)(void *, const unsigned char *, size_t), void *ctx)
{
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384
    };
    int rc = TLS_ERR_PROTOCOL;
    br_sslio_context io;
    unsigned n = 0;
    http_frame frame = {0};
    int framing = 0;
    *got = *flags = 0;
    if (!hostname || !*hostname || !request_len || !capacity || !read_cb || !write_cb)
        return TLS_ERR_PROTOCOL;
    if (!days || seconds >= 86400) return TLS_ERR_CLOCK;
    if (!seed || seed_len < 32) return TLS_ERR_ENTROPY;

    br_ssl_client_init_full(&client, &x509, TAs, TAs_NUM);
    br_ssl_engine_set_versions(&client.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(&client.eng, suites, sizeof(suites)/sizeof(suites[0]));
    br_ssl_engine_add_flags(&client.eng, BR_OPT_NO_RENEGOTIATION);
    /* Do not trust SHA-1 signed leaf/intermediate certificates. */
    br_x509_minimal_set_hash(&x509, br_sha1_ID, NULL);
    br_x509_minimal_set_time(&x509, days, seconds);
    br_ssl_engine_set_buffer(&client.eng, iobuf, sizeof iobuf, 1);
    br_ssl_engine_inject_entropy(&client.eng, seed, seed_len);
    /* Nonempty hostname is mandatory: sets both SNI and X.509 name matching. */
    if (!br_ssl_client_reset(&client, hostname, 0)) goto done;
    br_sslio_init(&io, &client.eng, read_cb, ctx, write_cb, ctx);
    if (br_sslio_write_all(&io, request, request_len) < 0 ||
        br_sslio_flush(&io) < 0) {
        rc = tls_error(0);
        goto done;
    }
    while (n < capacity) {
        int r = br_sslio_read(&io, (unsigned char *)response+n, capacity-n);
        if (r < 0) {
            /* BearSSL reports a peer close_notify as end of stream with no
             * engine error. Raw TCP EOF/timeout is BR_ERR_IO, not success. */
            if (br_ssl_engine_last_error(&client.eng) != 0) {
                rc = tls_error(1);
                goto done;
            }
            if (!n || framing != 2) { rc = TLS_ERR_TRANSFER; goto done; }
            rc = TLS_OK;
            goto done;
        }
        if (r == 0) { rc = TLS_ERR_TRANSFER; goto done; }
        n += (unsigned)r;
        framing = hf_parse(&frame, (const unsigned char *)response, n);
        if (framing < 0) { rc = TLS_ERR_TRANSFER; goto done; }
        /* Every byte was authenticated by BearSSL. A complete HTTP length or
         * terminal chunk proves the message boundary independently of TCP EOF. */
        if (framing == 1) { rc = TLS_OK; goto done; }
    }
    /* The caller accepts a deliberately bounded authenticated prefix. */
    *flags = 1; /* KNET_F_TRUNC */
    rc = TLS_OK;
done:
    if (rc == TLS_OK) *got = n;
    else {
        wipe(response, n);
        *flags = 0;
    }
    wipe(&client, sizeof client);
    wipe(&x509, sizeof x509);
    wipe(iobuf, sizeof iobuf);
    return rc;
}
