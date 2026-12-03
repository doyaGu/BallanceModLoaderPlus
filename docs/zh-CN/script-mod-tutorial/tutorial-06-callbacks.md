# 06 回调模型

前面几章写的代码已经涉及了多个回调：`OnLoad` 做初始化、`OnProcess` 每帧处理输入、`OnGUI` 每帧画窗口、命令回调响应输入。但我们一直在用它们，还没有停下来解释：为什么脚本被分成零散的函数，由 BML 在特定时机调用？

本章回答这个问题，给出完整的回调清单、调用时机、以及常见错误。

---

## 脚本由 BML 调用

很多小程序是从第一行一直执行到最后一行，跑完就结束。BML 脚本不是这种模型。它更像一组挂在游戏里的响应函数：游戏加载脚本后，脚本对象一直存在；游戏运行到某个时机，BML 调用对应函数。

例如加载脚本时调用 `OnLoad`，每帧调用 `OnProcess`，退出时调用 `OnUnload`。命令和 Timer 也是同一个思路：你先把函数交给 BML，等玩家输入命令或时间到了，BML 再调用它。

这些由宿主程序在特定时机调用的函数叫回调（callback）。你的脚本声明好函数，BML 在合适的时机来调。

---

## 两类回调

### 固定回调

BML 靠函数名匹配。函数名、返回值、参数类型全部对上，BML 才会认。拼错名字或者参数类型不对，回调不会被调用，日志里通常会出现签名不匹配的提示。

本章覆盖五个固定入口回调（`OnLoad`、`OnProcess`、`OnGUI`、`OnUnload`、`OnRender`）以及通过 `ctx.Events()` 订阅的游戏事件回调。

### 注册回调

函数名可以自由取，注册时把函数交给 BML。前面的命令回调就是注册回调，`ctx.Commands().Register` 注册，玩家输入命令时 BML 才调用。

下一章还会见到 Timer 回调（`After` / `Every` 注册，时间到了 BML 调用）。

---

## 时序总览

先给出常见循环的全貌，后面逐个展开。Process 与 Render 可分开调度；
下图不表示两者必然一一对应。

```text
游戏启动
  └─ BML 加载脚本
       └─ OnLoad <- 执行一次

游戏运行（每帧循环）
  ┌─ CKContext::Process：默认管理器/物理处理
  ├─ BML late PostProcess：Behavior 安全点 -> OnProcess -> ImGui 帧与 OnGUI
  │     OnProcess 检查按键、更新数据；OnGUI 提交 ImGui / BML::Bui
  ├─ 独立 Render -> OnRender（post-render 通知）
  │     读取 RenderEvent 中的渲染标志
  └─ 回到下一帧

游戏事件发生（关卡开始、重生等）
  └─ ctx.Events().On* 订阅的事件回调 <- 事件触发时

游戏退出
  └─ OnUnload <- 执行一次
```

