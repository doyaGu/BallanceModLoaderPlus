# 原生 Mod API

SDL 原生 Mod 使用版本化的 `bml.mod` C 协议。C++ SDK 是头文件内的作者接口：
类、STL 对象、虚调用和回调捕获都留在 Mod 模块内部，宿主只接收 C 记录、句柄和函数指针。
原 Windows 后端在独立分支维护。

## 入口与事件

```cpp
#include <BML/Events.hpp>
#include <BML/Mod.hpp>

class MyMod final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override {
        ctx.Log().Info("My Mod 已装载");
        m_StartLevel = ctx.Events().OnStartLevel([ctx](const auto &) {
            ctx.Log().Info("关卡开始");
        }).Value();
    }

private:
    BML::Scoped<BML::Events::Handle> m_StartLevel;
};

BML_DEFINE_MOD(MyMod, {
    .Id = "example.my-mod",
    .Name = "My Mod",
    .Version = "1.0.0",
})
```

`BML_DEFINE_MOD` 导出 `BML_GetModInterface`。反复查询得到同一份不可变声明，
查询不会构造 Mod。宿主复制声明、检查协议和依赖后，才执行 Create、OnLoad。
Instance 必须可默认构造，业务资源在 OnLoad 中注册。分配实例的模块负责 Destroy；
析构不得抛异常或开始新的宿主工作。纯 C11 写法见 `examples/native-c-mod`。

在 `BML_DEFINE_MOD` 中直接填写命名字段，可选字段省略即可。依赖也放在同一处：

```cpp
.Dependencies = {{"example.provider", "1.2.0"}, {"example.optional", "", true}},
```

无需独立 Define 函数、身份 getter、入口函数、构造函数或空生命周期回调。
宏生成原有 C 入口、模块内 Create/Destroy 和实际重写的回调。注册对象作为 Instance 成员，
宿主在销毁 Instance 前完成归属清理；自建线程退出等工作仍可放在 OnUnload。
计算元数据时继续支持 `BML_DEFINE_MOD(MyMod, DefineMyMod)`。
两种写法均在首次成功查询时生成一次声明，异常由入口捕获；不增加 DLL 装载期初始化或 C ABI。

Id、Name、Version 必填，Author、Description 可为空。Mod 版本与依赖下限接受语义化版本
（例如 `2.0.0-beta.1+build.5`：先行版优先级低于正式版，构建元数据不参与比较）；
`MinimumLoaderVersion` 使用 `MAJOR.MINOR.PATCH`。required/optional 依赖写入 Definition.Dependencies；
最低版本为空表示没有版本下限。不要在 OnProcess 中补注册依赖，SDK 也不会自动提高最低 Loader 版本。

在 `Mod::Instance` 上按需重写 4 个生命周期与帧钩子（`OnLoad`、`OnUnload`、`OnProcess`、`OnRender`），
C 侧 `BML_ModCallbacksV2` 表也仅保留这 4 个入口；其余游戏、引擎、配置、作弊与命令通知统一通过版本化的
`bml.event` C 表（`Events.h`）或 `ctx.Events()`（`Events.hpp`）动态订阅：

- `OnLoadObject`、`OnLoadScript`、`OnPhysicalize`、`OnUnphysicalize`；
- `OnModifyConfig`、`OnCheatEnabled`、`OnPreCommandExecute`、`OnPostCommandExecute`；
- `OnGUI`（即时模式 `BML::Bui` 与可选宿主 `BML::ImGui` 叠加绘制；也可直接在 `Mod::Instance` 上重写 `OnGUI(ctx, frame)` 由框架自动订阅）；
- 原有菜单、关卡、检查点、球、导航、计数器和生命事件，包括 `OnStartLevel`、`OnDead`、
  `OnPauseLevel`、`OnUnpauseLevel`。

各事件处理函数接收 `const BML::Context &` 及对应的类型化事件记录（如 `LoadObjectEvent`、
`ConfigEvent`、`CommandEvent`、`OnGUI` 接收的 `Bui::Frame &` 或空游戏事件视图）；引擎对象用
`ObjectRef` 标识，字符串和数组用借用视图表示。纯 C11 Mod 可直接通过 `BML_EVENT_INTERFACE_ID`
注册多个监听并分别取消，无需模块内 C++ 事件总线（参见 `examples/native-c-mod/Mod.c`）。C++
侧所有事件订阅都返回受 `ModSlot` 管理的 `Events::Handle`（配合 `BML::Scoped<Events::Handle>`
可实现 RAII 取消）。

