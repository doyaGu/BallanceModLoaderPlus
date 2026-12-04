# 选择原生 API

原生作者使用版本化 C 表之上的 C++ wrapper；类、STL 和虚调用留在 Mod 模块内。
C11 作者直接使用同一份 .h 表。原生和脚本共享同一份 Loader 服务状态。

| 需要 | 使用 |
| --- | --- |
| 身份、生命周期与帧钩子 | `Mod.h/.hpp`、`Instance`（`OnLoad`/`OnUnload`/`OnProcess`/`OnRender`）、不可变 `Definition` |
| 游戏、引擎、配置、命令与 GUI 绘制事件 | `Events.hpp`（`ctx.Events().On*` / `OnGUI`，或直接重写 `Instance::OnGUI`） |
| 日志、目录、Mod 查询、资源 | BML::Context |
| 配置值和菜单编辑元数据 | Config::View / Property |
| 一次、循环、有限重复计时器 | `Timer::Handle` / `BML::Scoped<Timer::Handle>`，显式毫秒/tick |
| 键鼠/手柄快照、计数屏蔽 | `Input::View` / `Input::Block`（或 `ScopedBlock`），RAW 读取原始状态 |
| 命令与补全 | `Command::Handle` / `BML::Scoped<Command::Handle>` |
| 对象身份、场景状态 | `Scene.h/.hpp`（`ctx.Scene()`）、已有 ObjectRef |
| 游戏、作弊、分数、能量、关卡数据 | `Gameplay.h/.hpp`（`ctx.Gameplay()`） |
| CK 时钟/tick、计速器 | `Time.h/.hpp`（`ctx.Time()`）、`Speedrun.h/.hpp`（`ctx.Speedrun()`） |
| 装载阶段球/地面/机关类型注册 | 通过 `ctx.Gameplay()` 提交 Gameplay 定义 |
| 下一次 Render 跳帧、宽屏 | `ctx.Scene().SkipNextRender()` / `ctx.Scene().SetWidescreenAdjustment(...)` |
| 初始条件、可见性 | `ctx.Scene().SetIC` / `RestoreIC` / `Show` |
| 消息、HUD、临时覆盖与输入捕获快照 | `HUD.hpp`（`ctx.HUD()`）或纯 C `UI.h` |
| 内建菜单开闭与 Mod 详情自定义页面 | `Menu.hpp`（`ctx.Menu()`）或纯 C `ModMenu.h` |
| Ballance 风格即时 UI（在 `OnGUI` / 菜单绘制中） | `Bui.hpp`（`BML::Bui`）、`BML::Bui::Frame&` 与本地 Window/Page/Menu |
| 原型、Block、执行、图编辑与运行期节点/参数槽访问 | `Behavior.hpp`（`bml.behavior.v2 2.1`）、`Behavior/Blocks` |
| 直接 CK 对象/管理器与实体属性 | `Engine.hpp`（`BML::Engine::SetAttributeInt`）+ `BML::Engine`，然后复用现有 CK2 API |
| 直接使用宿主 ImGui | ImGui.hpp + BML::ImGui |
| 高级控件 flags/callback | Bui/ImGui.hpp，依赖 Engine + ImGui |
| 命名字节共享 | DataShare |
| 原生/脚本类型化服务 | 生成的 IMC RPC/Topic/future |
| 原生 provider 进程内 C 表 | Interface.hpp，并声明 provider 依赖 |
| UTF-8 文件/路径/ZIP、显式 UTF-8/UTF-16 与堆分配工具 | `BML.h`（`BML_*Utf8` / `BML_Utf8ToUtf16` / `BML_Utf16ToUtf8`），按对应 `BML_Free*` 释放 |

BMLAll.h 汇总核心。引擎相关 Blocks、Guids、TypeConvert 和直接 CK/ImGui
访问需要显式扩展目标。IMod、IBML、ScriptHelper 和旧服务虚表已连同私有实现移除。内部身份使用组合的
ModRecord；作者 Instance 的虚调用仅在 Mod 模块内发生。

普通跨 Mod 服务用 IMC。确需进程内函数表的原生基础设施可以使用 provider C 表，消费者必须声明
依赖。宿主先完成消费者卸载，再清理 provider；缓存一个未声明 provider 的指针不构成保活。

新调用通常返回 BML_OK 或负错误码，Result 只拥有显式请求的值，事件视图仍为借用。
主通知失败会停用 owner；普通服务错误、命令退出状态由调用方处理。
旧 BML.h 工具保留其 0/1 约定，默认服务和引擎操作仍要求游戏线程。

参见[原生 API](native-mod-api.md)、[迁移](native-mod-migration.md)、
[Behavior](behavior-authoring.md)、[IMC](imc.md)。
