# 轻量版快速上手

## 1. 准备运行包

将轻量版解压到独立目录，保留 `CabbirdLauncher.exe` 和同级的 `Cabbird` 文件夹，避免覆盖其他版本的插件和设置。只有源码时，请从 [lite 分支](https://github.com/KinokoY/Cabbird/tree/lite) 按[构建说明](../developer-guide/building.md)运行 `build.cmd`。

> [!WARNING]
> Cabbird 是第三方工具，使用可能违反游戏用户协议并导致账号处罚。请先阅读[使用须知](../../notices/first-run.zh-CN.md)。

## 2. 打开启动器

双击 `CabbirdLauncher.exe`，按系统提示授予管理员权限。

在 **设置 → 外观** 选择 **浅色**（默认）、**深色** 或 **自定义**。游戏内 **设置 → 界面** 共用同一套配色和自定义颜色，任一端保存后，另一端下次打开时生效。两端的背景独立，可见度均默认为 75%。游戏内默认缩放 150%，窗口不透明度 100%。

## 3. 启动游戏

1. 点击 **选择游戏目录**，选择包含 `AzurPromilia.exe` 的目录。
2. **直接启动游戏** 默认开启。若要通过官方启动器进入，请关闭此项并选择官方启动器。
3. 确认游戏已退出，点击 **启动并附加**。若关闭了 **直接启动游戏**，请在官方启动器中启动游戏。

## 4. 打开游戏内界面

轻量版默认展开 **插件** 页，按 **`Insert`** 折叠或展开主窗口。若想启动时折叠窗口，可将 `Cabbird/cabbird.ini` 中 `[Platform]` 下的 `Visible` 改为 `0`。
也可以在启动器的 `设置 → 主窗口快捷键` 里改，改动会写回 `cabbird.ini`。
`Delete` 隐藏全部 Cabbird 界面，再按一次恢复。插件会继续运行。

## 5. 启用插件

点击 **插件**，找到需要的插件并打开开关。轻量版只包含[七个内建插件](../../README.md#轻量版功能)，默认关闭。启用状态保存在 `Cabbird/config/plugin-enablement.json`。

例如，启用 **后台静音** 后切到其他窗口，游戏声音应静音，切回游戏后应恢复。若插件未能运行，可在 **诊断** 查看原因。分享日志前请先检查并清除敏感信息。

## 6. 离线预览（可选）

开发者可运行 `build.cmd fixtures` 构建独立预览，在普通窗口中检查管理界面。以下命令渲染 30 帧后退出，预览不会连接游戏。

```powershell
.\.build\windows-vs2022\RelWithDebInfo\cabbird-platform-preview.exe --frames=30
```

## 7. 下一步

- 想改切换键、语言、插件目录、运行时开关 → [配置参考](configuration.md)；
- 界面不出现、插件不加载、功能显示不可用 → [故障排查与 FAQ](troubleshooting.md)；
- 想自己写插件 → [插件开发](../developer-guide/plugin-development.md)。
