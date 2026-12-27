<div align="center">

<img src="./logo.png" alt="Cabbird 轻量版" width="160" />

# Cabbird 轻量版

《蓝色星原：旅谣》插件平台 · [轻量版源码](https://github.com/KinokoY/Cabbird/tree/lite) · [使用须知](notices/first-run.zh-CN.md)

<a href="https://discord.gg/tfeh8QQ9Vy"><img src="https://img.shields.io/badge/Discord-Join%20the%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white" alt="Join the Cabbird Discord" /></a>

<p align="center">
  <a href="docs/user-guide/README.md">用户文档</a> ·
  <a href="docs/developer-guide/README.md">开发者文档</a> ·
  <a href="docs/api-reference/README.md">API 参考</a> ·
  <a href="docs/user-guide/quickstart.md">快速上手</a> ·
  <a href="https://github.com/CabbirdAP/Kibo">Kibo 奇波</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/platform-Windows%20x64-0078D6?logo=windows" alt="Platform" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus" alt="C++20" />
  <img src="https://img.shields.io/badge/plugin%20ABI-v1-success" alt="Plugin ABI v1" />
  <img src="https://img.shields.io/badge/Unity-2022.3%20IL2CPP-000000?logo=unity" alt="Unity 2022.3 IL2CPP" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-AGPL--3.0--only-blue" alt="License" /></a>
</p>

</div>

---

## ⚠️ 免责声明

> [!WARNING]
> Cabbird 是**面向研究、诊断与插件开发**的工具，并非游戏官方支持的产品，使用风险自负，并遵守所在地区的法律法规与游戏的用户协议。
>
> 日志、崩溃转储、Profile 数据与诊断包**可能包含敏感信息**，分享前请审查并脱敏。
>
> 插件是在游戏进程内运行的原生 DLL，只使用来源可信的插件。包结构和兼容性校验无法证明插件安全。

## 🧾 开源许可

本项目以 [**GNU Affero General Public License v3.0（AGPL-3.0-only）**](LICENSE) 分发，第三方组件及其各自的许可证见 [`NOTICE`](NOTICE) 与 `third_party/licenses/`。

## 轻量版功能

轻量版只打包以下七个插件。在游戏内按 `Insert` 打开 **插件** 页，按需启用。启动器和插件均不自动检查更新，使用统计默认关闭。

| 插件 | 作用 |
| --- | --- |
| **反虚化** | 镜头贴近或掠过角色时保持模型可见 |
| **后台静音** | 切到后台时静音，回到游戏或停用插件时恢复声音 |
| **奇波放生** | 按规则放生、批量锁定或解锁仓库奇波，支持导出数据 |
| **野外奇波蛋** | 标出当前地图已确认的野外奇波蛋，显示距离和已知品质 |
| **家园生产计划** | 按优先级、材料保留量和产物库存上限安排生产 |
| **帧率解锁** | 调整前台帧率，失焦或最小化时可单独限帧 |
| **特殊奇波标记** | 进图时自动扫描特殊奇波，或按 `F9` 手动扫描 |

## 🚀 快速上手

1. 将运行包完整解压到独立目录，保留 `CabbirdLauncher.exe` 和同级的 `Cabbird` 文件夹。启动器需要管理员权限。
2. 在 **启动** 页选择包含 `AzurPromilia.exe` 的游戏目录。默认直接启动游戏，若要通过官方启动器进入，请关闭 **直接启动游戏** 并选择官方启动器目录。
3. 确认游戏已退出，点击 **启动并附加**。进游戏后按 `Insert` 展开主窗口，按 `Delete` 隐藏或恢复界面。
4. 在启动器的 **设置 → 外观** 或游戏内的 **设置 → 界面** 选择 **浅色**（默认）、**深色** 或 **自定义**。配色和自定义颜色只需保存一次，另一端下次打开时生效。

启动器和游戏内分别使用不同的内置背景，可见度默认为 75% 和 25%。游戏内默认缩放 150%，窗口不透明度 100%。详见[配置参考](docs/user-guide/configuration.md)。

从源码构建（开发者）：

```powershell
.\build.cmd
```

需要 Windows x64、Visual Studio 2022 C++ 工具链和 CMake 3.22+。`build.cmd` 使用 `windows-vs2022` 与 `windows-relwithdebinfo` 预设，产出运行包 `.build\windows-vs2022\game-package\`；`build.cmd package` 另外暂存 Tools 和 SDK，`build.cmd fixtures` 显式构建平台预览。详见[从源码构建](docs/developer-guide/building.md)。

## 📚 文档

| 文档集 | 面向 | 内容 |
| --- | --- | --- |
| [📘 用户文档](docs/user-guide/README.md) | 使用者 | 安装、内建插件、配置和故障排查 |
| [🛠️ 开发者文档](docs/developer-guide/README.md) | 插件作者与框架贡献者 | 从源码构建、插件开发、架构和贡献流程 |
| [📑 API 参考](docs/api-reference/README.md) | 插件作者 | 纯 C ABI v1：生命周期、服务表、Manifest 与 capability |

项目级参考：[架构概览](docs/developer-guide/architecture.md)与 [`AGENTS.md`](AGENTS.md)。

## ❓ 常见问题

> [!TIP]
> 更多问题见[故障排查与 FAQ](docs/user-guide/troubleshooting.md)。

- **按 `Insert` 没反应？** 在启动器 **设置 > 启动设置** 修改主窗口快捷键；若用 `Delete` 隐藏过全部界面，再按一次恢复。
- **插件加载失败？** 确认插件目录包含 `manifest.json` 和 `plugin.dll`；游戏更新后，依赖的 Profile 或服务可能需要重新适配，可在 **诊断** 中查看原因。
- **日志在哪？** 运行包的 `Cabbird\logs\cabbird-runtime.jsonl` 记录宿主与插件日志，`Cabbird\cabbird-platform.log` 记录界面与渲染问题。

## 💻 开发指南

- [从源码构建](docs/developer-guide/building.md) — 环境、构建预设、产物与发布打包
- [架构概览](docs/developer-guide/architecture.md) — 模块边界、线程域与生命周期
- [插件开发](docs/developer-guide/plugin-development.md) — SDK、Manifest、配置持久化与热重载
- [贡献指南](docs/developer-guide/contributing.md) — 工作流、ABI 约定与验证要求

仓库 [`examples/`](examples/README.md) 提供四个独立 SDK 示例：C 界面插件、Tick 计数、配置持久化和 Unity 实体检查。插件还可使用[本机网页 API](docs/api-reference/web.md)与 [WebSocket](docs/api-reference/websocket.md)连接外部界面。

新插件可以从 [CabbirdPluginTemplate](https://github.com/CabbirdAP/CabbirdPluginTemplate) 的 **Use this template** 创建独立仓库，模板包含 SDK 构建、本地化与发布流程。

## ❤️ 鸣谢

- [Dear ImGui](https://github.com/ocornut/imgui) — 内嵌图形界面
- [MinHook](https://github.com/TsudaKageyu/minhook)（含 Hacker Disassembler Engine 32/64）— 函数 hook 与指令长度解码
- [nlohmann/json](https://github.com/nlohmann/json) 与 [JSON schema validator](https://github.com/pboettch/json-schema-validator) — JSON 解析与 Profile / Manifest Schema 校验
- [Noto Sans CJK](https://github.com/notofonts/noto-cjk) — 中英文 UI 字体
- [miniz](https://github.com/richgel999/miniz) — 插件包 ZIP 解析
