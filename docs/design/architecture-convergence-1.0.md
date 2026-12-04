# BML+ 1.0 架构收敛设计规范

**状态**　2026-12-02 接受的目标设计（2026-12-02 修订：保留并将 DataShare 异步等待/观察并入 C1，取消独立 Gate B），适用于 0.4.x 至 1.0 的破坏性迁移。下文将当前源码基线、目标契约和各阶段的放行条件分别列出。阶段尚未验收时，作者以所安装 SDK 的头文件及对应版本运行时为准。[ADR-0003](../adr/0003-pre-1-0-architecture-convergence.md) · [领域词汇](../../CONTEXT.md) · [文档及声明生成流程](../README.md)

<a id="inventory"></a>

## 1. 可复核的迁移基线

以下数量按本次审阅的工作树计。删除检查分别针对可执行源码、公开头、已安装 SDK、导出表及生成声明。历史 ADR、变更说明和验证“旧名称应缺席”的负向断言可以保留旧名称。

| 对象 | 0.4.x 事实与迁移范围 |
| --- | --- |
| 返回地址 | **14 个调用，另有 2 个宏定义**。`src/Api/Interfaces.cpp` 315、358 行为菜单注册/注销，520、550、596 行为扩展表查询/注册/注销。`src/DataShare/DataShare.cpp` 754、762、768、789 行为两种请求和两种取消。`src/Api/CommandApi.cpp` 190、218、233 行为命令注册、注销、使能。`src/Imc/ImcApi.cpp` 33 行打开 client，`src/Api/Behavior/Table.cpp` 70 行打开 session。`src/Platform/Module.h` 10、12 行为编译器实现。原独立阶段 B 已并入 C1；C1 一次性将全部 14 个调用降为零并删除宏定义。 |
| C 与 C++ | `Interfaces.cpp` 的内置清单有 15 张常规表，另有按构建开关注册的 Behavior 测试表。`include/BML/BML.h` 有 144 个导出声明，其中 37 个 `A`、37 个 `W`。在 `src/`、`mods/`、`examples/`、`tests/`、`tools/updater/` 按这 74 个完整函数名检索，命中 `src/Api/BmlApi.cpp` 的定义，没有其他调用。其他编码函数有实际消费者，见第 8 节。 |
| SDK 与引擎 | 12 个内置原生 Mod 中，11 个直接包含 `BML/Engine.hpp`。5 个 Mod、6 处直接包含公开 `BML/ScriptHelper.h`，详见第 6 节。`ModRuntime.hpp` 的 1,304 行包括实例、异常隔离、注册与事件适配。源码行数不能推导单个 DLL 的体积收益。 |
| 回调与宿主 | Timer、Command、Mod Menu 已有 Release，Behavior Watch 和 Hook 有成对的 Retain/Release。`BroadcastCallback` 按目标 Mod 保存 ImGui 状态，帧外快照为空。这项成本不能外推到所有调用。`ModContext` 同时连接 IMC 准入、Loader、CK、Shell 和生命周期锁。见 [Timer](../../include/BML/Timer.h)、[Command](../../include/BML/Command.h)、[Behavior](../../include/BML/Behavior.h)、[Loader 派发](../../src/Loader/ModLoader.h)、[组合根](../../src/Loader/ModContext.cpp)。 |
| 脚本与平台 | `ScriptAuthorApi.cpp`、`AngelScriptBindings.cpp` 分别有 4,811 和 2,889 行。仅统计 `src/` 中形如 `#if BML_RUNTIME_SDL` 与 `#if !BML_RUNTIME_SDL` 的指令，分别为 56 与 15 处。平台分支的数量不作为去重指标。 |

<a id="abi"></a>

## 2. A 的交付物与全程 ABI 规则

Gate A 的本机执行结果、构造器对照、0.4.0 恢复包摘要及复验命令见[验收记录](gate-a-abi-baseline.md)。

**发布单元。** A 保存 0.4.x 的宿主、已安装 SDK、生成模板、工具、示例二进制、脚本声明和 Player 基线。ABI 判定以嵌入模块的 `.bmlabi` 为准，解包/部署工具读取同一描述。保留 `schema=2` 描述格式，`mod_api="bml.mod"` 表示协议，`mod_api_major` 表示可装载集合。A 可用测试制品验证下一 major。第一个独立分发的破坏性集合使用 2，以后每个独立分发的不兼容集合再加一，含预发布包。多个未分发阶段可合并分配一次。schema 只随描述格式变化，版本号与产品版本独立。匹配在 DLL 打开、静态构造器执行之前完成。通过后再调用 Mod 导出 `BML_GetModInterface(major,out)` 核对定义表。任一层拒绝均报告期望和实得值，停止激活。[描述生成](../../cmake/BMLAbi.cmake) · [Mod 嵌入](../../cmake/BMLMod.cmake) · [宿主校验](../../src/Platform/ModAbi.cpp)

**比较规则。** 对 schema、协议及 major、runtime、platform、architecture、host_linkage 作精确比较。只对模块实际声明的 `extensions.engine` / `extensions.imgui` 比较宿主对应的 ABI 标识与配置。纯 C 消费端继续按 C ABI 匹配，单独编译的普通 C 模块无须匹配整套 C++ 头散列或宿主配置。`sdk_abi` 仍须通过 64 个小写十六进制字符的摘要格式校验，供诊断使用。缺段、未知 schema/扩展、旧协议或不匹配组合均拒绝。生成端、安装态 `BML.abi.json`、打包检查、安装器和宿主共用同一组正负样本。同步替换今日硬编码的 `1`，包括 CLI、安装器、示例和模板。[CLI 校验](../../scripts/bml.py) · [安装器](../../scripts/bml_installer.py) · [纯 C 示例](../../examples/native-c-mod/Mod.c)

**表版本。** 保持 C 调用约定、字段布局、对齐、`StructSize` 和大小检查。可选尾部指针追加并升 minor，使用方先检查 `BML_IFACE_HAS`。删除、重排、改签名、改变既有所有权或线程保证时使用新 struct、表 ID 和 major，按上一段决定发布集合。Mod bootstrap 保留入口符号及协议名，按请求的 major 返回相应布局或拒绝。本次 Mod、Command、Behavior、Mod Menu、Speedrun 和 UI 的新表均以 `.v2` 结尾，对应 C 类型以 `InterfaceV2` 结尾。Mod 回调类型为 `BML_ModCallbacksV2`。直接导出没有表头保护，删符号同样触发发布集合 major。不得让同一版本对应两种已发布的调用约定。[接口头](../../include/BML/Interface.h) · [Mod 入口](../../include/BML/Mod.h)

**返回值。** 新的有状态操作使用 `BML_OK` 或 `BML_ERROR_*`。先验证必要的输出地址，并在可写时清为零、空指针或无效句柄。空必填参数为 `INVALID_PARAMETER`，表结构/major 不符为 `VERSION_MISMATCH`，未知表 ID 为 `NOT_FOUND`，过期或零句柄为 `INVALID_HANDLE`，外部 owner/缺依赖为 `ACCESS_DENIED`，线程错误为 `WRONG_THREAD`，存活但已冻结为 `FROZEN`，环境缺失为 `UNAVAILABLE`，安全点尚未到达为 `BUSY`。同一 ID/major 重复注册为 `ALREADY_EXISTS`。C++ Result 和脚本保留区分。C 边界捕获异常。`BML.h` 和既有同步 DataShare 各自的布尔、长度及指针返回值继续按头文件解释。[错误码](../../include/BML/Defines.h)

