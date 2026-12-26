# HarmonyOS-MCP v0.2.0 发行说明

[English release notes](RELEASE_NOTES.md) · [更新日志](CHANGELOG.zh-CN.md) · [使用说明](README.zh-CN.md)

本版将 MCP 工具从 v0.1.0 的 39 个扩展到 **47 个**。新增的 8 个工具可以在鸿蒙电脑模拟器上跟踪窗口、采集画面并操作鼠标。

## 新功能

| 使用场景 | 工具 |
| --- | --- |
| 查找窗口，等待获得焦点或位置稳定 | `window_list`、`window_wait` |
| 比较窗口移动轨迹和采集到的画面 | `window_trace`、`frame_capture` |
| 一次完成连续拖拽 | `mouse_drag` |
| 分别控制鼠标按键与移动 | `mouse_down`、`mouse_move`、`mouse_up` |

验证应用窗口能否拖动时，可先用 `window_list` 取得窗口位置，启动轨迹采样，用 `mouse_drag` 拖动标题栏，再用 `window_wait` 确认窗口坐标。如果工具返回 `jobId`，请通过 `job_status` 读取最终结果后再判断采集是否成功。

## 从 v0.1.0 升级

1. Windows 用户下载 `harmonyos-mcp-0.2.0-windows-x64.zip`。自行编译时下载 `harmonyos-mcp-0.2.0-source.zip`。将下载文件的 SHA-256 与 `SHA256SUMS.txt` 中对应的值逐位比对。
2. 停止旧服务，将 Windows 安装包解压到新目录。保留已有配置文件，避免用示例配置覆盖个人设置。
3. 将 MCP 客户端的程序路径指向新的可执行文件，保留原有的 `--config` 路径。重启客户端，确认程序版本为 0.2.0，`tools/list` 返回 47 个工具，`env_doctor` 能找到 SDK。

在下载目录中用 PowerShell 计算文件哈希。

```powershell
Get-FileHash -Algorithm SHA256 .\harmonyos-mcp-0.2.0-windows-x64.zip
```

在解压后的程序目录中查看版本。

```powershell
.\harmonyos-mcp.exe --version
```

## 现有客户端需要留意的行为

- 使用自动选择时省略可选的 `device` 和 `project` 字段。显式传入空字符串会被拒绝，多台设备同时在线时要明确指定设备。
- 限定应用的日志和 UI 查询在目标发生变化或窗口被遮挡时可能失败。先刷新设备列表或控件树，再决定是否重试。文字输入失败后请先核对编辑框中的实际内容。
- 大型后台任务的响应可能带有 `truncated: true`。采集速度取决于设备，请检查实际帧数、清单和 `missedIntervals`。
- `device_shell` 默认关闭。建议单独设置项目和缓存目录，启用写操作前请核对 [配置说明](README.zh-CN.md)。

## 兼容性

需要 Windows x64、DevEco Studio 和 HarmonyOS SDK。本版验证环境为 DevEco Studio 26.0.1 和 HarmonyOS 7.0 电脑模拟器（2in1，API 26）。示例工程默认生成用于模拟器的未签名调试包，在实体设备部署前需要配置签名。本轮未覆盖实体设备和所有 SDK 版本。系统镜像需要通过厂商安装器另行获取，下载受网络状况和服务可用性影响。
