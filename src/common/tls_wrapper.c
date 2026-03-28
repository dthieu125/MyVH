/*
 * tls_wrapper.c — mbedTLS TLS 1.3 wrapper implementation
 *
 * Falls back to a no-op stub when MYVH_ENABLE_TLS is not defined,
 * so the rest of the codebase compiles cleanly without mbedTLS.
 */
#include "tls_wrapper.h"
#include "myvh_log.h"

#include <stdlib.h>
#include <string.h>

#ifdef MYVH_ENABLE_TLS

/* ── TLS context ──────────────────────────────────────────────────────────── */
struct tls_ctx {
    mbedtls_ssl_context      ssl;
    mbedtls_ssl_config       conf;
    mbedtls_net_context      net;
    mbedtls_x509_crt         own_cert;
    mbedtls_pk_context       own_key;
    mbedtls_x509_crt         ca_cert;
    mbedtls_entropy_context  entropy;
    mbedtls_ctr_drbg_context ctr_drbg;
    int                      is_server;
};

static void tls_ctx_init(tls_ctx_t *ctx)
{
    mbedtls_ssl_init        (&ctx->ssl);
    mbedtls_ssl_config_init (&ctx->conf);
    mbedtls_net_init        (&ctx->net);
    mbedtls_x509_crt_init   (&ctx->own_cert);
    mbedtls_pk_init         (&ctx->own_key);
    mbedtls_x509_crt_init   (&ctx->ca_cert);
    mbedtls_entropy_init    (&ctx->entropy);
    mbedtls_ctr_drbg_init   (&ctx->ctr_drbg);
}

static void tls_ctx_free_internals(tls_ctx_t *ctx)
{
    mbedtls_ssl_close_notify(&ctx->ssl);
    mbedtls_ssl_free        (&ctx->ssl);
    mbedtls_ssl_config_free (&ctx->conf);
    mbedtls_net_free        (&ctx->net);
    mbedtls_x509_crt_free   (&ctx->own_cert);
    mbedtls_pk_free         (&ctx->own_key);
    mbedtls_x509_crt_free   (&ctx->ca_cert);
    mbedtls_entropy_free    (&ctx->entropy);
    mbedtls_ctr_drbg_free   (&ctx->ctr_drbg);
}

