# Behavior 编写

`BML/Behavior.hpp` 是 Native Mod 使用 Virtools Behavior 的稳定 C++ interface。它能创建和执行使用受支持参数类型的已注册 Building Block、从零创建顶层 Script graph、读取和修改 Behavior graph，也能对既有 live 节点和参数槽进行受检的运行期状态读取、激活和参数读写。`BML/Behavior.h` 暴露版本化的 `bml.behavior.v2` C seam（当前 `2.1`，与 `2.0` 尾部二进制兼容）；一般 C++ 作者不需要直接操作其中的 wire DTO。Native Mod 必须使用匹配宿主平台与 ABI 的 SDL SDK。

`BML::Behavior` 中的领域类型和 `BML/Behavior.h` 中的版本化 C function table 是公开接口。`BML::Behavior::Detail` 只承载 header-only 实现；Mod 不应直接引用其中的名称，其源码兼容性不作保证。

### C seam 的位置

`BML/Behavior.h` 是完整的底层 interface，不是 C++ facade 的残缺传输格式。Prototype 查询、Block 执行、Frame 读取、Graph 检查、Watch、Script、Patch 和 Plan 都通过同一张 1.0 function table 提供；C++ facade 也只调用这张表，不使用私有模块入口。因此，一个 C 翻译单元可以在不包含 Virtools header 或 C++ Behavior header 的情况下直接使用它：

```c
#include <BML/Behavior.h>

static void UseBehavior(BML_ModContextHandle ctx) {
    const void *found = NULL;
    const BML_BehaviorInterfaceV2 *behavior;
    BML_BehaviorStatus status = {0};
    BML_BehaviorSession session = NULL;

    if (BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID,
                         BML_BEHAVIOR_INTERFACE_MAJOR, &found) != BML_OK)
        return;
    behavior = (const BML_BehaviorInterfaceV2 *) found;
    if (!BML_IFACE_HAS(behavior, BML_BehaviorInterfaceV2, CloseSession))
        return;

    status.StructSize = sizeof(status);
    if (behavior->OpenSession(ctx, &session, &status) != BML_OK)
        return;

    /* Discover a Prototype and use the rest of the Behavior table here. */
    behavior->CloseSession(session);
}
```

每个带 `StructSize` 的结构都应先填写该字段。1.0 的数据结构布局不再改变；后续次版本可以在 `BML_BehaviorInterfaceV2` 末尾追加函数指针，需要更多数据时则新增结构类型，不扩展现有结构。

输入字符串和数组只在调用期间借用。Frame、Graph 和 Layout 的变长读取要么写入完整结果，要么只报告所需缓冲区大小。完整 1.0 API 使用 `BML_BEHAVIOR_HAS_1_0` 检查，后续新增成员使用 `BML_IFACE_HAS`。

本 SDL 分支的 CK 名称、字符串值、状态消息和函数表文本都使用 UTF-8，不经过 ACP 转换。
畸形 UTF-8 不按旧代码页解释；owner、Patch、Plan 标识也保持 UTF-8。

纯 C Mod 使用 `BML/Mod.h` 的 `BML_GetModInterface` 启动，C++ 的 `BML_DEFINE_MOD`
也建立在同一 C 协议上。两者按 Mod 所有权、游戏线程、世界重置和 `BML_ObjectRef`
寿命规则调用 Behavior 表。Behavior 运行在 BML 内，不是独立引擎库；见
[原生 API](native-mod-api.md)及 SDK 的 `examples/native-c-mod`。

## 1. 对象模型

```text
Prototype -> Block -> Call / Task / Instance -> Frames
                         |
                         +--------------------> live CKBehavior

existing CKBehavior graph -> Graph snapshot -> Edit -> Patch / Plan

CKBeObject -> Script -> Graph snapshot -> Edit -> Patch
```

| 对象 | 含义 |
| --- | --- |
| `Prototype` | 一次具体的 BB provider 注册，由 GUID 和 provider generation 标识 |
| `Block` | 尚未实例化的 BB 配置；可复制，修改采用 copy-on-write |
| `Call` / `Task` / `Instance` | 各自拥有一个真实 `CKBehavior`，区别只是由谁继续 Execute |
| `Frames` | 从 native Execute 复制出的控制流结果和可选 Pout 值 |
| `Script` | 一个 owner-scoped 的顶层 graph-backed `CKBehavior` |
| `Graph` | 某个时刻的 immutable Behavior graph snapshot |
| `NodePattern` | 在一个 graph scope 内解析的结构条件 |
| `Edit` | 尚未安装的 symbolic graph transformation |
| `Patch` | 应用于一个确定 graph snapshot 的 Edit |
| `Plan` | 跨 world 按 script selector 反复 reconcile 的 Edit |

根据工作的生命期选入口：

| 需求 | 入口 | 结果 |
| --- | --- | --- |
| 在 graph 外执行一个 BB | `Session::Use` | `Block`，再得到 `Call`、`Task` 或 `Instance` |
| 读取或修改当前已存在的 graph | `Session::Inspect` | `Graph`，再得到 exact `Patch` |
| 让游戏 Script 的修改跨 world 保持 | `Session::Plan` | `Plan` |
| 从零创建顶层 Script | `Session::CreateScript` | `Script` |
| 用强类型 Options 配置已知 retail BB | `Behavior/Blocks/*.hpp` | 普通 `Block` |

下文按这个顺序展开：先讲 BB 执行，再讲 graph 读取与创建，最后讲 graph edit 及其生命期。

## 提交图编辑

新 Mod 通过 `Session::Apply(name, ownership, On(target, edit))` 提交 Edit。目标可以是逻辑 Graph 快照，或 `Scripts::One/Each` 选择器。一次精确提交会一起应用到指定的图。在 `OnLoadScript` 回调期间，目标落在新加载脚本或其子图上的精确提交会同步发布，因此后续 `SetInput` 与同帧加载的其他 Mod 可以立即观察到修改结果；指向无关或正在执行图表的提交仍会延迟到下一个安全点。发布成功后，图所有的安装分别随各自的目标图存活。Script 选择器对每个匹配实例分别安装，换关后继续生效。提交会分别报告应用错误和恢复错误。发布失败时，Loader 会恢复受影响的图。

所有权决定关闭提交后的行为。

- `EditOwnership::Submission` 会立即停止接收回调，并在安全点撤除安装。包含 Hook 或其他 Mod 回调的 Edit 使用此模式。
- `EditOwnership::Graph` 让已发布的编辑随图存活。关闭 Script 提交会停止匹配后续实例。排队中的精确编辑会先到达安全点，再释放提交。

通过 `Find(graph)` 精确定位一个当前安装，只有一个匹配时可用 `Find()`。关闭提交或底层安装变化后，原来的引用会失效。`Installation::Read/Set` 访问单个实例。`SetInput` 为 Edit 声明的 Local 设置值，同时更新当前匹配和将来的安装。传入的字面值必须匹配 Local 的声明类型。

