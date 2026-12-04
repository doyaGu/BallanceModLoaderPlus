# DataArray

## 读取 API

```angelscript
BML::Engine::View@ engine = ctx.Engine();
CKDataArray@ table;
BML::ObjectRef tableRef;
CKObject@ tableObject;
if (ctx.Scene().FindObject("CurrentLevel", CKCID_DATAARRAY, tableRef) == BML::ERROR_OK &&
    engine.BorrowObject(tableRef, CKCID_DATAARRAY, tableObject) == BML::ERROR_OK)
    @table = cast<CKDataArray>(tableObject);
int engine.GetRowCount(CKDataArray@ table);
int engine.GetColumnCount(CKDataArray@ table);
int engine.FindColumn(CKDataArray@ table, const string &in name);
string engine.GetString(CKDataArray@ table, int row, int col, const string &in defaultValue);
int engine.GetInt(CKDataArray@ table, int row, int col, int defaultValue);
float engine.GetFloat(CKDataArray@ table, int row, int col, float defaultValue);
bool engine.GetBool(CKDataArray@ table, int row, int col, bool defaultValue);
```

## 写入 API

```angelscript
bool engine.SetString(CKDataArray@ table, int row, int col, const string &in value);
bool engine.SetInt(CKDataArray@ table, int row, int col, int value);
bool engine.SetFloat(CKDataArray@ table, int row, int col, float value);
bool engine.SetBool(CKDataArray@ table, int row, int col, bool value);
```

成功时返回 `true`。表为空、行列越界或类型不匹配时返回失败。

## 安全读取模板

```angelscript
CKDataArray@ table;
BML::ObjectRef tableRef;
CKObject@ tableObject;
if (ctx.Scene().FindObject("CurrentLevel", CKCID_DATAARRAY, tableRef) == BML::ERROR_OK &&
    ctx.Engine().BorrowObject(tableRef, CKCID_DATAARRAY, tableObject) == BML::ERROR_OK)
    @table = cast<CKDataArray>(tableObject);
if (table is null) return;
int rows = ctx.Engine().GetRowCount(table);
if (rows <= 0) return;
int col = ctx.Engine().FindColumn(table, "Level ID");
if (col < 0) return;
int value = ctx.Engine().GetInt(table, 0, col, -1);
```

## 写入回滚模板

```angelscript
// 保存
int oldValue = ctx.Engine().GetInt(table, 0, col, 0);
// 写入
ctx.Engine().SetInt(table, 0, col, newValue);
// 恢复（在 PRE_EXIT_LEVEL 或 OnUnload）
ctx.Engine().SetInt(table, 0, col, oldValue);
```

## 已知 DataArray

| DataArray | 行数 | 关键列 | 写入风险 |
|-----------|------|--------|----------|
| CurrentLevel | 1 | Level ID, ActiveBall, Ball_Pos_Frame, CurrentResetpoint, Activation Phase?, Points | 高 |
| AllLevel | 13 | Levelfile, StartBall, StartResetpoint, Sky, Light, Skytranslation, LevelBonus, Music | 中高 |
| Energy | 1 | Points, Lifes, StartPoints, StartLifes, Timefactor, LifeBonus | 高 |
| IngameParameter | 1 | Activetrafo, Activate Sector, Deactivate Sector, Tutorial activ?, RollSound activate? | 高 |
| Physicalize_Balls | 2 | Group Name, Friction, Elasticity, Mass, Radius | 中高 |
| PH_Groups | 23 | Group Names, Amount, Activation, Reset | 高 |
| Checkpoints | varies | Matrix, Object | 高 |
| ResetPoints | varies | Resetpoint | 高 |

## 规则

- 行列索引从 0 开始
- 用 FindColumn 按名字查列，不要硬编码列号
- 每次操作前重新通过 `ctx.Scene().FindObject` + `ctx.Engine().BorrowObject` 解析句柄
- 写入前必须备份，退出关卡时回滚
- 读取安全，写入有风险
