# xyzroe component dependencies

XZG pulls its own ESP-IDF components from git (`main/idf_component.yml`):

```
xzg_radio_component ──> xzg_zigbee_coordinator ──> XZG
        └──────────────────────────────────────────┘   (XZG also pins radio directly)
xzg_ble_component, xzg_ir_component, xzg_automation_component ──> XZG
```

## Exact refs only

The ESP component manager accepts only an exact git ref (tag, branch or commit) for a git dependency, no semver range.
"Not lower than" therefore cannot be written into the manifest. Rule: **a requirer asks for exactly the version it was built and
tested with, and XZG pins the same version of that sibling.** When the coordinator requires radio `v0.10.0` while XZG pins
`v0.11.0`, the coordinator is behind and must be released with the new radio pin.

## Checks

- `tools/test/deps_consistency_test.py` (PR CI, job *release tools tests*; run locally with `--online`):
  1. every xyzroe git pin in `main/idf_component.yml` matches the commit in `dependencies.lock`
     (tags are resolved with `git ls-remote` when `--online`; commit pins are compared offline);
  2. a component in the lock that requires a sibling xyzroe component asks for the same version XZG pins
     (older requirer = release it with the new pin; newer requirer = bump XZG's pin);
  3. no `TEMP` marker in `main/idf_component.yml`.
  `--self-test` runs the negative cases on built-in samples.
- `.github/workflows/deps-check.yml` (weekly, Monday, and manual): `tools/release/deps_behind.py --issue` compares the pins
  with the latest releases of the components and opens/updates one issue *Dependencies behind* (closed again once
  everything is current). Dry run: `python3 tools/release/deps_behind.py`.

## Changing a pin (the lock procedure)

The build keeps the old commit silently if only the manifest is changed. For component `<name>`:

1. Edit `version:` in `main/idf_component.yml`.
2. Delete the `xyzroe/<name>` entry in `dependencies.lock` **and** in every `build-<variant>/dependencies.lock`
   (`tools/build_variant.sh` copies the tracked lock into the build dir once and then uses that copy).
3. Delete `managed_components/xyzroe__<name>`.
4. Build (`tools/build_variant.sh esp32-4mb`, `esp32-16mb`, ...) and verify in the log / `build-<variant>/dependencies.lock`
   that the new commit was fetched.
5. Copy only the changed entry back into the tracked `dependencies.lock` (keep `manifest_hash` from the build copy).
6. `python3 tools/test/deps_consistency_test.py --online` must pass.

## Release order for a change that spans repos

1. Component PR merged (e.g. xzg_radio_component), then its release (`chore: release X.Y.Z` + tag `vX.Y.Z`).
2. Consumers in the same work item: coordinator `fix(deps)` pin bump -> coordinator release -> XZG pin bump(s).
3. Temporary commit pins during development carry a `TEMP` comment and must be gone before the merge (CI fails on them).
