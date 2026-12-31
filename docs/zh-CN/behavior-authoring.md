# Behavior 编写

BML+ 0.3.15 提供 `bml.behavior` 2.0。查询时同时指定接口 ID 和主版本。请求主版本 1 会失败，使用函数表前必须检查返回码。`ScriptHelper` 和 `ExecuteBB` 仍然可用。

## 执行 Building Block

在 `OnLoad` 或之后的回调中构造 `BML::Context ctx(this)`（不要在注册完成前的 `IMod` 构造函数中获取）。凭证绑定当前 Mod 实例代次，卸载后失效。Behavior 操作在主线程执行。下面的 `PerSecond` 将每秒变化量换算为当前帧的变化量。

```cpp
#include <BML/Behavior.hpp>
#include <BML/BB/Logics.hpp>

BML::Result<float> Step(IMod *mod, float rate) {
    return BML::Context(mod).Behavior().Call(BML::BB::PerSecond(rate));
}
```

用 `Block(Guid)` 描述原型，通过 `Setting`、`Pin`、`Local`、`Target` 和 `Entry` 配置行为。端口和参数可以按索引或区分大小写的精确名称访问。更改设置后可用 `Refresh()` 显式划分布局刷新阶段。描述按值复制，修改副本不影响已构建的图。`Validate()` 只做预检，不执行行为。

| 操作 | 生命周期和结果 |
| --- | --- |
| `Call` | 同步执行。需要后续帧时返回 `BML_ERROR_REQUIRES_CONTINUATION`，不会自动重试。 |
| `Start` | 立即启动。启动失败表示任务未建立。建立后通过 `State()` 或 `IsFinished()` 检查状态，可重复读取 `GetResult()`。`Cancel()` 请求取消。释放句柄不取消任务。 |
| `Spawn` | 创建可复用实例。设置可写参数后，用 `Activate()` 提交待激活输入。`Close()` 使所有副本失效。最后一个拥有者释放时自动关闭。`Ref()` 返回弱引用，`Lock()` 尝试重新获得所有权。 |

普通描述的 `Call` 返回 `Result<Outputs>`。`IsActive(key)` 查询指定输出端口是否已激活（在 `Task::GetResult()` 中为跨步累计激活状态），`Get<T>` 读取最终参数值。需要区分查询错误时用 `Out`。没有输出激活也可以正常完成。`Returns<T>` 指定返回值类型，`Returns()` 忽略结果。通过 `OnOutput` 订阅中间输出。需要观察首步输出时，在 `Start` 时传入回调。

## 构建行为图

```cpp
BML::Graph pulse("Pulse");
auto enter = pulse.AddInput("Start");
auto leave = pulse.AddOutput("Done");
auto scale = pulse.Add(BML::BB::PerSecond(10.0f));
pulse.Flow(enter, scale.In(0));
pulse.Flow(scale.Out(0), leave);
pulse.Push(scale.Pout(0), pulse.AddPout("Step", BML_BehaviorFloatType()));

auto result = ctx.Behavior().Call(pulse.Returns<float>("Step"));
```

`Flow` 连接执行端口。`BindTo`、`ShareTo` 和 `Push` 连接数据。已绑定输入可读取实际值，禁止直接写入。用 `DirectSource()`、`RealSource()` 或 `Destination(index)` 明确访问数据源。`Node`、`Port` 和 `Link` 引用所属图的元素。刷新节点后重新获取受影响的端口。

`WithOwner(ref)` 指定 CK 执行对象，不改变资源所属的 Mod。每个节点保留自己的 `Target`。用 `ctx.Reference(object->GetID())` 和 `ctx.Resolve(ref)` 在对象 ID 与受控引用之间转换。要创建场景脚本，可调用 `service.WithOwner(ref).CreateScript(graph)` 并保留返回的 `Script`。

## 修改现有行为图

将 `Patch` 保存在 Mod 成员中。把示例里的节点名替换成目标脚本中的实际名称。

```cpp
BML::Patch patch;

int Observe(IMod *mod, uint32_t scriptId) {
    BML::Context ctx(mod);
    auto script = ctx.Reference(scriptId);
    if (!script) return script.Code();
    auto service = ctx.Behavior();
    auto snapshot = service.Inspect(*script);
    if (!snapshot) return snapshot.Code();
    auto node = snapshot->FindUnique("Start");
    if (!node) return node.Code();

    auto edit = snapshot->Edit();
    edit.HookAfter(*node, [](BML::HookContext &frame) {
        // Record frame.DeltaTime() here.
    });
    auto installed = service.Commit(edit, "Observe Start");
    if (!installed) return installed.Code();
    patch = installed.Take();
    return BML_OK;
}
```

