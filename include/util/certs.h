#ifndef CERTS_H
#define CERTS_H

// This is the embedded root CA certificate for api.energiegedrag.nl.
extern const char isrg_root_pem_start[] asm("_binary_isrg_root_pem_start");
extern const char isrg_root_pem_end[] asm("_binary_isrg_root_pem_end");

// This is the embedded root CA certificate for api.github.com.
extern const char github_root_pem_start[] asm("_binary_github_root_pem_start");
extern const char github_root_pem_end[] asm("_binary_github_root_pem_end");

// Which roots an HTTPS request trusts (TODO #crtbundle). With the ESP-IDF certificate bundle
// (CONFIG_MBEDTLS_CERTIFICATE_BUNDLE, on by default; a device firmware picks the common set with
// CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN) uploads and OTA keep working when a server moves to another root
// certificate, as Let's Encrypt and GitHub do from time to time. Without it the one pinned root above is used, which the
// device firmware still embeds (board_build.embed_txtfiles).
#include <sdkconfig.h>
#include <esp_http_client.h>
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include <esp_crt_bundle.h>
#endif

static inline void UseTrustedRoots(esp_http_client_config_t *config, const char *pinnedPem)
{
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    (void)pinnedPem;
    config->crt_bundle_attach = esp_crt_bundle_attach;
#else
    config->cert_pem = pinnedPem;
#endif
}

#endif // CERTS_H
