# host_test

Native unit and integration tests; no ESP-IDF needed, only a C compiler (OpenSSL for the server and Noise tests, `SSL=<prefix>` overrides the default `/opt/local`).

From the component root:

```sh
make -f host_test/Makefile.filter test   # advert filter
make -f host_test/Makefile.frame test    # framing
```

From this directory:

```sh
make test                      # protobuf codec
make -f Makefile.msgs test     # API messages vs golden vectors (gen_golden.py regenerates golden.h)
make -f Makefile.noise test    # Noise handshake against a noiseprotocol client
make -f Makefile.server asan   # API server with a fake GATT backend (used by ../py_test)
```
