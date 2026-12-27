# 轻量版配置参考

各版本请使用独立的运行目录。下表中的路径以 `CabbirdLauncher.exe` 所在目录为起点。

| 文件 | 用途 |
|---|---|
| `CabbirdLauncher.json` | 游戏路径、启动方式、语言、启动器背景偏好与交互帧率 |
| `Cabbird/config/platform-settings.json` | 两端共用的配色方案和自定义颜色，以及游戏内界面、输入和诊断设置 |
| [`Cabbird/cabbird.ini`](../../config/cabbird.ini) | 平台、快捷键、使用统计和性能设置 |
| `Cabbird/config/plugin-enablement.json` | 各插件的启用状态 |
| [`Cabbird/plugin-repositories.json`](../../config/plugin-repositories.json) | 插件源默认关闭，列表为空 |
| [CN](../../profiles/cn/unity-build-profiles.json) / [Global](../../profiles/global/unity-build-profiles.json) / [Japan](../../profiles/jp/unity-build-profiles.json) | 各客户端的 Unity 兼容资料 |

### 配色与背景

启动器的 **设置 → 外观** 和游戏内的 **设置 → 界面** 提供 **浅色**（默认）、**深色** 和 **自定义**。配色方案及五项自定义颜色只保存在 `Cabbird/config/platform-settings.json`，在任一端保存后，另一端下次打开时生效。

两端独立设置背景图和可见度。切换配色时保留各自的背景。

| 界面 | 默认布局 | 内置背景 | 默认可见度 |
|---|---|---|---|
| 启动器 | [`Cabbird/config/themes/layout.launcher.json`](../../config/themes/layout.launcher.json) | 雪跡梅香 | 75% |
| 游戏内 | [`Cabbird/config/themes/layout.json`](../../config/themes/layout.json) | 旅途风花（长裙版） | 75% |

背景可见度控制壁纸的显示强度，窗口不透明度作用于整个游戏内界面。游戏内默认缩放 150%，窗口不透明度 100%。

### 启动方式

**直接启动游戏** 默认开启，对应 `CabbirdLauncher.json` 中的 `skipOfficialLauncher`。关闭后请指定官方启动器目录。启动器的交互帧率默认 120 FPS，可选 15、30、60、120 或 240 FPS。

## 1. `cabbird.ini`

随包提供的默认值：

```ini
[Analyzer]
PipePrefix=Cabbird
MaxScanResults=1024

[Telemetry]
Enabled=0

[Platform]
Enabled=1
Visible=1
Embedded=1
AttachToProcessWindow=1
ToggleKey=45
HideAllKey=46
Language=auto
PluginDirectory=plugins

[Performance]
UpdateSlowMilliseconds=2
DrawSlowMilliseconds=4
PlayerSnapshotTickInterval=1
EntitySnapshotTickInterval=1
DirectPositionCall=1

[Profiles]
Game=ap
```

