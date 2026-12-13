# Contributing

Thanks for helping! Bug reports and pull requests are welcome.

- Open an issue first for larger changes.
- Keep the C style of the surrounding code (`.clang-format` is provided as a guide, do not reformat unrelated code).
- Run the host tests before sending a PR (see `host_test/README.md`); add a test for protocol/filter changes.
- Make sure `examples/basic` still builds: `cd examples/basic && idf.py set-target esp32 && idf.py build`.
- Describe user-visible changes in `CHANGELOG.md` under `[Unreleased]`.
- Use [Conventional Commit](https://www.conventionalcommits.org/) style messages (`feat:`, `fix:`, `docs:` ...).

Releases: bump `version` in `idf_component.yml`, update the changelog and push a tag `vX.Y.Z`; the
`upload-component` workflow publishes it to the ESP Component Registry.
