# 原生 Mod 迁移到 SDL C 协议

SDL SDK 使用 BML_GetModInterface 和模块内 C++ wrapper。原先 IMod/IBML 入口的 SDL
Mod 必须重新编译；独立原 Windows 分支的 ABI 不在本次迁移范围。
现有功能与事件时序保留；旧 I* 类型及实现已删除，不再作为私有兼容层存在。

| 原写法 | 当前写法 |
| --- | --- |
| IMod 派生类、IBML* 构造参数 | Mod::Instance 派生类、默认构造 |
| GetID/GetName/GetVersion/GetAuthor/GetDescription/GetBMLVersion | BML_DEFINE_MOD 的命名字段（或 Mod::Definition 工厂） |
| BMLEntry/BMLExit | BML_DEFINE_MOD(Type, Factory)，或 Mod.h 中的纯 C 表 |
| RegisterDependency/RegisterOptionalDependency | Create 前的 Definition.Dependencies |
| OnLoad/OnUnload/OnProcess/OnRender | 名称保留，增加 const BML::Context & |
| 各游戏事件 override | 通过 `ctx.Events().On*`（`Events.hpp`，底层为 `Events.h` 的版本化 `bml.event` C 表）订阅，返回受 `ModSlot` 管理的 `Events::Handle` |
| 引擎事件的裸 CK 参数 | 具名记录、ObjectRef、借用 span |
| GetLogger()->Info/Warn/Error | `ctx.Log().Info/Warn/Error`，UTF-8 文本 |
| GetConfig/GetProperty、IProperty | Config::View(ctx)、DeclareProperty/FindProperty、Property 值 |
| SetDefaultInteger/Float/Boolean/String/Key | Property::SetDefault，分别用 int32_t/float/bool/string/uint32_t |
| SetInteger/Float/Boolean/String/Key | Property::Set，使用相同的类型 |
| AddTimer/AddTimerLoop | `Timer::Handle`（析构自动取消可搭配 `BML::Scoped<Handle>`），显式区分毫秒/tick |
| InputHook 普通/原始查询 | Input::View 的 ReadKeyboard/ReadMouse/ReadJoystick，可选 INPUT_RAW |
| Block/Unblock | `Input::Block`（或 `Input::ScopedBlock`），每次获取对应一份独立计数 |
| GetCKContext/GetRenderContext | 可选 Engine::BorrowContext/BorrowRenderContext |
| Get*ByName 后直接操作对象 | Scene ObjectRef，或显式 Engine 下 CKContext 的原有查询 |
| IsIngame/IsPaused/IsPlaying、作弊、分数 | Gameplay 的状态、作弊、energy/highscore 接口 |
| ExitGame、类型注册、渲染选项 | 显式接收 Context 的 Gameplay 方法（跳过下一帧渲染与宽屏改用 `ctx.Scene().SkipNextRender()` / `SetWidescreenAdjustment(...)`） |
| SetIC/RestoreIC/Show | Context + ObjectRef 的 Scene 方法 |
| Bui.h、BGui、ModMenu::Page | `Bui.hpp`（`BML::Bui`）与 `Menu.hpp`（`ctx.Menu()`） |
| ExecuteBB | `BML::Behavior` `Session`/`Blocks`/`Call`/`Task`/`Instance` |
| `ScriptHelper.h`（`FindFirstBB`、`CreateBB`、`CreateLink`、`SetParamValue`、`SetAttribute` 等） | `BML::Behavior`（`Graph::FindFirst`/`FindNth`/`FindNext`、`Edit` + `Session::Apply`、`LiveNode`、`LiveSlot`、`Value::Key`）与 `BML::Engine::SetAttributeInt` |
| 旧 C++ provider bootstrap | 声明 provider 依赖，复用 Interface.h/.hpp 的 C 表（`BML_GetModInterfaceFor`） |

配置文件、Command、Behavior、IMC 的既有协议与语义保留；Mod API major 2 在
`BML_ModCallbacksV2` 中仅保留 `OnLoad`、`OnUnload`、`OnProcess`、`OnRender` 4 个入口
（业务事件统一由 `Events.h` 的版本化 `bml.event` C 表订阅），并在
`RegisterInterface`/`UnregisterInterface`、`GetModInterfaceFor`、`Command`、`Events`、
`ModMenu`、`BML_Imc_OpenClient`、`Behavior::OpenSession` 以及
`BML_DataShare_Watch`/`CancelWatch` 上统一显式传入 `BML_ModContextHandle`（移除返回地址推断）。

## 第二版接口表标识

提供方与消费方应使用同一版 SDK 重新编译，通过公共头的接口 ID 宏查询。
模块仍导出 `BML_GetModInterface`，嵌入描述符使用协议名称 `mod_api = "bml.mod"`
和 `mod_api_major = 2`。入口返回的表标识为 `bml.mod.v2`，回调结构名为 `BML_ModCallbacksV2`。

