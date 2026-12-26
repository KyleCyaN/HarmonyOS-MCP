# HarmonyOS-MCP v0.2.0

[中文发行说明](RELEASE_NOTES.zh-CN.md) · [Changelog](CHANGELOG.md) · [Setup](README.md#setup)

HarmonyOS-MCP now exposes **47 tools**, up from 39 in v0.1.0. Eight new tools let an MCP client follow windows, record frames and drive the mouse on a HarmonyOS computer emulator.

## What you can do

| Goal | Tools |
| --- | --- |
| Find a window and wait for focus or a stable position | `window_list`, `window_wait` |
| Compare window movement with recorded frames | `window_trace`, `frame_capture` |
| Drag an application window in a single gesture | `mouse_drag` |
| Control individual button and pointer events | `mouse_down`, `mouse_move`, `mouse_up` |

For example, find your app with `window_list`, start a trace, drag the title bar with `mouse_drag`, then use `window_wait` to check the new bounds. A background job returns a `jobId`. Retrieve the terminal result with `job_status` before evaluating the trace.

## Upgrading from v0.1.0

1. Choose `harmonyos-mcp-0.2.0-windows-x64.zip` for Windows or `harmonyos-mcp-0.2.0-source.zip` to build the server yourself. Compare the download's SHA-256 with its entry in `SHA256SUMS.txt`.
2. Stop the old server and extract the Windows ZIP into a new directory. Keep your existing configuration separate from the sample files.
3. Point the MCP client at the new executable and keep its `--config` path. Restart the client and confirm that `--version` reports 0.2.0, `tools/list` returns 47 tools and `env_doctor` finds your SDK.

In PowerShell, run these commands from the download directory and the extracted program directory respectively.

```powershell
Get-FileHash -Algorithm SHA256 .\harmonyos-mcp-0.2.0-windows-x64.zip
```

```powershell
.\harmonyos-mcp.exe --version
```

## Behavior to check in existing clients

- Omit optional `device` and `project` fields when using automatic selection. Empty strings are rejected. Specify the device when several are connected.
- A scoped log or UI request can fail if the target changes or another window blocks it. Refresh the device list or control tree before retrying. Read an editor's current value before repeating a failed input.
- Large job responses can include `truncated: true`. Capture frequency depends on device speed. Check the actual frame count, manifest and `missedIntervals`.
- The server keeps `device_shell` disabled by default. Use dedicated project and cache directories. Review the [configuration](README.md#configuration) before enabling write operations.

## Compatibility

Windows x64 with DevEco Studio and the HarmonyOS SDK is required. Validation targets DevEco Studio 26.0.1 and a HarmonyOS 7.0 2in1 emulator (API 26). The examples use unsigned debug packages for the emulator. Physical devices need a signing configuration. This validation does not cover physical devices or all SDK versions. Emulator images are obtained separately through the vendor's installer and are subject to its network and availability requirements.
