# Contributing

- Open an issue before larger changes.
- Use Conventional Commit messages (`feat:`, `fix:`, `docs:`, `refactor:`, `test:`, `chore:`).
- The component must not depend on the application: no includes from the host project, integration only through `include/`.
- Run the host tests before sending a change: `sh host_test/run.sh`. Add a test for new logic that does not need hardware. Library/CI changes: `host_test/run_dbci.sh` and `run_libclient.sh` (need a homed-service-zigbee clone).
- Build the example: `cd examples/minimal && idf.py set-target esp32s3 && idf.py build`.
- Behaviour follows homed-service-zigbee (names of properties, actions, exposes); keep it that way unless noted.
- Contributions are licensed under the component license (GPL-3.0).
