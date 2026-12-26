# HarmonyOS-MCP v0.2.2 发行说明

[English release notes](RELEASE_NOTES.md) · [更新日志](CHANGELOG.zh-CN.md) · [使用说明](README.zh-CN.md)

本版改善了 `frame_capture` 与窗口拖拽、位置追踪并发运行时的表现，保留全部 47 个 MCP 工具，现有配置可继续使用。

## 采集移动中的窗口

- 使用 `source="emulator"` 时，每个任务复用一个独立工作进程和位图缓冲区。写入上一帧时可以继续采集下一帧。文件写入成功后才会进入清单。
- 在系统支持的情况下，满足 `durationMs >= 1000`、`intervalMs <= 33` 且 `maxFrames >= 8` 的任务可以使用 Windows Graphics Capture。Windows 可能显示采集边框。没有合适的新图形帧时，工作进程可通过 `PrintWindow` 重新获取客户区快照。清单中每帧 BMP 的 `backend` 字段记录实际采集方式，值为 `graphics` 或 `printWindow`。
- 改进高负载下临近截止时间的采样处理。剩余采样时间耗尽时，任务可保留已经采集成功的帧。窗口归属变化、尺寸变化、最小化或写入失败仍会中止采集。服务不会转为截取 Windows 桌面。
- 默认仍使用设备端 JPEG 截图。模拟器窗口采集使用 32 位 BMP，达到 768 MiB 或指定帧数上限时停止。

保持模拟器窗口可见，建议先试用 `durationMs=2400`、`intervalMs=16`、`waitSeconds=0`。在同一连接中发起拖拽，再通过 `job_status` 查看结果。用 `1000 × count / elapsedMs` 估算平均采集速度。采样间隔无法保证固定帧率，实际速度受窗口大小、渲染负载和磁盘速度影响。

## Kairos 演示

[观看 4K 视频](Docs/Demo/kairos-demo.mp4) · [轻量 GIF](Docs/Demo/kairos-demo.gif) · [录制说明](Docs/Demo/README.md)

演示使用发布前优化版在真实鸿蒙模拟器上录制，展示 v0.2.0 引入的 8 个窗口与鼠标工具。4K 视频采用 23.97 FPS，另备一份 4K GIF 用于展示。

## 从 v0.2.1 升级

1. 使用 `SHA256SUMS.txt` 校验 `harmonyos-mcp-0.2.2-windows-x64.zip`。需要自行构建时，使用 `harmonyos-mcp-0.2.2-source.zip`。
2. 停止旧服务，将压缩包解压到新目录。把 MCP 客户端指向新的可执行文件，保留原有 `--config` 参数。
3. 确认 `harmonyos-mcp.exe --version` 输出 0.2.2，`tools/list` 返回 47 个工具，并用 `env_doctor` 核对 DevEco Studio 与鸿蒙 SDK。

需要 64 位 Windows 和兼容的 DevEco Studio。随附示例生成供模拟器使用的未签名调试包，真机部署需要配置签名。
