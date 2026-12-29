#!/usr/bin/env python3
"""The app image carries no TLS roots (they come from the 'certs' partition at boot, main/tls_roots.c).
Usage: IDF_PATH=... python3 tools/test/app_roots_test.py build-esp32-4mb [more build dirs]
Checks per build dir: sdkconfig has no default bundle, the generated x509_crt_bundle is 0 bytes, and no public key of any
root of ESP-IDF's full bundle (cacrt_all.pem) or of the certs partition (tools/bridge/certs/loader_roots.pem) is in the
app .bin. Needs the 'cryptography' module (part of the ESP-IDF Python environment)."""
import glob, os, re, sys, warnings
warnings.simplefilter("ignore")
from cryptography import x509
from cryptography.hazmat.primitives import serialization

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def keys(pem_path):
    data = open(pem_path, "rb").read()
    out = []
    for blk in data.split(b"-----END CERTIFICATE-----")[:-1]:
        c = x509.load_pem_x509_certificate(blk[blk.index(b"-----BEGIN"):] + b"-----END CERTIFICATE-----\n")
        out.append((c.subject.rfc4514_string()[:60], c.public_key().public_bytes(
            serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)))
    return out


def main(dirs):
    idf = os.environ.get("IDF_PATH")
    if not idf or not dirs:
        sys.exit(__doc__)
    roots = keys(os.path.join(idf, "components/mbedtls/esp_crt_bundle/cacrt_all.pem"))
    roots += keys(os.path.join(ROOT, "tools/bridge/certs/loader_roots.pem"))
    fails = 0
    for d in dirs:
        cfg = open(os.path.join(d, "sdkconfig")).read()
        bad_cfg = [k for k in ("CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_FULL=y", "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN=y")
                   if k in cfg]
        bundles = glob.glob(os.path.join(d, "esp-idf/mbedtls/x509_crt_bundle"))
        bsize = [os.path.getsize(b) for b in bundles]
        apps = [p for p in glob.glob(os.path.join(d, "*.bin")) if os.path.basename(p) not in ("littlefs.bin", "ota_data_initial.bin")]
        img = b"".join(open(p, "rb").read() for p in apps)
        found = [n for n, k in roots if k in img]
        pem = re.search(rb"-----BEGIN CERTIFICATE-----\s*MII", img) is not None  # a PEM body; the bare marker is mbedTLS parser text
        ok = not bad_cfg and (bundles or "loader" in d) and not any(bsize) and apps and not found and not pem
        fails += not ok
        print("%s %s: bundle %s B, %d roots checked in %s%s%s%s" % ("ok  " if ok else "FAIL", d, bsize, len(roots),
              ",".join(os.path.basename(a) for a in apps), " config: %s" % bad_cfg if bad_cfg else "",
              " roots in image: %s" % found[:5] if found else "", " PEM text in image" if pem else ""))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main(sys.argv[1:])
