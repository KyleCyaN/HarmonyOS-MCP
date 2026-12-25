# HarmonyOS-MCP

[中文说明](README.zh-CN.md)

[![HarmonyOS-MCP builds, operates and tests the app Kairos](Docs/Demo/kairos-demo.gif)](Docs/Demo/kairos-demo.mp4)

The server builds, operates and tests the example app Kairos on the emulator. Click the picture for the full video.

A local MCP server that lets an AI assistant develop and test HarmonyOS NEXT apps on Windows: create and build projects, run emulators, install and operate apps, read logs, run tests, search the official documents and check translations.

It is one native program without further dependencies. It speaks the Model Context Protocol over stdin and stdout and uses the tools of an installed DevEco Studio.

## Requirements

- Windows 10 or 11, 64 bit
- DevEco Studio with its HarmonyOS SDK (tested with 26.0.1)
- For emulators: a downloaded system image, accepted emulator license and the Windows virtualization features. `env_doctor` tells what is missing.

Phones, tablets and computers (2in1) are supported. So far the server was tested on the computer emulator with HarmonyOS 7.0; phones and real devices were not tested yet.

## Setup

1. Unpack the package, for example to `D:\Tools\harmonyos-mcp`.
2. Copy `Examples\Configuration\harmonyos-mcp.json` next to the program and enter your directories.
3. Register the server in your MCP client.

Claude Code:

```powershell
claude mcp add --scope user harmonyos -- D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Other clients that read a JSON file with `mcpServers` can use the content of `Examples\Configuration\claude-code.mcp.json`.

4. Ask the assistant to run `env_doctor`.

## Configuration

Set at least `projectRoots` and `cacheRoot`; the other entries are optional. The file is given with `--config` or with the variable `HARMONY_MCP_CONFIG`. An entry of the file wins over its variable.

| Entry | Variable | Meaning |
|---|---|---|
| `devecoHome` | `HARMONY_MCP_DEVECO_HOME` | Directory of DevEco Studio. Default: found in the registry. |
| `projectRoots` | `HARMONY_MCP_PROJECT_ROOTS` (separated by `;`) | Local files are read and written only inside these directories and `cacheRoot`. Default: the directory in which the server starts. |
| `cacheRoot` | `HARMONY_MCP_CACHE_ROOT` | Directory for the caches of ohpm and hvigor. Without it, projects cannot be built unless `allowSystemDrive` is `true`. |
| `emulatorImageRoot` | `HARMONY_MCP_IMAGE_ROOT` | Directory that contains `system-image`. Default: the setting of DevEco Studio. |
| `emulatorInstancePath` | `HARMONY_MCP_INSTANCE_PATH` | Directory of the emulators. Default: the setting of DevEco Studio. |
| `allowSystemDrive` | | `true` allows files, caches, images and emulators on the Windows drive. Default `false`. |
| `allowDeviceShell` | | `true` turns the tool `device_shell` on. Default `false`. |

## Tools

| Area | Tools |
|---|---|
| Environment | `env_doctor`, `job_status` |
| Emulators | `emulator_list`, `emulator_create`, `emulator_start`, `emulator_stop`, `emulator_delete`, `emulator_image_install`, `emulator_simulate` |
| Devices | `device_list`, `device_connect`, `device_info`, `device_file`, `device_forward`, `device_shell` |
| Projects | `project_create`, `project_info`, `project_deps`, `project_build`, `project_clean`, `project_lint` |
| Apps | `app_run`, `app_install`, `app_uninstall`, `app_launch`, `app_stop`, `app_info` |
| User interface | `ui_tree`, `ui_screenshot`, `ui_action`, `ui_wait` |
| Diagnosis | `log_read`, `crash_read`, `perf_snapshot` |
| Tests | `test_run` |
| Documents | `docs_search`, `docs_read` |
| Translations | `i18n_check`, `i18n_screenshots` |

Work that takes long, such as a build, returns a `jobId`. `job_status` waits for it, shows its result or cancels it.

## Example

`Examples\HelloHarmony` is a small app with tests and three languages. Copy it into one of your project directories and ask the assistant, for example:

- "Run the local tests of HelloHarmony."
- "Start an emulator, run HelloHarmony on it, click Add twice and show me a picture."
- "Run the device tests of HelloHarmony."
- "Are translations missing in HelloHarmony?"

`Examples\Kairos` is the app from the video: a task board with drag and drop, a focus timer, statistics and a dark theme. Its texts are Chinese.

## Safety

- Deleting an emulator, removing an app and downloading an image need `confirm=true`.
- `device_shell` is off by default.
- `docs_search` and `docs_read` send the query and the document name to a server of Huawei. The other tools talk only to local programs and to connected devices; ohpm and the image download use the servers that are set in DevEco Studio.

## Good to know

- With `cacheRoot` set, the `.ohpmrc` of your user directory is not read. Put settings for a private registry into the `.ohpmrc` of the project.
- Paths on the device may contain only ASCII characters. Local paths may contain any characters.
- Unsigned apps can be installed on emulators only. A real device needs a signing configuration in the project.
- Some seconds after the first start of an app the system may ask whether to add it to the home screen. The question covers the app; answer it with `ui_action`.
- When text is entered for the first time, the keyboard of the system may show its own terms. The server never accepts terms for you.
- `perf_snapshot` counts frames only while the screen changes. The computer emulator reports no frames; measure them on a real device.
- Huawei offers emulator images only in some regions.

## Build from source

Visual Studio 2022 with the C++ tools, CMake 3.25 or newer and Ninja are needed. In a developer command prompt for x64:

```powershell
cmake --preset release
cmake --build --preset release
ctest --preset release
cpack --config build/release/CPackConfig.cmake
```

The program is `build\release\harmonyos-mcp.exe`, the package is in `build\release\Package`.

## Contributors

- [KyleCyaN](https://github.com/KyleCyaN)
- [xinhe2007](https://github.com/xinhe2007)

## License

Copyright (c) 2026 KyleCyaN

HarmonyOS-MCP is licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`).
