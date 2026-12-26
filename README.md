# HarmonyOS-MCP

[中文说明](README.zh-CN.md) · [v0.2.2 release notes](RELEASE_NOTES.md) · [Changelog](CHANGELOG.md)

[![Kairos window and mouse automation on a HarmonyOS emulator](Docs/Demo/kairos-demo.gif)](Docs/Demo/kairos-demo.mp4)

[Watch the 35-second 4K video](Docs/Demo/kairos-demo.mp4) · [Demo guide and capture details](Docs/Demo/README.md)

Follow eight MCP tools as they find the Kairos window, click the Stats tab, switch to a 14-day chart, drag the window and replay the recorded frames. The chart beside the drag shows the coordinates returned by `window_trace`.

A local MCP server that lets an AI assistant develop and test HarmonyOS NEXT apps on Windows: create and build projects, run emulators, install and operate apps, read logs, run tests, search the official documents and check translations.

It is one native program without further dependencies. It speaks the Model Context Protocol over stdin and stdout and uses the tools of an installed DevEco Studio.

## Requirements

- Windows 10 or 11, 64 bit
- DevEco Studio with its HarmonyOS SDK (tested with 26.0.1)
- For emulators: a downloaded system image, accepted emulator license and the Windows virtualization features. `env_doctor` tells what is missing.

Phones, tablets and computers (2in1) are supported. So far the server was tested on the computer emulator with HarmonyOS 7.0; phones and real devices were not tested yet.

## Setup

