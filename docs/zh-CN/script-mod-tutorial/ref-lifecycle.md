# 生命周期与事件

## 入口回调签名

```angelscript
void OnLoad(const BML::Context &in ctx)
void OnUnload(const BML::Context &in ctx)
void OnProcess(const BML::Context &in ctx)
void OnGUI(const BML::Context &in ctx) // 或 void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame)
void OnRender(const BML::Context &in ctx, const BML::RenderEvent &in event)
```

签名必须完全匹配，否则 BML 不会调用。公开的 `OnGUI` 会在加载完成后自动接入每帧 UI 绘制通道（不要在同一个入口类同时声明两个公开 `OnGUI` 重载）；若需要多个监听或运行期取消，可在 `OnLoad` 中显式调用 `ctx.Events().OnGUI(...)`。关卡与引擎事件在 `OnLoad` 内通过 `ctx.Events()` 显式订阅（支持返回 `BML::EventHandle@` 以提前 `Cancel()`）：

```angelscript
ctx.Events().OnStartLevel(BML::EventCallback(this.HandleStartLevel));
ctx.Events().OnPhysicalize(BML::PhysicalizeEventCallback(this.HandlePhysicalize));
ctx.Events().OnConfigChanged(BML::ConfigEventCallback(this.HandleConfig));
ctx.Events().OnAnyGameEvent(BML::AnyGameEventCallback(this.HandleAnyGameEvent));
```

热重载状态迁移使用三个可选方法：

```angelscript
void SaveState(BML::StateBag@ state)
void MigrateState(const string &in fromVersion, BML::StateBag@ state)
void RestoreState(BML::StateBag@ state)
```

这些方法不是普通回调。只有热重载需要迁移脚本字段时才实现它们。

## 回调与事件时机

| 回调 / 订阅 | 触发时机 | 典型用途 |
| --- | --- | --- |
| `OnLoad` | Mod 加载完成 | 初始化配置、注册命令/事件、启动计时器 |
| `OnUnload` | Mod 即将卸载 | 清理资源 |
| `OnProcess` | 每帧调用（ImGui 帧外） | 输入处理、游戏逻辑与状态刷新 |
| `OnGUI` / `ctx.Events().OnGUI` | 每帧 UI 绘制阶段 | `ImGui` 与 `BML::Bui` 即时界面绘制 |
| `OnRender` | 渲染阶段 | 观察渲染状态 |
| `ctx.Events().On*` / `OnAnyGameEvent` | 游戏事件发生 | 关卡开始时查找对象、退出时清理 |
| `ctx.Events().OnCommand` / `OnPreCommand` / `OnPostCommand` | 命令执行前后 | 观察命令执行流程 |
| `ctx.Events().OnConfigChanged` | 配置变更 | 同步成员变量 |
| `ctx.Events().OnLoadObject` | 对象加载 | 观察对象进入场景 |
| `ctx.Events().OnLoadScript` | 行为脚本加载 | 观察脚本加载 |
| `ctx.Events().OnPhysicalize` | 对象物理化 | 记录物理参数 |
| `ctx.Events().OnUnphysicalize` | 对象取消物理化 | 清理物理相关状态 |
| `ctx.Events().OnCheatEnabled` | 作弊开关切换 | 切换调试功能 |

## GameEvent 枚举