```cpp
namespace Behavior = BML::Behavior;

Behavior::Edit edit;
auto root = edit.Root();
auto input = root.AppendLocal("Enabled", CKPGUID_BOOL);
root.Set(input, true);
auto result = session.Apply(
    "My edit", Behavior::EditOwnership::Submission,
    Behavior::On(Behavior::Scripts::One("Levelinit_build"), edit));
if (result) {
    auto submission = std::move(result).Value();
    auto updated = submission.SetInput(input, false);
    if (updated) {
        auto installation = submission.Find();
        if (installation) {
            auto observed = installation->Read(input);
            // Use the observed value while this installation is current.
        }
    }
    // Retain the submission for as long as the selection should reconcile.
}
```

由提交所有的编辑可以通过 `ApplyOptions{.Enabled = false}` 创建为禁用状态。
`Submission::SetEnabled(false)` 在安全点恢复当前安装，同时保留定义和输入。
再次启用会使用同一句柄重新匹配。已启用的 Script 提交可以再次请求启用来重试失败实例，
健康的安装继续生效。安全点前的关开请求由最后一次请求决定。
`Replace` 在同一提交上换版，保留未变化的安装前缀。新定义失败时恢复旧定义及其符号和输入。
`Info()` 同时给出请求的启用状态、实际安装状态以及应用和恢复错误。
`Installations()` 枚举当前安装，`Installation::Resolve` 将其符号节点解析为对象引用。

AngelScript 使用 `edit.Apply(name, graph, ownership)` 或 `edit.Apply(name, script, ownership, each)`，
也可选用带显式 `enabled` 参数的重载。C 客户端通过 `BML_BEHAVIOR_HAS_1_1` 检查后调用
`SubmitEdit`。1.2 提供跨目标绑定的原子输入更新，1.3 增加启停、换版及当前安装查询。
使用追加的函数前请检查 `BML_IFACE_HAS`。已有的 Patch 和 Plan 入口使用同一套提交与恢复实现。

## 2. 打开 Session

在 `OnLoad(const BML::Context &ctx)` 内打开 `Session`，
`m_Behavior` 是 Mod 的 `Session` 成员：

```cpp
#include <BML/Behavior.hpp>
using namespace BML::Behavior;

auto opened = Session::Open(ctx);
if (!opened) {
    ctx.Log().Error("Behavior unavailable: " + opened.GetStatus().Message);
    return;
}
m_Behavior = std::move(opened).Value();
```

Loader 会校验显式传入的 `ctx` 能力句柄，并把 Session 绑定到当前 Mod generation。Session 跨 world reset 保持有效。绑定到旧 world 的 Run、Script、Watch 和 Patch 会失效。替换宿主会使旧宿主的 Session 失效。同一进程内，Session、Run 和 Watch 句柄均不会复用。Mod 卸载时，Loader 会先停止新 admission，并在模块释放前完成 callback 和 native Behavior 的退役。

`Behavior::Result<T>` 是共用 `BML::Result<T, Behavior::Status>` 的别名，只有诊断信息属于 Behavior。对具名 Result 调用 `Result<T>::Value()` 会借用其中的值；对临时 Result 调用 `.Value()` 或对具名 Result 调用 `std::move(result).Value()` 会把 move-only 领域对象的所有权移出，同时清空 Result 中保存的值并保留 `Code()` 与 `GetStatus()` 供诊断读取。

由 Session 创建的对象持有自己所需的 Session lease。移动或对最初的 `Session` 值调用 `Reset()`，只会释放这个值持有的 lease，不会使仍存活的 Block、run、Script、Watch、Patch 或 Plan 失效。最后一个 lease 释放时，native Session 才关闭。

`Session::Adopt(api, handle)` 接管一个通过 C 函数表以其他方式打开的 Session handle，例如宿主替它运行的 Mod 打开的 Session。接管后的 handle 遵守同样的 lease 规则；Adopt 失败时会立即关闭该 handle。

### 查找 Prototype

已知 GUID 时可以直接 `Use(CKGUID)`。不知道 GUID，或需要固定当前 provider 时，先查询 catalog：

```cpp
PrototypeQuery query;
query.Name = "Physicalize";

auto found = m_Behavior.Prototypes(query);
if (!found || found->size() != 1)
    return;

Prototype prototype = found->front().Ref;
auto declared = m_Behavior.Layout(prototype);
```

空 `PrototypeQuery` 返回当前可发现的全部注册。`Session::Layout(prototype)` 读取 declared Layout，不创建 native Instance，也不发送 lifecycle callback。

## 3. 配置任意 Building Block

`Session::Use` 从 Prototype 创建 `Block`：

```cpp
auto block = m_Behavior.Use(prototype)
    .TargetOwner()
    .Settings({{"Mode", 2}, {"Detail", 4}})
    .Settings({{"Created Later", 9}})
    .Pins({{"Strength", 12.0f}})
    .Locals({{"Accumulator", 0.0f}});

auto task = block.Start("Run", Signals(64).Pouts());
```

每次 `Settings({...})` 是一个 Setting stage。一个 stage 写完后，Runtime 会发送 `SETTINGSEDITED`；BB 可以在 callback 中重建 interface，所以下一个 stage 必须在新的 live Layout 上重新解析。全部 Setting stage 完成后，Runtime 才应用 Pin 和 Local。Frame retention 属于每次 Call、Task 或 Instance，而不是可复用的 Block。

Target 有三种形式：`TargetOwner()`、`Target(type, object)` 和 `NullTarget(type)`。slot selector 也必须明确：`At(index)`、`Named(name, occurrence)` 或 `Unique(name)`。字符串重载等价于 `Unique(name)`，重名时不会擅自选择第一项。

`Identity` 一类 variable-parameter Block 在 Block 自身选择 native parameter
type：

```cpp
auto identity = session.Use(VT_LOGICS_IDENTITY)
    .PinType(At(0), CKPGUID_BOOL)
    .PoutType("pOut 0", CKPGUID_BOOL)
    .Pins({{At(0), true}});
```

`PinType` 和 `PoutType` 接受与其他 Block 配置相同的 index/name selector。
Runtime 在 Setting callback 确定 live Layout 后、Pin binding 与最终 `EDITED`
callback 前应用类型。因此同一个配置可用于 `Call`、`Start`、`Spawn`、
`SpawnIn` 和 `Edit::Graph::Add`；它不是 graph transformation，也不能修改借用的
game Node。

`Block::Validate()` 是可选的 declared-Layout 检查，不创建 `CKBehavior`。它只能验证 Prototype 初始声明中已有的 Target、selector 和 type；Setting callback 动态创建的 slot 仍由真正打开 run 时的 native lifecycle 验证。即使没有先调用 `Validate()`，run admission 也不会跳过这些检查。

第一次能够可靠识别 provider 的验证或 admission 会固定 provider generation。之后若同一 GUID 被另一 provider 替换，旧 Block 会返回 stale，不会静默换用新实现。无法可靠跟踪 provider retirement 时，即时 run 仍可使用 generation-zero provider，但这种 Block 不能存入 Plan。

