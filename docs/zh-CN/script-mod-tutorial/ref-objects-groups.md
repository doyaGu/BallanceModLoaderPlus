# 对象与组

## 查找 API

```angelscript
BML::ObjectRef reference;
CKObject@ object;
if (ctx.Scene().FindObject("CurrentLevel", CKCID_DATAARRAY, reference) == BML::ERROR_OK &&
    ctx.Engine().BorrowObject(reference, CKCID_DATAARRAY, object) == BML::ERROR_OK) {
    CKDataArray@ table = cast<CKDataArray>(object);
}
```

## 对象信息

通过 `ctx.Engine()` 返回的 `BML::Engine::View@` 访问（例如 `BML::Engine::View@ engine = ctx.Engine();`）：

```angelscript
bool engine.IsValid(CKObject@ object);
string engine.GetName(CKObject@ object);
int engine.GetId(CKObject@ object);
int engine.GetClassId(CKObject@ object);
bool engine.IsVisible(CKObject@ object);
bool engine.IsDynamic(CKObject@ object);
```

借用的 CK 句柄不拥有对象。对象删除、切换关卡或 CK reset 后，先用
`ctx.Engine().IsValid(object)` 检查；它会在当前 CK 对象表中按地址确认对象仍然存活，
不会为了验证而先解引用可能已经悬空的句柄。其他 `ctx.Engine()` 查询应在检查通过后调用。地址存活检查不等于原对象身份验证；
跨回调优先保存 CKAS 可验证引用，再在使用时解析，避免把后来复用地址的对象当成原对象。

## 位置和可见性

```angelscript
VxVector engine.GetPosition(CK3dEntity@ entity);
void engine.SetPosition(CK3dEntity@ entity, const VxVector &in position);
VxVector engine.GetScale(CK3dEntity@ entity, bool local = true);
void engine.SetScale(CK3dEntity@ entity, const VxVector &in scale, bool local = true);
void engine.Show(CKBeObject@ object, CK_OBJECT_SHOWOPTION show = CKSHOW, bool hierarchy = false);
```

`Show` 参数：`CKSHOW` 显示，`CKHIDE` 隐藏。`hierarchy = true` 影响子对象。

## 层级

```angelscript
int engine.GetChildCount(CK3dEntity@ entity);
CK3dEntity@ engine.BorrowChild(CK3dEntity@ entity, int index);
CK3dEntity@ engine.BorrowParent(CK3dEntity@ entity);
```

## BeObject 操作

```angelscript
int engine.GetPriority(CKBeObject@ object);
int engine.GetScriptCount(CKBeObject@ object);
int engine.GetAttributeCount(CKBeObject@ object);
void engine.SetIC(CKBeObject@ object, bool hierarchy = false);
void engine.RestoreIC(CKBeObject@ object, bool hierarchy = false);
```

## 组

```angelscript
CKGroup@ group;
BML::ObjectRef groupRef;
CKObject@ groupObject;
if (ctx.Scene().FindObject("P_Extra_Point", CKCID_GROUP, groupRef) == BML::ERROR_OK &&
    ctx.Engine().BorrowObject(groupRef, CKCID_GROUP, groupObject) == BML::ERROR_OK)
    @group = cast<CKGroup>(groupObject);
if (group is null) return;

int count = group.GetObjectCount();
for (int i = 0; i < count; i++) {
    CKBeObject@ member = group.GetObject(i);
    if (member !is null) {
        string name = ctx.Engine().GetName(member);
    }
}
```

CKGroup 成员方法（由 CKAS 提供）：

```angelscript
int GetObjectCount();
CKBeObject@ GetObject(int pos);
CKERROR AddObject(CKBeObject@ obj);
CKERROR AddObjectFront(CKBeObject@ obj);
CKERROR InsertObjectAt(CKBeObject@ obj, int pos);
CKBeObject@ RemoveObject(int pos);
void RemoveObject(CKBeObject@ obj);
void Clear();
CK_CLASSID GetCommonClassID();
```

## 资源加载

```angelscript
BML::ObjectLoadOptions options;
options.File = resourcePath;
options.Rename = true;
options.MasterName = "MyObject";
options.AddToScene = true;
options.ReuseMeshes = true;
options.ReuseMaterials = true;
options.Dynamic = true;

BML::ObjectLoadResult@ result = ctx.Engine().LoadObject(options);
if (result !is null && result.Success && result.Count > 0) {
    CKObject@ obj = result.BorrowObject(0);
    CKObject@ main = result.BorrowMainObject();
}
```

## 查询时机

- 菜单阶段：关卡对象不存在
- OnLoad：仅表示脚本加载，不代表关卡已加载
- 安全时机：`GAME_EVENT_START_LEVEL` 之后

## 规则

- 所有 `Borrow*` 返回值必须判空。
- 原始 CK 句柄只在对象仍存在时有效。仅缓存关卡内生命周期明确的对象，并在
  对象可能被删除或退出关卡前清空。
- 跨回调保存身份时，优先使用 CKAS 的 `ObjectRef`、`Entity3DRef` 等可重新验证
  引用并在使用前检查 `valid`；也可以保存 `CK_ID` 后在操作前重新解析。
- 名称只有在对应对象确实唯一且名称稳定时才能作为重新查找键。
- 组名查实体、实体名查组都会返回 `null`；关卡切换后必须重新查询。