| 枚举值 | 说明 |
|--------|------|
| `GAME_EVENT_PRE_START_MENU` | 进入主菜单前 |
| `GAME_EVENT_POST_START_MENU` | 进入主菜单后 |
| `GAME_EVENT_EXIT_GAME` | 游戏退出 |
| `GAME_EVENT_PRE_LOAD_LEVEL` | 关卡加载前 |
| `GAME_EVENT_POST_LOAD_LEVEL` | 关卡加载后 |
| `GAME_EVENT_START_LEVEL` | 关卡开始 |
| `GAME_EVENT_PRE_RESET_LEVEL` | 重置关卡前 |
| `GAME_EVENT_POST_RESET_LEVEL` | 重置关卡后 |
| `GAME_EVENT_PAUSE_LEVEL` | 关卡暂停 |
| `GAME_EVENT_UNPAUSE_LEVEL` | 关卡恢复 |
| `GAME_EVENT_PRE_EXIT_LEVEL` | 退出关卡前 |
| `GAME_EVENT_POST_EXIT_LEVEL` | 退出关卡后 |
| `GAME_EVENT_PRE_NEXT_LEVEL` | 进入下一关前 |
| `GAME_EVENT_POST_NEXT_LEVEL` | 进入下一关后 |
| `GAME_EVENT_DEAD` | 玩家死亡 |
| `GAME_EVENT_PRE_END_LEVEL` | 关卡结束前 |
| `GAME_EVENT_POST_END_LEVEL` | 关卡结束后 |
| `GAME_EVENT_COUNTER_ACTIVE` | 倒计时/计数器激活 |
| `GAME_EVENT_COUNTER_INACTIVE` | 倒计时/计数器关闭 |
| `GAME_EVENT_BALL_NAV_ACTIVE` | 球导航激活 |
| `GAME_EVENT_BALL_NAV_INACTIVE` | 球导航关闭 |
| `GAME_EVENT_CAM_NAV_ACTIVE` | 摄像机导航激活 |
| `GAME_EVENT_CAM_NAV_INACTIVE` | 摄像机导航关闭 |
| `GAME_EVENT_BALL_OFF` | 球离开有效区域 |
| `GAME_EVENT_PRE_CHECKPOINT_REACHED` | 到达存档点前 |
| `GAME_EVENT_POST_CHECKPOINT_REACHED` | 到达存档点后 |
| `GAME_EVENT_LEVEL_FINISH` | 关卡完成 |
| `GAME_EVENT_GAME_OVER` | 游戏结束 |
| `GAME_EVENT_EXTRA_POINT` | 获得额外分数 |
| `GAME_EVENT_PRE_SUB_LIFE` | 扣除生命前 |
| `GAME_EVENT_POST_SUB_LIFE` | 扣除生命后 |
| `GAME_EVENT_PRE_LIFE_UP` | 增加生命前 |
| `GAME_EVENT_POST_LIFE_UP` | 增加生命后 |

工具函数：`string BML::GetGameEventName(BML::GameEvent event)`，返回枚举的可读名称。

## 执行顺序

```
启动 -> BML 扫描脚本 -> 创建脚本对象 -> OnLoad
  -> [每帧: OnProcess]
  -> OnUnload
```

关卡加载序列：

```
PRE_LOAD_LEVEL -> POST_LOAD_LEVEL -> START_LEVEL
```

## Process 与 Render

SDL 后端在靠后的 `PostProcess` 中，先依次到达 Behavior 安全点、处理普通 Mod/服务（含 `OnProcess`、
Timer、IMC 与 DataShare 观察），然后开启一次 ImGui 帧、处理累积平台输入、绘制内建 UI 并派发
`OnGUI`、完成 ImGui 绘制数据并发布输入捕获快照。此时引擎已按默认调度处理管理器与物理，
但仍在 `CKContext::Process` 内部，并非等它返回后才调用 Mod。

Render 独立调度，`OnRender` 来自引擎的 post-render 通知，不用于画 ImGui。
连续 Process 不保证发生同等次数的 Render。
`ctx.Scene().SkipNextRender()` 请求用 `CK_RENDER_SKIPALL`
跳过下一次 Render；请求会合并，期间经过多少次 Process 都不消耗它。

## 热重载

热重载只替换已经被 BML 发现的脚本 mod runtime，不会在运行中新增 mod，也不会重排依赖图。

常用命令：

```text
script reload                  # 重载全部脚本 mod
script reload <id>             # 重载一个脚本 mod
script reload <id> --dry-run
script reload <id> --dry-run --check-state
script diag <id>
script logs error
script panel
```

关键规则：