| 键 | 含义 |
|---|---|
| `[Analyzer] PipePrefix` | 诊断命名管道前缀；`cabbird-cli` 连的是 `\\.\pipe\LOCAL\<前缀>-<pid>` |
| `[Analyzer] MaxScanResults` | 内存扫描结果上限 |
| `[Telemetry] Enabled` | 使用统计，默认 `0`（关闭） |
| `[Platform] Enabled` / `Visible` | 平台是否启用 / 主窗口是否默认展开 |
| `[Platform] Embedded` | 使用嵌入渲染（游戏内覆盖层）；日服客户端会忽略该键并改用独立覆盖窗口 |
| `[Platform] AttachToProcessWindow` | 把界面挂到目标进程窗口 |
| `[Platform] ToggleKey` | 主窗口快捷键，**Win32 虚拟键码**；`45` = `VK_INSERT` |
| `[Platform] HideAllKey` | 隐藏或恢复全部 UI，**Win32 虚拟键码**；`46` = `VK_DELETE` |
| `[Platform] Language` | `auto` / `en-US` / `zh-CN` / `zh-TW`；改完需要重启 Cabbird 才生效；自动模式识别简中与台湾、香港、澳门的繁中系统语言 |
| `[Platform] PluginDirectory` | 相对宿主根目录的插件扫描目录，默认 `plugins` |
| `[Performance] UpdateSlowMilliseconds` / `DrawSlowMilliseconds` | 回调慢调用阈值（界面里显示为 Update 2 ms / Draw 4 ms 预算） |
| `[Performance] EntitySnapshotTickInterval` | **实体走查**每多少 tick 重建一次实体集合，1 = 每 tick，默认 `1`。走查真正贵的是「读一个实体的世界坐标」：走 `il2cpp_runtime_invoke` 实测约 1.29 ms/次（158791 µs / 123370 次），~80 个实体就是 ~106 ms/tick；现在坐标改走**直接调用编译体**（调用约定从本 build 的机器码里读出，调用前逐字节校验 profile 记录的 prologue），因此**坐标和 box 每 tick 都是新的**，这个值只剩下「实体集合 / 名称 / 分类的重建频率」这一层含义——调大它只会让新刷出的实体最多晚 `interval-1` 个 tick 进列表。只有直接调用被拒绝时（profile 缺失 / prologue 不匹配 / 调用出错 / 与反射结果不一致），适配器才会把它下限抬到 `8`，那时代价回到 ~1.29 ms/实体；拒绝原因在状态文档的 `directPosition` 字段里，逐次代价在 `directPositionMicros`/`directPositionReads`（对照反射路径的 `positionMicros`/`positionReads`）里。ESP 启动后的第一次走查、以及场景失效后的恢复走查都不受它限制 |
| `[Performance] DirectPositionCall` | **实体走查是否可以直接调用 `UnityEngine.Transform::get_position` 的编译体**，默认 `1`（开）。这是移植版里唯一一处会**调用**游戏代码而不是读它的地方；关掉（`0`）后坐标回到 `il2cpp_runtime_invoke` 反射路线，代价约 1.29 ms/实体，此时上面的采样间隔会被下限抬到 `8`。直接调用不是凭信任使用的：调用前从活进程重读该函数前 24 字节与 profile 比对、跨调用对托管对象打 canary、返回值必须与反射结果一致，任何一条不过就**永久拒绝**该路径并把原因写进状态文档的 `directPosition` 字段；调用若触发访问违例会被 SEH 捕获（映射进游戏的宿主 DLL 已用 `RtlAddFunctionTable` 注册 `.pdata`），累计 8 次后同样永久回退。留这个开关是为了让「崩溃是不是这条快路径造成的」能用一行配置回答，而不必改代码重编译 |
| `[Performance] PlayerSnapshotTickInterval` | 玩家快照的采样间隔，单位为 Game tick，默认 `1`。首次请求或读到超过 250 ms 的旧快照时，下一个 Game tick 会优先采样，无需等满间隔。玩家 getter、字段与类型解析按 adapter generation 缓存 |
| 旧 `[Performance] ActorSnapshotTickInterval` | 已移除。Unity 的实体集合由 `EntitySnapshotTickInterval` 控制，读取旧键时记录配置诊断 |
| `[Profiles] Game` | 目标游戏 id，本作是 **`ap`**（AzurPromilia） |

启动器的 `设置 → 主窗口快捷键` 改的就是 `[Platform] ToggleKey`，写回启动器旁
`Cabbird\cabbird.ini`，与实际加载的 Core 使用同一份配置。切换启动器语言时，也会将
`[Platform] Language` 写入这份配置，在下次加载 Core 时生效；切换客户端或游戏目录不改变配置位置。
`Delete` 是隐藏或恢复全部 UI 的独立快捷键；主窗口快捷键只控制主面板。

## 2. `cabbird_overlay.ini`

宿主运行时的开关。文件本身就是最完整的说明，下面只摘结构：

| 段 / 键 | 默认 | 含义 |
|---|---|---|
| `[runtime] enable_hooks` | 1 | 0 = 完全不碰游戏，只记录加载了什么 |
| `[runtime] enable_overlay` | 1 | 0 = 钩 Present 但什么都不画（隔离「钩子活不活」） |
| `[runtime] init_delay_ms` | 1500 | 触碰进程前先等引擎启动 |
| `[runtime] retry_interval_ms` / `retry_attempts` | 500 / 20 | 假设备创建的退避策略，0 = 无限重试 |
| `[overlay] wndproc_hook` | 0 | 子类化游戏窗口过程以接收输入；最侵入的一步，默认关 |
| `[overlay] status_text` | 1 | 是否画状态文字 |
| `[logging] level` | 3 | 0 关 / 1 error / 2 info / 3 debug |
| `[logging] debugger` | 1 | 同时镜像到 `OutputDebugString` |
| `[manual_map] il2cpp_probe` / `il2cpp_probe_after_frames` | 1 / 240 | 探针**在渲染满 N 帧之后**才启动 |
| `[manual_map] il2cpp_dump*` | 0 | 类型系统 dump 的各开关 |