## 4. 选择 Execute 的所有权

三种 run 都拥有一个 native Behavior；它们不是三种 Behavior 类型。

| 创建方式 | 首次 Execute | 后续 Execute |
| --- | --- | --- |
| `Call(input)` | 立即一次 | 只有 `Continue()` 成功后才由 Loader 托管 |
| `Start(input)` | 立即一次 | Loader 按 game frame 推进 native continuation |
| `Spawn()` | 不执行 | Mod 用 `Pulse(input)` 驱动 |
| `SpawnIn(graph)` | 不执行 | 与 `Spawn` 相同，但 Behavior 作为未连接节点留在 graph 中 |

```cpp
auto once = block.Call("Run");
auto task = block.Start("Run", Latest());
auto instance = block.Spawn();
auto parked = block.SpawnIn(graph);

if (instance)
    instance->Pulse("Reset");
```

Frame policy 只属于本次 run；可复用的 Block 不保存观察策略。`Call::Continue()` 保留同一个 native Instance；它不是重新激活或重新创建。成功时 Call 被消费并返回对应 Task；失败时 Call 仍可继续使用。

BB 只有一个 In 时，可直接使用 `Call(policy)` 和 `Start(policy)`，无需传入占位 Selector；需要选择特定 In 时再使用 Selector 或字符串重载。

同一 Instance 每个 game frame 最多 Execute 一次。同 frame 或 callback 重入的 Pulse 会排队；相同 logical In 合并，不同 In 保持首次 admission 顺序。按 index 排队的 Pulse 记住 admission 时选中的 In：执行前 In 的位置变了，它仍激活这个 In；只有这个 In 被删除时，run 才以 `LayoutChanged` 失败。来自旧 layout generation 的 Slot 在 admission 时就会被拒绝。`Ready` 只表示没有 native continuation 和 queued In，不表示 BB 已经释放 Local、manager 注册或其他持久状态。

三种 run 都提供 `Info()`、`TakeFrames()`、`Layout()`、`Inspect()`、`Set()`、`Bind()`、`Settings()` 和 `Close()`。只有 `Call` 提供 `Continue()`；`Task` 和 `Instance` 提供 `Pulse()`。

## 5. 读取 Frames

每次 native Execute 都会在清除本次 active Out 前形成一个 immutable Frame。Frame 记录 sequence、game frame、native result、continuation、active Outs 和 diagnostic。

Frame retention 与 Pout capture 是两个独立选择：

| Policy | 保留内容 |
| --- | --- |
| `Signals(n)` | 首次、出现 active Out、失败和 non-continuing Frame |
| `EachFrame(n)` | 每次 Execute |
| `Latest()` | 最新 continuing、failure 和 non-continuing Frame |
| `Ignore()` | 不保留普通 Frame，但保留 failure 与 non-continuing Frame |

只有在 policy 上调用 `.Pouts()`，Runtime 才读取并复制 Pout：

```cpp
auto task = block.Start("Run", Signals(64).Pouts());

Frames frames;
frames.Reserve(16, 4096);
if (auto taken = task->TakeFrames(frames)) {
    for (Frame frame : frames) {
        if (frame.HasOut("Done")) {
            auto speed = frame.Pout<float>("Speed");
            if (speed)
                Use(speed.Value());
        }
    }
}
```

`TakeFrames()` 是自动分配版本；`TakeFrames(Frames&)` 会复用已有 header 和 payload buffer。容量足够时，它只调用一次 C seam，且不为 record 或 string 另行分配。这个名字也明确区分了它的消费语义与 `Result<T>::Take()`。`Frame`、`Out` 和 `Pout` 都是所属 `Frames` 的只读 view；下一次修改该 `Frames` 后，旧 view 全部失效。

只有左值 `Frames` 能产生 view，因此临时对象不会泄出悬空 `Frame`。`Clear()` 保留可复用容量；遇到异常大的批次后，可用 `ShrinkToFit()` 释放不再需要的 header 与 payload 空间。

object Pout 会在对象仍 live 时签发 `ObjectRef`。Object List Pout
（`CKPGUID_OBJECTARRAY`）对应 `ObjectList`，它是 capture-time reference 的
零分配 view：

```cpp
auto loaded = frame.Pout<ObjectList>("Loaded Objects");
if (loaded) {
    for (ObjectRef object : loaded.Value()) {
        if (auto info = ctx.Scene().ReadObject(object))
            Use(static_cast<CK_ID>(info.Value().Id));
    }
}
```

与 `Frame`、`Out` 和 `Pout` 一样，这个 view 属于 `Frames`，遍历本身不分配。
之后读取 Frame 不再访问原 CK parameter、Object List 或 CK object；对象已经删除时，
得到的是 stale `ObjectRef`，而不是悬空 CK pointer。任何 Pout 读取或 encoding 失败
都会丢弃该次不完整的 Pout batch，但保留同一 Frame 的 active Outs 和 diagnostic。
Object List 只是一种输出形式，不能作为 Block literal。

没有 continuation 的 Frame 不等于 run handle 已经关闭：处于 `Ready` 的 Instance 仍可接受下一次 Pulse。只有失败、显式关闭或队列溢出才会停止 admission。

Block 执行期间请求的 `Close()` 会让这次 Execute 的 Frame 成为该 run 的最后一个 Frame。它带有 `Cancelled`，不报告 continuation；policy 包含 `.Pouts()` 时，它也保留 Pouts。

有界队列满时不会丢弃旧 Frame；run 会停止，并在独立 failure slot 中报告 `FrameQueueFull`。成功 Take 后会释放普通队列容量。

## 6. 使用 live Layout

run 的 `Layout()` 返回当前配置后的 native interface。`Slot` 带有 Instance identity 和 layout generation，可直接交给 `Set()` 或 `Bind()`：

```cpp
auto layout = instance->Layout();
if (layout) {
    if (auto strength = layout->Find(SlotKind::Pin, "Strength"))
        instance->Set(*strength, 20.0f);
}
```

`Layout::Find(kind, name, occurrence)` 按名称查找 Slot。`Layout::Select(kind, selector)` 接受与 Block 配置相同的 selector；要求唯一匹配的 selector 命中多个 Slot 时返回 null，并通过可选的 flag 报告歧义。

lifecycle callback 边界会使旧 Slot 失效，因为 provider 可能重建了相同形状的 interface。普通 Execute 只有在 Target、In/Out、Pin/Pout、Setting 或 Local identity 实际变化时才推进 layout generation。旧 Slot 或 Port 会返回 `LayoutChanged`，不会按旧 ordinal 写错参数。

`Settings({...})` 可对 live run 应用新的 Setting stage。Runtime 会重新取得 Layout，并恢复仍然唯一且类型匹配的 Target、Pin、Local 和 source relation。native mutation 一旦开始，任何写入、callback、Layout 或 relation 失败都会让 run 进入 `Failed`：`Info()` 保留首个 `Status`，后续 mutation 和 execution 返回同一 diagnostic，而 native Instance 仍由该 run 持有，直到 `Close()`。