`OnProcess` 运行在任意 ImGui 帧之外，位于引擎管理器 PostProcess 和 Behavior 安全点之后，
与 Timer、IMC、DataShare 观察和脚本 pump 同属普通 tick 逻辑；在此期间可通过
`ctx.HUD().ReadInputCapture()` 读取上一已发布 UI 帧的输入捕获快照。普通 tick 处理完成后，
BML 才开启一次 ImGui 帧、提交累积的平台输入、绘制内建 UI（HUD、Mod 菜单、Console、脚本工具
与调试面板）并按拓扑 owner 顺序派发 `OnGUI`，最后发布绘制数据与输入捕获快照。
此时仍在 `CKContext::Process` 内，尚未返回。`OnRender` 不建立 ImGui 帧，也不推进计时器。
Process 与 Render 可以分开调用；`ctx.Scene().SkipNextRender()` 在下一次 Render 消费请求，
不会按 Process 间隔代替跳帧。

常用服务可直接通过 `ctx.Config()`、`ctx.Input()`、`ctx.Timers()`、`ctx.Commands()` 取得。
它们是复用既有 wrapper 的轻量非拥有视图，Mod.hpp 已提供这些入口，不隐式包含引擎或 ImGui。
完整示例见 examples/native-mod/Mod.cpp：配置一次写完默认值和说明，命令返回受 `ModSlot` 管理的 `Command::Handle`，
定时器可用无参数 lambda 或完整 Context/Event 回调。void 循环回调持续到取消，bool 回调可返回
false 结束。失败的 Result 取值抛出 `BML::ResultError`（派生自 `std::runtime_error`），并包含错误码及已有诊断。

## 功能入口

| 头文件 | 用途 |
| --- | --- |
| `Mod.h/.hpp`、`Events.h/.hpp` | 主协议、Context、元数据、Mod 查询、版本化 `bml.event` 事件订阅、日志、资源 |
| Config.h/.hpp | 类型化声明、非拥有 Property 视图 |
| `Timer.h/.hpp` | 受 `ModSlot` 管理的定时器句柄、超时、循环、有限重复 |
| Input.h/.hpp | 原始/过滤快照、设备屏蔽、光标、键盘重复 |
| Command.h/.hpp | 控制台命令、参数、补全、shell 状态、管道 |
| Behavior.h/.hpp、Behavior/Blocks/ | 原型、执行、Frames、脚本根和可逆图编辑 |
| Scene.h/.hpp、Gameplay.h/.hpp、Time.h/.hpp、Speedrun.h/.hpp | 场景和游戏状态、时钟、游戏注册与计速器视图 |
| `UI.h`、`HUD.hpp`、`ModMenu.h`、`Menu.hpp` | Loader HUD/消息、渲染选项及 Mod 详情页导航 |
| Bui.h/.hpp | Ballance 风格即时控件及本地 Window/Page/Menu |
| `DataShare.h/.hpp` | 命名字节共享、显式 `ctx` 的一次性就绪等待与持续观察 |
| `Imc.h/.hpp`、`ImcWire.hpp` | 生成的跨 Mod RPC、future、Topic |
| `Interface.h/.hpp` | 声明 provider 依赖的进程内 C 表（通过 `BML_GetModInterfaceFor` 查询） |
| `File.hpp` | `BML::File` 与 `BML::Path` UTF-8 文件、目录与路径工具（由 `Mod.hpp` 自动包含） |
| `BML.h` | 独立 C 内存分配、UTF-8 文件/路径/ZIP、终端 ANSI 与显式 UTF-8/UTF-16 工具 |
| Engine.h/.hpp、ImGui.h/.hpp | 显式选择的 CK2/VxMath 和宿主 ImGui 互操作 |

