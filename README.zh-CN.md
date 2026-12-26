# HarmonyOS-MCP

[English](README.md) · [v0.2.2 发行说明](RELEASE_NOTES.zh-CN.md) · [更新日志](CHANGELOG.zh-CN.md)

[![在鸿蒙模拟器中自动操作 Kairos 窗口和鼠标](Docs/Demo/kairos-demo.gif)](Docs/Demo/kairos-demo.mp4)

[观看 35 秒 4K 视频](Docs/Demo/kairos-demo.mp4) · [演示指南与采集说明](Docs/Demo/README.md)

演示中，8 个 MCP 工具依次定位 Kairos 窗口、点击统计页、切换到 14 天图表、拖动窗口并回放采集的画面。拖动时，左侧曲线显示 `window_trace` 返回的实际坐标。

一个本地 MCP 服务，让 AI 助手在 Windows 上开发和测试 HarmonyOS NEXT 应用：创建和构建工程、运行模拟器、安装和操作应用、读取日志、运行测试、查询官方文档、检查多语言翻译。

它是一个不依赖其他组件的原生程序，通过标准输入输出使用 MCP 协议，并调用本机 DevEco Studio 自带的工具。

## 使用条件

- 64 位 Windows 10 或 11
- DevEco Studio 及其 HarmonyOS SDK（已用 26.0.1 测试）
- 使用模拟器时：已下载的系统镜像、已同意的模拟器协议，以及 Windows 虚拟化功能。缺什么可以用 `env_doctor` 查看。

支持手机、平板和电脑（2in1）。目前只在 HarmonyOS 7.0 的电脑模拟器上实测过，手机和真机还没有实测。

## 安装