| 退役的表 ID | 当前表 ID | 当前 C 类型 |
| --- | --- | --- |
| `bml.mod` | `bml.mod.v2` | `BML_ModInterfaceV2` |
| `bml.command` | `bml.command.v2` | `BML_CommandInterfaceV2` |
| `bml.behavior` | `bml.behavior.v2` | `BML_BehaviorInterfaceV2` |
| `bml.mod-menu` | `bml.mod-menu.v2` | `BML_ModMenuInterfaceV2` |
| `bml.speedrun` | `bml.speedrun.v2` | `BML_SpeedrunInterfaceV2` |
| `bml.ui` | `bml.ui.v2` | `BML_UIInterfaceV2` |

## 已移除的兼容接口

源码和安装后的公共 SDK 均不再包含 IMod.h、IBML.h、IMessageReceiver.h、IConfig.h、
ICommand.h、ILogger.h、InputHook.h、ExecuteBB.h、ScriptHelper.h、Gui.h、ModMenu.hpp、ModInterface.hpp 和 RefCount.h。
宿主以组合的 ModRecord 和服务实现管理生命周期，不保留旧 I* 继承体系，私有 ScriptHelper 实现亦已删除。
旧 `MOD_EXPORT` 和 `DECLARE_BML_VERSION` 宏已移除；C++ 用 `BML_DEFINE_MOD`，
纯 C 入口用 `BML_MOD_ENTRY(int)`，最低版本要求放在 Mod 定义中。

| 已移除导出 | 替代用法 |
| --- | --- |
| BML_GetLoaderPathW/Utf8、BML_GetModRootW/Utf8 | `ctx.Resources().Directory(BML::Directory::*)` |
| BML_UnregisterCommand | `Command::Handle::Cancel()`（可选用 `BML::Scoped<Command::Handle>` 包装） |
| BML_SetCommandStatus | 命令回调直接返回 shell 状态 |
| BML_GetCommandInput | `Command::Call::Input()` |
| BML_Get/SetConfigPropertyEditor、BML_GetConfigPropertyChoiceCount/Choice、BML_SetConfigPropertyChoices | `Config::Property::Read()` / `SetEditor()` / `SetChoices()` |
| ExecuteBB 的 C++ 导出 | Behavior Session/Blocks/Call/Task/Instance |
| 37 组文件操作、词法路径、系统路径、属性、I/O 与目录枚举的 `BML_*A` / `BML_*W` 导出（共 74 项） | 同词干 `BML_*Utf8` 导出（含 `BML_ListFilesUtf8Ex` / `BML_ListDirectoriesUtf8Ex`，或 `File.hpp` 中的 `BML::File` / `BML::Path`） |
| `BML_AnsiToUtf16`、`BML_Utf16ToAnsi`、`BML_ToWString`、`BML_ToString` | 显式 `BML_Utf8ToUtf16` / `BML_Utf16ToUtf8`（不隐式按活动代码页转换） |

`BML_DIR_*` 目录编号保留在 `Mod.h`。`BML.h` 保留 68 项纯 UTF-8 与显式编解码工具导出：
堆分配/释放（含 `BML_FreeWString`、`BML_FreeWStringArray`）、字符串哈希（含 `BML_HashWString`）、
终端转义剥离（`BML_StripAnsiCodes`）、显式 UTF-8/UTF-16 转换（`BML_Utf8ToUtf16`/`BML_Utf16ToUtf8`），
以及 UTF-8 文件、词法路径（含 `BML_GetDriveUtf8`、`BML_GetDriveAndDirectoryUtf8`）与 ZIP 工具。
跨堆返回缓冲区一律由对应的 `BML_Free*` 释放，禁止使用 `free` 或 `delete[]`。
脚本接口和既有配置文件格式保持原样。

推荐将 `BML::Scoped<Handle>`（或仅由宿主在卸载时清理的 `Handle`）放在 Instance 成员中。
跨回调需要 Context 时保存值，后续回调优先使用自己的 Context 参数。
不要捕获事件 string_view/span 或裸 CK 指针用于延迟工作：复制确有需要的数据，
或保留 ObjectRef/CKObjectHandle，在使用时重新解析。
业务资源在 OnLoad 注册，OnUnload 能处理部分初始化并停止外部线程。
宿主在 Destroy 前清理剩余 SDK 归属注册。

Timer 回调内可自 Cancel。自然完成和重复 wrapper Cancel 是幂等的；真实取消失败仍返回错误并保留
释放责任。原始 C Cancel 对未知句柄继续返回 INVALID_HANDLE。脚本 TimerHandle 的丢弃行为不变。

核心只需 BML::BML；直接 CK/ImGui 调用才增加 BML::Engine、BML::ImGui，匹配其完整依赖 ABI。
引擎、SDL 和 ImGui 的共享状态归 Player 进程，不要再次静态链接一份。

SDK 模板和十二个仓库 Mod 已迁移，可作为源码参考。
当前执行记录和未验收目标见[验证状态](validation.md)，发布门槛见
[发布手册](https://github.com/doyaGu/BallanceModLoaderPlus/blob/sdl/RELEASING.md#native-c-protocol-release-gate)。