`Inspect` 默认查看逻辑图。查看插入的节点时使用 `View::Physical`。`Next`、`Previous`、`NextLink` 和 `PreviousLink` 按 CK 连接顺序查询。`FindUnique` 遇到重名会报错。结构变更后重新获取快照。`Commit` 可一次提交一个或多个编辑。通过 `patch.Resolve` 获得新节点和端口的实时引用。`Replace` 原子替换补丁，`SetEnabled` 控制回调准入，`Close` 请求恢复。游戏脚本重新加载时需要重新安装补丁。

`HookBefore` 和 `HookAfter` 紧邻节点执行。`Hook` 作用于一条连接，`Tap` 观察端口，`CreateHook` 创建自定义节点。普通 Hook 默认放行，调用 `Skip()` 可阻断后续节点。每次执行都有独立的回调上下文，自定义 Hook 需要显式激活输出。Hook 回调执行期间，对当前所属顶层脚本自身执行同步 `Commit`、`Replace` 或 `SetEnabled` 会返回 `BML_ERROR_BUSY`（对其他脚本的编辑不受影响，`Close` 则自动延迟至下一安全点恢复）。回调结束后不要继续使用上下文。切换世界后不要复用裸 CK 指针。

## C 接口

从 Mod 所在模块传入已注册的 `IMod` 指针地址，转换为 `uintptr_t`。`bml.behavior.context` 1.0 提供 `Acquire`、`Reference` 和 `Resolve`。`BML/BB` 下的 C 辅助函数通过同一份 Behavior 表构造请求。描述句柄使用上下文 0 释放，运行时句柄使用创建它的上下文释放。回调参数仅供临时借用，需要保留时先调用 `Retain`。

```c
#include <BML/BB/Logics.h>

int Step(uintptr_t mod, float rate, float *value) {
    const void *table = NULL;
    const BML_BehaviorContextInterface *context;
    const BML_BehaviorInterface *api;
    BML_ModContextHandle ctx = 0;
    BML_BehaviorRequest request = {0};
    BML_BehaviorHandle result = 0;
    size_t size = sizeof(float);
    int rc;
    if (!value) return BML_ERROR_INVALID_PARAMETER;
    rc = BML_GetInterface(BML_BEHAVIOR_CONTEXT_ID, BML_BEHAVIOR_CONTEXT_MAJOR, &table);
    if (rc) return rc;
    context = (const BML_BehaviorContextInterface *)table;
    if (context->Header.StructSize < sizeof *context) return BML_ERROR_VERSION_MISMATCH;
    rc = context->Acquire(mod, &ctx);
    if (rc) return rc;
    rc = BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR, &table);
    if (rc) return rc;
    api = (const BML_BehaviorInterface *)table;
    rc = BML_BBPerSecond(api, rate, &request);
    if (rc) return rc;
    rc = api->Call(ctx, &request, &result);
    api->Release(0, request.Description);
    if (rc) return rc;
    rc = api->ReadValue(ctx, result, BML_BehaviorFloatType(), value, &size);
    api->Release(ctx, result);
    return rc;
}
```

## AngelScript

使用 0.3.14 `BML::Behavior` 命名空间的脚本需要迁移到 `ctx.Behavior()`。通过 `BML::Block` 或 `BML::BB` 工厂构造行为，使用快照和补丁编辑已有行为图。

将下列成员放入 `[bml.mod]` 类。绑定复用公开 C++ SDK，通过当前 `BML::ModContext` 获取服务。操作返回整数状态码，通过输出参数写入结果。已有 CK 借用对象时用 `ctx.Reference(obj)`，在 `OnLoadScript` 内可以直接用 `event.Script`。

```angelscript
BML::Patch@ patch;

void OnProcess(const BML::ModContext &in ctx) {
    float step;
    if (ctx.Behavior().Call(BML::BB::PerSecond(10.0f), step) != 0)
        return;
    // Use step for this frame.
}

void AfterStart(const BML::ModContext &in ctx, BML::HookContext@ frame) {
    ctx.LogInfo("Start");
}

void OnLoadScript(const BML::ModContext &in ctx, const BML::LoadScriptEvent &in event) {
    if (patch !is null && patch.IsValid()) return;
    auto service = ctx.Behavior();
    BML::GraphSnapshot graph;
    BML::NodeView node;
    if (service.Inspect(event.Script, graph) != 0 || graph.Name() != "Example") return;
    if (graph.FindUnique("Start", node) != 0) return;
    auto edit = graph.Edit();
    edit.HookAfter(node, BML::HookCallback(this.AfterStart));
    if (service.Commit(edit, patch) != 0) ctx.LogError("Cannot install hook");
}
```

`Commit` 和 `Replace` 都可接收 `array<BML::Edit@>` 批量操作。需要修改持续生效时保留返回的 `Patch@`。已有的单连接回调仍可使用 `HookBlockRef@` 和 `InsertHookBlock*`。
