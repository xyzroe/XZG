# XZG_esp-idf

ESP-IDF v6.1 (plain C) port of the [XZG](https://github.com/xyzroe/XZG) Zigbee / serial gateway firmware. Work in progress.

- Build, environment, layout: [AGENTS.md](AGENTS.md)
- Port status and remaining work: [docs/PORT_SCOPE.md](docs/PORT_SCOPE.md)
- Test hardware and procedures: [docs/TESTBENCH.md](docs/TESTBENCH.md)

```bash
arch -arm64 /bin/bash -c '. tools/idf_env.sh && idf.py build'
```
