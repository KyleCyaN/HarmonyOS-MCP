# HarmonyOS-MCP v0.2.1 发行说明

[English release notes](RELEASE_NOTES.md) · [更新日志](CHANGELOG.zh-CN.md) · [使用说明](README.zh-CN.md)

本次维护更新保留全部 47 个 MCP 工具，改进应用首次启动时的控件读取、多语言截图和模拟器镜像下载诊断。

## 本次修复

- `i18n_screenshots` 每次启动应用后的默认等待时间从 3 秒调整为 8 秒。截图前会检查目标窗口是否稳定。若确认窗口缺失且应用进程已退出，每种语言最多重新启动一次原应用入口。恢复后成功保存的图片记录会包含 `relaunched: true`。窗口归属、遮挡检查和语言恢复继续生效。
- `ui_tree` 在首次导出成功但没有控件时最多重读两次。导出数据损坏仍会报错。若应用被系统提示遮挡，请先读取未限定应用的控件树并核对提示所属应用。
- `emulator_image_install` 分别报告传输、证书和解压错误。用户确认下载后，若明确指定的全新镜像目录没有残留文件，特定传输中断可自动重试两次。证书校验失败、地区限制或目录已有文件时不会自动重试。通过 `attempts` 查看次数，有重试或失败原因时可查看 `retryReason`、`reason`。
- Kairos 示例在生成 14 天统计图标签时复用日期对象，避免每轮循环都分配新对象。

## 从 v0.2.0 升级

1. 下载 `harmonyos-mcp-0.2.1-windows-x64.zip`，用 `SHA256SUMS.txt` 核对 SHA-256。需要自行构建时使用 `harmonyos-mcp-0.2.1-source.zip`。
2. 停止旧服务，解压到新目录，保留个人配置。将客户端的程序路径指向新 EXE，沿用原有的 `--config` 参数。
3. 确认 `harmonyos-mcp.exe --version` 输出 0.2.1，`tools/list` 返回 47 个工具，用 `env_doctor` 检查 DevEco Studio 和鸿蒙 SDK。

多语言截图可能超过首次调用的等待时间。任务仍在运行时，请保持同一 MCP 会话，通过 `job_status` 查询最终结果。`settleSeconds` 控制每次启动应用后的等待时间，`waitSeconds` 控制本次调用等多久返回。每次测试请使用新的输出目录。

运行环境需要 Windows x64、DevEco Studio 和兼容的 HarmonyOS SDK。示例默认生成供模拟器使用的未签名调试包，实体设备需要配置签名。