- `--dry-run` 检查编译、元数据、兼容性和必要的状态钩子。加上 `--check-state` 还会通过反射核对新旧入口类声明的全部 `SaveState`、`MigrateState`、`RestoreState`，签名错误或重载均会失败。候选脚本的全局初始化、入口对象构造和状态迁移只在实际重载时执行。准备或丢弃私有候选模块期间，宿主暂停该 VM 的自动 GC 与 CKAngelScript 主动触发的 GC，离开时恢复先前设置。编译或库批次预检失败也走同一清理路径，已排队的析构器留给正常 GC。缺少此能力的 CKAngelScript 2.39.0 仍可正常启动脚本，重载与 dry-run 会在编译候选前返回 `CKAS_UNSUPPORTED`。
- 编译失败或 metadata 失败时，如果旧 runtime 存在，旧 runtime 会继续运行。
- 启动时首次编译失败时，修正文件后重启 Player，确保重新执行完整发现和依赖排序。
- 运行中放入新的 `*.mod.as` 不会新增 mod。新增 mod 需要重启 Player。
- 修改 Mod ID 或依赖声明后需要重启 Player。
- Timer、Command、DataShare 和回调句柄在实例替换后失效，新实例必须在 `OnLoad` 中重新注册所需资源。
- CKAngelScript `Async::*` 任务不归 BML 管理，可能在热重载后继续持有旧的物理 module。需要跟随 Mod 卸载的延迟工作应使用 BML Timer。
- BML 只能恢复自己持有的脚本资源，不能自动撤销脚本改过的游戏世界状态。

状态迁移示例：

```angelscript
int counter = 0;
string mode = "idle";

void SaveState(BML::StateBag@ state) {
    state.SetInt("counter", counter);
    state.SetString("mode", mode);
}

void MigrateState(const string &in fromVersion, BML::StateBag@ state) {
    if (!BML::MeetsModVersion(fromVersion, "2.0.0") && state.Has("oldMode")) {
        state.SetString("mode", state.GetString("oldMode", "idle"));
        state.Remove("oldMode");
    }
}

void RestoreState(BML::StateBag@ state) {
    counter = state.GetInt("counter", counter);
    mode = state.GetString("mode", mode);
}
```

`MigrateState` 收到的 `fromVersion` 为上一版本 `[bml.mod version="..."]` 的原始 SemVer 字符串（会保留 `-prerelease` 与 `+build` 元数据），请避免直接做原始字符串相等或字典序比较。可使用 `BML::IsValidModVersion(version)` 校验 SemVer 2.0.0 语法，使用 `BML::MeetsModVersion(version, minimum)` 判断是否满足最低版本要求，或调用 `BML::CompareModVersion(left, right, order)` 比较优先级（任一参数非法时返回 `false` 并将 `order` 置为 `0`，合法时返回 `true` 并向 `int &out order` 写入 `-1` / `0` / `1`）。

`StateBag` 只保存 `bool`、`int`、`float`、`string`。不要把 CK 句柄、脚本对象、Timer、Command、DataShare 或 ModRef 放进去。状态迁移方法应只复制/转换纯数据，资源在 `RestoreState` 后的 `OnLoad` 里按当前状态重新创建。

BML 不会在状态迁移方法里封锁其他脚本 API；“只搬运纯数据”是热重载的状态迁移规则，不是运行时白名单。注册资源、执行命令或修改游戏世界都会立即产生真实副作用，失败回滚无法撤销这些副作用。

## 规则

- 不要在进入关卡事件（`OnStartLevel` / `GAME_EVENT_START_LEVEL`）之前查询关卡对象
- 在 `OnPreExitLevel` 或 `OnPreLoadLevel` 时清除关卡状态
- 禁止在 `OnProcess` 中每帧打日志
- 成员变量在帧之间持久存在
- 回调签名必须精确匹配，否则 BML 不会调用
- 如果需要跨热重载保留成员变量，实现 `SaveState` / `RestoreState`，版本升级时再实现 `MigrateState`