1. Download the package from the [Releases page](https://github.com/KairosophiaLabs/HarmonyOS-MCP/releases) and unpack it, for example to `D:\Tools\harmonyos-mcp`.
2. Copy `Examples\Configuration\harmonyos-mcp.json` next to the program and enter your directories; see [Configuration](#configuration).
3. Register the server in your AI client; see [Connect your AI client](#connect-your-ai-client).
4. Ask the assistant to run `env_doctor`. It tells what is still missing.

## Connect your AI client

The server works with every client that can start a local MCP server over stdio. Each client needs the same two things: the path of the program and the path of your configuration file. The examples use `D:\Tools\harmonyos-mcp`; replace it with your directory.

### The common entry

Most clients read a JSON file with this content:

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

- In JSON every `\` of a path is written as `\\`.
- If the file already contains `mcpServers`, add only the entry `harmonyos` to it and separate the entries with a comma. Do not replace your other servers.
- `~` stands for your user directory, `%USERPROFILE%`. If a file or directory does not exist yet, create it.
- The commands below are for PowerShell. The quotes around `'--'` are needed there, because PowerShell otherwise drops the two dashes for clients that were installed with npm. In the Command Prompt write `--` without quotes.
- Set the client timeout to at least 60 seconds. Tools with `waitSeconds` wait up to 50 seconds for a job. Use 0 to return a job ID immediately. Device selection, preparation and response transfer can take additional time. Other tools depend on device and network latency.
- Set `projectRoots` to keep the same project directories across clients. If omitted, the server checks `HARMONY_MCP_PROJECT_ROOTS` first, then the client's working directory.

### Overview

| Client | Where to register |
|---|---|
| Claude Code | command `claude mcp add` |
| Codex (CLI, IDE extension, ChatGPT desktop app) | command `codex mcp add` or `~/.codex/config.toml` |
| Gemini CLI | command `gemini mcp add` or `~/.gemini/settings.json` |
| DeepSeek Harness | Plugins → Connectors, or `~/.dsh/cordis.patch.yml` |
| Qwen Code | command `qwen mcp add` or `~/.qwen/settings.json` |
| Kimi Code | `~/.kimi-code/mcp.json` |
| GitHub Copilot CLI | command `copilot mcp add` or `~/.copilot/mcp-config.json` |
| OpenCode | command `opencode mcp add` or `opencode.json` |
| Grok Build | command `grok mcp add` or `~/.grok/config.toml` |
| Droid (Factory) | `~/.factory/mcp.json` |
| Amp | command `amp mcp add` or `~/.config/amp/settings.json` |
| CodeBuddy Code | command `codebuddy mcp add` or `~/.codebuddy/.mcp.json` |
| Goose | `%APPDATA%\Block\goose\config\config.yaml` |
| Cursor | `~/.cursor/mcp.json` |
| Visual Studio Code (GitHub Copilot) | command `MCP: Add Server` or `~/.copilot/mcp-config.json` |
| Visual Studio 2022 / 2026 (GitHub Copilot) | `%USERPROFILE%\.mcp.json` |
| JetBrains AI Assistant (IntelliJ IDEA, CLion and others) | settings page of the IDE |
| Junie and JetBrains Air | `~/.junie/mcp/mcp.json` |
| Devin Desktop and Devin CLI | command `devin mcp add` or `%APPDATA%\devin\mcp_config.json` |
| Google Antigravity | command `agy mcp add` or `~/.gemini/config/mcp_config.json` |
| Kiro | `~/.kiro/settings/mcp.json` |
| Trae | Settings → MCP |
| Qoder | settings, page MCP |
| Zed | `settings.json` of Zed |
| Cline | page MCP Servers in the Cline panel |
| Kilo Code | `~/.config/kilo/kilo.jsonc` |
| Continue | `.continue/mcpServers` in the project |
| Claude Desktop | `%APPDATA%\Claude\claude_desktop_config.json` |
| Cherry Studio | Settings → MCP → MCP Servers |
| LM Studio | `mcp.json` of LM Studio |
| Warp | `~/.warp/.mcp.json` |

### Terminal agents

<details>
<summary><b>Claude Code</b></summary>

Run this in PowerShell:

```powershell
claude mcp add --scope user harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

`--scope user` makes the server available in all your projects. `--scope project` writes it to `.mcp.json` of the current project instead, so that the team can share it; Claude Code then asks once whether you trust it. Without `--scope` it is registered only for you in the current project.

Content of `.mcp.json` (the same as `Examples\Configuration\claude-code.mcp.json`):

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

Check: `claude mcp get harmonyos` in the terminal, or `/mcp` in a session. Remove: `claude mcp remove harmonyos`.

[Official documents](https://code.claude.com/docs/en/mcp)

</details>

<details>
<summary><b>Codex (CLI, IDE extension, ChatGPT desktop app)</b></summary>

All three share one configuration, so you register the server once. In PowerShell:

```powershell
codex mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Or add this to `~/.codex/config.toml`:

```toml
[mcp_servers.harmonyos]
command = 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
args = ['--config', 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json']
startup_timeout_sec = 30
tool_timeout_sec = 120
```

The single quotes keep the backslashes as they are. The default limit for one tool call is 60 seconds; the example raises it. A `.codex/config.toml` inside a project works too, but only if you trust the project.

In the desktop app or the IDE extension you can also use the settings page: MCP servers → Add server → STDIO, enter the program and the two arguments, save and restart.

Check: `codex mcp list` in the terminal, or `/mcp` in Codex.

[Official documents](https://learn.chatgpt.com/docs/extend/mcp)

</details>

<details>
<summary><b>Gemini CLI</b></summary>

In PowerShell:

```powershell
gemini mcp add --scope user harmonyos D:\Tools\harmonyos-mcp\harmonyos-mcp.exe '--' --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Without `--scope user` it is registered only for the current project (`.gemini/settings.json`).

Or add this to `~/.gemini/settings.json`:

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

Check: enter `/mcp` in the client.

[Official documents](https://github.com/google-gemini/gemini-cli/blob/main/docs/tools/mcp-server.md)

</details>

<details>
<summary><b>DeepSeek Harness</b></summary>

In the desktop app or the web app:

1. Open Plugins and turn on Connectors under the experimental plugins. A tab Connectors appears next to the installed plugins.
2. Open this tab and click Add MCP server.
3. Enter `harmonyos` as the name and choose Local command as the connection.
4. Enter `D:\Tools\harmonyos-mcp\harmonyos-mcp.exe` as the launch command.
5. Add two arguments, one per line: `--config` and `D:\Tools\harmonyos-mcp\harmonyos-mcp.json`.
6. Save and confirm that the command may run on your computer.

If the server is already registered in Claude Code or Codex, Import MCP servers on the same tab takes it over.

Without the user interface, for example for `dsh headless`, add this to `~/.dsh/cordis.patch.yml`. It then works in every profile:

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

If the file already has entries, add this one to the list; if it contains only `[]`, replace the brackets. For a single profile use `~/.dsh/profiles/<name>/cordis.patch.yml`. Restart DeepSeek Harness afterwards. Use only one of the two ways, because the same server name may not be registered twice.

Check: a server that was added on the tab Connectors has the button Test connection there. In both cases you can ask the assistant to call `mcp__harmonyos__env_doctor`.

[Official documents](https://github.com/deepseek-ai/deepseek-harness/blob/master/packages/mcp/mcp-client/README.md)

</details>

<details>
<summary><b>Qwen Code</b></summary>

In PowerShell:

```powershell
qwen mcp add --scope user harmonyos D:\Tools\harmonyos-mcp\harmonyos-mcp.exe '--' --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Use `--scope project` to write it to `.qwen/settings.json` of the current project instead.

Or add this to `~/.qwen/settings.json`:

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

Check: enter `/mcp` in the client.

[Official documents](https://github.com/QwenLM/qwen-code/blob/main/docs/users/features/mcp.md)

</details>

<details>
<summary><b>Kimi Code</b></summary>

Add this to `~/.kimi-code/mcp.json`:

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

For a single project use `.kimi-code/mcp.json` in the root of the repository. You can also add the server step by step with `/mcp-config` inside Kimi Code.

Check: enter `/mcp` in the client.

The older Kimi CLI, which is no longer maintained, reads `~/.kimi/mcp.json` instead; leave out `toolTimeoutMs` there.

[Official documents](https://github.com/MoonshotAI/kimi-code/blob/main/docs/en/customization/mcp.md)

</details>

<details>
<summary><b>GitHub Copilot CLI</b></summary>

In PowerShell:

```powershell
copilot mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Or add this to `~/.copilot/mcp-config.json`:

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

Check: `copilot mcp get harmonyos` in the terminal, or `/mcp` in a session.

[Official documents](https://docs.github.com/en/copilot/how-tos/copilot-cli/customize-copilot/add-mcp-servers)

</details>

<details>
<summary><b>OpenCode</b></summary>

In PowerShell:

```powershell
opencode mcp add harmonyos --global '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Without `--global` the server is written to the configuration of the current project.

Or add this to `~/.config/opencode/opencode.json` (all projects) or `opencode.json` in the project. Here the program and its arguments form one list:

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

This is the format of OpenCode 2. OpenCode 1 has no `servers` level: `harmonyos` stands directly under `mcp`.

Check: `opencode mcp list`.

[Official documents](https://opencode.ai/docs/mcp-servers/)

</details>

<details>
<summary><b>Grok Build</b></summary>

In PowerShell:

```powershell
grok mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Or add this to `~/.grok/config.toml`:

```toml
[mcp_servers.harmonyos]
command = 'D:\Tools\harmonyos-mcp\harmonyos-mcp.exe'
args = ['--config', 'D:\Tools\harmonyos-mcp\harmonyos-mcp.json']
```

With `--scope project` the entry goes to `.grok/config.toml` of the current directory. Grok also reads the servers from `~/.claude.json`, `.cursor/mcp.json` and `.mcp.json`; if the server is already registered there, nothing more is needed.

Check: `grok mcp doctor harmonyos` in the terminal, or `/mcps` in the client.

[Official documents](https://docs.grok.com/build/features/mcp-servers)

</details>

<details>
<summary><b>Droid (Factory)</b></summary>

Add this to `~/.factory/mcp.json`:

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

For a single project use `.factory/mcp.json` in its root. Droid reads the file again as soon as it changes.

Check: `droid mcp list` in the terminal, or `/mcp` in Droid.

[Official documents](https://docs.factory.ai/cli/configuration/mcp)

</details>

<details>
<summary><b>Amp</b></summary>

In PowerShell:

```powershell
amp mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Or add this to `~/.config/amp/settings.json`, or to `.amp/settings.json` in the project. The name of the entry contains a dot:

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

[Official documents](https://ampcode.com/docs/customize/mcp)

</details>

<details>
<summary><b>CodeBuddy Code</b></summary>

In PowerShell:

```powershell
codebuddy mcp add --scope user harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Or add this to `~/.codebuddy/.mcp.json` (all projects) or `.mcp.json` in the project:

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

Check: `codebuddy mcp list`.

[Official documents](https://www.codebuddy.cn/docs/cli/mcp)

</details>

<details>
<summary><b>Goose</b></summary>

Goose calls MCP servers extensions. Add this to `%APPDATA%\Block\goose\config\config.yaml`; if `extensions:` already exists, add only the part below it:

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

`timeout` is given in seconds. In the desktop app you can use Extensions → Add custom extension with the type Standard IO instead.

[Official documents](https://goose-docs.ai/docs/getting-started/using-extensions)

</details>

### Editors and IDEs

<details>
<summary><b>Cursor</b></summary>

Add this to `~/.cursor/mcp.json`:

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

For a single project use `.cursor/mcp.json` in its root. Cloud agents do not start local programs of your computer, so use a local agent.

Check: open the Customize page; `harmonyos` is listed among the MCP servers with its tools.

[Official documents](https://docs.grok.com/build/agents-window/mcp)

</details>

<details>
<summary><b>Visual Studio Code (GitHub Copilot)</b></summary>

1. Press `Ctrl+Shift+P` and run `MCP: Add Server`.
2. Choose Command (stdio) and enter this line:

```text
D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

3. Enter `harmonyos` as the server ID.
4. Choose Global and then Copilot Global, so that it works in every workspace.
5. Confirm the question whether you trust the server.

This writes `~/.copilot/mcp-config.json`, which Copilot CLI uses as well. You can also write the file yourself, or use `.mcp.json` in the root of the workspace:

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

Older versions of VS Code, and the Local harness, read `.vscode/mcp.json` in the workspace. There the first key is `servers`:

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

Check: run `Chat: Open Customizations` and open MCP Servers. The tools are used in agent mode.

[Official documents](https://code.visualstudio.com/docs/copilot/customization/mcp-servers)

</details>

<details>
<summary><b>Visual Studio 2022 / 2026 (GitHub Copilot)</b></summary>

Visual Studio 2022 needs version 17.14 or later. Add this to `%USERPROFILE%\.mcp.json` (all solutions) or to `.mcp.json` next to the solution. The first key is `servers`:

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

Check: open the Copilot chat, choose Agent and open the list of tools; turn the tools of `harmonyos` on.

[Official documents](https://learn.microsoft.com/en-us/visualstudio/ide/mcp-servers)

</details>

<details>
<summary><b>JetBrains AI Assistant (IntelliJ IDEA, CLion and others)</b></summary>

1. Open Settings → Tools → AI Assistant → Model Context Protocol (MCP).
2. Click Add, choose the JSON configuration and paste this:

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

3. Click OK and then Apply. In the column Level you choose whether the server works in all projects or only in this one.

If the server is already registered in Claude Desktop, Import from Claude takes it over. Check: the icon in the column Status shows the list of tools.

[Official documents](https://www.jetbrains.com/help/ai-assistant/mcp.html)

</details>

<details>
<summary><b>Junie and JetBrains Air</b></summary>

Add this to `~/.junie/mcp/mcp.json`:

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

For a single project use `.junie/mcp/mcp.json` in its root. For JetBrains Air put the same content into `~/.jetbrains/mcp/mcp.json` (Settings → AI → Air → MCP Servers → Edit MCPs), reload the list and start a new session.

Check: enter `/mcp` in Junie.

[Official documents](https://junie.jetbrains.com/docs/junie-cli-mcp-configuration.html)

</details>

<details>
<summary><b>Devin Desktop and Devin CLI</b></summary>

In PowerShell:

```powershell
devin mcp add -s user harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Without `-s user` the server is registered only for you in the current project; `-s project` shares it with the team through `.devin/mcp_config.json`.

Or add this to `%APPDATA%\devin\mcp_config.json`:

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

Check: `devin mcp list` in the terminal, or the page Customize → MCPs in Devin Desktop.

[Official documents](https://docs.devin.ai/cli/extensibility/mcp/configuration)

</details>

<details>
<summary><b>Google Antigravity</b></summary>

The app, the IDE and the CLI share one file. With the CLI, in PowerShell:

```powershell
agy mcp add harmonyos '--' D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --config D:\Tools\harmonyos-mcp\harmonyos-mcp.json
```

Or add this to `~/.gemini/config/mcp_config.json`:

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

In the IDE you reach the file through Manage MCP Servers → View raw config. For a single project use `.agents/mcp_config.json`.

Check: `agy mcp list` in the terminal, or `/mcp` in the CLI.

[Official documents](https://antigravity.google/docs/mcp)

</details>

<details>
<summary><b>Kiro</b></summary>

Press `Ctrl+Shift+P`, run `Kiro: Open user MCP config (JSON)` and add this. The file is `~/.kiro/settings/mcp.json`, and Kiro CLI uses it too:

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

For a single project use `.kiro/settings/mcp.json`. MCP support must be turned on in the settings (search for "MCP"). Kiro connects again as soon as the file is saved.

[Official documents](https://kiro.dev/docs/mcp/configuration/)

</details>

<details>
<summary><b>Trae</b></summary>

Open Settings → MCP, choose to add a server manually and paste this. In the agent window choose the local environment first:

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

The path of the program must not contain spaces. For a single project turn on the project MCP servers on the same page and use `.trae/mcp.json`.

Check: the server appears in the MCP list with its tools; then add it to the agent you use.

[Official documents](https://docs.trae.ai/ide/add-mcp-servers)

</details>

<details>
<summary><b>Qoder</b></summary>

1. Press `Ctrl+Shift+,` to open the Qoder IDE settings and choose MCP.
2. On the tab My Servers click + Add and enter this in the file that opens:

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

3. Close the file and save it. The link icon means that the server is connected.
4. In the details of the server set Request Timeout to 60 seconds or more.

[Official documents](https://docs.qoder.com/user-guide/chat/model-context-protocol)

</details>

<details>
<summary><b>Zed</b></summary>

Open Settings → AI → MCP Servers → Add Server → Add Local Server, or add this to the `settings.json` of Zed. The first key is `context_servers`:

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

Check: a green dot next to the server on the same page means that it is active.

[Official documents](https://zed.dev/docs/ai/mcp)

</details>

<details>
<summary><b>Cline</b></summary>

In the editor click the MCP Servers icon in the Cline panel, open the tab Configure and click Configure MCP Servers. For Cline CLI the file is `~/.cline/data/settings/cline_mcp_settings.json`. Add this:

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

Set the request timeout of the server to one minute or more in its settings.

[Official documents](https://docs.cline.bot/mcp/adding-and-configuring-servers)

</details>

<details>
<summary><b>Kilo Code</b></summary>

Add this to `~/.config/kilo/kilo.jsonc` (all projects) or `.kilo/kilo.jsonc` in the project. The program and its arguments form one list:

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

Keep `timeout`: the default of 30 seconds is too short for this server.

Check: Settings → Agent Behaviour → MCP Servers.

[Official documents](https://kilo.ai/docs/automate/mcp/using-in-kilo-code)

</details>

<details>
<summary><b>Continue</b></summary>

Create `.continue/mcpServers/harmonyos.yaml` in the workspace:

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

Instead you can copy `Examples\Configuration\claude-code.mcp.json` into the same directory; Continue reads that format too.

[Official documents](https://docs.continue.dev/customize/deep-dives/mcp)

</details>

### Desktop apps

<details>
<summary><b>Claude Desktop</b></summary>

1. Open Settings → Developer → Edit Config. This opens the directory with `claude_desktop_config.json`.
2. Add this to the file:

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

3. Quit Claude Desktop completely, also in the system tray, and start it again.

[Official documents](https://modelcontextprotocol.io/docs/develop/connect-local-servers)

</details>

<details>
<summary><b>Cherry Studio</b></summary>

1. Open Settings → MCP → MCP Servers → Add, choose the import from JSON and paste this:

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

2. Turn the server on and wait until its state is normal.
3. Edit your agent and turn the server on under MCP; servers are not assigned to agents automatically.

[Official documents](https://cherryai.com.cn/docs/zh-cn/advanced-basic/extensions/mcp/)

</details>

<details>
<summary><b>LM Studio</b></summary>

Needs version 0.3.17 or later. Open the tab Program in the right sidebar, choose Install → Edit mcp.json and add this:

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

Choose a model that can call tools and has a large context; the descriptions of all tools take up space in it.

[Official documents](https://lmstudio.ai/docs/app/mcp)

</details>

<details>
<summary><b>Warp</b></summary>

Open Settings → Agents → MCP servers, click + Add and paste this, or write it to `~/.warp/.mcp.json`:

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

For a single project use `.warp/.mcp.json` in its root; such a server must be started by hand on the same page. View Logs there shows errors.

[Official documents](https://docs.warp.dev/agents/capabilities/mcp/)

</details>

### Other clients

Look for "MCP", "local server", "command" or "stdio" in the settings of the client and enter:

| Field | Value |
|---|---|
| Name | `harmonyos` |
| Type | stdio (also called local or command) |
| Command | `D:\Tools\harmonyos-mcp\harmonyos-mcp.exe` |
| Arguments | `--config` and `D:\Tools\harmonyos-mcp\harmonyos-mcp.json`, as two separate arguments |
| Environment | empty; `HARMONY_MCP_CONFIG` with the path of the file can replace the two arguments |

Clients that run only in the cloud or in a browser cannot start a program on your computer and therefore cannot use this server.

### Check the connection

1. Restart the client or open a new session.
2. Look at the list of MCP servers: `harmonyos` must be connected and show its tools.
3. Ask the assistant: "Run `env_doctor` of harmonyos and tell me what is missing."

### If it does not connect

| Problem | What to do |
|---|---|
| The server does not start | Run `D:\Tools\harmonyos-mcp\harmonyos-mcp.exe --version` in PowerShell. It must print the version. If not, the path is wrong or the package was not unpacked completely. |
| The client reports an error in the file | Check the backslashes (`\\` in JSON), missing commas and the first key: `mcpServers`, `servers`, `mcp` or `context_servers`, depending on the client. |
| `unknown option --config` when registering | The two dashes got lost. In PowerShell write `'--'`, or edit the file of the client instead. |
| The program waits and shows nothing when started by hand | This is normal. It waits for messages of a client; press `Ctrl+C` to end it. |
| Calls end with a timeout | Raise the time limit for tools in the client to 60 seconds or more. |
| A path is refused | Add the directory to `projectRoots` and restart the client. |
| The tools are missing in the chat | Switch the chat to its agent mode, turn the tools of `harmonyos` on and open a new session. |

## Configuration

We recommend setting `projectRoots` and `cacheRoot`. Select the file with `--config` or the variable `HARMONY_MCP_CONFIG`. An entry in the file takes precedence over its environment variable.

If you omit `projectRoots`, the server uses `HARMONY_MCP_PROJECT_ROOTS`. If that provides no directories, the server uses its working directory unless it is a drive root or inside the Windows directory. An explicit empty array (`[]`) or an empty path in the array is a configuration error and prevents startup.

| Entry | Variable | Meaning |
|---|---|---|
| `devecoHome` | `HARMONY_MCP_DEVECO_HOME` | Directory of DevEco Studio. Default: found in the registry. |
| `projectRoots` | `HARMONY_MCP_PROJECT_ROOTS` (separated by `;`) | Array of absolute paths. Local files are read and written only inside these directories and `cacheRoot`. |
| `cacheRoot` | `HARMONY_MCP_CACHE_ROOT` | Directory for the caches of ohpm and hvigor. Without it, projects cannot be built unless `allowSystemDrive` is `true`. |
| `emulatorImageRoot` | `HARMONY_MCP_IMAGE_ROOT` | Directory that contains `system-image`. Default: the setting of DevEco Studio. |
| `emulatorInstancePath` | `HARMONY_MCP_INSTANCE_PATH` | Directory of the emulators. Default: the setting of DevEco Studio. |
| `allowSystemDrive` | | `true` allows files, caches, images and emulators on the Windows drive. Default `false`. |
| `allowDeviceShell` | | `true` turns the tool `device_shell` on. Default `false`. |

## Tools

The 0.2.2 source tree provides 47 tools. Use `tools/list` to check which tools your running server exposes.

| Area | Tools |
|---|---|
| Environment | `env_doctor`, `job_status` |
| Emulators | `emulator_list`, `emulator_create`, `emulator_start`, `emulator_stop`, `emulator_delete`, `emulator_image_install`, `emulator_simulate` |
| Devices | `device_list`, `device_connect`, `device_info`, `device_file`, `device_forward`, `device_shell` |
| Projects | `project_create`, `project_info`, `project_deps`, `project_build`, `project_clean`, `project_lint` |
| Apps | `app_run`, `app_install`, `app_uninstall`, `app_launch`, `app_stop`, `app_info` |
| User interface | `ui_tree`, `ui_screenshot`, `ui_action`, `ui_wait` |
| Windows and frames | `window_list`, `window_wait`, `window_trace`, `frame_capture` |
| Mouse | `mouse_drag`, `mouse_down`, `mouse_move`, `mouse_up` |
| Diagnosis | `log_read`, `crash_read`, `perf_snapshot` |
| Tests | `test_run` |
| Documents | `docs_search`, `docs_read` |
| Translations | `i18n_check`, `i18n_screenshots` |

Builds, application installation, emulator management and file transfers can return a `jobId`. Use `job_status` to wait, read the result or cancel. Cancelling a request before the server commits its response also requests cancellation of its job. After that, use `job_status` with `cancel`. Each server runs up to four jobs at a time. Retry later if the project or device is busy.

- In `project_create`, `compatibleSdkVersion` sets the minimum system version. When building an example or a generated project with a different SDK, check `targetSdkVersion` in the project's `build-profile.json5`.
- `app_run` and device tests only auto-install packages attributable to the build. Clean and rebuild ambiguous outputs. Use `skipBuild=true` only for known existing packages. For background runs, retrieve the launch screenshot with `job_status` and `get`.
- `test_run` defaults to a 600-second `timeoutSeconds` budget. Locally it covers the entire `hvigor test` command including its build stage. On a device it starts after build and installation and includes any lock-screen retry.
- `docs_read` returns `nextOffset` in bytes from the start of the document. To page through one section, repeat the same `heading` and pass `nextOffset` as `offset`.
- `log_read` and `crash_read` restrict results to the supplied `app`. Omit `app` for a device-wide query. An explicit empty string is rejected.
- `i18n_screenshots` preserves existing pictures unless you set `overwrite=true`. It reports failure if it cannot verify restoration of the original locale. In `i18n_check`, skipped files or directories and localized text without a base resource directory set `scanComplete=false`. The `truncated` flag refers only to the list of findings.
- When pulling with `device_file`, an existing local directory is a container. Pulling `/data/local/tmp/media` into an existing `D:\demo\downloads` creates `D:\demo\downloads\media`. Reuse the parent directory on retry. Passing the new `media` directory as the destination would instead target `media\media`. Even with `overwrite=true`, existing destination directories cannot be replaced or merged.
- Omit optional scope parameters such as the bundle name and control ID when unused. Empty strings are invalid. Both `app_run` and device tests use the effective bundle name for the selected product.
- MCP requests use UTF-8. A request may contain up to 65,536 JSON values and each object may contain up to 512 members. A JSON-encoded request ID can be at most 4,096 bytes long. Keep reading responses after closing the input stream. The server allows 15 seconds for draining and cleanup.

- For multilingual screenshots, `settleSeconds` defaults to 8 seconds per launch. The server checks for a stable window and may relaunch once per language if the app exited. Use `job_status` for a running job.
- A confirmed image install can retry an interrupted transfer up to twice in an explicitly configured, empty store. It skips automatic retries when files remain. Check `attempts` and `retryReason`.

### Windows, frames and mouse input

Use the selected device's display pixels for window bounds and mouse coordinates. When several devices are connected, pass the same `device` serial to each call. Check the target window and record only screens you have permission to capture.

| Tool | How to use it |
|---|---|
| `window_list` | Filter by `app` or `windowId`. Set `all=true` to include hidden and system entries. Each row includes bounds, display ID, layer, bundle, process ID, visibility and focus. |
| `window_wait` | Supply `app` or `windowId` and choose `visible` (default), `hidden` or `focused` as the `state`. For visible or focused windows, you can match `x`, `y`, `width` and `height` with a pixel `tolerance`. Use `stableSamples` for consecutive matches. `timeoutMs` defaults to 5000. Set it to 0 for one query. A timeout returns `matched=false`. |
| `window_trace` | Sample windows with the same filters as `window_list`. An empty `windows` array means no entries matched that sample. Some systems update window bounds only after the drag ends. |
| `frame_capture` | Set `saveTo` to an absolute directory under a project root or `cacheRoot`. Each run creates a new folder. The default `source="device"` saves device screenshots as JPEGs. Use `source="emulator"` for 32-bit BMPs of the selected local DevEco emulator's visible, unminimized client area, including its toolbar. Its scale and offset can differ from the device's. Capture never falls back to the Windows desktop. |
| `mouse_drag` | Drag continuously with the left button from `x,y` to `toX,toY`. Set `durationMs` to 100–10000 ms (default 800). |
| `mouse_down`, `mouse_move`, `mouse_up` | Down and move require `x,y`. Down and up accept `button` values `left`, `right` or `middle`. Always release the same button. If exactly one button is held, `mouse_up` can infer it. With several buttons held, specify `button`. Supply both coordinates or use the last known point for this device in the same session. |

Each mouse call takes exclusive access to the device and fails immediately if it is busy. After a failed or cancelled gesture the server attempts to release the button and clears the saved position. Provide both coordinates on the next release. Some emulators lose the held-button state between calls. For a continuous drag use `mouse_drag`.

To record a drag, send these three calls separately on one connection. Replace the example ID with one from `window_list`, choose a point on its title bar and adjust the destination and output path. Keep both returned job IDs and use `job_status` to retrieve each result after the drag.

```json
[
  {"name":"window_trace","arguments":{"windowId":68,"durationMs":3000,"intervalMs":50,"waitSeconds":0}},
  {"name":"frame_capture","arguments":{"saveTo":"E:\\HarmonyProjects\\captures","durationMs":3000,"waitSeconds":0}},
  {"name":"mouse_drag","arguments":{"x":1950,"y":35,"toX":1400,"toY":535,"durationMs":820}}
]
```

Both sampling tools accept `durationMs` (50–30000) and `intervalMs` (5–5000). Align samples on the same host using `startTickMs + tMs`. Inspect `queryMs` in the trace and `captureMs` in `manifest.json` for actual latency. `missedIntervals` estimates skipped sampling periods. It cannot measure display frame drops. A trace holds up to 500 samples or about 500 kB. Frame storage is capped at 768 MiB and `maxFrames` (default 180, maximum 600).

With `source="emulator"`, each job reuses its own isolated worker and bitmap buffer. High-frequency jobs can use Windows Graphics Capture, which may display a window border. The worker reads fresh graphics frames only when the capture bounds match the client area exactly. Short jobs, unsupported systems and intervals without a fresh frame use `PrintWindow` to take a new snapshot. Each BMP entry in the manifest identifies its `backend` as `graphics` or `printWindow`. Capture stops if the window is minimized, resized or changes owner.

For a concurrent drag, try `durationMs=2400`, `intervalMs=16` and `waitSeconds=0`. Start the drag in the same session and poll `job_status`. The interval is the minimum requested spacing. Estimate the job's average sampling rate including writes with `1000 × count / elapsedMs`. Static snapshots can be identical, so this rate can differ from the app's actual refresh rate.

## Example

`Examples\HelloHarmony` is a small app with tests and three languages. Copy it into one of your project directories and ask the assistant, for example:

- "Run the local tests of HelloHarmony."
- "Start an emulator, run HelloHarmony on it, click Add twice and show me a picture."
- "Run the device tests of HelloHarmony."
- "Are translations missing in HelloHarmony?"

`Examples\Kairos` is the app from the video. It has a drag-and-drop task board, a focus timer, statistics and a dark theme. The interface follows the system language. Chinese is the default, with English resources in `en_US`. Switching languages leaves your saved task titles and notes unchanged.

To compare the two interfaces, ask the assistant to run Kairos on an emulator and use `i18n_screenshots` with `zh_CN` and `en_US`.

## Safety

- Deleting an emulator, removing an app and downloading an image need `confirm=true`.
- `device_shell` is off by default.
- `docs_search` and `docs_read` send the query and the document name to a server of Huawei. The other tools talk only to local programs and to connected devices; ohpm and the image download use the servers that are set in DevEco Studio.

## Good to know

- With `cacheRoot` set, the `.ohpmrc` of your user directory is not read. Put settings for a private registry into the `.ohpmrc` of the project.
- Paths on the device may contain only ASCII characters. Local paths may contain any characters.
- The examples and projects generated by `project_create` have no signing configuration by default. Unsigned packages work only on emulators. To install on a real device, configure project signing in DevEco Studio and rebuild.
- Some seconds after the first start of an app the system may ask whether to add it to the home screen. The prompt can obscure the app even after the app named in the prompt has been uninstalled. If a device test cannot find a control, inspect `ui_tree` and `window_list` without an `app` filter. Check which app the prompt names, resolve it with `ui_action` and retry the test.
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

Copyright (c) 2026 KyleCyaN and xinhe2007

HarmonyOS-MCP is licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`).

This is an independent community project. It is not affiliated with or endorsed by Huawei. HarmonyOS and DevEco Studio are trademarks of Huawei.