<a id="datashare"></a>

## 3. DataShare 同步黑板与异步等待/观察契约（并入 C1）

**同步保留面。** 在工作线程与无活动 `ModContext` 上下文可继续获取命名 store，`BML_GetDataShare`、`AddRef/Release`、`Set/Get/Copy/CopyEx/Has/SizeOf/Remove`、C++ 的 `Store`/`View`/`DataShareCodec<T>` 与脚本同步读写继续工作。`Get` 借用指针至多在同键下次修改或 store 销毁前有效，跨线程读用 `CopyEx`。`Has` 与 `CopyEx` 明确区分“0 字节存在值”与“键不存在”；内置静态表查找和同步 store 均不要求活动 Mod 权限。[C 黑板](../../include/BML/DataShare.h) · [C++ 黑板](../../include/BML/DataShare.hpp)

**异步等待与持续观察（替代旧 4 个导出）。** 直接移除旧的返回地址推断入口（`BML_DataShare_Request`、`RequestForOwner`、`CancelRequest`、`CancelRequestForOwner`）、混淆失败清理与完成通知的旧 `(callback, userdata, cleanup)` 语义、专用 `DataShareRequestControl`，以及绑定在 `ModInvocationGate` 上的全局 `s_CallbackMutex`。原异步能力随 **C1** 一并迁移到显式 `ctx` 与统一退休模型：

- **显式入口与版本化事件**：新增显式收 `ctx`、返回状态码 `BML_OK` / `BML_ERROR_*` 的注册与注销入口（如 `BML_DataShare_Watch` / `BML_DataShare_CancelWatch`），参数校验沿用第 2 节状态码约定。回调接收版本化 POD 事件结构 `BML_DataShareEvent`（含 `StructSize` 与按键单调递增的 `Version`），明确区分 `SET`（含 0 字节：`HasValue=true`、`HasBytes=(DataSize>0)`）与 `REMOVE`（`HasValue=false`、`Data=nullptr, DataSize=0`），并带 `INITIAL` / `FINAL` 等状态标志。
- **双模式语义**：`ONCE`（一次性就绪等待，对应 C++/脚本 `RequestOnce`）在键已存在时命中初始状态或在首次后续写入/删除时触发一次后自动退休；`WATCH`（持续变化订阅，对应 C++/脚本 `Watch`）持续观察同一键上的 `Set`/`Remove`（可选 `EMIT_INITIAL` 先送当前快照，若键已存在），直到显式取消或 owner 卸载。脚本层继续屏蔽原语句柄细节、提供与原生一致的强类型读取视图，同时开放 `Watch`。
- **执行线程与背压**：默认采用 `GAME_THREAD` 安全点派发——store 锁内拷贝事件快照并持有注册计数租约，切回游戏线程安全点调用外部回调，避免 `OnUnload` 与写线程发生锁反转；持续 `WATCH` 在 `GAME_THREAD` 队列默认采用按键 `COALESCE_LATEST` 合并最新 `Version`（包含 0 字节与 `REMOVE`），保证高频写入下内存有界且最终收敛到最新权威状态。原生额外提供显式 opt-in 的 `CALLER_THREAD` 模式（在 store 锁与注册表锁之外、持 C1 非阻塞租约同步回调；遵守工作线程禁调 CK/UI API 约束；`ONCE` 同步命中时返回 `BML_OK` + `AlreadyCompleted` 结果且不留悬空句柄，仍由宿主在回调返回后统一执行一次 `release`）。脚本异步回调始终绑定激活世代并在 `GAME_THREAD` 安全点执行。
- **统一 C1 归属与退休**：注册失败不触发 callback 或 release，调用方自行清理；注册成功后向宿主移交恰好一份 `release` 义务。`Cancel` 立即关闭准入（支持在回调内自注销与跨线程逻辑取消），丢弃尚未准入的队列项，首次逻辑取消返回 `BML_OK`，重复或失效令牌返回 `INVALID_HANDLE`。最终 `release` 在最后一次在途回调退出后于游戏线程安全点、全部锁外执行且仅执行一次。若 `CALLER_THREAD` 回调阻塞关闭，Stop 返回 `BUSY` 待重试并在不可排空时随 owner 进入 `Abandon()` 隔离，绝不阻塞等锁。C++ 适配器改用共享 `HostRegistrationControl` 与受 `ModSlot` 托管的弱句柄。

| 实际消费者 | C1 同步迁移内容 |
| --- | --- |
| 原生 C/C++ | `include/BML/DataShare.h/.hpp`、`src/DataShare/DataShare.*`、`include/BML/Detail/ModRuntime.hpp`、`src/Loader/ModContext.cpp`；迁入显式 `ctx` 入口、`ONCE`/`WATCH`、执行模式选项及统一退休表。 |
| AngelScript | `ScriptDataShareService`、`ScriptAuthorApi`、`AngelScriptBindings`、`ScriptApiSurface`、`ScriptMod`、`ScriptDevToolsService` 与生成声明（`bml-script-mod-api.as` / `as.predefined`）；保留并升级 `RequestOnce` 与 `Watch` 并在 `GAME_THREAD` 按代次派发与清理。 |
| ABI 与单测 | `tests/abi/BmlCAbiCompile.c`、`DataShareCppAbiCompile.cpp`、`DataShareTest`、`Phase2ServicesTest`、`ModRuntimeTest`、`ScriptServiceLifecycleTest`、`ScriptExtensionLifecycleTest`，新增/扩展 `ONCE` 与 `WATCH`、`GAME_THREAD`/`CALLER_THREAD`、`Set`（含 0 字节）vs `Remove`、合并背压与阻塞重试测试。 |
| 实机脚本 | `tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.as` 与 `runtime.v2.txt` 继续覆盖就绪通知、热重载替换、旧代停止、新代消费及失败回滚。[v1](../../tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.as) · [v2](../../tests/smoke/AngelScript/BMLAngelScriptStateReloadSmoke/runtime.v2.txt) |

**三套跨 Mod 机制分工。** DataShare 负责轻量命名状态与按键就绪/变更观察；IMC 负责带 schema 版本的生成式 RPC、future 与结构化 Topic 流；原生 Provider Interface 表负责声明依赖检查后的同步 C 调用。[DataShare 实现](../../src/DataShare/DataShare.cpp) · [脚本服务](../../src/AngelScript/ScriptDataShareService.cpp) · [IMC 实现](../../src/Imc/ImcRuntime.cpp)

<a id="identity"></a>

## 4. C1 的归属、并发与卸载契约

### 4.1 能力与接口查询

`BML_ModContextHandle` 是宿主签发的不透明能力。0 保留为无效值。Loader 按一次 native 激活或一次脚本运行代签发，owner ID 相同也不复用。映射到宿主、owner、代际、准入状态和所需模块引用。校验及取得调用租约为一个原子步骤。停用后旧令牌不能命中新实例。句柄空间耗尽时拒绝签发。TLS 只标记当前调用、重入和阶段，用于拒绝不合法的调用，不能替调用者挑选 owner。进程内原生 Mod 须保护自己的句柄。

