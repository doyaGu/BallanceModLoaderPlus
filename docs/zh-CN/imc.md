# 跨 Mod 通信（IMC）

IMC 是 BML+ 的类型化进程内通信机制，用于一个 Mod 发布给其他 Mod 的接口，
包含两种操作：

- RPC：请求/响应调用；
- Topic：发布/订阅通知。

当独立发布的原生或脚本 Mod 需要稳定接口，又不能共享 C++ 对象、STL 容器、
分配器或 Virtools 指针时，应使用 IMC。任意 native/script 组合都可以提供和消费
同一份生成式接口。使用方在运行期查询路由，因此提供方缺失只是一个状态码，
而不是装载失败。
完整示例参见[创建类型化 IMC API](imc-author-guide.md)。

IMC 不承载任何 Loader 能力。Loader 自己的状态、事件和 UI 都通过
`BML_GetInterface` 取得的带版本 interface struct 提供，它自己也不发布任何
`.imc` 接口。各项能力分别走哪条路线，参见[原生 API 该走哪条路](native-api-routes.md)。

## 编程模型

IMC 将传输机制与业务术语分开：

| API 意图 | IMC 表达方式 |
| --- | --- |
| 读取当前状态 | 无请求载荷的 RPC |
| 查找对象 | 接收不透明 `BML_ObjectRef` 的 RPC |
| 执行查询 | 请求/响应 RPC |
| 执行命令 | 带显式结果的请求/响应 RPC |
| 返回集合 | 响应中包含计数数组的 RPC |
| 通知观察者 | Topic |

资源、组件、命令和集合属于 API 设计模式，不是额外的传输类型。保持传输层精简，
可以让线程、生命周期和错误处理在所有接口中保持一致。

## 推荐工作流

1. 在带版本的 `.imc` 文件中定义 Record、RPC 和 Topic。
2. 使用 `bml_target_imc_api()` 将接口加入 CMake 目标。
3. 通过 CMake 目标 `bml_update_imc_locks` 生成或更新相邻的 `.imc.lock`，审查差异后提交。
4. 生成 C++ 头、AngelScript 门面，或同时生成两者。
5. 实现生成的 `Provider` 回调，并通过生成的 Client 接口调用。
6. 在关闭或释放成功前，保持 Provider、Client、Subscription、Future 和回调数据存活。

生成的绑定是常规使用入口。它们负责编解码和校验载荷、缓存路由 ID、管理不透明
句柄并返回 BML 状态码。大多数 Mod 不应手工构造 `BML_ImcMessage`。

## 公开 API 层次

IMC 有三层公开接口；生成层按语言提供两种门面：

| 层次 | 用途 |
| --- | --- |
| 生成的 `*_imc.hpp` | 类型化载荷、编解码器、Client、Provider、Future 和 Subscription |
| 生成的 `*_imc.as` | 面向 ASMod Client/Provider 的同一套类型与路由；传输细节留在 `BML::Detail` |
| `BML/Imc.hpp` | 面向自定义集成的通用 C++ RAII 包装，以及生成的绑定复用的 Client、Subscription 和 RPC 机制 |
| `BML/Imc.h` | 跨 DLL 使用的固定布局 C ABI |

从 0.3.15 起，可用 `BML_GetInterface(BML_IMC_INTERFACE_ID, 1, &table)` 获取
`BML_Imc` 表。在游戏线程使用自身的 `IMod` 地址调用 `BML_BehaviorContextInterface`
的 `Acquire`，将得到的 `BML_ModContextHandle` 传给表中的 `OpenClient`。
凭证随 Mod 实例失效。原先导入 `BML_Imc_*` 的原生 Mod 需要重新编译。
C 调用方改用表中的函数指针。C++ 调用方需重新生成绑定，并在打开客户端或启动
Provider 时传入实例凭证。已有 AngelScript 绑定可继续使用。
如果排队期间 RPC 注册被替换，旧请求返回 `BML_ERROR_IMC_ENDPOINT_NOT_FOUND`。

C ABI 只使用 C 标量、固定布局结构体、字节区间、
回调和不透明句柄。C++ 类、异常、RTTI 对象和由分配器持有的值不会跨模块边界。

`BML/ImcWire.hpp` 定义生成绑定使用的小端字段编码。生成的载荷只声明一张字段表，
该头文件里的大小计算、编码和解码驱动会遍历这张表，因此新增字段只多一行，而不是
多三段代码。回调只能在本次回调期间借用 `BML_ImcMessage` 的字节；生成的解码器会把字符串、数组和 Blob 复制到类型化结果。
消息本身已经携带载荷类型，因此载荷不会重复保存 Schema ID 或描述哈希。字段使用
类似 Protobuf 的 Varint Tag，将永久字段 ID 和物理线类型组合起来。定长标量没有
冗余长度，只有字符串、复合值和打包数组使用长度分隔。

`BML/Imc.h` 的底层结构使用 `Size` 校验调用方存储空间，并不表示可以扩展原结构。
这些 1.0 布局在当前 major 版本内固定；后续运行时 API 需要更多字段时，应新增命名结构
与函数。生成的载荷 Record 则通过带 tag 的 wire field 和 lock file 独立演进。

## 接口身份与兼容性

API ID 使用小写字母和数字组成的点分段形式，例如 `example.echo`。对应的生成头为
`example_echo_imc.hpp`，C++ 命名空间为
`BML::Imc::Generated::Example::Echo`。

