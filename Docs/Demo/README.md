# Kairos · HarmonyOS-MCP v0.2.2

[4K MP4](kairos-demo.mp4) · [GIF](kairos-demo.gif) · [English guide](../../README.md) · [中文指南](../../README.zh-CN.md)

The video follows Kairos in DevEco Studio and on a HarmonyOS 7.0 computer emulator. The eight tools shown here were introduced in v0.2.0. This recording uses the capture improvements prepared for v0.2.2.

视频展示了 DevEco Studio 中的 Kairos 源码，以及鸿蒙 7.0 电脑模拟器中的实际操作。这 8 个工具在 v0.2.0 引入。本次实录使用为 v0.2.2 准备的采帧优化版。

| Time / 时间 | Action / 操作 | MCP |
| --- | --- | --- |
| 00:02 | Inspect the 14-day chart in DevEco Studio / 查看 14 天统计逻辑 | DevEco Studio |
| 00:06 | Find the window and wait for focus / 定位窗口并等待焦点 | `window_list`, `window_wait` |
| 00:10 | Open Stats and switch from 7 to 14 days / 打开统计页并切换周期 | `mouse_move`, `mouse_down`, `mouse_up` |
| 00:17 | Drag the title bar / 拖动标题栏 | `mouse_drag` |
| 00:20 | Follow the return path / 追踪窗口移动 | `window_trace` |
| 00:25 | Replay sampled frames / 回放采集帧 | `frame_capture` |
| 00:31 | Verify the final position / 验证最终位置 | `window_wait` |

The silent MP4 has 839 frames at 3840 × 2160 and a constant 23.97 FPS. The edit combines 3120 × 2080 device frames, 1408 × 882 high-speed emulator footage and editor close-ups. Pointer highlights, coordinates and captions were added in editing. The main return drag yielded 145 frames and 37 position samples. Those counts describe one run on this machine.

无声 MP4 共 839 帧，成片规格为 3840 × 2160、恒定 23.97 FPS。剪辑素材包含 3120 × 2080 的设备原帧、1408 × 882 的模拟器高速画面和编辑器特写。鼠标高亮、坐标与字幕为后期标注。回程拖拽实测得到 145 帧和 37 个位置样本，具体数值与运行环境有关。

The 960 × 540 preview GIF runs for 13.35 seconds. For the separate 4K files, look for `HarmonyOS-MCP-v0.2.2-4K-23.97.mp4` and `HarmonyOS-MCP-v0.2.2-4K-23.97.gif` in the release assets.

轻量预览 GIF 为 960 × 540，时长 13.35 秒。发布附件中另备 4K 视频与 4K GIF。GIF 用 40 和 50 毫秒两种帧时长，平均约 23.97 FPS。
