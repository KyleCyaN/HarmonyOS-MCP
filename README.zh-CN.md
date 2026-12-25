# HarmonyOS-MCP

[English](README.md)

[![HarmonyOS-MCP 构建、操作并测试示例应用 Kairos](Docs/Demo/kairos-demo.gif)](Docs/Demo/kairos-demo.mp4)

服务器在模拟器上构建、操作并测试示例应用 Kairos。点击图片观看完整视频。

一个本地 MCP 服务，让 AI 助手在 Windows 上开发和测试 HarmonyOS NEXT 应用：创建和构建工程、运行模拟器、安装和操作应用、读取日志、运行测试、查询官方文档、检查多语言翻译。

它是一个不依赖其他组件的原生程序，通过标准输入输出使用 MCP 协议，并调用本机 DevEco Studio 自带的工具。

## 使用条件

- 64 位 Windows 10 或 11
- DevEco Studio 及其 HarmonyOS SDK（已用 26.0.1 测试）
- 使用模拟器时：已下载的系统镜像、已同意的模拟器协议，以及 Windows 虚拟化功能。缺什么可以用 `env_doctor` 查看。

支持手机、平板和电脑（2in1）。目前只在 HarmonyOS 7.0 的电脑模拟器上实测过，手机和真机还没有实测。

## 安装

1. 解压安装包，例如放到 `D:\Tools\harmonyos-mcp`。
2. 把 `Examples\Configuration\harmonyos-mcp.json` 复制到程序旁边，填入自己的目录。
3. 在 MCP 客户端里登记这个服务。

Claude Code：

```powershell
claude mcp add --scope user harmonyos -- D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

其他使用 `mcpServers` JSON 文件的客户端，可以参考 `Examples\Configuration\claude-code.mcp.json`。

4. 让助手运行 `env_doctor`。

## 配置

至少要设置 `projectRoots` 和 `cacheRoot`，其他配置项可以省略。配置文件用 `--config` 或环境变量 `HARMONY_MCP_CONFIG` 指定。同一项同时写在文件和环境变量里时，以文件为准。

| 配置项 | 环境变量 | 含义 |
|---|---|---|
| `devecoHome` | `HARMONY_MCP_DEVECO_HOME` | DevEco Studio 所在目录。默认从注册表查找。 |
| `projectRoots` | `HARMONY_MCP_PROJECT_ROOTS`（用 `;` 分隔） | 只读写这些目录和 `cacheRoot` 里的本机文件。默认是服务启动时所在的目录。 |
| `cacheRoot` | `HARMONY_MCP_CACHE_ROOT` | ohpm 和 hvigor 的缓存目录。不设置时不能构建工程，除非把 `allowSystemDrive` 设为 `true`。 |
| `emulatorImageRoot` | `HARMONY_MCP_IMAGE_ROOT` | 包含 `system-image` 的目录。默认使用 DevEco Studio 的设置。 |
| `emulatorInstancePath` | `HARMONY_MCP_INSTANCE_PATH` | 模拟器所在目录。默认使用 DevEco Studio 的设置。 |
| `allowSystemDrive` | | 设为 `true` 才允许把文件、缓存、镜像和模拟器写到系统盘。默认 `false`。 |
| `allowDeviceShell` | | 设为 `true` 才能使用 `device_shell`。默认 `false`。 |

## 工具

| 类别 | 工具 |
|---|---|
| 环境 | `env_doctor`、`job_status` |
| 模拟器 | `emulator_list`、`emulator_create`、`emulator_start`、`emulator_stop`、`emulator_delete`、`emulator_image_install`、`emulator_simulate` |
| 设备 | `device_list`、`device_connect`、`device_info`、`device_file`、`device_forward`、`device_shell` |
| 工程 | `project_create`、`project_info`、`project_deps`、`project_build`、`project_clean`、`project_lint` |
| 应用 | `app_run`、`app_install`、`app_uninstall`、`app_launch`、`app_stop`、`app_info` |
| 界面 | `ui_tree`、`ui_screenshot`、`ui_action`、`ui_wait` |
| 诊断 | `log_read`、`crash_read`、`perf_snapshot` |
| 测试 | `test_run` |
| 文档 | `docs_search`、`docs_read` |
| 多语言 | `i18n_check`、`i18n_screenshots` |

构建等耗时较长的操作会返回 `jobId`，用 `job_status` 等待、查看结果或取消。

## 示例

`Examples\HelloHarmony` 是一个带测试和三种语言的小应用。把它复制到你的工程目录，然后可以这样对助手说：

- “运行 HelloHarmony 的本地测试。”
- “启动模拟器，运行 HelloHarmony，点两次增加按钮，给我看截图。”
- “运行 HelloHarmony 的设备测试。”
- “HelloHarmony 有没有漏翻译的文字？”

`Examples\Kairos` 是视频中的应用：支持拖拽的任务看板、专注时钟、统计图表和深色主题，界面为中文。

## 安全

- 删除模拟器、卸载应用、下载镜像都必须带 `confirm=true`。
- `device_shell` 默认关闭。
- `docs_search` 和 `docs_read` 会把搜索词和文档名发给华为的服务器。其他工具只与本机程序和已连接的设备通信；ohpm 和镜像下载使用 DevEco Studio 中设置的服务器。

## 注意事项

- 设置 `cacheRoot` 后，不会读取用户目录里的 `.ohpmrc`。私有仓库的设置请写在工程自己的 `.ohpmrc` 里。
- 设备上的路径只能使用英文等 ASCII 字符，本机路径没有这个限制。
- 未签名的应用只能装到模拟器。装到真机需要在工程里配置签名。
- 应用首次启动几秒后，系统可能会问是否添加到桌面。这个窗口会盖住应用，可以用 `ui_action` 回答。
- 第一次输入文字时，系统输入法可能会显示自己的条款。本服务不会替你接受任何条款。
- `perf_snapshot` 只在画面变化时统计帧率。电脑模拟器不提供帧率，请在真机上测量。
- 华为只在部分地区提供模拟器镜像。

## 从源码构建

需要带 C++ 工具的 Visual Studio 2022、CMake 3.25 或更高版本，以及 Ninja。在 x64 开发者命令行中运行：

```powershell
cmake --preset release
cmake --build --preset release
ctest --preset release
cpack --config build/release/CPackConfig.cmake
```

程序是 `build\release\harmonyos-mcp.exe`，安装包在 `build\release\Package`。

## 贡献者

- [KyleCyaN](https://github.com/KyleCyaN)
- [xinhe2007](https://github.com/xinhe2007)

## 许可证

Copyright (c) 2026 KyleCyaN

HarmonyOS-MCP 采用 [GNU 通用公共许可证第 3 版](LICENSE)（仅限第 3 版，`GPL-3.0-only`）。