/* ── Common setup ─────────────────────────────────────────────────────────── */
static tls_ctx_t *tls_create_common(int sock,
                                    const char *cert_pem,
                                    const char *key_pem,
                                    const char *ca_pem,
                                    int endpoint, /* MBEDTLS_SSL_IS_SERVER/CLIENT */
                                    const char *server_name)
{
    tls_ctx_t *ctx = (tls_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    tls_ctx_init(ctx);
    ctx->is_server = (endpoint == MBEDTLS_SSL_IS_SERVER);

    /* Seed RNG */
    const char *pers = ctx->is_server ? "myvh_server" : "myvh_client";
    int ret = mbedtls_ctr_drbg_seed(&ctx->ctr_drbg,
                                     mbedtls_entropy_func, &ctx->entropy,
                                     (const unsigned char *)pers, strlen(pers));
    if (ret != 0) {
        char err[128]; tls_strerror(ret, err, sizeof(err));
        LOG_ERR("tls", "ctr_drbg_seed: %s", err);
        goto fail;
    }

    /* Load CA certificate */
    if (ca_pem) {
        ret = mbedtls_x509_crt_parse_file(&ctx->ca_cert, ca_pem);
        if (ret != 0) {
            char err[128]; tls_strerror(ret, err, sizeof(err));
            LOG_ERR("tls", "x509_crt_parse(ca): %s", err);
            goto fail;
        }
    }

    /* Load own certificate + key (server always needs them; client: optional) */
    if (cert_pem) {
        ret = mbedtls_x509_crt_parse_file(&ctx->own_cert, cert_pem);
        if (ret != 0) {
            char err[128]; tls_strerror(ret, err, sizeof(err));
            LOG_ERR("tls", "x509_crt_parse(own): %s", err);
            goto fail;
        }
        ret = mbedtls_pk_parse_keyfile(&ctx->own_key, key_pem, NULL,
                                       mbedtls_ctr_drbg_random,
                                       &ctx->ctr_drbg);
        if (ret != 0) {
            char err[128]; tls_strerror(ret, err, sizeof(err));
            LOG_ERR("tls", "pk_parse_keyfile: %s", err);
            goto fail;
        }
    }

    /* Configure SSL */
    ret = mbedtls_ssl_config_defaults(&ctx->conf, endpoint,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) goto fail;

    mbedtls_ssl_conf_rng(&ctx->conf,
                         mbedtls_ctr_drbg_random, &ctx->ctr_drbg);

    /* Certificate verification */
    if (ca_pem) {
        mbedtls_ssl_conf_ca_chain(&ctx->conf, &ctx->ca_cert, NULL);
        mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    } else {
        mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_NONE);
        LOG_WARN("tls", "TLS peer verification disabled (no CA provided)");
    }

    if (cert_pem) {
        ret = mbedtls_ssl_conf_own_cert(&ctx->conf,
                                        &ctx->own_cert, &ctx->own_key);
        if (ret != 0) goto fail;
    }

    /* Bind the raw socket to mbedtls_net_context */
    ctx->net.fd = sock;

    ret = mbedtls_ssl_setup(&ctx->ssl, &ctx->conf);
    if (ret != 0) goto fail;

    mbedtls_ssl_set_bio(&ctx->ssl, &ctx->net,
                        mbedtls_net_send, mbedtls_net_recv, NULL);

    /* SNI (client only) */
    if (!ctx->is_server && server_name) {
        mbedtls_ssl_set_hostname(&ctx->ssl, server_name);
    }

    /* Handshake */
    do {
        ret = mbedtls_ssl_handshake(&ctx->ssl);
    } while (ret == MBEDTLS_ERR_SSL_WANT_READ ||
             ret == MBEDTLS_ERR_SSL_WANT_WRITE);

    if (ret != 0) {
        char err[128]; tls_strerror(ret, err, sizeof(err));
        LOG_ERR("tls", "Handshake failed: %s", err);
        goto fail;
    }

    LOG_INFO("tls", "TLS handshake OK  [%s]  cipher=%s",
             ctx->is_server ? "server" : "client",
             mbedtls_ssl_get_ciphersuite(&ctx->ssl));
    return ctx;

fail:
    tls_ctx_free_internals(ctx);
    free(ctx);
    return NULL;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

tls_ctx_t *tls_server_accept(int         sock,
                              const char *cert_pem,
                              const char *key_pem,
                              const char *ca_pem)
{
    return tls_create_common(sock, cert_pem, key_pem, ca_pem,
                             MBEDTLS_SSL_IS_SERVER, NULL);
}

tls_ctx_t *tls_client_connect(int         sock,
                               const char *ca_pem,
                               const char *server_name)
{
    return tls_create_common(sock, NULL, NULL, ca_pem,
                             MBEDTLS_SSL_IS_CLIENT, server_name);
}

int tls_recv(tls_ctx_t *ctx, void *buf, size_t len)
{
    size_t  left = len;
    uint8_t *ptr = (uint8_t *)buf;
    while (left > 0) {
        int n = mbedtls_ssl_read(&ctx->ssl, ptr, left);
        if (n == MBEDTLS_ERR_SSL_WANT_READ ||
            n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n <= 0) {
            char err[128]; tls_strerror(n, err, sizeof(err));
            LOG_ERR("tls", "ssl_read: %s", err);
            return -1;
        }
        ptr  += n;
        left -= (size_t)n;
    }
    return 0;
}

int tls_send(tls_ctx_t *ctx, const void *buf, size_t len)
{
    size_t        left = len;
    const uint8_t *ptr = (const uint8_t *)buf;
    while (left > 0) {
        int n = mbedtls_ssl_write(&ctx->ssl, ptr, left);
        if (n == MBEDTLS_ERR_SSL_WANT_READ ||
            n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n <= 0) {
            char err[128]; tls_strerror(n, err, sizeof(err));
            LOG_ERR("tls", "ssl_write: %s", err);
            return -1;
        }
        ptr  += n;
        left -= (size_t)n;
    }
    return 0;
}

void tls_free(tls_ctx_t *ctx)
{
    if (!ctx) return;
    tls_ctx_free_internals(ctx);
    free(ctx);
}

void tls_strerror(int err, char *buf, size_t buflen)
{
    mbedtls_strerror(err, buf, buflen);
}

#else /* MYVH_ENABLE_TLS not defined — no-op stubs */

struct tls_ctx { int _dummy; };

tls_ctx_t *tls_server_accept(int s, const char *c, const char *k, const char *ca)
{ (void)s;(void)c;(void)k;(void)ca; return NULL; }

tls_ctx_t *tls_client_connect(int s, const char *ca, const char *sn)
{ (void)s;(void)ca;(void)sn; return NULL; }

int tls_recv(tls_ctx_t *c, void *b, size_t l) { (void)c;(void)b;(void)l; return -1; }
int tls_send(tls_ctx_t *c, const void *b, size_t l) { (void)c;(void)b;(void)l; return -1; }
void tls_free(tls_ctx_t *c) { (void)c; }
void tls_strerror(int e, char *b, size_t l)
{ (void)e; if(b&&l) b[0]='\0'; }

#endif /* MYVH_ENABLE_TLS */