## 7. 读取 graph

`Session::Inspect` 和 run 的 `Inspect` 返回 immutable `Graph` snapshot：

```cpp
auto snapshot = m_Behavior.Inspect(script);
if (!snapshot)
    return;

auto counter = snapshot->Find(Named("Counter_Active", 0));
if (counter) {
    auto value = snapshot->Read(counter->Pout("Count"));
    // 在 snapshot 有效期间使用 value。
}
```

需要 physical graph 时，直接向 `Session::Inspect` 传入 `View::Live`，无需先读取一次 Logical snapshot。已有 snapshot 需要切换视图时，仍使用 `Graph::Logical()` 和 `Live()`。

`Find` 和 `FindAll` 与 Block slot 使用同一组 selector：`At(index)`、
`Named(name, occurrence)` 和 `Unique(name)`，还可附加 Prototype GUID 进一步
限定。它们只查找直接 child Node；snapshot root 只能通过 `Root()` 取得。
`Node::Index()` 是该 graph 中的直接子节点位置，`Node::IsGraph()` 用来
区分 graph-backed Behavior 和 function-backed BB。`Graph::Inspect(node)` 进入
graph-backed child，返回以该 Node 为 root 的新 snapshot。原生指针只通过
`Session::Inspect(CKBehavior *)` 进入根 graph；child Node 和 Link 必须来自
snapshot，因此一个 Edit 不会暗中混用不同 graph 的 identity。
`At(index)` 明确表示位置选择，按当前 Graph view 的 child 顺序解析。Logical
view 隐藏 Patch 基础设施后重新生成连续 index，Live view 使用 native child
位置。Virtools 在新增 child 时会按 priority 重新排序；同 priority 的相对顺序
会被调度器观察到，但不是跨 world 的结构身份。exact Graph snapshot 会保护这个位置；
`Require(snapshotNode)` 则复制唯一名称、Prototype、kind 和 port shape，供以后
进行结构解析。
`Port::Index()` 同样保留 CK 原生 slot index。Setting 与 Local 共用 CK 的
local-parameter 数组、但在 API 中属于不同 slot kind，因此 Local index 可能不连续；
除非 BB 的参数布局明确要求原生 index，否则应优先使用名称 selector。

`Incoming` 和 `Outgoing` 返回零分配的索引 Link view，不扫描无关 Link。
`Links()` 和 `Incoming` 使用 graph 的 Link collection 顺序，`Outgoing` 使用每个
source IO 的 Virtools 遍历顺序。
`Entering`、`Leaving`、
`Previous` 和 `Next` 只接受唯一的 topology 结果；遇到分支时报告歧义，不会
随意挑一条。Node、Port、Link 和 ParameterOperation 都是指向同一个共享
snapshot allocation 的轻量 view。`Graph::Operations()` 列出每个真实
`CKParameterOperation`，包括 operation GUID、精确的 result/input type tuple、
graph owner 和 object identity。Port 保留所属 Node 的 layout generation；把
旧 snapshot 的 Port 用于新的 live Layout 会失败。

`Logical()` 重新读取作者可见的 graph，`Live()` 重新读取实际 CK graph。Logical view 保留显式 Add 和 Flow，隐藏由 Tap、Before、After 与 Splice 安装的精确基础设施，并恢复 splice anchor 的 logical endpoints。graph fingerprint 包含 native identity、priority、layout、parameter operation、Link topology、child 调度顺序以及每个 source IO 的 Link 遍历顺序。graph 自身 Link 集合的顺序只影响 CK2 的激活标记，所以 fingerprint 不包含它。Patch journal 会精确恢复 child 调度顺序和 source IO 遍历顺序。source IO 若能到达属于另一 graph 的 Link，该 native graph 不完整，Runtime 会拒绝发布 snapshot。其他代码若改坏 Patch 声明的 after-image，Apply 返回 `GraphChanged`；Close 会在修改 graph 前返回 `RevertConflict`。

`Graph::Read` 跟随 stored、direct 和 shared source，但不会为了读取而执行 Parameter Operation；operation value 会报告 indeterminate。`ObservedValue::As<T>()` 提供类型化提取（`bool`、`int32_t`、`float`、`std::string`、`BML_Vec*`、`VxVector`、`VxMatrix`、`ObjectRef` 等），类型不匹配时直接返回明确的 `TypeMismatch` 错误；`Value::Key(...)` 用于构造 `CKPGUID_KEY` 字面值。

当图中存在多个同名子节点或多条出边时，可使用 `Graph` 上的有序静态查询：

- `FindFirst(name|selector, prototype)` 和 `FindNth(name, occurrence, prototype)` 按图的原生子节点顺序返回首个或第 N 个匹配子节点。
- `VisitNodes(recursive, visitor)` 按顺序遍历子节点；`recursive == true` 时先进入 graph-backed 子节点后序遍历，再对子图节点本身调用 `visitor`；`visitor` 返回 `false` 时提前终止。`FindFirstRecursive(name, prototype)` 基于该遍历实现。
- `FindNextLink(source, targetName, sourceOutIndex, targetInIndex)` 和 `FindNext(...)` 按出边顺序返回首个匹配的 Link 或目标 Node，并提供直接从 `Port` 出发的重载（例如 `graph.FindNext(graph.Root().In(0))`）。

### 受检的运行期节点与参数槽访问

`Graph` 快照不可变，只反映检查时刻的值。如果 Mod 需要每帧查询节点激活状态、命令式激活输入或读写运行期参数值（由 `bml.behavior.v2 2.1` 提供，C 端通过 `BML_BEHAVIOR_HAS_2_1` 检测），可从快照获取轻量句柄：

```cpp
auto node = graph->FindFirst("TT Set Dynamic Position");
auto liveDynPos = node->Live(); // BML::Behavior::LiveNode
auto sectorSlot = nextNode->Pout(0).Destination(0); // BML::Behavior::LiveSlot

if (auto state = liveDynPos.ReadState(session, SlotKind::Out, 1); state && state->Active) {
    // state->QuerySlotActive 给出 Out(1) 的精确激活状态（支持超过 64 个端口）。
}
auto sector = sectorSlot.ReadAs<std::int32_t>(session);
if (!sector)
    return;
auto written = sectorSlot.Write(session, sector.Value() + 1);
if (!written)
    return;
auto activated = liveDynPos.ActivateInput(session, 0, /*activateNode=*/true);
if (!activated) {
    if (auto restored = sectorSlot.Write(session, sector.Value()); !restored)
        ctx.Log().Warn("Could not restore the previous sector.");
    return;
}
```

