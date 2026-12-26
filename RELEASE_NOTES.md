# HarmonyOS-MCP v0.2.2

[中文发行说明](RELEASE_NOTES.zh-CN.md) · [Changelog](CHANGELOG.md) · [Setup](README.md#setup)

This release improves `frame_capture` during concurrent dragging and window tracing. All 47 MCP tools are still available. Existing configurations work without migration.

## Capturing a moving window

- With `source="emulator"`, each job reuses one isolated worker and its bitmap buffers. Sampling can proceed while the previous frame is being written. The manifest lists a frame only after its write succeeds.
- On supported systems, jobs with `durationMs >= 1000`, `intervalMs <= 33` and `maxFrames >= 8` can use Windows Graphics Capture. Windows may show a capture border. When no suitable fresh graphics frame is available, the worker can request a new client-area snapshot with `PrintWindow`. Each BMP entry identifies the path used in `backend` (`graphics` or `printWindow`).
- Short deadlines under load are handled more carefully. A job can finish with its completed frames when the remaining sampling budget expires. A changed owner, a resized or minimized window, or a write failure still stops sampling. The server never switches to desktop capture.
- Device screenshots remain the default and use JPEG. Local emulator capture uses 32-bit BMP files and stops at 768 MiB or the configured frame limit, whichever comes first.

Try `durationMs=2400`, `intervalMs=16` and `waitSeconds=0` with a visible emulator. Keep the connection open, issue the drag and check `job_status`. Use `1000 × count / elapsedMs` to estimate throughput. A requested interval does not guarantee a frame rate. Rendering, window size and disk speed all affect the result.

## Kairos demo

[Watch the 4K video](Docs/Demo/kairos-demo.mp4) · [Lightweight GIF](Docs/Demo/kairos-demo.gif) · [Recording details](Docs/Demo/README.md)

The demo covers the eight window and mouse tools introduced in v0.2.0. It uses the pre-release capture implementation on a real HarmonyOS emulator. The 4K video runs at 23.97 FPS. A separate 4K GIF is available for presentations.

## Upgrade from v0.2.1

1. Verify `harmonyos-mcp-0.2.2-windows-x64.zip` against `SHA256SUMS.txt`. To build locally, use `harmonyos-mcp-0.2.2-source.zip`.
2. Stop the previous server. Extract the ZIP to a fresh folder, point your MCP client to the new executable and retain your existing `--config` argument.
3. Check that `harmonyos-mcp.exe --version` reports 0.2.2, that `tools/list` returns 47 tools and that `env_doctor` detects DevEco Studio and the HarmonyOS SDK.

The server requires 64-bit Windows and a compatible DevEco Studio installation. The included examples build unsigned debug packages for emulators. Physical devices require signing.