| 入口 | 身份、有效期与失败语义 |
| --- | --- |
| `BML_GetInterface(id,major,out)` | 仅读取宿主静态表。允许无活动 owner 及工作线程查询。能查到表不授予表中操作的执行权。扩展 ID 在此返回 `NOT_FOUND`。 |
| `BML_GetModInterfaceFor(ctx,id,major,out)`（新增宿主导出） | 游戏线程从 Mod 注册表查询。对活动 provider 执行 `CanUseProvider`，限自身或声明了依赖且满足最低版本的 consumer。两个注册表不互相 fallback。保留 Mod 导出的 `BML_GetModInterface` 作为独立的 bootstrap。 |
| `BML_RegisterInterface(ctx,table)` 与 `BML_UnregisterInterface(ctx,id,major)` | 表和 ID 在 provider 模块的静态存储区，函数入口由该模块在整个注册期保证可执行。保留内置 ID，拒绝覆盖。不同 owner 无权删除。有存活依赖者时注销或卸载返回 `BUSY`。裸表仅限活动消费方在游戏线程同步使用，到 consumer 最终清理为止。consumer 的资源回收及实例 Destroy 完成后才可释放 provider。 |
| IMC、Command、Menu、Events、DataShare（异步等待/观察）、Behavior、UI/HUD、Input 等 | 建立归属或使用 Mod 权限的根操作显式收 `ctx`。已有 client、session、registration 等子句柄携带同一 owner/世代。纯子句柄操作逐次校验父代，已有独立身份参数的操作还校验两者匹配。owner 字符串用于元数据和诊断。 |
| Loader Services 与库转发 | `StartRuntime` 签发私有系统能力给保留身份 `"BML"`，无 `ModRecord`，只开放内置功能实际使用的私有操作，最后回收。公开调用不能请求、枚举或伪造该身份。现有单个 native 导出描述一个 Mod 定义。多定义 DLL 不在本协议的加载模型中。静态/共享辅助库可以转发调用，归属取显式传入的实例能力。原生保留回调、release 入口使用 owner 模块内的 trampoline。拒绝未受托管的外部代码地址。trampoline 依赖的共享库由该模块保持加载到最后一次 release 返回。 |

C++ `Interfaces::Reference<Traits>::Open(ctx)` 从 consumer 的 Context 查询扩展，`Publication<Traits>::Open(ctx,table)` 保存 provider 的能力供 Close 使用。当前 `Interface.hpp` 的无参查表、以 null owner 注册/注销都要替换。同步迁移独立 provider/consumer、生成接口的 traits、脚手架及动态符号探针。[C++ 适配](../../include/BML/Interface.hpp) · [接口生成器](../../tools/interface_codegen.py) · [安装态探针](../../tests/sdk/NativeConsumerProbe.cpp)

内置与扩展查询目前在同一函数内分流。`CanUseProvider` 已核对依赖的最低版本。改造保留这些检查，并补上系统 owner 的私有路由。进程仍有一个活动 Runtime Context。实际需要宿主的入口在能力解析或 `ModContextLease` 内借用，最后一次借用释放前不得析构。[现有查询与地址检查](../../src/Api/Interfaces.cpp) · [依赖检查](../../src/Loader/ModLoader.cpp) · [Mod 入口布局](../../include/BML/Mod.h)

<a id="retirement"></a>

### 4.2 注册、撤销与精确释放

| 类别 | 宿主责任 |
| --- | --- |
| 长期托管的原生或 VM 回调 | 概念签名 `(ctx, callback, userData, destroy)`，可保留现有结构中的等价 `Release` 字段。宿主复制注册元数据，检查地址、世代和线程，提交时将结果句柄写好再开放派发。成功只接收一个释放义务，失败输出无效、无调用、无释放，调用者自行清理。在允许并发派发的 API 上，提交后回调可能先于注册函数返回。`destroy=null` 只适用于空状态或由 owner 保证存活到退休的静态状态。 |
| 同步 visitor、Bui 布局闭包、命令枚举 | 只在调用期间借用 callback/userData，退出即结束，成功或失败均不留存、不调用 destroy。Input block 等无回调资源仅持有可释放的令牌。 |
| Behavior Watch/Hook | 按实际存活的 occurrence 配对 Retain/Release，允许一项定义对应多次 retain。停止准入后仍须在游戏线程安全点撤销图改动并释放最后一个 occurrence，才能退休注册。Command 执行/补全、Menu Enter/Draw/Leave、Timer 的在途引用同样覆盖完整的一次调用。 |

**状态机。** 每个注册只经历 `Active → Retiring → Released`。在同一临界区验证 owner/代际、检查 `Active`，取得资源和代码租约、增加在途计数。注销的线性化点是关闭新准入并移出可发现集合。已获准的调用可完成，尚未获准的快照条目跳过。即使在回调内注销自己或外层监听者也立即返回，不等待当前调用。第一次逻辑取消返回 `BML_OK`，已取消或失效的普通注册令牌返回 `INVALID_HANDLE`。需要显式等待图恢复的 Behavior 操作沿用其 `BUSY` 语义。嵌套深度完全退出后才可能释放外层仍持有的状态。

**线程归属。** CK/VM、图和 UI 的域操作在游戏线程执行。标为线程安全的 IMC 与 DataShare 操作可从工作线程调用：二者默认按游戏线程安全点派发，并允许原生注册显式选择 `CALLER_THREAD` 在发布/写入线程派发（脚本始终回游戏线程）。通用托管注册令牌的逻辑取消可跨线程，只负责关闭准入。域内恢复与最终释放调度回游戏线程。游戏线程专属的其他操作从错误线程调用返回 `WRONG_THREAD`。

**最后释放。** 队列工作须持有可计数租约或仅保存可重验的句柄。取消时丢弃未准入的队列项并归还其引用。仅一个线程能领取最终释放任务。领取时先摘除令牌，保持 owner、模块、VM、依赖及必要后端存活。在游戏线程安全点、所有注册表锁及 invocation/mutation gate 之外调用 destroy（包括空 userData 配非空 destroy），返回后才减最后一个代码引用。release 回调可重入宿主，不能重新打开已冻结代。C++ trampoline 截获异常，脚本异常进入 owner 的故障路径，引用均须归还。主线程不得一边阻塞等待一边占用工作线程结束所需的门、消息泵或 VM。

**停止与放弃。** owner 由可服务态进入冻结态后，拒绝新增工作，撤下事件/队列，允许已承诺的关闭通知、OnUnload 及释放操作。先尝试非阻塞排空。回调内请求 Stop、竞争中的工作线程、图恢复或外部借用尚未完成时，返回 `BUSY` 并由游戏线程下一安全点重试。重复 Stop 只推进未完成步骤。冻结即对进行中的工作公开停止状态。普通在途业务退出后，OnUnload 独占该 owner 的生命周期。Mod 自建线程须主动响应停止，最迟在 OnUnload 成功前确认已退出。需要游戏循环才能完成的工作在安全点推进，禁止在游戏线程无限 join。宿主不会从注册回调计数推断未登记线程已经退出。尚有后续安全点时保留状态重试。最终 Destroy 无法再安排安全点且仍未排空时，`Abandon()` 关闭所有新入口，将实例、DLL、回调状态及仍被引用的服务整体隔离到进程退出。不得继续使用已失效的 CK 借用。不能保证引擎依赖仍有效时须终止本次 Player 会话。普通退休保证非空 destroy 恰好一次。隔离时仍未安全释放的义务可以永久挂起。

