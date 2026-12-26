# Changelog

[中文更新日志](CHANGELOG.zh-CN.md) · [Upgrade instructions](RELEASE_NOTES.md)

## v0.2.2

- Reuse an isolated worker and bitmap buffers for each local emulator capture job. Overlap sampling with at most one outstanding frame write.
- Try Windows Graphics Capture for eligible high-frequency jobs and record the actual backend on each BMP entry in `manifest.json`. Keep `PrintWindow` for fresh client-area snapshots.
- Bound waits around the last sample under load and check window identity and dimensions throughout capture. Only completed frame writes enter the manifest.
- Refresh the Kairos demo with a lightweight GIF and a 4K video covering the eight window and mouse tools introduced in v0.2.0.
- Serialize unit test executables in the same Windows session to prevent concurrent builds from competing for test devices.

## v0.2.1

- Check that application windows are stable before multilingual capture. Wait 8 seconds by default and allow one verified relaunch per language.
- Retry empty UI exports twice at most and improve first-launch guidance.
- Distinguish image download and extraction failures. Retry selected transfer interruptions up to twice in a fresh image store.
- Reuse a date object in the Kairos 14-day statistics view.

## v0.2.0

### Added

- Added eight tools for window discovery, waiting, tracing, frame capture, mouse dragging and individual pointer events. The server now registers 47 tools.
- Added frame manifests and timing information for inspecting completed captures.
- Added bilingual Kairos resources and regression tests for saved data, device selection, background jobs and window input.

### Changed

- Automatic selection requires an unambiguous target. Omit optional selectors instead of sending empty values.
- The server checks app details, device command outcomes and process ownership before reporting results. Restart requests resolve the entry point before stopping the app.
- Builds and device tests check package provenance and test report completeness. Long jobs expose completion, cancellation or failure through `job_status`.

### Fixed

- Prevented application-scoped reads from returning unverified process logs or controls from a different window.
- Preserved usable job summaries for oversized replies. Kept completed frames when the final capture uses up the sampling budget.
- Improved handling of interrupted transfers, stale build outputs, incomplete test reports and document pagination.
- Fixed focus checks during text entry, mouse cleanup after interrupted gestures and restoration checks for multilingual screenshots.
- Protected Kairos records against identifier reuse and overlapping saves. The focus timer retains subsecond precision when paused and uses elapsed time across wall-clock changes.

## v0.1.0

Initial Windows release with 39 MCP tools for projects, emulators, devices, apps, UI automation, diagnostics, tests, documentation and localization.