- `LiveNode`（由 `Node::Live()`、`LiveNode::FromNode(ref, layoutGen)` 或 `LiveNode::FromScript(ref)` 构造）提供 `ReadState(session)`（读取整节点状态，兼容 `FromScript`）、`ReadState(session, queryKind, queryIndex)`（按索引查询 `In`/`Out` 端口，要求非零 `LayoutGeneration`）、`IsActive`、`IsInputActive`、`IsOutputActive`、`Activate`、`ActivateInput(session, index, activateNode, activateParent)` 和 `ActivateSceneReset`（用于顶层脚本）。每次调用都会校验游戏线程、对象存活、layout generation 和端口边界。
- `LiveSlot`（由 `Port::Live(SlotSource)` 或 `Port::Destination(index)` 构造）提供 `Read`、`ReadAs<T>` 与 `Write(session, value, propagate)`。`SlotSource` 显式区分 `Real`（默认）、`Direct`、`Shared` 与 `Destination`（`Pout` 目标参数）。对 `CKParameterOperation` 输出的直接写入会被 `SourceConflict` 拒绝；`Pout` 写入默认 `propagate = false`（仅更新该 `Pout` 自身），显式传入 `propagate = true` 时才向目标传播。

在修改游戏状态前检查每次 live 操作的结果。修改场景对象或记录存档点之前，先读取并校验参数。如果写入和激活共同完成一个操作，请保存原值，以便在激活失败时恢复。

Watch 每个 game frame 采样一次 graph、layout 或 value。callback 或观察失败后，Watch 保留第一条 `Status`，进入 `Failed` 并停止后续 callback。被观察的 graph 或 Node 被删除时，Watch 同样失败，不会跟随之后复用该 CK_ID 的对象。采样值按存储的 bit 比较，NaN 不会被每帧报告为变化。

## 8. 创建 Script graph

`Session::CreateScript` 在当前 Scene 中创建一个由 live `CKBeObject` 拥有的顶层 Script，并在返回前安装初始 `Edit`。Script 初始不激活，因此 Virtools 不会调度一个只完成了一半的 graph：

```cpp
Edit body;
auto graph = body.Root();
graph.AppendIn("Start");
graph.AppendOut("Done");
auto left = graph.AppendLocal("Left", CKPGUID_FLOAT);
auto sum = graph.AddOperation(
    addition, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT);
graph.Bind(left, 2.0f)
    .Bind(sum.Input(0), left)
    .Bind(sum.Input(1), 3.0f);

auto created = m_Behavior.CreateScript(owner, "My Script", body);
if (!created)
    return;
Script script = std::move(created).Value();
script.Activate();
```

`CreateScript` 只执行一次 native `AddScript`，同时建立 owner 与 Scene membership，然后编译并应用完整 Edit。validation、lifecycle、callback 或 graph 任一阶段失败都不会返回 Script handle；未发布的 root 会被移除，也不会进入 Plan。安装后的初始 graph 由 Script 自身拥有，不要求作者额外保存第二个 Patch handle。

`Activate()` 在不请求 reset 的情况下调度 inactive Script；`Restart()` 明确请求 Virtools activation reset，即使 Script 已经 active 也一样；`Deactivate()` 停止调度。

`Edit::Root()` 返回正在编写的 symbolic graph root scope；这里不能用 `Use()` 导入 snapshot root。root 可以拥有 In、Out、Pin、Pout 和 Local。`AddOperation` 创建一个由 graph 拥有的真实 `CKParameterOperation`；Virtools 根据 operation GUID 和精确的 result/input type tuple 选择函数，并在 consumer 读取 result 时惰性求值。每个已声明的 operation input 都必须绑定。后续增量修改仍使用 `Script::Apply()`。激活请求在下一个 Behavior safe point 应用，并排在待处理 Patch reconcile 之后。`Restart()` 即使在 Script 已经 active 时也会请求 Virtools reset 语义。

Script 关闭也在 safe point 完成：首次 `Close()` 可能返回 `CloseState::Closing`；完成 deactivate、从 owner 移除和 native destruction 后，再次调用返回 `Closed`。应先关闭 Script，再销毁 owner；Mod unload 和 world reset 会自动执行相同的退役流程。

## 9. 修改 graph

`Edit` 是带显式 graph scope 的唯一 symbolic transformation：

```cpp
Edit edit;
auto root = edit.Root();
auto dispatch = root.Require(
    NodePattern("Switch On Message")
        .Kind(BehaviorKind::Function)
        .Ins(2).Outs(11).Pins(11).Pouts(0));
auto checkpoint = root.Require(
    NodePattern("Wait Message").Pin(
        0, Value::As(CKPGUID_MESSAGE, checkpointMessage)));
auto highscoreNode = root.Require("Highscore");
auto highscore = highscoreNode.Graph();

auto done = highscore.AppendOut("Done");
auto activators = highscore.Each("Activate Script");
highscore.Flow(activators.Out(), done);
root.After(highscoreNode.Out("Done"), hook);
```

`NodePattern` 是 `Require` 使用的结构词汇。它可以组合 index/name
selector、Prototype、Behavior kind、各类 port 的精确数量，以及对 Target、Pin、
Pout、Setting 或 Local 值的 non-forcing 观察。所有条件共同标识一个 Node；找
不到或结果不唯一时，Plan 保持 unsatisfied，不会猜测。Pattern 不保存 native
identity，也不接受作者 predicate，因此 Script 在另一个 world 出现时，Plan
可以用同一份 Edit 重新解析。只有已经通过廉价结构条件的候选 Node 才会读取值。
Pin 值条件同时按 Pin 声明的类型和其 source 的类型比较，因为 CK2 允许 Pin 读取
类型派生自它自身类型的 source。

`Require(pattern)` 必须唯一选中一个 Node。`Each(pattern)` 选择非空 Node 集合，
按原生 child index 顺序对其 `Ports` 重复 operation；它不是作者 callback，也不
保留可执行 predicate。`Splice`、`Redirect` 和 `Reconnect` 只改接一条 Link，
所以遇到 `Each` Node 的 port 会以 `StateInvalid` 拒绝。`Next`、`Previous` 取得一条 control Link 另一端的 Node；
可选的 `NodePattern` 会先过滤相连 Node，再要求 relation 唯一，因而可以准确表达
合法的 fan-out。`Leaving`、`Entering` 和 `To` 按 topology 标识 Link。Plan 每次
安装时都会从 logical graph 重新解析这些 relation，调用者无需缓存 snapshot 或
slot index。`Redirect(incoming, leaving)` 会把第一条 Link 送到第二条 Link 当前的
destination，可直接表达绕过一个 Block。Redirect 本身是作者期望的 topology，
所以仍出现在 Logical view 中；隐藏的只是实现它的物理 Link chain infrastructure。

`Next`、`Previous`、`Leaving` 和 `Entering` 的 Node 重载要求相应的 In 或 Out 唯一，绝不会暗中选择第 0 个端口。Node 有多个控制端口时，应显式传入 `At(index)`、`Named(name, occurrence)` 或 `Unique(name)`。