`LockMutation` 当前可能先于 Abandon 等待外部回调。IMC 与 DataShare 会在 invocation gate / 全局回调锁中执行外部代码。必须一起拆分：移除 DataShare 的全局回调锁与 Gate 耦合，并将 `ModInvocationGate` 拆分为非阻塞生命周期租约、TLS 重入标记与作用域借用钉扎。`ModResourceRegistry` 只持 owner/世代、关闭标志、在途使用和退休票据。各域保留自己的业务状态与图恢复顺序。按“取得生命周期租约 → 域内短锁 → 释放短锁 → 调用外部代码”组织派发，域间退休只传票据，禁止跨域嵌套持锁执行清理。[调用门](../../src/Loader/ModInvocationGate.h) · [IMC 派发](../../src/Imc/ImcRuntime.cpp) · [Shutdown 与 Abandon](../../src/Loader/ModContext.cpp)

<a id="events"></a>

### 4.3 C2 的事件与宿主构造顺序

**Events。** C ABI 增加版本化事件表，按事件族给出 POD payload、callback 类型、filter、`userData/release` 和可注销令牌。payload 的字符串、数组等只在本次回调中借用。保留实例 Create/Destroy、OnLoad/OnUnload 及普通 OnProcess 生命周期入口。每个可订阅业务事件只从宿主发一次。原固定业务回调与同名订阅在切换版本时一并迁移。C-only Mod 可在 OnLoad 注册两个监听并各自取消，无需 C++ 本地总线。脚本委托通过相同的宿主注册和游戏线程 VM 适配器派发。

1. 先取按依赖拓扑排好的活动 owner 快照，无依赖关系时沿用 Loader 激活顺序。同一 owner/事件族按注册先后混排通配和定向监听，保留 Command 的 pre/post 过滤、Config 只通知所属 owner 等语义。OnLoad 中注册在提交后可服务允许重入的事件。激活失败冻结并清理整个未完成代。
2. 到达一个 owner 时固定本次监听序号上界，逐项重验。派发中新增的监听不加入该 owner 的本轮，嵌套派发独立取上界。取消对尚未准入的条目立即生效。监听失败停止该故障 owner 的新派发、记录来源，继续其他合格 owner。热重载先冻结旧代，在提交点公开新代。队列与令牌携带代际。
3. C++ SDK 保留实例与 trampoline、类型转换、闭包释放、异常隔离及弱令牌。宿主负责监听列表、取消竞态和释放计数。基准使用相同编译器、优化、链接选项及同一示例比较剥离符号后的 DLL 大小和热路径开销。正确性验收看派发轨迹及零重复交付。[C++ 当前适配](../../include/BML/Mod.hpp) · [本地事件表](../../include/BML/Detail/ModRuntime.hpp) · [脚本现有派发](../../src/AngelScript/ScriptEventService.cpp)

**宿主依赖。** Loader 拥有身份、依赖及实例，Runtime Context 借 CK 并拥有服务。域可持有显式借用或查询接口，销毁回调不重新查找已析构的兄弟服务。按下表通过故障注入后，再把可独立验证的 Behavior、Command 等域从 `ModContext` 移出。只为分文件而创建同构的 `*Host` 类没有验收价值。

| 生命周期 | 强制顺序及重试条件 |
| --- | --- |
| Initialize / StartRuntime | 先备好 CK 借用、日志、平台、接口路由和本次运行需要的 renderer/VM 设施。建立私有 BML owner → Gameplay Type Registry → Loader Services（Config、命令、字体、HUD、Menu）→ Loader 按依赖激活 Mod。记录成功步骤。半途失败只逆序撤销已完成部分，部分激活的 consumer 先退，再退 provider。 |
| StopRuntime | 挡住新业务，关闭可见页面、处理草稿，服务及配置仍可用。正常关闭先送达已欠的 Config 通知，再按逆依赖执行一次 OnUnload。允许释放和最终配置写入，OnUnload 后只持久化、不再发送业务通知。依次回收本 owner 的图安装 → 脚本图资源 → sessions/runs/watches，并排空命令、事件、IMC、UI 引用，最后 Destroy 实例。含 owner 贡献数据的已发布绘制列表须在 Destroy 前安全丢弃或消费完，并归还所有后端租约。渲染正在使用时立即返回待重试。只有 consumer 和它的 release 已完成才可拆 provider。随后停止 Loader Services、Gameplay Type Registry，最后退 BML owner。 |
| Shutdown / 析构 | 停止生产新帧，消费完或丢弃 draw data，关闭 API 新借用并确认旧借用归还。解除 hook/平台拦截、VM extension、renderer 时，分别保留它们需要的 CK、平台回调、VM adapter 和日志，最后释放组合根。任一步 `BUSY` 或解绑失败，保留该步及依赖、记录阶段并上返失败。`ModManager::StopRuntime` 不得在失败后无条件销毁 renderer。AS 注销失败传播是 C1 的安全前提，E 再拆注册单元。 |

现有代码给出了要保留的顺序，也显示了部分失败的缺口。`ModLoader.cpp` 717 行要求先完成 consumer 的 Destroy，`ModContext.cpp` 690 行集中退休 Behavior，`ModManager.cpp` 194 行在 Stop 返回后就拆 renderer。[Loader Services](../../src/Loader/LoaderServices.cpp) · [ModLoader](../../src/Loader/ModLoader.cpp) · [ModManager](../../src/Loader/ModManager.cpp)

<a id="ui"></a>

## 5. D1 的 UI 帧、输入与延迟渲染

**帧协议。** C 传不透明 POD 帧令牌，C++ 暴露 `Bui::Frame&`，脚本得到随调用失效的 Frame 视图。`OnUiDraw` 和当前页面的 `Menu::Definition::OnDraw` 共用一次 ImGui 底层帧，但分别签发绑定 owner、代际、帧序号和当前 listener 的绘制能力。页面导航只属于活动路由。全局绘制监听不能操作页面栈。`BML::ImGui::BorrowContext(ctx)` 的兼容外形必须验证当前线程、最内层调用类型、owner 及活动帧，显式传 Frame 的重载执行相同检查。帧外为 `FROZEN`，缓存/跨监听令牌为 `INVALID_HANDLE`，错误线程为 `WRONG_THREAD`。嵌套普通事件暂挂外层绘制权，返回后才恢复。原生裸指针只在借用范围内有效，不得缓存、切换宿主帧或自行调用 NewFrame/Render。脚本的原生 ImGui 桥也必须在 VM 入口执行帧守卫。[当前 BorrowContext](../../src/Api/InteropApi.cpp) · [脚本 ImGui](../../src/UI/ScriptImGui.cpp)