作者不在 `.imc` 中手写字段编号。生成器把永久字段 ID 分配到相邻的 `.imc.lock`，
该文件必须随接口源码一起提交。接口发布后：

- 不要修改现有字段的类型或 required/optional 状态；
- 新字段必须是 optional；
- 保留现有 RPC、Topic 名称和载荷 Record；
- 保留 Enum 名称、数值和底层类型。

兼容的小版本更新需要增加接口 minor 版本，并执行一次 `--update-lock`。生成器会校验
演进规则、保留现有 ID，并为删除的 optional 字段保留墓碑。普通构建只校验 Lock。
未知字段会被跳过，未知 Enum 数值会被保留，由具体 API 决定回退行为。

不能遵守这些规则时增加 major 版本。运行时路由 ID 只是进程内缓存键，不能作为兼容
身份；真正决定互操作的是 API ID、major 版本、端点载荷类型和冻结后的字段布局。

## RPC 执行与等待

每个 RPC Provider 都要选择执行方式：

- `BML_IMC_EXECUTION_CALLER_THREAD`：立即在调用线程执行，只适用于短小且线程安全的工作；
- `BML_IMC_EXECUTION_GAME_THREAD`：排入 BML 游戏线程 Pump，适用于 Virtools 对象、
  BML UI 和其他仅限游戏线程的状态。

生成的 ASMod Provider 固定使用游戏线程，因为 AngelScript、Virtools 对象和脚本持有
的回调状态都属于游戏线程服务。ASMod 调用固定为异步，并通过类型化回调完成。只有确实
需要调用线程执行或原生热路径时才使用原生 Provider；脚本调用方仍复用同一 `.imc` 接口定义。

同步生成调用会在指定超时时间内等待类型化结果。生成的 `Begin*` 方法返回只可移动的
类型化 Future，可用于轮询、取消或有界等待。

不要在游戏线程上用非零超时等待游戏线程任务。零超时等待是安全轮询；任务尚未完成时
返回 `BML_ERROR_BUSY`。

同一个 RPC 名称最多只有一个存活 Provider。即使先做了可用性检查，也必须处理
`BML_ERROR_IMC_ENDPOINT_NOT_FOUND`，因为 Provider 随时可能卸载。

## Topic 投递与背压

一个 Topic 可以有任意数量的订阅者。调用线程订阅会内联执行；游戏线程订阅使用每个
Subscription 独立的有界队列。

订阅时选择溢出策略：

- `BML_IMC_BACKPRESSURE_DROP_OLDEST`：保留较新的消息；
- `BML_IMC_BACKPRESSURE_DROP_NEWEST`：保留已经排队的消息；
- `BML_IMC_BACKPRESSURE_FAIL`：向发布者返回 `BML_ERROR_WOULD_BLOCK`。

容量应匹配消费者排空队列的速度。通过 Subscription 的丢弃计数检测持续过载。构造
事件载荷代价较高时，可先查询订阅者数量。

## 所有权与关闭顺序

Client 和 Provider 都关联一个 Mod Owner。BML 会在 Mod 卸载时撤销其 IMC 状态，
但正常流程仍应显式关闭：

1. 停止发起新调用或发布新消息；
2. 取消或释放未完成的 Future；
3. 在销毁回调数据前关闭 Subscription；
4. 注销 Provider 回调；
5. 关闭 Provider 和 Client。

ASMod 的 Request、Subscription 和 Provider 句柄归脚本 Mod 所有。卸载或成功热重载
替换时，BML 会在释放 AngelScript Module 前取消并关闭它们。服务需要提前结束时，
脚本仍应显式调用 `Cancel()` / `Close()`。

在 Client 或 Subscription 自己的活动回调中关闭它时，Runtime 会立即阻止新的分派，
并在最外层回调返回后完成删除。因此，生成的 Provider 和 Subscription 可以在自己的
游戏线程回调中安全销毁。若在 Provider 回调中直接注销单个 Route，仍会返回
`BML_ERROR_BUSY`；关闭整个 Provider 时应使用生成的 `Provider::Close`。

调用线程 Handler 可能并发执行。在其中销毁共享的 Provider 或 Callback 数据前，
作者必须先确保其他调用线程 Handler 已不再使用这些对象。

不透明句柄在成功释放后立即失效。`BML_ERROR_INVALID_HANDLE` 表示过期 Owner 或重复
释放等编程错误，不是可恢复的路由失败。

## 哪些内容不该定义成接口

不要为 Loader 已经提供的能力定义 `.imc` 接口。它的运行状态、场景查找、Gameplay
数据、UI 和 Speedrun 计时器都是 interface struct，分别写作 `BML::Time`、
`BML::Scene`、`BML::Gameplay`、`BML::UI` 和 `BML::Speedrun`。Loader 事件通过
Mod 回调到达。只有能力确实由你的 Mod 拥有时，才定义接口。

## 性能特征

生成的 Client 只解析一次名称，之后复用数字路由 ID。小载荷使用内联存储；直接调用
线程 RPC 不经过队列；游戏线程任务使用有界队列和每帧 Pump 预算；Topic 发布具有
零订阅者快速路径。

这些优化不会放宽公开规则：回调仍需明确执行线程，队列仍需背压策略，载荷仍需稳定
Record。

## 参考

- [创建类型化 IMC API](imc-author-guide.md)
- [原生 API 该走哪条路](native-api-routes.md)
- C ABI：`BML/Imc.h`
- C++ 包装：`BML/Imc.hpp`
- 线格式编解码：`BML/ImcWire.hpp`