服务 `.h` 可用纯 C11 编译（不含 C++ 包装命名空间），`.hpp` 提供模块内 C++20 包装
（通过 `Context::Scene()`、`Gameplay()`、`Time()`、`Speedrun()`、`HUD()`、`Menu()` 访问）。
BMLAll.h 汇总核心接口，不隐式包含引擎或 ImGui 头。
IMod、IBML、IMessageReceiver、IConfig、IProperty、ICommand、ILogger 连同 `Gui.h`、`Gui.hpp`、
`ModMenu.hpp`、`Gui/*`（BGui）均已移除。InputHook 留在 Loader 私有实现；旧 ExecuteBB
作者接口已移除，脚本便捷引擎调用归 ScriptEngineCalls。已有 Mod 参照[迁移说明](native-mod-migration.md)。

Context/Config/Input/Timer/Command 作者接口中，无业务返回值的可失败操作
统一返回 `Result<void>`，包括 Set、Pause、Cancel、Release 和 Unregister。
可检查结果，也可调用 `.Value()` 抛出携带错误码的 `BML::ResultError`。读取/创建使用
`Result<T>`；对临时结果调用 `.Value()`，或对具名结果调用 `std::move(result).Value()`
提取 move-only 值。纯局部谓词仍返回 bool，`Get<T>` 保留既有的检查后直接取值用法。
补全回调返回 `Result<void>`；命令执行回调返回的是 shell 业务状态。C 表继续返回整数错误码。

UI 作者接口使用 `BML::Bui`（`Bui.hpp`）进行即时绘制，使用 `ctx.Menu()`（`Menu.hpp`）
注册 Mod 详情页面；旧 `Gui.h`（`bml.gui`）、`Gui.hpp` / `BGui::`、`ModMenu.hpp` 及全局
`namespace Bui` 别名均已移除。

## 配置

```cpp
#include <BML/Config.hpp>

auto config = ctx.Config();
auto enabled = config.DeclareProperty({"General", "Enabled", true}).Value();
const bool value = enabled.Get<bool>();
enabled.Set(false).Value();
```

声明成功后宿主复制元数据。同 category/key/type 的重复声明返回原属性，不覆盖当前值；
不同类型返回 TYPE_MISMATCH。无默认值的声明为 NONE，可在首次使用时通过 SetDefault
补齐类型；已知属性应通过 FindProperty 再查询。SetDefault 不重置用户值。
Read 返回拥有型 Info，Get 按类型读值并可指定回退值。Property 不拥有配置；owner 或声明代次
结束后失效。

存储沿用原配置实现，保留迁移、修改通知、选项/颜色编辑器和 UTF-8 原子保存。
只保存代码实际声明的键。保存失败保留脏值供显式重试或下次装载重新声明使用，
不因纯文件 I/O 失败保留 Mod 模块。

## 定时器与回调

```cpp
#include <BML/Timer.hpp>

// 可直接按值保存（生命周期随 ModSlot），或用 BML::Scoped<BML::Timer::Handle> 包装实现析构自动取消。
auto result = ctx.Timers().AfterTicks(1, [ctx] {
    ctx.Log().Info("下一次 timer pump");
});
BML::Scoped<BML::Timer::Handle> timer(result.Value());
```

方法名区分毫秒和 tick。TIME、REALTIME 的 Definition 也使用毫秒。
有限 REPEAT 的次数范围为 1..INT32_MAX，无限 RemainingIterations 为 -1，计数达到
INT32_MAX 后饱和。零延迟也从后续 pump 开始。DEBOUNCE/THROTTLE 枚举保留，
创建返回 NOT_IMPLEMENTED。Priority 钳制到 -128..127。

`Timer::Handle` 是受 `ModSlot` 生命周期管理的可拷贝弱句柄（丢弃句柄本身不会取消；
需要析构时自动取消请包装为 `BML::Scoped<BML::Timer::Handle>`）。回调内 Cancel 会阻止后续调用，返回 true 不能复活它。
原生和脚本通过同一私有注册表完成句柄检查、终结和释放。脚本 `TimerHandle` 与原生句柄一样遵循 VM 语义：
丢弃引用不自动取消注册。

C 侧注册（含 `BML_DataShare_Watch`）仅在成功后移交一份 userdata `Release`
责任，并在最后一个在途回调退出后于游戏线程安全点执行；失败不触发回调与释放。
显式取消失败保留 wrapper 以便重试；析构无法取消时停止其业务回调，释放交由
宿主清理完成。Behavior 继续遵循其成对的 Retain/Release 约定。

## 输入