| 一次 CK tick | 目标时序 |
| --- | --- |
| 输入与普通业务 | 平台拦截端持续收集 SDL/Win32 原始事件。原版物理后处理、Virtools 及普通 OnProcess 在帧外运行。此时读 CK 输入边沿、显式 Input block 和上一绘制帧发布的 capture 快照，禁止据此假定本 tick 已执行 NewFrame。菜单打开请求当场占用键盘，以宿主 tick/序号记录触发键，下一绘制 tick 才允许该键驱动导航。 |
| 开帧与绘制 | 同步字体、viewport、renderer 状态，随后处理积累的平台输入，调用平台和 CK renderer NewFrame，再调用一次 ImGui NewFrame。取本帧 `WantCaptureMouse/Keyboard`。按既有宿主顺序绘制 HUD、当前菜单及活动页面、Console、脚本工具和调试面板，再按 owner 顺序派发 OnUiDraw。Console 的斜线键、点外关闭和 IME 在此处理。保留游戏计时与 HUD 状态更新在原 CK 节点的时序。`src/UI/Bui.cpp` 中访问 ImGui 键所有权的定时工作移入此阶段。仅依靠 CK 按键松开状态归还 Input block 的工作仍可在普通 tick 运行。字体图集更新须在 NewFrame 之前，尺寸和布局读取在活动帧内完成。 |
| 收帧与派发 | 每个 listener/page 单独保存并恢复当前 ImGui context 及受支持的窗口、ID、样式、字体、焦点等栈。异常同样走清理。脚本交互作用域只清理自身窗口的 active/hover/鼠标捕获。恢复超出可修复范围时丢弃整帧、记录故障 owner，禁止向后端提交受损命令。IME presentation 在 Render 前执行。Render 后发布 draw data 与最终 capture 快照，实际光标可见性为游戏请求 OR overlay 鼠标请求。键盘屏蔽仍按 InputHook 的 owner/token 规则。关闭时只释放该 owner 的占用。菜单与 Console 延续按键释放后再解除屏蔽的规则，避免 Enter/Escape 穿透到游戏。 |
| 末尾、复位与渲染 | 延迟的 CK Input PostProcess 在本 tick 正常及错误出口恰好完成一次（存在 input 时）。最后一次访问本帧指针后才推进可触发 reset/exit 的 UI 自动化。无 input/renderer、跳帧、异常、Stop 或 reset 必须明确 end/discard、清除 overlay 捕获与陈旧 draw data，首次开帧前及 reset 后的 capture 快照初始化为 false，普通可运行的游戏逻辑继续。PostSpriteRender 对已发布数据可消费零至多次。 |

**已发布 draw data 的生存期。** Frame 在回调返回时失效。已发布的 `ImDrawCmd`、纹理和自定义 draw callback 可在之后的 PostSpriteRender 才被使用。宿主为延迟命令提供带 owner、回调、数据和 release 的受管入口，产出可识别的宿主 trampoline。提交时检查自定义回调属于内建哨兵或已登记命令。每份 draw data 保留贡献者的模块/资源租约，直到最后一次渲染退出且该份数据已被替换或显式丢弃。延迟命令只接受由 owner 注册为该帧保活的回调和数据，受托管数据持有至租约释放。任意临时指针不能作为延迟状态。原生逃生舱须执行同一协议，未能担保自定义命令生存期则拒绝提交该帧。在渲染内重入 Stop 返回 `BUSY`，不得 FreeLibrary 或提前释放纹理。[Overlay 的发布、丢弃及后端调用](../../src/UI/Overlay.cpp)

**迁移清单。** `ModManager` 的启动路径与 PreProcess 目前都可开帧。`LoaderServices::OnProcess` 包括 Console、菜单、HUD、Script DevTools、debug demo。迁移 `mods/Segment`、`examples/script-mod/input-ui`、脚本 smoke 的普通 OnProcess 绘制和 Win32 IME Probe。输入两端、菜单打开键的下一帧规则、重复 PostSprite 和失焦均需实机覆盖。原生 Bui 内部明确使用 `::ImGui::`。[帧入口](../../src/Loader/ModManager.cpp) · [菜单待开逻辑](../../src/ModMenu/ModMenu.cpp) · [Console 输入](../../src/Console/Console.cpp) · [光标规则](../../src/Hooks/CursorVisibilityPolicy.h) · [脚本示例](../../examples/script-mod/input-ui/InputUi.mod.as)

**职责迁移。** 菜单开闭移至 `ctx.Menu()`，`SkipNextRender/SetWidescreenAdjustment` 移至 Scene 的渲染操作。HUD 的 `SetMode` 只更新持久配置。分别查询 configured 与 effective 值。临时显示覆盖按 owner/位保存，同一位最后一次设置的活动覆盖生效，显式释放或卸载后恢复上一覆盖或配置值。临时覆盖不写配置。

<a id="behavior"></a>

## 6. D2 的 Behavior 迁移与公开头退场

`Graph::Find/Next/Inspect/Read/Apply`、`Edit::Flow/Set` 已提供图快照、选择和成组编辑。现有唯一匹配与 ScriptHelper 的 CK 枚举顺序首匹配不同。图快照的一次读取也不能替代下一 tick 的活值。五个 Mod 合计 81 处静态调用。迁移以实际调用表达式及其相邻 CK 操作为单位，含 `using namespace ScriptHelper` 引入的未限定调用。下表的数字为静态调用表达式数。[图查询](../../include/BML/Behavior/Graph.hpp) · [编辑](../../include/BML/Behavior/Edit.hpp) · [原查找顺序](../../include/BML/ScriptHelper.h)

| Mod | 等价迁移必须支持的操作 | Player 验收观察 |
| --- | --- | --- |
| [BallSticky](../../mods/BallSticky/BallSticky.cpp) · 16 | 按方向筛选同名 SetPhysicsForce，早停枚举。建立 typed local、实体引用、带 target 的 BB、指定端口的控制流，保留 shared/direct source 差别。OnProcess 写已创建的一正一负两个力参数。 | 普通球的力归零，Sticky 球两个方向的力随配置生效。重载关卡无重复连线。 |
| [DebugUtilities](../../mods/DebugUtilities/DebugUtilities.cpp) 与 [DebugCommands](../../mods/DebugUtilities/DebugCommands.cpp) · 37 | 取前两个 Nop、选后继、创建 key/vector/local、分支连线并复用质量/方向/target。配置更新与命令中读写键码、真实来源上的 float 及扇区输出的 destination。定时器写字符串并激活已有节点。 | 两个调试力热键、倍率、切球、扇区及停球命令在同名节点和重置后作用于原目标。 |
| [DualBallControl](../../mods/DualBallControl/DualBallControl.cpp) · 11 | 遍历子图及指定后继，运行期读距离、写变球字符串并激活端口。碰撞组两处 `GetAttributeParameter(collId)` 属于实体属性，由 Engine 的窄类型适配写入。 | 两球碰撞组分别为 1、2，距离阈值和切换球种与基线相同。 |
| [DynamicFov](../../mods/DynamicFov/DynamicFov.cpp) · 4 | 对已有图将 BallManager 输出连到已生成的 Hook。由 Init Ingame 找指定后继。每 tick 读节点及输出的活动位，相机操作仍由 Engine 承担。 | Hook 执行一次，动态 FOV 的启停与配置恢复一致。退场后原图可运行。 |
| [NewSpawn](../../mods/NewSpawn/NewSpawn.cpp) · 13 | 从图输入 IO 找后继，再取输出参数的第一个 destination。菜单启动、命令和复活阶段定位嵌套节点，读写扇区、变球源与激活输入。 | 设点、跨扇区复活、切球及换图后重绑正常，旧世界引用被拒绝。 |

**最小原语。** 在已有 selector、关系枚举与 `Graph::Apply` 上补齐以下语义。有等价实现就直接复用。C++ 可以组合调用，只有需要新宿主能力时才扩 C 表。

