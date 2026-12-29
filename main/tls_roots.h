// TLS roots of the app: the PEM roots of the 'certs' partition (the same copy the loader uses, tools/bridge/main/certs.c),
// handed to ESP-IDF's esp_crt_bundle at run time. The image itself carries no roots (empty bundle, sdkconfig.defaults).
#pragma once
#include <stdbool.h>
#include <stddef.h>

// once at boot, before any https: reads the partition, builds the bundle, frees the PEM. Returns the number of roots (0 = none)
int tls_roots_init(void);
// after the app wrote new roots into the partition (fwupdate.c certs_update); the old table stays allocated (a handshake
// in another task may still read it): a few KB once per certs change
void tls_roots_reload(void);
// roots loaded: https is possible at all
bool tls_roots_ok(void);
// text for a failed https connect: "no TLS roots ..." / "untrusted TLS certificate ..." / NULL (not a certificate problem).
// tls_code = mbedTLS error, tls_flags = x509 verify flags (esp_http_client_get_and_clear_last_tls_error)
const char *tls_roots_why(int tls_code, int tls_flags);