BML 在 late PostProcess 中先执行普通 Mod 处理（含 `OnProcess`）再开启 ImGui 帧、
派发 `OnGUI` 并发布输入捕获快照。`OnProcess` 仍在 `CKContext::Process` 内部。完整的跳帧
与回调顺序见[生命周期参考](ref-lifecycle.md#process-render)。

---

## OnLoad

```angelscript
void OnLoad(const BML::Context &in ctx)
```

**触发时机**：脚本被 BML 加载后，执行且仅执行一次。

**适合做的事**：

- 注册命令
- 读取配置
- 启动 Timer
- 写一条启动日志

```angelscript
void OnLoad(const BML::Context &in ctx) {
    LoadConfig(ctx);
    RegisterCommands(ctx);
    ctx.Log().Info("MyMod loaded");
}
```

**不要做的事**：

- 画 ImGui 窗口（此时渲染循环还没开始）
- 访问关卡对象（玩家可能还在主菜单，关卡没有加载）
- 把 `ctx` 存到成员变量里长期持有（BML 不保证跨回调有效性）

---

## OnProcess

```angelscript
void OnProcess(const BML::Context &in ctx)
```

**触发时机**：游戏运行时，每一帧调用一次。如果游戏跑 60 fps，这个函数每秒被调 60 次。

**适合做的事**：

- 检查输入（如需知道 UI 是否捕获键鼠，读取 `ctx.HUD().ReadInputCapture(...)`）
- 更新游戏状态与数据

```angelscript
void OnProcess(const BML::Context &in ctx) {
    HandleWindowToggle(ctx);
}
```

**不要做的事**：

- 在 `OnProcess` 中调用 ImGui / `BML::Bui`（请在入口类声明 `OnGUI` 或通过 `ctx.Events().OnGUI` 订阅绘制界面）
- 每帧写日志（日志文件会迅速膨胀到几百 MB）
- 在里面注册命令或读配置（那是一次性动作，放 `OnLoad`）
- 做耗时运算（搜索文件、解析大数据）。每帧有 16ms 预算（60fps），超了就会卡顿

### OnProcess 与 OnGUI 的分工

第 04 章提到：ImGui 是即时模式 UI，每帧提交才能持续显示。BML 把普通逻辑和 UI 绘制明确拆开：`OnProcess` 在 ImGui 帧之外处理输入与游戏逻辑，而入口类的 `OnGUI`（或通过 `ctx.Events().OnGUI(...)` 订阅的回调）在每帧活动的 ImGui 帧内提交 `ImGui::Begin`/`End` 和 `BML::Bui` 控件。

### 成员变量在帧之间活着

`OnProcess` 和 `OnGUI` 结束后，脚本类的成员变量不会销毁。下一帧进来时，`showWindow`、`fps` 这些值和上一帧结束时一样。这就是成员变量能充当「状态」的原因，在第 04 章里 `showWindow` 记住窗口开关，`fps` 记住帧率。

---

## OnUnload

```angelscript
void OnUnload(const BML::Context &in ctx)
```

**触发时机**：脚本被 BML 卸载时，执行且仅执行一次。通常发生在游戏退出时。

**适合做的事**：

- 取消还在运行的 Timer
- 写一条卸载日志

```angelscript
void OnUnload(const BML::Context &in ctx) {
    if (statusTimer !is null && statusTimer.IsValid()) {
        statusTimer.Cancel();
    }
    ctx.Log().Info("MyMod unloaded");
}
```

**不要做的事**：

- 画 ImGui 窗口（渲染循环已经结束或即将结束）
- 注册命令（太晚了，命令不会被使用）
- 访问关卡对象（可能已经被销毁）

---

## 游戏事件订阅（ctx.Events()）

```angelscript
// 在 OnLoad 中订阅常用关卡事件或通用游戏事件
ctx.Events().OnStartLevel(BML::EventCallback(this.OnStartLevel));
ctx.Events().OnAnyGameEvent(BML::AnyGameEventCallback(this.OnAnyGameEvent));

// 回调签名
void OnStartLevel(const BML::Context &in ctx)
void OnAnyGameEvent(const BML::Context &in ctx, BML::GameEvent event)
```

**触发时机**：游戏状态发生变化时，关卡开始、关卡结束、玩家重生等。

注意 `OnAnyGameEvent` 的参数 `event` 是按值传递的，没有 `const &in`；单事件快捷订阅（如 `OnStartLevel`、`OnPreExitLevel`）只接收 `const BML::Context &in ctx`。

**适合做的事**：

- 关卡开始时初始化关卡数据
- 重生时重置计时器或统计
- 关卡结束时汇总信息

```angelscript
void OnAnyGameEvent(const BML::Context &in ctx, BML::GameEvent event) {
    // 根据 event 判断发生了什么，再执行对应逻辑
    ctx.Log().Info("Game event received");
}
```

**不要做的事**：

- 在 `OnAnyGameEvent` 里不判断事件类型就执行逻辑（你会在关卡结束时也执行关卡开始的代码）
- 假设此时一定有关卡对象（某些事件类型在关卡卸载后触发）

---

## OnRender

```angelscript
void OnRender(const BML::Context &in ctx, const BML::RenderEvent &in event)
```

**触发时机**：每帧的 Virtools 渲染阶段，在 `OnProcess` 之后。

**和 OnProcess / OnGUI 的区别**：`OnProcess` 处理普通逻辑，ImGui 窗口和 `BML::Bui`
控件在 `OnGUI`（或 `ctx.Events().OnGUI` 订阅回调）中提交；`OnRender` 用于接收 Virtools 渲染回调及其
`RenderEvent.Flags`，不用于提交 BML/ImGui 绘制命令。

**不要做的事**：

- 在这里调用 ImGui 或 `BML::Bui` 绘制函数
- 在这里做逻辑计算（逻辑放 `OnProcess`，职责分离）

---

## ctx：服务入口

每个回调都收到 `const BML::Context &in ctx`。它是当前脚本的服务入口，通过它获取日志、输入、配置、定时器和命令等服务视图。

几个要点：

1. **不要存起来**。BML 每次调用回调时传入 `ctx`，保证这一次调用期间有效。不要把它保存到成员变量留着下次用。
2. **每个回调都有**。无论 `OnLoad` 还是 `OnProcess`，拿到的 `ctx` 指向同一个 mod 的服务。
3. **往下传就行**。需要使用 Mod 服务的 helper 函数，把 `ctx` 当参数传进去即可；
   简单日志直接调用 `ctx.Log().Info(...)`。

### 已经用过的服务

| 写法 | 用途 |
| --- | --- |
| `ctx.Log().Info/Warn/Error()` | 日志 |
| `ctx.Input().IsKeyPressed(...)` / `ReadKeyboard(out)` | 输入 |
| `ctx.HUD().ShowMessage(...)` | 游戏内消息 |
| `ctx.Commands().Register(...)` | 注册命令 |

### 下一章将用到的服务

| 写法 | 用途 |
| --- | --- |
| `ctx.Config()` | 配置 |
| `ctx.Timers().After(...)` | 一次性 Timer |
| `ctx.Timers().Every(...)` | 循环 Timer |

---

## 回调签名必须精确匹配

BML 通过函数名和完整签名来匹配固定回调。如果你的函数签名写错了，BML 会跳过这个函数；排查时先看 `ModLoader/ModLoader.log` 里的签名提示。

常见的签名错误：

| 错误写法 | 问题 |
| --- | --- |
| `void onLoad(...)` | 小写 `o`，BML 不认识 |
| `void OnLoad(BML::Context &in ctx)` | 少了 `const` |
| `int OnProcess(...)` | 返回值不是 `void` |
| `void OnAnyGameEvent(const BML::Context &in ctx, const BML::GameEvent &in event)` | `event` 不是 `const &in`，是按值传 |

如果一个回调看起来永远不被调用，首先检查签名是否和本章列出的完全一致。

---

## 故障诊断

### OnLoad 没有执行

- 脚本加载失败。检查日志里有没有语法错误
- 函数签名不对。和上面的签名表逐字对照
- 脚本文件没有放在 `ModLoader/Mods/` 目录下

### OnProcess 没有执行

- `OnLoad` 里有异常导致脚本被卸载。先确认 `OnLoad` 的日志出现
- 脚本在加载阶段就失败了。看 BML 日志里有没有报错

### Events 订阅回调 没有收到事件

- 忘记在 `OnLoad` 中调用 `ctx.Events().On*` 订阅，或委托函数签名不匹配（例如给 `event` 加了 `const &in`）
- 当前没有进入关卡（主菜单里不会有关卡事件）

### ImGui 窗口不显示

- `OnProcess` 没有被调用（先解决上面的问题）
- `Begin`/`End` 不配对（即使窗口折叠也必须调 `End`）
- `showWindow` 初始值设成了 `false`

---

## 本章如何连接前后

回顾前面的章节：

- 第 02 章的 `OnLoad` 里写启动日志，现在知道这是「脚本加载后执行一次」
- 第 04 章在 `OnProcess` 里画窗口，现在知道这是「每帧调用」，所以窗口每帧存在
- 第 05 章在 `OnLoad` 里注册命令，现在知道注册只做一次，执行靠另一个注册回调

下一章会引入 Config 和 Timer。Config 在 `OnLoad` 读取一次，Timer 回调是又一种注册回调，BML 在时间到了之后才调用你给它的函数。

---

## 完成状态

理解了回调模型后，前面写过的窗口、输入、命令都能串起来：`OnLoad` 做一次初始化，`OnProcess` 每帧更新，`OnUnload` 清理退出，`ctx.Events()` 订阅响应关卡变化，`OnRender` 对接 Virtools 渲染阶段。固定回调靠名字匹配，注册回调靠 `ctx.Commands().Register` / `ctx.Timers().After` / `Every` 交出函数引用。

下一步：[07 配置与 Timer](tutorial-07-config-timer.md)