- 静态图支持按 CK 顺序选择首项/第 N 项/全部及早停，保留显式唯一匹配。层级查找指定是否递归，递归时子图先于节点。控制流区分图输入 IO、节点输出、目标输入和端口索引，带名称/端口筛选的“下一项”按原图连线顺序取第一项。
- 活对象、节点和参数引用绑定世界、对象/布局代际及类型。在游戏线程重新解析后才能读取活动位、触发已有输入、读取或写入 typed slot。区分 local、target、direct/shared/real source、输出 destination 及输出值向目的地传播。显式选择写入目标和是否传播。值支持本例需要的 key/int、float、string、vector、对象引用。错误类型、歧义、过期布局、越界均返回错误且无修改。只有 owner 自建或明确选定并验证可写的现有参数允许活写。
- 结构编辑在 OnLoadScript 的可编辑窗口或宿主批准的图安全点提交。单次编辑可在一个已载图上提交为 owner 的 Patch。失败回滚本次已改的节点/连线，退休或换图时按域规则恢复。跨世界重放才需要 Plan。对象属性与相机、材质、数据数组继续用显式 opt-in `BML::Engine`。公开 SDK 安装清单删 `include/BML/ScriptHelper.h`。`src/Behavior/ScriptHelper.{h,cpp}` 是独立私有实现，按宿主依赖判断去留。[安装与编译清单](../../src/CMakeLists.txt)

<a id="script"></a>

## 7. E 的 AngelScript 投影、VM 所有权与热重载

**投影边界。** C ABI 定义跨语言共享的权限、错误和资源寿命。CKAngelScript 可以通过宿主私有适配器操作 VM/CK 对象，遵守相同的 owner 与阶段规则。保留 `Path` 的纯路径运算、版本和错误格式化等无状态函数。命名空间内纯枚举、常量和值转换可独立使用，状态操作才需要视图。ScriptLibs 是按 ID/版本解析、编译进使用方的源码库，本身不签发 owner。纯计算 helper 继续只收值，例如 `FormatScore(int)`。需要交互的 helper 只收调用者传入的最窄视图或 Frame，例如 `DrawScore(Frame@ frame, int score)`。库不得缓存环境 Context 或在静态初始化时注册资源。[库解析](../../src/AngelScript/ScriptLibraryRegistry.cpp) · [原注册清单](../../src/AngelScript/AngelScriptBindings.cpp)

| 现有入口 | 目标责任与寿命 |
| --- | --- |
| `BML::CK` | 对象查询、变换和可见性由 Context 的引擎视图执行。借来的对象遵守游戏线程及世界代际，存到下一次调用使用对象引用。 |
| `BML::Physics` | Context 的物理视图保留按 target 的 SetForce/ClearForce 语义。一个目标对应一份当前力，后一次设置覆盖前次，显式清除及目标/世界销毁时结束。改变目标世界状态不构成可自动撤销的 Mod 注册。 |
| `BML::Text` | Text 视图创建 2DText，显式传入 ownerScript、target、材质。生成的 BB 隶属该 CK 图，返回借用句柄，生命周期到图销毁。需要随 Mod 卸载撤销的编辑使用 owner 的 Behavior Patch。 |
| `BML::Hook` | Behavior 视图创建或插入的 hook 绑定当前激活代。委托保活到图恢复且最后一次调用退出。 |
| `BML::Bui` 与脚本 ImGui | 状态绘制收至 D1 的 Frame，只有活动 draw 能进入。脚本示例的 `ImGui::Begin` 等直接绑定与 Bui 包装都须检查该条件。纯数据类型及按键格式化可直接传给库。 |

**注册与卸载。** 目标 VM 固定为 AngelScript 2.39.0。若 BML 配置组的公开签名实例化默认组的 `array<BML::T>` 或其句柄变体，模板特化可能使 `RemoveConfigGroup("BML")` 返回 `asCONFIG_GROUP_IS_IN_USE`。集合查询优先返回现有非模板 SnapshotList（如 ModList、CommandList、CatalogList）。确实接受脚本端数组的操作可保留 `? &out`，在运行时校验数组元素、引擎及句柄类型。基础类型/字符串数组按现有 adapter 使用。保持 generic 字符串 ABI 和委托 `@+` 的引用转移。[Behavior 数组出口](../../src/AngelScript/ScriptBehaviorBindings.inc) · [运行时类型检查](../../src/AngelScript/ScriptBehavior.cpp)

- 每个 engine/extension 有一个注册状态，持有有效 adapter、engine 借用、宿主引用及错误文本。现有 `extension.UserData=context`、`g_Engine`、`g_Api`、`g_Error` 都进入这项生命周期。诊断由状态保存至调用方复制完毕。Config 选项数组的构造、拷贝和 Release 仍需要原 adapter。先注册全部域的枚举、类型和 funcdef，再注册引用它们的行为、属性、方法及函数。每步恢复 namespace 并记录已注册进度。拆分以领域依赖为界。
- 停止脚本入口及热重载，释放实例、委托、视图和快照，在游戏/VM 线程执行 GC → 通过 CKAngelScript 的 UnloadModule 释放 BML 拥有的模块 → 再 GC → UnregisterEngineExtension，并确认配置组实际移除。CK 拥有的模块生命周期经过其适配器，禁止直接 Discard 活动模块。所有步骤成功后才清注册标记、adapter、错误存储和宿主。注册中途失败也走同一撤销路径。卸载函数必须返回并上报结果到 `Shutdown`。失败保留 extension.UserData 的宿主、VM 和已完成步骤以供重试，期间禁止重复注册。`AS=OFF` 路径正常返回“无扩展待退”。[现有注册/注销](../../src/AngelScript/AngelScriptBindings.cpp) · [全局状态的实际消费者](../../src/AngelScript/ScriptAuthorApi.cpp)

**热重载事务。** C1 的激活句柄与 `ScriptRuntimeScope` 同时校验，验证当前 script、执行阶段、owner、scope 和游戏线程。`ModRecord` 未更换也必须换代。候选编译/准备及 dry-run 不执行 Mod 业务或改变活动注册。提交时先捕获旧 StateBag，并留存可回滚的模块、入口、依赖映射和独立快照。冻结并排空旧代，再在候选私有激活代进行加载、迁移及恢复。候选资源登记在该代，直到提交成功才对其他消费者可见。StateBag 只存 bool/int/float/string 并按值复制，访问仅限授权的 Save/Migrate/Restore 范围。禁止把 Context、Frame、委托、服务句柄或 CK 引用存入袋中。

失败占位 Mod 晋升在提交安全点核验真实 ID、冲突及依赖，再更新记录。失败时恢复占位 ID、可见性和诊断。旧版回滚以独立原始 StateBag、旧模块和**新的**激活句柄重建订阅，先退休候选的资源。已交还的 handle 永久无效。共享 ScriptLibs 批量更新须固定消费者次序，全部 prepare 成功才开始 commit，先前已提交的按逆序回滚。批次对外恢复派发前完成全部提交或回退。回滚失败的 owner 隔离并报告各 owner 结果，禁止发布批次成功。事务可恢复 BML 管理的资源和袋中状态。已执行的 CK 世界副作用须在诊断中单列。[Mod 事务](../../src/AngelScript/ScriptMod.cpp) · [批量重载](../../src/AngelScript/ScriptModHotReloadService.cpp) · [作用域检查](../../src/AngelScript/ScriptRuntimeScope.cpp) · [StateBag](../../src/AngelScript/ScriptStateBag.h)