1. 从 [Releases 页面](https://github.com/KairosophiaLabs/HarmonyOS-MCP/releases)下载安装包并解压，例如放到 `D:\Tools\harmonyos-mcp`。
2. 把 `Examples\Configuration\harmonyos-mcp.json` 复制到程序旁边，填入自己的目录，见[配置](#配置)。
3. 在 AI 客户端里登记这个服务，见[接入 AI 客户端](#接入-ai-客户端)。
4. 让助手运行 `env_doctor`，它会指出还缺什么。

## 接入 AI 客户端

凡是能通过 stdio 启动本地 MCP 服务的客户端都可以使用。各家要填的都是同样两样东西：程序的路径，和你的配置文件的路径。示例统一使用 `D:\Tools\harmonyos-mcp`，请换成自己的目录。

### 通用配置

大多数客户端读取这样一份 JSON：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

- JSON 里路径中的每个 `\` 都要写成 `\\`。
- 文件里已经有 `mcpServers` 时，只把 `harmonyos` 这一项加进去，各项之间用逗号隔开，不要覆盖其他服务。
- `~` 表示用户目录，也就是 `%USERPROFILE%`。文件或目录还不存在时，自己新建。
- 下面的命令用于 PowerShell。`'--'` 的引号不能省：对用 npm 安装的客户端，PowerShell 会吞掉不带引号的两个短横线。在命令提示符（cmd）里则直接写 `--`，不加引号。
- 建议把客户端超时设为至少 60 秒。支持 `waitSeconds` 的工具最多等待后台任务 50 秒，设为 0 可立即取得任务编号。设备选择、准备工作和响应传输也会耗时。其他同步工具的耗时取决于设备和网络。
- 建议在配置文件里设置 `projectRoots`，让各客户端使用相同的项目目录。省略该项时，服务会先查看 `HARMONY_MCP_PROJECT_ROOTS`，再考虑客户端启动服务时所在的目录。

### 一览

| 客户端 | 在哪里登记 |
|---|---|
| Claude Code | 命令 `claude mcp add` |
| Codex（CLI、IDE 扩展、ChatGPT 桌面应用） | 命令 `codex mcp add` 或 `~/.codex/config.toml` |
| Gemini CLI | 命令 `gemini mcp add` 或 `~/.gemini/settings.json` |
| DeepSeek Harness | 插件 → 连接器，或 `~/.dsh/cordis.patch.yml` |
| Qwen Code | 命令 `qwen mcp add` 或 `~/.qwen/settings.json` |
| Kimi Code | `~/.kimi-code/mcp.json` |
| GitHub Copilot CLI | 命令 `copilot mcp add` 或 `~/.copilot/mcp-config.json` |
| OpenCode | 命令 `opencode mcp add` 或 `opencode.json` |
| Grok Build | 命令 `grok mcp add` 或 `~/.grok/config.toml` |
| Droid（Factory） | `~/.factory/mcp.json` |
| Amp | 命令 `amp mcp add` 或 `~/.config/amp/settings.json` |
| CodeBuddy Code | 命令 `codebuddy mcp add` 或 `~/.codebuddy/.mcp.json` |
| Goose | `%APPDATA%\Block\goose\config\config.yaml` |
| Cursor | `~/.cursor/mcp.json` |
| Visual Studio Code（GitHub Copilot） | 命令 `MCP: Add Server` 或 `~/.copilot/mcp-config.json` |
| Visual Studio 2022 / 2026（GitHub Copilot） | `%USERPROFILE%\.mcp.json` |
| JetBrains AI Assistant（IntelliJ IDEA、CLion 等） | IDE 的设置页 |
| Junie 和 JetBrains Air | `~/.junie/mcp/mcp.json` |
| Devin Desktop 和 Devin CLI | 命令 `devin mcp add` 或 `%APPDATA%\devin\mcp_config.json` |
| Google Antigravity | 命令 `agy mcp add` 或 `~/.gemini/config/mcp_config.json` |
| Kiro | `~/.kiro/settings/mcp.json` |
| Trae | 设置 → MCP |
| Qoder | 设置中的 MCP 页面 |
| Zed | Zed 的 `settings.json` |
| Cline | Cline 面板的 MCP Servers 页面 |
| Kilo Code | `~/.config/kilo/kilo.jsonc` |
| Continue | 项目里的 `.continue/mcpServers` |
| Claude Desktop | `%APPDATA%\Claude\claude_desktop_config.json` |
| Cherry Studio | 设置 → MCP → MCP 服务器 |
| LM Studio | LM Studio 的 `mcp.json` |
| Warp | `~/.warp/.mcp.json` |

### 终端里的助手

<details>
<summary><b>Claude Code</b></summary>

在 PowerShell 中运行：

```powershell
claude mcp add --scope user harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

`--scope user` 表示在你的所有项目里都能用。换成 `--scope project` 会写进当前项目的 `.mcp.json`，可以和团队共享，Claude Code 第一次会询问是否信任。不写 `--scope` 时，只对你自己在当前项目里生效。

`.mcp.json` 的内容（与 `Examples\Configuration\claude-code.mcp.json` 相同）：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：在终端运行 `claude mcp get harmonyos`，或在会话里输入 `/mcp`。移除：`claude mcp remove harmonyos`。

[官方文档](https://code.claude.com/docs/en/mcp)

</details>

<details>
<summary><b>Codex（CLI、IDE 扩展、ChatGPT 桌面应用）</b></summary>

三者共用同一份配置，登记一次即可。在 PowerShell 中运行：

```powershell
codex mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

也可以在 `~/.codex/config.toml` 中写入：

```toml
[mcp_servers.harmonyos]
command = 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
args = ['--config', 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json']
startup_timeout_sec = 30
tool_timeout_sec = 120
```

单引号里的反斜杠不需要写两遍。单次工具调用默认限时 60 秒，示例里已经调大。也可以写在项目自己的 `.codex/config.toml` 里，但只对受信任的项目有效。

在桌面应用或 IDE 扩展里也可以用设置页：MCP servers → Add server → STDIO，填入程序路径和两个参数，保存后重启。

检查：在终端运行 `codex mcp list`，或在 Codex 里输入 `/mcp`。

[官方文档](https://learn.chatgpt.com/docs/extend/mcp)

</details>

<details>
<summary><b>Gemini CLI</b></summary>

在 PowerShell 中运行：

```powershell
gemini mcp add --scope user harmonyos D:\Tools\harmonyos-mcp\harmonyos-mcp.exe '--' --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

不写 `--scope user` 时，只登记到当前项目（`.gemini/settings.json`）。

也可以在 `~/.gemini/settings.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：在客户端里输入 `/mcp`。

[官方文档](https://github.com/google-gemini/gemini-cli/blob/main/docs/tools/mcp-server.md)

</details>

<details>
<summary><b>DeepSeek Harness</b></summary>

在桌面版或网页版里：

1. 打开“插件”，在“实验性插件”下启用“连接器”，“已安装”旁边会多出“连接器”标签。
2. 打开这个标签，点击“添加 MCP 服务器”。
3. 名称填 `harmonyos`，连接方式选“本地命令”。
4. 启动命令填 `D:\Tools\harmonyos-mcp\harmonyos-mcp.exe`。
5. 添加两个参数，每行一个：`--config` 和 `D:\Tools\harmonyos-mcp\harmonyos-mcp.json`。
6. 点击“保存”，并确认允许在本机运行这个命令。

如果已经在 Claude Code 或 Codex 里登记过，可以用同一标签里的“导入 MCP 服务器”直接导入。

不用界面时（例如使用 `dsh headless`），在 `~/.dsh/cordis.patch.yml` 中写入以下内容，对所有 profile 生效：

```yaml
- insert:
    - id: mcp-server-harmonyos
      name: '@deepseek-ai/dsh-mcp-client'
      config:
        serverName: harmonyos
        transport: stdio
        command: 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
        args:
          - '--config'
          - 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json'
        toolCallTimeoutMs: 120000
```

文件里已有其他条目时，把这一项加进列表；文件里只有 `[]` 时，用它替换方括号。只给某个 profile 用时，写在 `~/.dsh/profiles/<名称>/cordis.patch.yml`。改完后重启 DeepSeek Harness。两种方式只用一种，同一个服务名称不能登记两次。

检查：在“连接器”标签里添加的服务器，可以打开它并点击“测试连接”。两种方式都可以让助手调用 `mcp__harmonyos__env_doctor`。

[官方文档](https://github.com/deepseek-ai/deepseek-harness/blob/master/packages/mcp/mcp-client/README.zh.md)

</details>

<details>
<summary><b>Qwen Code</b></summary>

在 PowerShell 中运行：

```powershell
qwen mcp add --scope user harmonyos D:\Tools\harmonyos-mcp\harmonyos-mcp.exe '--' --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

换成 `--scope project` 会写进当前项目的 `.qwen/settings.json`。

也可以在 `~/.qwen/settings.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：在客户端里输入 `/mcp`。

[官方文档](https://github.com/QwenLM/qwen-code/blob/main/docs/users/features/mcp.md)

</details>

<details>
<summary><b>Kimi Code</b></summary>

在 `~/.kimi-code/mcp.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "toolTimeoutMs": 120000
    }
  }
}
```

只给某个项目用时，写在仓库根目录的 `.kimi-code/mcp.json`。也可以在 Kimi Code 里输入 `/mcp-config`，按提示添加。

检查：在客户端里输入 `/mcp`。

已停止维护的旧版 Kimi CLI 读取的是 `~/.kimi/mcp.json`，写在那里时去掉 `toolTimeoutMs`。

[官方文档](https://github.com/MoonshotAI/kimi-code/blob/main/docs/zh/customization/mcp.md)

</details>

<details>
<summary><b>GitHub Copilot CLI</b></summary>

在 PowerShell 中运行：

```powershell
copilot mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

也可以在 `~/.copilot/mcp-config.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "type": "local",
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "tools": ["*"]
    }
  }
}
```

检查：在终端运行 `copilot mcp get harmonyos`，或在会话里输入 `/mcp`。

[官方文档](https://docs.github.com/en/copilot/how-tos/copilot-cli/customize-copilot/add-mcp-servers)

</details>

<details>
<summary><b>OpenCode</b></summary>

在 PowerShell 中运行：

```powershell
opencode mcp add harmonyos --global '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

不写 `--global` 时，会写进当前项目的配置。

也可以写进 `~/.config/opencode/opencode.json`（所有项目）或项目里的 `opencode.json`。这里程序和参数写在同一个列表中：

```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "harmonyos": {
        "type": "local",
        "command": ["D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe", "--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
      }
    }
  }
}
```

这是 OpenCode 2 的格式。OpenCode 1 没有 `servers` 这一层，`harmonyos` 直接写在 `mcp` 下面。

检查：运行 `opencode mcp list`。

[官方文档](https://opencode.ai/docs/mcp-servers/)

</details>

<details>
<summary><b>Grok Build</b></summary>

在 PowerShell 中运行：

```powershell
grok mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

也可以在 `~/.grok/config.toml` 中写入：

```toml
[mcp_servers.harmonyos]
command = 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
args = ['--config', 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json']
```

加上 `--scope project` 会写进当前目录的 `.grok/config.toml`。Grok 还会读取 `~/.claude.json`、`.cursor/mcp.json` 和 `.mcp.json` 里的服务，已经在那里登记过就不用重复登记。

检查：在终端运行 `grok mcp doctor harmonyos`，或在客户端里输入 `/mcps`。

[官方文档](https://docs.grok.com/build/features/mcp-servers)

</details>

<details>
<summary><b>Droid（Factory）</b></summary>

在 `~/.factory/mcp.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

只给某个项目用时，写在项目根目录的 `.factory/mcp.json`。文件一改动，Droid 会自动重新读取。

检查：在终端运行 `droid mcp list`，或在 Droid 里输入 `/mcp`。

[官方文档](https://docs.factory.ai/cli/configuration/mcp)

</details>

<details>
<summary><b>Amp</b></summary>

在 PowerShell 中运行：

```powershell
amp mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

也可以写进 `~/.config/amp/settings.json`，或项目里的 `.amp/settings.json`。注意键名里带一个点：

```json
{
  "amp.mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

[官方文档](https://ampcode.com/docs/customize/mcp)

</details>

<details>
<summary><b>CodeBuddy Code</b></summary>

在 PowerShell 中运行：

```powershell
codebuddy mcp add --scope user harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

也可以写进 `~/.codebuddy/.mcp.json`（所有项目）或项目里的 `.mcp.json`：

```json
{
  "mcpServers": {
    "harmonyos": {
      "type": "stdio",
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：运行 `codebuddy mcp list`。

[官方文档](https://www.codebuddy.cn/docs/cli/mcp)

</details>

<details>
<summary><b>Goose</b></summary>

Goose 把 MCP 服务叫作扩展。在 `%APPDATA%\Block\goose\config\config.yaml` 中写入以下内容；如果已经有 `extensions:`，只加它下面的部分：

```yaml
extensions:
  harmonyos:
    name: harmonyos
    type: stdio
    cmd: 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
    args:
      - '--config'
      - 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json'
    enabled: true
    timeout: 300
```

`timeout` 的单位是秒。在桌面应用里也可以用 Extensions → Add custom extension，类型选 Standard IO。

[官方文档](https://goose-docs.ai/docs/getting-started/using-extensions)

</details>

### 编辑器和 IDE

<details>
<summary><b>Cursor</b></summary>

在 `~/.cursor/mcp.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

只给某个项目用时，写在项目根目录的 `.cursor/mcp.json`。云端助手不会启动你电脑上的程序，请使用本地助手。

检查：打开 Customize 页面，MCP 服务列表里应有 `harmonyos` 及其工具。

[官方文档](https://docs.grok.com/build/agents-window/mcp)

</details>

<details>
<summary><b>Visual Studio Code（GitHub Copilot）</b></summary>

1. 按 `Ctrl+Shift+P`，运行 `MCP: Add Server`。
2. 选择 Command (stdio)，输入这一行：

```text
D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

3. 服务 ID 填 `harmonyos`。
4. 依次选择 Global、Copilot Global，这样在所有工作区里都能用。
5. 询问是否信任这个服务时，确认信任。

配置会写进 `~/.copilot/mcp-config.json`，Copilot CLI 也用这个文件。也可以自己编辑它，或在工作区根目录放一个 `.mcp.json`：

```json
{
  "mcpServers": {
    "harmonyos": {
      "type": "stdio",
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

旧版本 VS Code 以及 Local harness 读取工作区里的 `.vscode/mcp.json`，最外层的键是 `servers`：

```json
{
  "servers": {
    "harmonyos": {
      "type": "stdio",
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：运行 `Chat: Open Customizations`，打开 MCP Servers。工具在代理（Agent）模式下使用。

[官方文档](https://code.visualstudio.com/docs/copilot/customization/mcp-servers)

</details>

<details>
<summary><b>Visual Studio 2022 / 2026（GitHub Copilot）</b></summary>

Visual Studio 2022 需要 17.14 或更高版本。在 `%USERPROFILE%\.mcp.json`（所有解决方案）或解决方案旁边的 `.mcp.json` 中写入以下内容，最外层的键是 `servers`：

```json
{
  "servers": {
    "harmonyos": {
      "type": "stdio",
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：打开 Copilot 聊天，模式选 Agent，在工具列表里勾选 `harmonyos` 的工具。

[官方文档](https://learn.microsoft.com/en-us/visualstudio/ide/mcp-servers)

</details>

<details>
<summary><b>JetBrains AI Assistant（IntelliJ IDEA、CLion 等）</b></summary>

1. 打开 Settings → Tools → AI Assistant → Model Context Protocol (MCP)。
2. 点击 Add，选择 JSON 配置，粘贴以下内容：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

3. 点击 OK，再点击 Apply。在 Level 一列可以选择对所有项目生效，还是只对当前项目生效。

如果已经在 Claude Desktop 里登记过，可以用 Import from Claude 直接导入。检查：点击 Status 一列的图标，可以看到工具列表。

[官方文档](https://www.jetbrains.com/help/ai-assistant/mcp.html)

</details>

<details>
<summary><b>Junie 和 JetBrains Air</b></summary>

在 `~/.junie/mcp/mcp.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

只给某个项目用时，写在项目根目录的 `.junie/mcp/mcp.json`。JetBrains Air 用同样的内容，写在 `~/.jetbrains/mcp/mcp.json`（Settings → AI → Air → MCP Servers → Edit MCPs），然后刷新列表并新开会话。

检查：在 Junie 里输入 `/mcp`。

[官方文档](https://junie.jetbrains.com/docs/junie-cli-mcp-configuration.html)

</details>

<details>
<summary><b>Devin Desktop 和 Devin CLI</b></summary>

在 PowerShell 中运行：

```powershell
devin mcp add -s user harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

不写 `-s user` 时，只对你自己在当前项目里生效；`-s project` 会写进 `.devin/mcp_config.json`，和团队共享。

也可以在 `%APPDATA%\devin\mcp_config.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

检查：在终端运行 `devin mcp list`，或打开 Devin Desktop 的 Customize → MCPs 页面。

[官方文档](https://docs.devin.ai/cli/extensibility/mcp/configuration)

</details>

<details>
<summary><b>Google Antigravity</b></summary>

应用、IDE 和 CLI 共用一个文件。装了 CLI 时，在 PowerShell 中运行：

```powershell
agy mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

也可以在 `~/.gemini/config/mcp_config.json` 中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "timeoutSeconds": 120
    }
  }
}
```

在 IDE 里通过 Manage MCP Servers → View raw config 打开这个文件。只给某个项目用时，写在 `.agents/mcp_config.json`。

检查：在终端运行 `agy mcp list`，或在 CLI 里输入 `/mcp`。

[官方文档](https://antigravity.google/docs/mcp)

</details>

<details>
<summary><b>Kiro</b></summary>

按 `Ctrl+Shift+P`，运行 `Kiro: Open user MCP config (JSON)`，写入以下内容。对应的文件是 `~/.kiro/settings/mcp.json`，Kiro CLI 也用它：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

只给某个项目用时，写在 `.kiro/settings/mcp.json`。需要在设置里打开 MCP 支持（搜索“MCP”）。保存文件后，Kiro 会自动重新连接。

[官方文档](https://kiro.dev/docs/mcp/configuration/)

</details>

<details>
<summary><b>Trae</b></summary>

打开 设置 → MCP → 添加 → 手动添加，粘贴以下内容。在 Agent 窗口里，先把运行环境选为“本地”：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "env": {
        "START_MCP_TIMEOUT_MS": "60000",
        "RUN_MCP_TIMEOUT_MS": "120000"
      }
    }
  }
}
```

程序路径里不能有空格。只给某个项目用时，在同一页面启用“项目级 MCP”，并写在 `.trae/mcp.json`。

检查：MCP 列表里出现该服务及其工具，然后在所用的智能体里启用它。

[官方文档](https://docs.trae.cn/ide_add-mcp-servers)

</details>

<details>
<summary><b>Qoder</b></summary>

1. 按 `Ctrl+Shift+,` 打开 Qoder IDE 设置，选择 MCP。
2. 在 My Servers 标签页点击 + Add，在打开的文件中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

3. 关闭文件并保存。出现链接图标表示已连接。
4. 在服务详情里把 Request Timeout 设为 60 秒或更长。

[官方文档](https://docs.qoder.com/user-guide/chat/model-context-protocol)

</details>

<details>
<summary><b>Zed</b></summary>

打开 Settings → AI → MCP Servers → Add Server → Add Local Server，或在 Zed 的 `settings.json` 中写入以下内容，最外层的键是 `context_servers`：

```json
{
  "context_servers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "env": {}
    }
  }
}
```

检查：同一页面里，服务旁边出现绿点表示已在运行。

[官方文档](https://zed.dev/docs/ai/mcp)

</details>

<details>
<summary><b>Cline</b></summary>

在编辑器里点击 Cline 面板的 MCP Servers 图标，打开 Configure 标签页，点击 Configure MCP Servers。Cline CLI 用的文件是 `~/.cline/data/settings/cline_mcp_settings.json`。写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "disabled": false,
      "autoApprove": []
    }
  }
}
```

在该服务的设置里，把请求超时设为 1 分钟或更长。

[官方文档](https://docs.cline.bot/mcp/adding-and-configuring-servers)

</details>

<details>
<summary><b>Kilo Code</b></summary>

在 `~/.config/kilo/kilo.jsonc`（所有项目）或项目里的 `.kilo/kilo.jsonc` 中写入以下内容，程序和参数写在同一个列表中：

```json
{
  "mcp": {
    "harmonyos": {
      "type": "local",
      "command": ["D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe", "--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"],
      "enabled": true,
      "timeout": 120000
    }
  }
}
```

请保留 `timeout`：默认的 30 秒对本服务来说太短。

检查：打开 Settings → Agent Behaviour → MCP Servers。

[官方文档](https://kilo.ai/docs/automate/mcp/using-in-kilo-code)

</details>

<details>
<summary><b>Continue</b></summary>

在工作区新建 `.continue/mcpServers/harmonyos.yaml`：

```yaml
name: HarmonyOS
version: 0.0.1
schema: v1
mcpServers:
  - name: harmonyos
    type: stdio
    command: 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
    args:
      - '--config'
      - 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json'
```

也可以把 `Examples\Configuration\claude-code.mcp.json` 直接复制到这个目录，Continue 也能读取这种格式。

[官方文档](https://docs.continue.dev/customize/deep-dives/mcp)

</details>

### 桌面应用

<details>
<summary><b>Claude Desktop</b></summary>

1. 打开 Settings → Developer → Edit Config，会定位到 `claude_desktop_config.json`。
2. 在文件中写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

3. 完全退出 Claude Desktop（包括系统托盘里的图标），再重新启动。

[官方文档](https://modelcontextprotocol.io/docs/develop/connect-local-servers)

</details>

<details>
<summary><b>Cherry Studio</b></summary>

1. 打开 设置 → MCP → MCP 服务器 → 添加，选择“从 JSON 导入”，粘贴以下内容：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

2. 启用服务器，等待状态正常。
3. 编辑所用的智能体，在 MCP 中启用该服务器；服务器不会自动绑定到智能体。

[官方文档](https://cherryai.com.cn/docs/zh-cn/advanced-basic/extensions/mcp/)

</details>

<details>
<summary><b>LM Studio</b></summary>

需要 0.3.17 或更高版本。在右侧边栏打开 Program 标签页，选择 Install → Edit mcp.json，写入：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

请选择支持工具调用、上下文较长的模型，因为所有工具的说明都会占用上下文。

[官方文档](https://lmstudio.ai/docs/app/mcp)

</details>

<details>
<summary><b>Warp</b></summary>

打开 Settings → Agents → MCP servers，点击 + Add 并粘贴以下内容，或写进 `~/.warp/.mcp.json`：

```json
{
  "mcpServers": {
    "harmonyos": {
      "command": "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.exe",
      "args": ["--config", "D:\\Tools\\harmonyos-mcp\\harmonyos-mcp.json"]
    }
  }
}
```

只给某个项目用时，写在项目根目录的 `.warp/.mcp.json`，这种服务需要在同一页面手动启动。出错时点击该页面的 View Logs 查看日志。

[官方文档](https://docs.warp.dev/agents/capabilities/mcp/)

</details>

### 其他客户端

在客户端设置里找“MCP”“本地服务”“命令”或“stdio”，按下表填写：

| 字段 | 内容 |
|---|---|
| 名称 | `harmonyos` |
| 类型 | stdio（也叫 local 或 command） |
| 命令 | `D:\Tools\harmonyos-mcp\harmonyos-mcp.exe` |
| 参数 | `--config` 和 `D:\Tools\harmonyos-mcp\harmonyos-mcp.json`，分成两个参数 |
| 环境变量 | 留空；也可以用 `HARMONY_MCP_CONFIG` 指定配置文件路径，代替上面两个参数 |

只在云端或浏览器里运行的客户端无法启动你电脑上的程序，因此不能使用本服务。

### 检查是否接通

1. 重启客户端，或新开一个会话。
2. 查看 MCP 服务列表：`harmonyos` 应为已连接，并列出工具。
3. 对助手说：“运行 harmonyos 的 `env_doctor`，告诉我还缺什么。”

### 接不上时

| 现象 | 处理办法 |
|---|---|
| 服务启动不了 | 在 PowerShell 中运行 `D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --version`，应当显示版本号。没有显示说明路径不对，或安装包没有完整解压。 |
| 客户端提示配置文件有错 | 检查反斜杠（JSON 里写 `\\`）、是否漏了逗号，以及最外层的键：不同客户端分别是 `mcpServers`、`servers`、`mcp` 或 `context_servers`。 |
| 登记时提示 `unknown option --config` | 两个短横线丢了。在 PowerShell 里写成 `'--'`，或直接编辑客户端的配置文件。 |
| 手动运行程序后一直没有输出 | 这是正常的，它在等待客户端发来消息，按 `Ctrl+C` 结束。 |
| 调用工具时超时 | 把客户端的工具超时调到 60 秒或更长。 |
| 提示路径不被允许 | 把该目录加进 `projectRoots`，然后重启客户端。 |
| 聊天里看不到工具 | 把聊天切换到代理（Agent）模式，启用 `harmonyos` 的工具，并新开会话。 |

## 配置

建议设置 `projectRoots` 和 `cacheRoot`。配置文件用 `--config` 或环境变量 `HARMONY_MCP_CONFIG` 指定。同一项同时写在文件和环境变量里时，以文件为准。

省略 `projectRoots` 时，服务会读取 `HARMONY_MCP_PROJECT_ROOTS`。如果环境变量也没有提供目录，服务会尝试使用启动时的工作目录，但会排除盘符根目录、Windows 目录及其子目录。显式填写空数组（`[]`）或在数组中填写空路径会导致配置错误，服务无法启动。

| 配置项 | 环境变量 | 含义 |
|---|---|---|
| `devecoHome` | `HARMONY_MCP_DEVECO_HOME` | DevEco Studio 所在目录。默认从注册表查找。 |
| `projectRoots` | `HARMONY_MCP_PROJECT_ROOTS`（用 `;` 分隔） | 由绝对路径组成的数组。只读写这些目录和 `cacheRoot` 里的本机文件。 |
| `cacheRoot` | `HARMONY_MCP_CACHE_ROOT` | ohpm 和 hvigor 的缓存目录。不设置时不能构建工程，除非把 `allowSystemDrive` 设为 `true`。 |
| `emulatorImageRoot` | `HARMONY_MCP_IMAGE_ROOT` | 包含 `system-image` 的目录。默认使用 DevEco Studio 的设置。 |
| `emulatorInstancePath` | `HARMONY_MCP_INSTANCE_PATH` | 模拟器所在目录。默认使用 DevEco Studio 的设置。 |
| `allowSystemDrive` | | 设为 `true` 才允许把文件、缓存、镜像和模拟器写到系统盘。默认 `false`。 |
| `allowDeviceShell` | | 设为 `true` 才能使用 `device_shell`。默认 `false`。 |

## 工具

0.2.2 源码提供 47 个工具。用 `tools/list` 可以核对当前运行的服务实际提供哪些工具。

| 类别 | 工具 |
|---|---|
| 环境 | `env_doctor`、`job_status` |
| 模拟器 | `emulator_list`、`emulator_create`、`emulator_start`、`emulator_stop`、`emulator_delete`、`emulator_image_install`、`emulator_simulate` |
| 设备 | `device_list`、`device_connect`、`device_info`、`device_file`、`device_forward`、`device_shell` |
| 工程 | `project_create`、`project_info`、`project_deps`、`project_build`、`project_clean`、`project_lint` |
| 应用 | `app_run`、`app_install`、`app_uninstall`、`app_launch`、`app_stop`、`app_info` |
| 界面 | `ui_tree`、`ui_screenshot`、`ui_action`、`ui_wait` |
| 窗口与画面 | `window_list`、`window_wait`、`window_trace`、`frame_capture` |
| 鼠标 | `mouse_drag`、`mouse_down`、`mouse_move`、`mouse_up` |
| 诊断 | `log_read`、`crash_read`、`perf_snapshot` |
| 测试 | `test_run` |
| 文档 | `docs_search`、`docs_read` |
| 多语言 | `i18n_check`、`i18n_screenshots` |

构建、应用安装、模拟器管理、文件传输等操作超过等待时间时会返回 `jobId`，用 `job_status` 等待、查看结果或取消。取消尚未交付任务编号的请求会同时请求停止任务。已取得编号的任务请用 `job_status` 的 `cancel` 操作取消。每个服务最多同时运行 4 个后台任务。若工程或设备正由其他任务独占，请稍后重试。

- `project_create` 的 `compatibleSdkVersion` 指定最低支持的系统版本。更换 SDK 后构建示例工程或生成的工程时，请核对工程根目录下 `build-profile.json5` 中的 `targetSdkVersion`。
- `app_run` 和设备测试只自动安装能关联到本次构建的包。若产物有歧义，请清理并重新构建。仅在确认已有包正确时使用 `skipBuild=true`。`app_run` 转入后台后，可以用 `job_status` 的 `get` 操作取得启动截图。
- `test_run` 的 `timeoutSeconds` 默认为 600 秒。本地测试从启动 `hvigor test` 开始计时，包含该命令的构建阶段。设备测试在构建和安装后计时，锁屏重试共用剩余时间。
- `docs_read` 的 `nextOffset` 是相对整篇文档的字节偏移量。分页读取单个章节时，每次请求保留相同的 `heading` 并把 `nextOffset` 传给 `offset`。
- `log_read` 和 `crash_read` 使用 `app` 限制应用范围。需要整机范围时省略 `app`。显式空字符串会被拒绝。
- `i18n_screenshots` 默认保留已有图片，覆盖时需要 `overwrite=true`。无法确认恢复原始地区设置时会报告失败。`i18n_check` 在跳过文件、目录或缺少翻译对照所需的基础资源目录时返回 `scanComplete=false`，`truncated` 只表示问题列表是否截短。
- `device_file` 拉取时，已有的本地目录是容器。将设备上的 `/data/local/tmp/media` 拉到已有的 `D:\demo\downloads` 目录，将生成 `D:\demo\downloads\media`。重试时仍传入同一个父目录。若传入刚创建的 `media` 目录，目标就会变成 `media\media`。即使指定 `overwrite=true` 也不会覆盖或合并已有的目标目录。
- 传入应用名、控件 ID 等范围参数时请提供有效值。不要用空字符串表示省略。切换产品后，`app_run` 和设备测试按选定产品的实际包名操作。
- MCP 请求使用 UTF-8。单条请求最多包含 65,536 个 JSON 值，每个对象最多 512 个成员，JSON 编码后的请求 ID 最多 4,096 字节。客户端关闭输入后应继续读取剩余响应。服务退出时有 15 秒用于排空响应和收尾。

- 多语言截图的 `settleSeconds` 默认每次等待 8 秒。程序会检查窗口稳定性，确认应用已退出后每种语言最多重新启动一次。任务仍在运行时请通过 `job_status` 查看进度。
- 已确认的镜像安装遇到特定传输中断时，在明确指定的空镜像目录最多自动重试两次。若目录中已有文件则不自动重试。可查看 `attempts` 和 `retryReason`。

### 窗口、画面与鼠标操作

窗口位置、尺寸和鼠标坐标均以鸿蒙设备的显示屏像素计。连接多台设备时，每次调用都要传入同一个 `device` 序列号。操作前先核对目标窗口，只采集已获授权的画面。

| 工具 | 使用方法 |
|---|---|
| `window_list` | 可按 `app` 或 `windowId` 过滤。设置 `all=true` 可包含隐藏窗口和系统条目。每行返回位置、尺寸、显示屏 ID、层级、应用包名、进程 ID、可见性和焦点。 |
| `window_wait` | 指定 `app` 或 `windowId`，将 `state` 设为 `visible`（默认）、`hidden` 或 `focused`。等待可见或聚焦时，可指定 `x`、`y`、`width`、`height` 和像素容差 `tolerance`。用 `stableSamples` 设置连续匹配次数。`timeoutMs` 默认为 5000，设为 0 时只查询一次。超时返回 `matched=false`。 |
| `window_trace` | 按照与 `window_list` 相同的条件采样。某次采样的 `windows` 数组为空，表示当次没有符合条件的条目。部分系统只在拖动结束后更新窗口位置。 |
| `frame_capture` | 将 `saveTo` 设为工程根目录或 `cacheRoot` 下的绝对目录，每次采集会新建子目录。默认 `source="device"` 将设备截图保存为 JPEG。`source="emulator"` 只采集所选本地 DevEco 模拟器可见、未最小化的客户区，包含工具栏，保存为 32 位 BMP。模拟器窗口与设备坐标可能有缩放和偏移。采集失败时不会改为截取 Windows 桌面。 |
| `mouse_drag` | 连续按住左键，从 `x,y` 拖到 `toX,toY`。`durationMs` 可设为 100 至 10000 毫秒，默认 800 毫秒。 |
| `mouse_down`、`mouse_move`、`mouse_up` | 按下和移动需要 `x,y`。按下和松开时可将 `button` 设为 `left`、`right` 或 `middle`。按下后务必松开同一按键。只有一个键按下时，`mouse_up` 可自动选择该键，同时按下多个键时必须指定 `button`。松开时可同时传入两个坐标，或使用本次会话中该设备最后记录的位置。 |

每次鼠标调用都需要独占设备，设备忙时立即返回失败。手势执行失败或取消后，服务会尝试松开按键并清除已记录的位置。下次松开时请同时传入两个坐标。部分模拟器会在独立调用间丢失按住状态，连续拖动请用 `mouse_drag`。

要同时记录窗口轨迹和拖动画面，可以在同一连接上依次单独发送下面三个调用。用 `window_list` 返回的 ID 替换示例值，在目标窗口标题栏上选取起点，并按实际环境调整终点和保存路径。保留两个采集任务返回的编号，拖动后用 `job_status` 分别读取结果。

```json
[
  {"name":"window_trace","arguments":{"windowId":68,"durationMs":3000,"intervalMs":50,"waitSeconds":0}},
  {"name":"frame_capture","arguments":{"saveTo":"E:\\HarmonyProjects\\captures","durationMs":3000,"waitSeconds":0}},
  {"name":"mouse_drag","arguments":{"x":1950,"y":35,"toX":1400,"toY":535,"durationMs":820}}
]
```

两种采集任务均支持 `durationMs`（50 至 30000）和 `intervalMs`（5 至 5000）。在同一台电脑上用 `startTickMs + tMs` 对齐时间，通过轨迹里的 `queryMs` 和 `manifest.json` 里的 `captureMs` 查看实际耗时。`missedIntervals` 估算错过的采样周期，不能用来计算屏幕掉帧数。轨迹上限为 500 个样本或约 500 kB。帧文件受 768 MiB 和 `maxFrames` 双重限制，默认 180 张，最多 600 张。

使用 `source="emulator"` 时，单个任务会复用隔离的采帧进程和位图缓冲区。高频采集可使用 Windows 图形捕获，系统可能显示窗口边框。只有客户区与捕获区域完全重合时才会读取新的图形帧。短任务、系统不支持图形捕获或没有新画面时，使用 `PrintWindow` 重新取像。每张 BMP 在清单中的 `backend` 为 `graphics` 或 `printWindow`。窗口最小化、尺寸或归属变化时会停止采集。

并发拖拽可先试 `durationMs=2400`、`intervalMs=16`、`waitSeconds=0`，再在同一会话发起拖拽并用 `job_status` 查询。采样间隔是最短请求间隔。用 `1000 × count / elapsedMs` 估算包含写盘的任务平均采样率。静止画面可能相同，采样率和应用实际刷新率可以不同。

## 示例

`Examples\HelloHarmony` 是一个带测试和三种语言的小应用。把它复制到你的工程目录，然后可以这样对助手说：

- “运行 HelloHarmony 的本地测试。”
- “启动模拟器，运行 HelloHarmony，点两次增加按钮，给我看截图。”
- “运行 HelloHarmony 的设备测试。”
- “HelloHarmony 有没有漏翻译的文字？”

`Examples\Kairos` 是视频中的应用，提供支持拖拽的任务看板、专注时钟、统计图表和深色主题。界面跟随系统语言，默认资源为中文，英文资源位于 `en_US` 目录。切换语言不会翻译已保存的任务标题和备注。

要对比两种语言的界面，可以让助手在模拟器上运行 Kairos，再用 `i18n_screenshots` 分别截取 `zh_CN` 和 `en_US` 的界面。

## 安全

- 删除模拟器、卸载应用、下载镜像都必须带 `confirm=true`。
- `device_shell` 默认关闭。
- `docs_search` 和 `docs_read` 会把搜索词和文档名发给华为的服务器。其他工具只与本机程序和已连接的设备通信；ohpm 和镜像下载使用 DevEco Studio 中设置的服务器。

## 注意事项

- 设置 `cacheRoot` 后，不会读取用户目录里的 `.ohpmrc`。私有仓库的设置请写在工程自己的 `.ohpmrc` 里。
- 设备上的路径只能使用英文等 ASCII 字符，本机路径没有这个限制。
- 示例工程和 `project_create` 生成的工程默认没有配置签名。未签名的安装包只能用于模拟器。要安装到真机，请先在 DevEco Studio 中为工程配置签名，再重新构建。
- 应用首次启动几秒后，系统可能会问是否添加到桌面。这个窗口会盖住应用，可以用 `ui_action` 回答。即使刚刚卸载了另一个应用，它的桌面提示也可能仍在前台。设备测试找不到控件时，先用未限定 `app` 的 `ui_tree` 和 `window_list` 核对前台窗口及弹窗中的应用名，处理弹窗后再重试。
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

Copyright (c) 2026 KyleCyaN and xinhe2007

HarmonyOS-MCP 采用 [GNU 通用公共许可证第 3 版](LICENSE)（仅限第 3 版，`GPL-3.0-only`）。

本项目是独立的社区项目，与华为没有关联，也未获得华为认可。HarmonyOS 和 DevEco Studio 是华为的商标。