```cpp
#include <BML/Input.hpp>

auto input = ctx.Input();
auto raw = input.ReadKeyboard(BML_INPUT_RAW).Value();
auto filtered = input.ReadKeyboard().Value();
auto block = input.AcquireBlock(BML_INPUT_BLOCK_KEYBOARD).Value();
const bool down = raw.IsKeyDown(30); // CK 键码，无需引擎头
```

引擎负责采集设备。现有 InputHook 提供过滤查询和 RAW 对应的原始方法。
RAW 绕过 BML 屏蔽，不绕过输入管理器 Pause。读取不会轮询事件或推进输入。
每个 Block 是独立计数份额，Release 和 owner 清理只移除本份额；键鼠、手柄、光标、
重复和按键边沿行为沿用现有实现。

KeyboardState 中的 span 在所属 Mod/服务回调内借用。同回调重复读取、合法重入及同帧
屏蔽变化不会让旧视图提前失效；新读取反映当前屏蔽状态。复制视图不延长寿命，
延迟工作确实需要数据时自行复制拥有值。

## UI 与引擎互操作

Bui 与 ImGui 绘制必须在 `Mod::Instance::OnGUI`、`ctx.Events().OnGUI(...)`
（支持 `()`、`(ctx)`、`(frame)`、`(ctx, frame)` 四种签名）或 Mod 菜单页面绘制回调
（`Menu::Definition::OnDraw`）中进行，使用宿主传入的回调作用域 `BML::Bui::Frame&`
（不要在 `OnProcess` 或 `OnRender` 中绘制）。`BML::Bui` 的 Window/Page/Menu 留在模块内部，
构造时传入 Context 或 Frame。`BML::Bui::At` 恢复光标后在模块内重新抛出本地异常。
Begin/End 必须配对，折叠时同样如此；其他 owner 或嵌套绘制作用域不能结束你的窗口，
且嵌套触发的普通回调会暂挂外层绘制权直至返回。

`HUD.hpp`（`ctx.HUD()`）控制 Loader 自己的 HUD、游戏内消息与输入捕获快照查询
（`ReadInputCapture()`，底层为纯 C `UI.h`），与 `BML::Bui` 分离。`SetMode` 仅更新持久配置值，
而 `ShowTitle`/`ShowFPS`/`ShowSRTimer`（及 `ctx.Speedrun().SetVisible(...)`）管理按 owner
隔离的临时显示覆盖，叠加在配置值之上（通过 `HUDState::ConfiguredMode` 与 `EffectiveMode`
分别读取），不写入配置，并在显式清除或 owner 卸载时自动恢复。

`ctx.Menu()`（`Menu.hpp`，底层为纯 C `ModMenu.h`）负责内建菜单开闭
（`OpenModsMenu`、`CloseModsMenu`、`OpenMapMenu`、`CloseMapMenu`）以及 Mod 详情页注册
（`Register(...)` 支持可见/隐藏路由与 Push/Replace/Back/Close；保持返回的句柄存活直到不再需要）。
下一次渲染跳帧（`SkipNextRender`）与宽屏校正（`SetWidescreenAdjustment`）归属 `ctx.Scene()`。

直接操作 CK 对象时包含 `Engine.hpp` 并链接 `BML::Engine`。
`BorrowContext`、`BorrowRenderContext`、`BorrowObject` 返回非拥有 CK 指针，`ReferenceObject`
产生既有 ObjectRef，`Engine::SetAttributeInt` 用于写入 `CKBeObject` 的整型 Virtools 属性。
跨世界变化保存 ObjectRef 或 CKObjectHandle，使用时重新解析。
管理器查询复用 CKContext 已有方法。`Behavior/Blocks`、`Guids`、`TypeConvert`
属于引擎相关便利层。

临时调整相机视场角时，可使用 `Engine::SetCameraFovOverride` 和
`Engine::ClearCameraFovOverride`（`bml.engine` 1.1）。传入相机 ObjectRef、目标视场角和恢复值，
角度均以弧度表示。重复写入会更新当前覆盖。如果同一相机仍保有该覆盖的最后写入值，
Loader 会在 Mod 退役或世界重置时恢复视场角。其他 owner 可以接管覆盖，相机删除时覆盖失效。

