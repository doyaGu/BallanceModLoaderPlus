# UI、计时与资源

## 游戏内消息

```angelscript
ctx.HUD().ShowMessage("text");
ctx.HUD().ClearMessages();
```

`ClearMessages` 会清除当前消息板上的全部消息。

## HUD 控制

```angelscript
BML::HUDState state;
if (ctx.HUD().ReadState(state) == BML::ERROR_OK)
    ctx.HUD().SetMode(state.ConfiguredMode);
ctx.HUD().ShowTitle(true);
ctx.HUD().ShowFPS(true);
ctx.HUD().ShowSRTimer(true);
ctx.HUD().ClearOverrides();

BML::UIInputCapture capture;
if (ctx.HUD().ReadInputCapture(capture) == BML::ERROR_OK) {
    bool uiWantsMouse = capture.WantCaptureMouse;
}
```

`SetMode` 仅更新持久配置值（`state.ConfiguredMode`）；`ShowTitle`、`ShowFPS`、`ShowSRTimer` 为当前 Mod 的临时覆盖，叠加在配置值之上形成 `state.EffectiveMode`，不写入配置文件，调用 `ClearTitleOverride()` / `ClearFPSOverride()` / `ClearSRTimerOverride()` / `ClearOverrides()` 或卸载 Mod 时自动恢复。

## Speedrun 计时

```angelscript
ctx.Speedrun().SetVisible(true);
ctx.Speedrun().ClearVisibleOverride();
ctx.Speedrun().Reset();
ctx.Speedrun().Start();
ctx.Speedrun().Pause();
BML::Speedrun::TimerState state;
if (ctx.Speedrun().ReadTimerState(state) != BML::ERROR_OK) return;
float elapsed = state.ElapsedTime;
```

Speedrun 计时是 Loader 的共享功能。`SetVisible` 写入当前 Mod 的临时显示覆盖，不改写配置；只有确实需要控制计时流程的 Mod 才应调用修改函数。

## 菜单与渲染控制

```angelscript
ctx.Menu().OpenModsMenu();
ctx.Menu().CloseModsMenu();
ctx.Menu().OpenMapMenu();
ctx.Menu().CloseMapMenu();

ctx.Scene().SkipNextRender();
ctx.Scene().SetWidescreenAdjustment(true);
```

不要在 `OnLoad` 中自动打开菜单。

## 文件路径

```angelscript
string root; string path; bool exists = false; array<uint8> bytes;
int code = ctx.Resources().GetDirectory(BML::DIR_MOD_ROOT, root);
code = ctx.Resources().Exists("data/message.txt", exists);
if (code == BML::ERROR_OK && exists) {
    code = ctx.Resources().GetPath("data/message.txt", path);
    code = ctx.Resources().ReadBytes("data/message.txt", bytes);
}
```

规则：
- 路径用正斜杠
- 不要硬编码绝对路径
- 读取和解析均检查状态；`ctx.Resources().GetPath` 只解析已存在文件，构造新路径使用 `Path::Combine`

## 文件布局

```
ModLoader/Mods/
  MyMod/
    MyMod.mod.as
    libs/
      MyUtils.as
    data/
      message.txt
```

## 脚本库 (#include)

```angelscript
#include "libs/MyUtils.as"
```

库文件不能有 [bml.mod] 属性。放在当前 mod 目录自己的 `libs/` 下，不要放到全局
`ModLoader/Mods/libs/` 里给多个 mod 共用。热重载按单个 mod 的入口和资源根目录
计算源码范围；全局 include 文件不是稳定的热重载边界。

## 加载资源对象

```angelscript
BML::ObjectLoadOptions options;
string game;
if (ctx.Resources().GetDirectory(BML::DIR_GAME, game) != BML::ERROR_OK) return;
options.File = BML::Path::Combine(game, "3D Entities/PH/P_Ball_Wood.nmo");
options.Rename = true;
options.MasterName = "UniqueObjectName";
options.AddToScene = true;
options.Dynamic = true;

BML::ObjectLoadResult@ result = ctx.Engine().LoadObject(options);
if (result !is null && result.Success && result.Count > 0) {
    CKObject@ obj = result.BorrowObject(0);
}
```

返回值必须检查 `result !is null && result.Success`。
