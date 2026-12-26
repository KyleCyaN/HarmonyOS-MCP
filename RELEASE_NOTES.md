# HarmonyOS-MCP v0.2.1

[中文发行说明](RELEASE_NOTES.zh-CN.md) · [Changelog](CHANGELOG.md) · [Setup](README.md#setup)

This maintenance release keeps all 47 MCP tools. It improves first-launch UI reads, multilingual screenshots and diagnostics for emulator image downloads.

## Changes

- `i18n_screenshots` now waits at least 8 seconds by default after launching the app, up from 3. It checks for a stable target window before capture. If the window is missing and the app has exited, it can relaunch the same entry point once per language. A successful picture from this recovery includes `relaunched: true`. Window ownership, occlusion checks and locale restoration remain in force.
- `ui_tree` can request up to two more exports after an empty first layout. A malformed export still fails. If a system dialog covers the app, inspect the unfiltered control tree and identify the prompt before acting.
- `emulator_image_install` distinguishes transfer errors from extraction errors. After confirmation it can retry an interrupted transfer up to twice in a fresh, explicitly configured image store if no files remain. It skips the retry for certificate verification failures, regional restrictions and stores containing files. Check `attempts` and, when present, `retryReason` or `reason`.
- The Kairos example reuses a date object when generating labels for the 14-day chart.

## Upgrade from v0.2.0

1. Download `harmonyos-mcp-0.2.1-windows-x64.zip` and verify its SHA-256 against `SHA256SUMS.txt`. The corresponding source archive is `harmonyos-mcp-0.2.1-source.zip`.
2. Stop the old server, extract the ZIP to a new directory and keep your own configuration. Point the MCP client to the new executable and retain its `--config` argument.
3. Verify that `harmonyos-mcp.exe --version` reports 0.2.1 and that `tools/list` returns 47 tools. Use `env_doctor` to check your installation of DevEco Studio and the HarmonyOS SDK.

A multilingual run can outlast the initial response window. For a running job, keep the MCP session open and poll `job_status` until the job reaches a terminal state. `settleSeconds` controls the per-launch delay. `waitSeconds` controls how long a call waits for a result. Use a new output directory for each run.

Windows x64, DevEco Studio and a compatible HarmonyOS SDK are required. The included examples produce unsigned debug packages for emulators. Physical devices require a signing configuration.