> [!WARNING]
> 轻量版未打包 `UnityDump`，`[manual_map] il2cpp_dump*` 不生效。

## 3. `plugin-enablement.json`

由宿主在首次扫描插件后创建/更新，Schema 见
[`schemas/plugin-enablement.schema.json`](../../schemas/plugin-enablement.schema.json)。
同一份文件里的 `defaultEnabled` 决定新插件的初始状态。宿主对这个文件挂了文件监听，
**改动会被热加载**（`src/plugin/plugin_manager.cpp` 的 `enablement_file_watcher_`）。

## 4. `plugin-repositories.json`

轻量版的插件源默认关闭，没有预置源。**插件** 页仅管理已安装的插件，启动器和游戏内界面都不提供更新入口，也不会自动检查更新。

## 5. `unity-build-profiles.json`

描述某个游戏 build 的符号。随包的一份：

```json
{
  "schema": 1,
  "profiles": [
    {
      "id": "ap-1.0.1.1",
      "game": "AzurPromilia",
      "gameAssembly": "GameAssembly.dll",
      "methods": {
        "unity.playerloop.dispatch": {
          "type": "Runtime.Extension.UPlayerLoop",
          "method": "Dispatch",
          "signature": "System.Void Dispatch()",
          "token": "0x6000F71",
          "rva": "0x68C1F20",
          "prologue": "48895C2408574881EC900000000F29B42480000000803DBB"
        }
      }
    }
  ]
}
```

`unity.playerloop.dispatch` 是**游戏自己的帧边界**，也就是挂游戏域 tick 的正确位置。
CN / Global / Japan 资料分别位于 `profiles/cn/`、`profiles/global/` 和 `profiles/jp/`，宿主在发布 Unity 服务前等待模块加载，
按记录的帧入口字节选择对应文件；活动 Profile 同时用于帧时钟、玩家移动与坐标绑定，入口失配时停止相关功能。
Profile 没有绑定成功时，依赖它的 Unity 服务会按 `UNAVAILABLE` 降级，
插件窗口会显示 unavailable 而不是崩溃——`诊断 → 概览 → 游戏运行时与 Profile` 与 `诊断 → 开发者` 能看到级别与原因。

这份文档是诊断中 Unity 运行时绑定状态的数据源。插件随包的 `profile/` 通过 `cabbird.profile`
读取，描述各插件自己的兼容数据；当前 Unity build 的绑定依据仍由这里统一报告：

| 页面字段 | 来源 |
|---|---|
| `构建 ID` | `profiles[].id` |
| `Profile 来源` | 该文件在运行目录下的路径 |
| `Profile 哈希` | 该文件的 SHA-256 |
| 功能矩阵每一行 | `methods` 里的一个方法键 |
| 该行的 `可用` / `验证` | 宿主的**实际绑定结果**：`metadata` = 走 IL2CPP 元数据解析，`profile` = 用记录在案的 RVA + `prologue` 校验后绑定；未绑定则写失败原因 |

级别由绑定结果决定：全部绑定 = `支持`，部分绑定 = `部分可用`，一个都没绑定 = `仅核心`，
文档缺失或损坏 = `未知`（原因写具体错误）。所以**加一个方法就多一行矩阵**，
不需要改代码，也不需要造一份上游格式的 profile。

## 6. 语言与文案

宿主文案在 `locales/host/{en-US,zh-CN,zh-TW}.json`，插件跟随宿主语言，文案在各自目录的 `locales/`（例如
`plugins/HomeProduction/locales/zh-CN.json`）。找不到对应语言的文案时回退到英文。

在 **设置 → 界面** 可调整缩放（100% 至 200%）和窗口不透明度（10% 至 100%），每次调整 5 个百分点。
进入游戏时默认展开 **插件** 页。要恢复上次打开的页面，可在 **设置 → 界面** 开启 **记住上次页面**。这里也能开启减少动效和降低透明效果。