直接使用宿主 ImGui 需链接 BML::ImGui 并包含 ImGui.hpp，通过
`BML::ImGui::WithContext(frame, [&] { ... })`、`BML::ImGui::ContextScope(frame)`
或 `BML::ImGui::BorrowContext(ctx, frame)` 在游戏线程的当前 `OnGUI` / 菜单页绘制回调内借用宿主上下文（帧外或嵌套普通回调返回 `BML_ERROR_FROZEN`，
过期/跨监听令牌返回 `BML_ERROR_INVALID_HANDLE`，非游戏线程返回 `BML_ERROR_WRONG_THREAD`）；
不得静态编译第二份 ImGui，也不得自行调用 `ImGui::NewFrame()`/`Render()`。
`Bui/ImGui.hpp` 保留高级 ImGui flags/callback 重载。
纹理复用 CKTexture/CKSprite 和已有对象引用，不暴露 rasterizer ABI，也不设计第二套纹理句柄。
自定义 draw-list 回调须通过 `BML::ImGui::AddDeferredDrawCommand(ctx, frame, drawList, ...)`
登记，由宿主 trampoline 校验回调地址并在已发布帧完成最后一次渲染或丢弃时执行一次 `Release`；
未登记的裸 `ImDrawList::AddCallback` 会导致整帧被拒收。

## ABI、错误与卸载

新增 C 函数指针统一显式 cdecl，标量使用固定宽度；记录 pack(8) 并恢复调用方 packing。
每种可增长记录都有冻结的 1.0 前缀大小。未知尾部忽略，缺少必填前缀则拒绝，
不会越过调用方容量写入。可选追加函数先检查 BML_IFACE_HAS。
C 字符串为 UTF-8；文本 required/capacity 包含 NUL，二进制不包含。
缓冲区不足报告所需容量，不发布部分文本。

Context 是可按值保存的非拥有 owner 能力，不要保存回调参数引用。
ModHandle 仅用于观察，不是 instance 指针或操作其他 Mod 的权限。
默认服务/引擎操作要求游戏线程；复制 Context 不赋予后台线程权限。
DataShare/IMC 保持各自线程安全入口（持续观察默认按 `GAME_THREAD` 合并派发，
原生可显式选择 `CALLER_THREAD`）。

Result 在调用方保存其值，但值中的 span、view 或句柄仍遵循各自的借用寿命，
使用 `std::move(result).Value()` 不会把输入或事件借用数据变成拥有存储。失败无可读 Value。
普通服务错误由调用方处理。
主通知或 Timer callback 失败会停止该 owner 的普通分派，在安全点清理，当前事件仍继续其他 Mod。
C++ trampoline 在模块内部捕获异常并记录可用诊断，不把异常跨 C seam 传播。

卸载先完成消费者，再停用 provider。顺序为停止接纳、排空回调、OnUnload、归属清理、Destroy。
重试不重复成功阶段。OnUnload 或恢复失败时保留必要实例和模块。
Mod 自建线程、直接注册的系统/引擎回调必须在 OnUnload 停止并等待退出；做不到就报告失败。
Destroy/Release 不抛异常，也不能开始新的宿主工作。

## 构建与分发

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyMod LANGUAGES CXX)
find_package(BML CONFIG REQUIRED)
bml_add_mod(MyMod MyMod.cpp)
# 用到才显式添加：
# target_link_libraries(MyMod PRIVATE BML::Engine BML::ImGui)
bml_install_mod(MyMod)
```

纯 C ABI 模块不锁定宿主的 C++ 编译器/标准库；Engine/ImGui 扩展仍要求匹配编译器、
运行库、依赖头和公开编译设置。SDK 仅在最终链接图使用扩展时发现并检查相应依赖，
通过中间 interface library 链接同样生效。

bml_add_mod 生成内嵌 schema 2 ABI 段的 .bmodp。schema 2 检查运行时、平台、架构、宿主链接方式、
bml.mod major，以及实际要求的扩展 ABI。SDK 内容 hash 用于诊断。
旧 SDL C++ 入口产物会收到迁移错误，需重新编译。分发时直接携带 `.bmodp` 或打成 ZIP；
不要打包用户配置。静态宿主集成仍待完成。
macOS/ELF 模块按 SDK 链接规则复用 Player 的依赖，测试 runner 不重定位消费者二进制。