`Edit` 拥有 transformation program，`Edit::Graph` 是唯一公开的 authoring
interface。`Edit::Root()` 返回 root scope，`Edit::Node::Graph()` 进入一个
graph-backed Node；`Edit` 本身不再镜像 graph-local operation。graph scope
是可低成本复制的值，修改操作也返回值，因此从 `Root()` 临时值开始的链式调用可以
安全保存。提交后的 Patch 或 Plan 会继续持有所属 Edit 的符号身份，因此局部 Edit
离开作用域后，已保存的 Node 和 Port 仍可用于 installation operation。每版定义带有
不透明 binding token，排队 Replace 或失败回滚不会让不同 Edit 中相同数值的 handle
发生串号。父 graph 只能连接 child 的 public port；不同 scope 的
internal port 不能直接相连。`AddGraph(name, priority)` 创建真实的 graph-backed
child，其 nested scope 在同一个 transaction 中定义 public interface 与内部
body。root 和所有 nested scope 一起验证，恢复顺序固定为 child 在前、parent 在后。

`Edit::Node`、`Edit::Port`、`Edit::Link` 和 `Edit::Path` 是 authoring symbol，
不是 graph snapshot view。symbol 同时属于创建它的 Edit 和 graph scope。
`Require(snapshotNode)` 复制一项必须唯一匹配的结构要求：存在时使用名称，并
同时约束 Prototype、graph/function kind 和完整 port layout；它不会复制 native
child index。若这些事实仍无法区分两个 Node，解析会报告歧义，不按数组位置猜测。
`Require(snapshotLink)` 对两端 Node 使用相同规则，并保留 endpoint port 与 delay。
这些要求可以在新 world 重新解析，结构一旦漂移就明确失败。`Use(snapshotNode)`
和 `Use(snapshotLink)` 保留精确 ObjectRef，只适用于 exact Patch。Plan 会拒绝这些
identity，以及 Edit 或 Block 中的所有 non-null ObjectRef。

`Add(block)` 会复制 Block 配置和已经固定的 provider generation；之后修改原 Block 不影响 Edit。Block 的 Frame policy 不属于 graph authoring。

安装时，所有新增 Block 都会先完成 `CREATE`、`ATTACH` 和 Setting stages，再建立 graph parameter relation。每个新增 Block 唯一一次最终 `EDITED` callback 能看到这些 relation；只有 callback 完成并重新验证 Layout 后，Patch 才建立 control Flow。被修改 value 或 parameter relation 的已有 Block 同样在安装后收到一次 `EDITED`，并在成功恢复后再收到一次；只有 control Flow 的 Patch 不发送 block-level `EDITED`。

常用 transformation：

- `Flow` / `FlowCycle`：增加 Behavior Link；
- `Bind` / `Share` / `Push`：声明 parameter relation；
- `Tap` / `Before` / `After`：安装 callback；
- `Splice`：让现有 Link 经过新增 Block；
- `Redirect`：暂时改变 Link destination；
- `Reconnect` / `ReconnectCycle`：移动同一个既有 Link 的两端，不重新创建 Link；
- `Next` / `Previous` 与 `Leaving` / `Entering` / `To`：描述每个 world 中重新解析的 topology；
- `Each`：对 Pattern 匹配的所有 Node 应用同一个 operation；
- `AppendIn/Out/Pin/Pout`：扩展 dynamic interface；
- `AppendLocal`：用于 graph root 或同一 Edit 新增的 Block。Local 属于其实现，
  Edit 不能向借用的既有 Node 添加 Local；
- `AddGraph`：新增 graph-backed child，并直接编写它的 nested scope；
- `AddOperation`：增加由 graph 拥有、惰性求值的 Parameter Operation；
- `Replace`：用 public interface 完全相同的 configured Block 替换一个 idle child Node；
- `Remove`：在 Patch 存续期间，将一个既有 child Node 及其所有入/出 Behavior Link
  移出 graph。

`Replace` 保留原有 Link 对象及其 delay、Pin 与 Target source、Pout destination、
名称、priority 和 owner。Settings 与 Locals 是实现私有状态，因此 replacement
使用自身 Block 配置，不复制原 Node 的私有状态。关闭 Patch 时，会先恢复同一个
原 Node 及上述全部 relation，再销毁 replacement Block。若 Node 仍 active 或
public interface 不一致，替换会直接失败，不会按位置猜测适配。

`Remove` 改变的是可恢复的 graph membership，不是销毁对象。Patch 保留同一个 Node
和所有关联 Link；Link 在停放期间与原 endpoint 断开，关闭 Patch 时再恢复原 endpoint
与 delay。这样，仍在运行的兄弟 Block 就无法从自己的 output port 遍历一条已经不属于
graph 的 Link。应用 Remove 时，目标 Node、它的 control port 以及每条关联 Link 的
source 都必须 idle；
非目标 sink 已经 active 时不再依赖这条 Link。Remove 还会读取每条关联 Link 的
delayed list 标记，CK2 仍把它留在 graph delayed list 中时直接拒绝。graph 通过不带
reset 的方式被 deactivate 时同样适用，因为该操作不会清空 delayed list。graph 内
无关的工作可以保持 active。

`Reconnect` 修改所选 native `CKBehaviorLink` 的 source 与 destination relation。
它保留 Link identity、initial delay 和 current delay；关闭 Patch 时恢复原 endpoint
以及 source port 上的原遍历顺序。`Redirect` 仍然只是 destination-only 的 Link
overlay；需要移动 Link 本身时使用 `Reconnect`。若新结构引入 same-frame cycle，
必须显式使用 `ReconnectCycle`。

`Replace`、`Remove` 和 `Reconnect` 都是 structural edit。它们要求 graph 中没有
其他 Patch 持有的 Link overlay，并在关闭前拒绝后续 Patch。同一个 Patch 仍可原子
修改不相关的 Link，但不能同时 reconnect 和 overlay 同一条 Link。`Replace` 和
`Remove` 还会排除本 Patch 自己的 Link overlay，避免物理 chain 穿过 parked Node。

使用 `On(graph, edit)` 将多个当前 world 的 graph 和 Edit 组合起来。Session 为整个
功能返回一个 Patch：

```cpp
auto patch = session.Apply(
    "overclock",
    On(deactivateGraph, deactivateEdit),
    On(newBallGraph, newBallEdit),
    On(energyGraph, energyEdit));
```

`On(...)` 只负责在这些调用中连接目标和 Edit，不引入新的公开 graph 或 patch 类型；
它会在调用时冻结 Edit，之后才向同一个 Edit 追加的 symbol 不属于该 target 或 rule。

第一个 graph 改变前，所有 target 都会完成解析和静态检查。随后按参数顺序提交；
后面的 target 失败时，前面的 target 按逆序恢复。同一个 graph 不能在顶层出现两次。
任一 exact target 被删除时，整个 Patch 退役，其余仍存在的 graph 会在下一个
Behavior safe point 恢复。`Graph::Apply` 和 `Script::Apply` 是这项操作的单 graph
便利入口。

一个 Plan 可以拥有多条相互独立的 Script rule：

```cpp
auto plan = session.Plan(
    "game-events",
    On(Scripts::One("Event_handler"), eventEdit),
    On(Scripts::One("Gameplay_Ingame"), gameplayEdit),
    On(Scripts::One("Gameplay_Energy"), energyEdit));
```

