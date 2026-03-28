/**
 * tls_wrapper.h — mbedTLS TLS 1.3 wrapper for MyVH
 *
 * Provides a transparent read/write interface that can be used as a
 * drop-in replacement for myvh_recv_all / myvh_send_all when TLS is
 * enabled.
 *
 * Server usage:
 *   tls_ctx_t *ctx = tls_server_accept(sock, cert_pem, key_pem, ca_pem);
 *   tls_recv(ctx, buf, len);
 *   tls_send(ctx, buf, len);
 *   tls_free(ctx);
 *
 * Client usage:
 *   tls_ctx_t *ctx = tls_client_connect(sock, ca_pem, server_hostname);
 *   ...
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef MYVH_ENABLE_TLS
#   include <mbedtls/ssl.h>
#   include <mbedtls/net_sockets.h>
#   include <mbedtls/entropy.h>
#   include <mbedtls/ctr_drbg.h>
#   include <mbedtls/x509_crt.h>
#   include <mbedtls/pk.h>
#   include <mbedtls/error.h>
#endif

typedef struct tls_ctx tls_ctx_t;

/**
 * Create a TLS server context and perform the handshake.
 *
 * @param sock          Already-connected socket (raw TCP)
 * @param cert_pem      Path to server PEM certificate
 * @param key_pem       Path to server private key PEM
 * @param ca_pem        Path to CA certificate PEM (for client auth, or NULL)
 * @return ctx on success, NULL on failure
 */
tls_ctx_t *tls_server_accept(int         sock,
                              const char *cert_pem,
                              const char *key_pem,
                              const char *ca_pem);

/**
 * Create a TLS client context and perform the handshake.
 *
 * @param sock          Already-connected socket (raw TCP)
 * @param ca_pem        Path to CA certificate PEM to verify server cert
 * @param server_name   Server hostname (used for SNI + certificate validation)
 * @return ctx on success, NULL on failure
 */
tls_ctx_t *tls_client_connect(int         sock,
                               const char *ca_pem,
                               const char *server_name);

/**
 * Receive exactly 'len' bytes (TLS decrypted).
 * Returns 0 on success, -1 on error.
 */
int tls_recv(tls_ctx_t *ctx, void *buf, size_t len);

/**
 * Send exactly 'len' bytes (TLS encrypted).
 * Returns 0 on success, -1 on error.
 */
int tls_send(tls_ctx_t *ctx, const void *buf, size_t len);

/** Free a TLS context (sends TLS close_notify). */
void tls_free(tls_ctx_t *ctx);

/** Return a human-readable mbedTLS error string. */
void tls_strerror(int err, char *buf, size_t buflen);

#ifdef __cplusplus
}
#endif