**声明产物。** `tools/generate_script_api.py` 当前只扫描三个硬编码文件以恢复反射中缺失的 `@+`。分文件的提交必须同步更新注册源清单并验证其覆盖率。用 `BML_TEST_DUMP_API_OUT` 或匹配的 Player 导出实际注册面，执行 `python tools/generate_script_api.py --export <dump> --check`。按参考 SDL 配置的 CKAngelScript 导出重建 `docs/api/as.predefined`，包含 `bml-script-mod-api.as` 和 `bml-imgui-api.as`。修改 cimgui 绑定时按项目固定 metadata 与生成器重新生成后一项。验收比对签名、默认值、命名空间及保留标注。[生成器](../../tools/generate_script_api.py) · [参考环境与命令](../README.md)

<a id="platform"></a>

## 8. F 的路径边界与导出清单

**内部表示。** 宿主存储目录、日志及诊断采用 UTF-8，消除长生命周期的宽/窄双份路径。Windows 文件、监控、载入 DLL 等 OS 调用在适配器边界转为 UTF-16。SDL 的 CK 文本和路径使用 UTF-8，包括 Windows 上的 SDL Player。原版 Virtools 的 `CKPathManager` 搜索目录、`CKContext` 加载及对象名等 CKSTRING 入口使用引擎原生编码。输入和返回值都按运行时明确转码，不能以“字节恰是合法 UTF-8”猜测代码页。[CK 文本边界](../../src/Engine/Text.h) · [搜索路径注册/移除](../../src/Loader/ModContext.cpp)

- 原版路径先走 active code page 无替代字符的精确往返校验。不可表示时尝试实际存在并经同样校验的 8.3 短路径。对于自定义地图优先使用现有可定位、可编码的相对 staging 路径及受管文件，再按 staging 规则回退。两种表示都不可用则返回带原 UTF-8 路径及失败边界的诊断。失败不得以问号路径注册成功。注册、排序、共享引用计数和移除使用当初实际交给 CK 的字节拼写，BML 新增的目录只在最后一个 owner 退出时移除，保留引擎预置路径。替换独占路径时保留搜索优先级，失败保留原登记。staging 清理只处理本次受管文件。[代码页与短路径](../../src/Platform/FileSystemNative.cpp) · [地图 staging](../../src/CustomMaps/MapStaging.cpp)
- `VTablePatchWin32` 与 SDL 的 Windows 分支可以共享查询页面的底层操作，上层仍检查 committed、保护位、整段范围及适用的同一 AllocationBase 要求。保留 slot 已被替换、恢复页保护失败、卸钩部分完成时各自的恢复/保活语义。保留原版 `CKIpionManager` 物理后处理的能力差异。以跨页、第三方改写和恢复失败的既有行为作回归依据。[Win32 patch](../../src/Hooks/VTablePatchWin32.cpp) · [SDL patch](../../src/Hooks/VTablePatchSdl.cpp) · [物理钩子](../../src/Hooks/PhysicsHook.cpp)

**公开导出。** 以下表逐项规定 `BML.h` 的删除集合。37 个词干均以 `BML_` 开头，每个删除 `A` 与 `W` 两个版本，保留同词干的 `Utf8` 版本及原有语义，包括用于字符串拆分的 `GetDriveUtf8` 和 `GetDriveAndDirectoryUtf8`。其余导出沿用现名，避免让纯 UTF-8 消费者再次迁移。[公开声明](../../include/BML/BML.h) · [实现](../../src/Api/BmlApi.cpp)

| 类别 | 删除 A/W 的词干 |
| --- | --- |
| 文件操作 | `FileExists`、`DirectoryExists`、`PathExists`、`CreateDirectory`、`CreateFileTree`、`DeleteFile`、`DeleteDirectory`、`CopyFile`、`MoveFile`、`ExtractZip` |
| 词法路径 | `GetDrive`、`GetDirectory`、`GetDriveAndDirectory`、`GetFileName`、`GetExtension`、`RemoveExtension`、`CombinePath`、`NormalizePath`、`IsPathValid`、`IsAbsolutePath`、`IsRelativePath`、`IsPathRooted`、`ResolvePath`、`MakeRelativePath` |
| 系统路径及属性 | `GetTempPath`、`GetCurrentDirectory`、`SetCurrentDirectory`、`GetExecutablePath`、`GetFileSize`、`GetFileTime` |
| 文件内容及枚举 | `ReadTextFile`、`WriteTextFile`、`ReadBinaryFile`、`WriteBinaryFile`、`CreateTempFile`、`ListFiles`、`ListDirectories` |

同时移除公开 `BML_AnsiToUtf16`、`BML_Utf16ToAnsi` 和带编码选择开关的 `BML_ToWString/BML_ToString`。保留显式 `BML_Utf8ToUtf16/BML_Utf16ToUtf8` 与对应释放函数 `BML_FreeWString/BML_FreeString`，以及 `BML_FreeWStringArray`、`BML_HashWString`。它们不隐式选择 ACP。`BML_StripAnsiCodes` 处理终端转义序列，继续保留。按本基线做上述 78 项删除（37×2 + 4），加上基线后新增的 2 项 UTF-8 错误透传枚举导出 `BML_ListFilesUtf8Ex` / `BML_ListDirectoriesUtf8Ex`（原基线 66 + 2），应留下 **68** 个 `BML.h` 导出。与其他头的导出分别校验。

| 消费者 | 必须验证的链接与运行语义 |
| --- | --- |
| 调色板与分配器 | `src/UI/PaletteCommand.cpp` 20、29、43 行实际调用 `BML_Utf16ToAnsi`，返回值来自 BML 堆，当前使用 `delete[]`。先改成具有值语义的私有 UTF-8 路径转换再删导出。跨堆返回一律由匹配的 `BML_Free*` 释放。 |
| updater 与启动 | `tools/updater/UpdaterPathsSdl.cpp` 的 `utils::*W` 来自私有平台库。保留独立 updater 的 `BML_Platform/BML_PathUtils/BML_StringUtils` 链接。`src/BMLWin32.cpp` 的 `utils::OutputDebugA` 和 `::GetModuleHandleA` 属私有/OS 调用。负向检查针对被删除的完整 BML 名字。 |
| 纯 C 与 ABI | `examples/native-c-mod/Mod.c` 消费内置表及 Mod 入口 major。`tests/abi/BmlCAbiCompile.c` 实际使用 `BML_FreeWStringArray`。按导入库、动态导出表和重定位安装的纯 C 程序分别检验，不能仅靠头文件编译。 |
| File 轻量链接 | `File::ReadText` 路径只允许 `BML_ReadTextFileUtf8`、`BML_FreeString` 两个 BML 符号。`BML_ReadBinaryFileUtf8` 遇到零字节文件返回 0、data=null、size=0。`File::ReadBytes` 对存在的空文件返回成功空向量，对缺失文件返回 `NOT_FOUND`。保留二进制读取所需的文件探测，不把依赖带进纯文本读取。[File.hpp](../../include/BML/File.hpp) · [最小链接探针](../../tests/unit/core/SegmentCommandBehaviorTest.cpp) |

<a id="gates"></a>

## 9. 阶段依赖、验收与回滚门槛

实施顺序为 **A → C1 → C2 →（D1 UI 与 D2 Behavior 可并行）→ E → F**（原独立阶段 B 已并入 C1）。C1 先建立身份、unified retirement、major 2 切换及升级后的 DataShare 异步契约，C2 再搬派发与拆宿主。D1 内同时迁 C、C++、脚本绘制和实机调用者。E 不承担 D1 临时留下的帧外兼容入口。