每条 rule 只在对应 Script 名称发生变化时 reconcile，不会逐帧扫描全部 graph。
rule 可选择 `One` 或 `Each`；其 root 与 nested scope 作为一个原子 Patch 安装。
`Partial` 表示至少一条 rule 已安装、但仍有 rule 没有匹配；`Unsatisfied` 表示当前
没有任何安装。定义会跨 world reset 保留，并在下一 world 重新 reconcile。每条
rule 必须指向不同的 Script：所有 rule 都以 Plan 的名称安装，所以同一个 Plan 里
同时有 `One("A")` 和 `Each("A")` 会被拒绝。

exact Patch 可用 `Patch::Read` 和 `Patch::Set` 读写其 Edit 命名的参数 Port。
Plan 则先取得当前实例快照，再选择对应 rule 与 Script 的 instance：

```cpp
Edit levelEdit;
auto level = levelEdit.Root().Require("Load LevelXX").Graph();
const auto levelRow = level.Root().Local("AllLevel row", CKPGUID_INT);
const auto customLevel = level.AppendLocal("Custom Level", CKPGUID_BOOL);

auto submitted = session.Plan(
    "custom-level-route",
    On(Scripts::One("Levelinit_build"), levelEdit));
if (submitted) {
    Plan plan = std::move(submitted).Value();
    auto instances = plan.Instances();
    if (instances && instances->size() == 1) {
        Plan::Instance instance = std::move(instances->front());
        auto previous = instance.Read(levelRow);
        if (previous &&
            previous->State == ObservationState::Available) {
            auto changed = instance.Set(customLevel, true);
        }
    }
}
```

运行期还要使用的 Node 或 Port 必须在把 Edit 传给 `On(...)` 之前保存；该调用会冻结
definition 及其 binding handle 上限。
这是带 revision 的 Plan instance 快照，不是 native parameter handle。
Patch 与 Plan 会在自身有效期内保留对应 Edit 的符号身份；提交所用的局部 Edit
离开作用域后，先前保存的 Node 和 Port 仍可用于这些绑定。
每次 `Resolve`、`Read` 或 `Set` 都会重新校验 definition、world 与实际安装的
Patch；world 变化、Replace、Disable 或重建都会让旧快照失效。读取不会强制求值。
写入会沿 Pin 或 Target 找到当前 stored source，并保持 direct/shared relation；这类
运行期写入不进入 Patch journal，因此调用方必须自己管理事务与回滚。

Patch 和 Plan 都提供 `Enable()`、`Disable()`、`Replace(...)`、`Info()` 与
`Close()`。Disable 恢复 native graph，但保留 handle 和 owned definition；Enable
重新验证后再安装。Replace 保留未变化的前缀，先逆序恢复变化后的旧后缀，再安装
新后缀。新内容失败时恢复上一份完整定义；若连旧定义也因外部冲突无法恢复，
`Info()` 报告 `Conflicted` 并保留 journal。safe point 前的多次请求以最后一份
definition 和最后一个 active state 为准。

`Info().LastStatus` 表示最近一次调和的结果。`ApplyFailure` 保留应用当前请求
definition 时的第一个失败，`RestoreFailure` 表示当前阻止恢复或回滚的错误；两者
相互独立。一次被拒绝的 Replace 可以成功恢复旧 definition，此时 Patch 仍为
`Active`，只有 `ApplyFailure`；若恢复也受阻，则两个错误同时保留。控制流判断
`Error` 和 `Phase`；message 只用于日志，并附加 Patch/Plan 名、Mod generation，
以及可确定的 world、rule/target index 和 Script 名。

Close 会比较 installation 仍然拥有的 Link、source 和 graph after-image；外部修改
导致 `RevertConflict` 时，handle 保持可读，作者修复冲突后可以再次 Close。
`Closing` 同样会保留 handle；调用方应持有它，并在后续 safe point 查询或重试，
不能把它当作已恢复完成而直接丢弃。

Patch 可以叠加在另一个 Patch 之上。后来的 active Patch 仍在修改先前 Patch 引入的
Node、Link 或 port 时，先前的 Patch 不能先关闭：Close 返回可重试的
`RevertConflict`，直到后来的 Patch 关闭。出于同样的原因，world reset 和 Mod
unload 按从新到旧的顺序关闭 Patch。

Hook callback 在 game thread 执行。异常不会穿过 模块边界；callback 内 self-close 只关闭后续 admission，graph restore、native teardown 和 callback state release 会在 safe point 完成，不会等待当前 callback。

返回 `HookResult::Error` 可以停止这条链：Hook Block 让所有 Out 保持未激活，callback 在下一次激活时照常运行。抛出异常的 callback 返回 `HookResult::Fault`；Loader 把第一个 fault 保留为该 Hook 的 diagnostic，此后不再调用它，Block 把这次激活原样传下去。Hook 或 Watch callback 持有的状态在释放其最后一个引用的那次 Behavior 调用结束时释放，所以它的析构函数可以关闭其他 Behavior 对象。

### 放置 Hook Block

`Tap`、`Before` 和 `After` 把 Hook 作为某个 Edit 的一部分安装。Block 需要先于连接它的 Patch 存在，或需要比多个这样的 Patch 活得更久时，用 `Session::SpawnIn(graph, hook, shape)` 直接放置。它返回持有该 Hook Block 的 Instance：

```cpp
HookBlock shape;
shape.Outputs = 2;
shape.ActivatesOutputs = false;

auto spawned = m_Behavior.SpawnIn(script, Hook([](const HookEvent &event) {
    ChooseBranch(event.Block);
    return HookResult::Ok;
}), shape);
if (!spawned)
    return;
Instance hook = std::move(spawned).Value();
```

`HookBlock` 设置 In 与 Out 的数量，以及 callback 之后是否激活全部 Out。`ActivatesOutputs = false` 时，由 callback 在 `HookEvent::Block` 指向的 Block 上激活它选择的 Out。callback 没有完成时，这次激活仍会传给全部 Out，出错的 hook 不会让 graph 停住。只有放置出来的那个 Block 绑定到 callback：它的副本，或保存后重新载入的 Block，会把每次激活原样传下去。

Block 创建后没有任何连接。先 Inspect graph，找到 `Object()` 指向该 Block 的 Node（`hook.Inspect(View::Live)` 的 snapshot root 就是它），再用 Patch 把它 splice 到一条 Link 上：

```cpp
Edit edit;
auto root = edit.Root();
root.Splice(root.Use(link), root.Use(blockNode));
auto placement = graph->Apply("my hook", edit);
```

先关闭放置用的 Patch，再关闭 Instance，这样 Block 离开之前 graph 已经恢复。关闭 Instance 会立即停止 callback，并在之后的 safe point 移除 Block。

## 10. AngelScript