每个阶段保存上一套通过验证的宿主、SDK/导入库、Mod、脚本、声明、打包工具和测试数据的版本、构建配置与校验值。**放行**须通过该行全部条件和受影响的第 10 节检查。**回滚**由该行任一失败触发，停止发布/后继合入，恢复指定的匹配集合，在新 Player 进程重跑上一基线的加载、活动和退出探针。阶段若涉及持久文件变更，升级前备份，先用副本验证回滚可读性。隔离中的 DLL 或 VM 只可随进程退出。D1/D2 只回退已验证可独立运行的组合，否则共同退至 C2。

| 阶段与前置依赖 | 放行条件（均须满足） | 触发回滚的观察与恢复点 |
| --- | --- | --- |
| **A** · 匹配的 0.4.x 基线 | 捕获导出/表布局、14 个调用、关键行为和两套构建基线。旧/新描述的正负样本贯通 CMake、CLI、installer、宿主。坏模块在构造器执行前被拒。重定位安装后分别构建纯 C、独立 provider/consumer 和 opt-in 扩展并加载。 | 任一校验器结论不一致、错包执行、SDK 依赖源码树，恢复原 SDK、工具和宿主，复验已知良好/不兼容包。 |
| **C1** · A | 作为首个破坏性集合切换 `mod_api_major=2` 并拒绝 A 归档的真实 major-1 二进制；宏调用 **14 → 0** 并删除定义。验证过期/跨 owner、系统 BML、无依赖/版本不足、provider 存活顺序、静态/共享转发及拒绝外来入口。用同步屏障验证并发注销、自注销、嵌套、destroy 重入、游戏线程待办、重复 Stop、阻塞重试及永久 Abandon。核对 release 次数和 DLL/VM 保活。AS 解绑失败可传回顶层。验证升级后的 DataShare `RequestOnce` 与 `Watch`（`GAME_THREAD` 默认合并派发与原生 `CALLER_THREAD`、`Set` 含 0 字节 vs `Remove`、`AlreadyCompleted`、两版 state-reload smoke 及其回调）。 | 死锁、过早释放、重复 Destroy、冻结代仍可注册、旧 major 未拒载、拒绝 Stop 后拆后端或 DataShare 状态丢失/乱序，恢复 A 的整套 ABI、工具、脚本声明与 smoke 夹具，使用新进程检查卸载。 |
| **C2** · C1 | C-only、C++ 和脚本同一事件轨迹，覆盖通配、定向、订阅中增删、异常和 reload。对服务启动及每步退出注入失败，跟踪 consumer Destroy 先于 provider、Behavior 子序、BML owner 最后回收。两种 AS 配置通过并记录体积实测。 | 漏/重复派发、排序改变、部分启动留资源、重试重复 OnUnload 或拆除仍需的服务，恢复 C1 的事件适配、宿主装配及 SDK。 |
| **D1** · C2 | 两个 Player 验证开启菜单的那次按键、Console/IME、键鼠捕获、游戏光标、字体热更新、脚本及 Segment 绘制、缺 input、跳帧/reset 和关闭。测跨监听借用、异常恢复、两次 PostSpriteRender、发布后撤销及渲染中 Stop。 | 帧外可借用、双重推进输入、残留捕获、后端调用已退代码或绘制缺失，成组恢复 C2 的绘制生产者、渲染器、绑定与消费者。 |
| **D2** · C2 | 五个 Mod 逐行满足第 6 节玩法探针。覆盖重复名称、错类型、失效世界/布局、编辑失败无残留、卸载恢复。公开头从 CMake 安装和干净重定位 SDK 消失，迁移后消费者独立编译并链接。 | 任一玩法或恢复失败、仍依赖源码内公开头，恢复前一组五个 Mod、公开 SDK 与对应宿主。 |
| **E** · D1、D2 集成 | 实际 2.39.0 VM 执行注册/移除/再注册，保留引用时失败后可重试。覆盖两个库消费者、占位晋升/冲突、Save/Migrate/Restore 失败、批次中段失败、旧视图失效及声明零漂移。AS=OFF 仍可独立安装并运行。 | 配置组仍被引用却释放宿主、资源跨代泄漏、回滚袋污染或生成声明缺 `@+`，恢复已验证 D 集合、旧脚本包、注册器和声明。 |
| **F** · E | 原版 Win32、Windows SDL 及其他受支持 SDL 平台通过路径与导出测试。用可由 ACP 表示、不可表示且有/无短路径、ACP 65001 的实际目录验证地图、资源搜索路径优先级与删除。验证 updater、File 最小链接、74 项删除清单、页保护回滚及完整交付矩阵。 | 路径静默替换、仅对象名通过而资源无法加载、恢复页保护失败后卸钩、旧导出遗漏或独立 SDK/updater 断链，恢复 E 的路径适配、导出表、SDK 与安装工具。 |

<a id="verification"></a>

## 10. 交付矩阵与 1.0 完成条件

- **编译、链接、加载分开验证。** `RelWithDebInfo/BML_ENABLE_ANGELSCRIPT=ON` 和 `Release/BML_ENABLE_ANGELSCRIPT=OFF` 都开启 `BML_BUILD_TESTS`、`BML_BUILD_MODS` 并跑各自全量 CTest。在相应平台覆盖 `BML_BUILD_PLATFORM_TESTS=ON`、`BML_BUILD_UI_AUTOMATION=ON`、`BML_BUILD_UPDATER=ON`。包含常规及测试专用 Behavior 表、ABI 结构、动态符号有/无、最小链接目标。UI headless 用例和实际 Player 均需通过。[ABI 用例](../../tests/abi) · [UI 测试说明](../../tests/ui/README.md)
- **脱离仓库消费。** 核对 `src/CMakeLists.txt` 的公开头、可选扩展 target、SDK 工具和数据安装清单，核对运行包文件清单。移动已安装 SDK 后，运行 `scripts/bml.py` 的建项、构建和打包。先安装 provider 的头及 CMake 包，再在独立项目构建 consumer。以纯 C、C++、Engine、ImGui、脚本及生成的 IMC 示例验证，打包/解包/部署须复验嵌入描述。安装器和 Loader 均拒绝旧 ABI、错误运行时以及不匹配扩展。保留脚手架与负向包测试。[SDK 消费探针](../../tests/sdk/SdlSdkConsumerTest.py) · [安装清单](../../src/CMakeLists.txt) · [运行包清单](../../cmake/BMLRuntimePackage.cmake)
- **运行证据。** SDL 的 macOS/Linux/Windows 及原版 Win32 x86 分别记录制品、适用探针及执行结果。至少使用两类实际 Player 验证加载、场景切换、卸载、重复关闭。UI、五个 Mod 的玩法及非 ASCII 地图要进入相关关卡。只编译或只启动不能放行这些分项。每阶段验证恢复点可在新进程加载、运行与退出。[Player 探针](../../tests/player/README.md)
- **同步公开契约。** 实施改变公开契约的阶段同时更新 `CONTEXT.md`、`examples/`、`templates/`、`docs/en/`、`docs/zh-CN/`、安装包文档与脚本声明。按参考配置检查运行时反射，英文和中文分别执行 MkDocs strict。最终要求生产调用/宏定义零返回地址推断、DataShare 异步等待/观察全部迁入显式 `ctx` 与统一退休契约、安装物零公开 ScriptHelper。检查各阶段回滚记录后方可标记 1.0 完成。[双语校验与声明流程](../README.md)