启用 CKAngelScript 时，每个 Script Mod 通过 `ctx.Behavior()`（`const BML::Context &in ctx`）
取得 owner-scoped 的 `BML::Behavior::Session@` 投影。`Use`、`Find`、`Describe`、
`Inspect`、`Edit`、`CreateScript`、`ReadInstallations` 以及 Hook Block 创建
（`CreateHook` / `InsertHookAfter` / `InsertHookBefore` / `InsertHookBetween`）都作为
该显式 Session 的成员方法提供，不再作为环境全局函数暴露；卸载或热重载前会统一关闭它创建的
Run、Watch、Patch、Plan、Script、Hook 和 callback。这个投影只使用 C++ facade 和 BML 为该
Script Mod 打开的 Session，脚本 Hook Block 服务共用同一个 Session。

```angelscript
auto@ behavior = ctx.Behavior();
auto@ block = behavior.Find("My Building Block", "My Category")
    .Settings({
        BML::Behavior::SlotValue("Mode", BML::Behavior::Value(2))
    })
    .Pins({
        BML::Behavior::SlotValue("Strength", BML::Behavior::Value(12.0f))
    });

auto@ instance = block.Spawn(BML::Behavior::Signals(16).Pouts());
auto@ layout = instance.Layout();
auto@ strength = layout.Find(
    BML::Behavior::SlotKind::Pin, BML::Behavior::Unique("Strength"));
instance.Set(strength, BML::Behavior::Value(18.0f));
instance.Pulse(BML::Behavior::Unique("Run"));

auto@ frames = instance.TakeFrames();
float result = 0.0f;
if (!frames.Empty)
    frames[0].Read(BML::Behavior::Unique("Result"), result);
```

Graph 路径同样使用 `Graph → Edit → Patch / Plan` 这组领域概念，包括嵌套 graph、
`NodePattern`/`Each`、Add/Replace/Remove、Flow、parameter relation、Parameter
Operation、Hook 和 Watch。AngelScript handle 是引用对象；需要从一个 Block 配置
派生互不影响的副本时显式调用 `Clone()`。当前 Script Patch 一次只对应一个 Graph，
Script Plan 一次只包含一条 Script 规则；需要由一个 handle 原子组合多个 Graph 或
多条 Script 规则时仍使用 Native C++ facade。捕获到的 CK object 以 `ObjectRef`
返回；`Borrow()` 只用于当前调用，object 或 world 失效后会返回 null。Watch、
Patch、Plan 或 Script 的 `Close()` 失败时抛出 script exception；在 stale handle
上或没有 Session 时调用 Graph `Apply` 或 `Inspect`、Patch 或 Plan 的 `Enable`
与 `Disable`、Script activity 等也会抛出，它们都不会静默返回 null 或 false。原始
CKAngelScript Behavior/Param API 仍可用于低层 CK2 操作，但它不会获得 BML 的
owner retirement、Patch journal 或跨 world Plan 语义。

## 11. 已命名的 retail BB

`BML/Behavior/Blocks.hpp` 汇总 BML+ 已知的 header-only adapter，例如 Object Load、Physicalize、Physics Force、Physics Impulse、Physics Wake Up、Send Message 和 2D Text。每个 header 只封装该 BB 的 Prototype、Options 和 slot knowledge：

```cpp
#include <BML/Behavior/Blocks/Text2D.hpp>

Blocks::Text2D::Options options;
options.Text = "score";
options.FontIndex = 2;

auto made = Blocks::Text2D::Make(m_Behavior, options);
if (made) {
    auto text = std::move(made).Value().SpawnIn(graph);
}
```

这些 adapter 仍返回普通 `Block`，不会绕过统一的 lifecycle、execution 或 teardown。新 Native Mod 不应再使用 已移除的 ExecuteBB 作者接口。

## 12. 生命周期、错误与性能

| 事件 | Session | Run | Script | Watch / Patch | Plan |
| --- | --- | --- | --- | --- | --- |
| 显式释放 | `Reset()` 释放当前值的 lease；最后一个 lease 关闭 native Session | `Close()` 停止 admission，safe point 完成 teardown | `Close()` 先关闭初始 graph，再在 safe point deactivate、离开 owner，然后销毁 | `Close()` 期间仍可读取 closure/conflict | `Close()` 期间仍可读取 rule 退役状态 |
| world reset | 保持有效 | 关闭 | 随旧 world 关闭 | 随旧 graph 关闭 | 保持有效，在新 world reconcile |
| Mod unload/reload | owner generation 退出 | DLL unload 前关闭 | 离开 owner，并在 DLL unload 前关闭 | callback 和 graph state 先退役 | callback code unload 前退役 |

所有 Behavior 操作都要求 game thread，Close 也一样。在其他线程调用会返回 `BML_ERROR_WRONG_THREAD`，不做任何改动。facade 值也应在 game thread 销毁：在其他线程运行的析构函数关不掉它持有的资源，Loader 要等 Mod retire 时才回收。所有 `Result<T>` 都同时包含稳定错误类别和 `Status`；控制流只应判断 error/phase，不应解析 message 文本。

作为 graph、Node 或 owner 传入的 `ObjectRef` 已失效或指向错误种类的对象时，返回 `BML_ERROR_OBJECT_INVALID`。Block、值写入或 edit program 中失效的 Target 或 object 值同样返回 `BML_ERROR_OBJECT_INVALID`，`Status` 以 `TargetInvalid` 或 `SourceInvalid` 指出出错的字段。object Target 完全没有给出引用时，Block 格式错误，返回 `BML_ERROR_INVALID_PARAMETER`。Session、Run、Watch、Patch、Plan 或 Script 句柄为空或已失效时，返回 `BML_ERROR_INVALID_HANDLE`。对已失效的非空句柄重复调用 `CloseSession`、`CloseRun` 或 `CloseWatch` 是安全的。C 接口在失败时会清零输出句柄、计数与固定结构体字段，并保留调用方提供的 `StructSize`。缓冲区太小时，接口仍会报告所需的条目数和字节数。

高频路径应复用 `Block`、`Frames` 和已有 graph snapshot。Block 会共享已编译的 C descriptor；`TakeFrames(Frames&)` 在容量足够时避免额外分配；Node、Port、Link、ParameterOperation、LinkRange 和 Frame 都是 view，不复制 record 或 string，两个方向的 LinkRange 都使用 snapshot 自带的索引。Plan 只处理 Loader 报告为已变化的 Script 名称；disabled definition 和 Replace 中未变化的前缀不会重建 native graph。

健康状态下，Patch/Plan 的 `Info()` 不复制保留的 apply/restore 错误对；仅当
`LastStatus` 表示调和失败时才读取详细错误。Plan 已稳定且 Script 集合没有变化时，
每帧不扫描 Script、不解析 Edit、不触发 native 安装，也不分配内存。

当前公开 interface 直接暴露 native Parameter Operation，但不在其上另造一套 expression language。`bml.behavior.v2 2.1` 不包含第三方 parameter format registration、active Node replacement 或精确的 DataChanged observer。缺少这些能力时会明确返回 unavailable/unsupported，不会把未知 Virtools parameter 当作任意 bytes 复制。
