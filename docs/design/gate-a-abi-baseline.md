# Gate A · 0.4.0 原生 Mod ABI 验收记录

2026-12-02，macOS arm64 动态 SDL 宿主通过 Gate A 的本机验收。交付的宿主、SDK 和普通 Mod 使用 `schema=2`、`mod_api="bml.mod"`、`mod_api_major=1`。major 2 只出现在验收制品中。第一次分发破坏性 ABI 时仍须按 ADR 整套换代。Win32 x86 和 Windows x64 的补充证据来自 Wine 下真实 PE DLL 的装载，原生 Windows、Linux Player 的平台放行仍待各自实机记录。[阶段门槛](architecture-convergence-1.0.md#gates)

## 同一份二进制经过哪些入口

每个构建配置由 CMake 生成两套测试用目标描述和 12 个模块。测试核对生产 SDK 与 runtime 描述中的公共字段，再取同一模块文件运行 `bml.py pack`、`bml_installer.py install --dry-run` 和宿主的 `OpenNativeMod`。打包成功时逐字节核对 ZIP 内容；打包失败时，将原始字节装入测试 ZIP 继续检验安装器。安装器分别接收散装模块、普通 ZIP，以及包名与模块名不同的嵌套 ZIP。每次宿主装载都在单独进程和空标记目录内执行，构造器追加自己的名称，装载成功后再查询导出表的 major。[CMake 样本](../../tests/sdk/abi-gate/CMakeLists.txt) · [入口及断言](../../tests/sdk/abi-gate/Matrix.py) · [构造器](../../tests/sdk/abi-gate/Constructor.cpp)

| CMake 样本 | major 1 宿主 | major 2 测试宿主 |
| --- | --- | --- |
| 普通 major 1 模块 | 通过 | 拒绝 |
| 普通 major 2 模块 | 拒绝 | 通过 |
| major 1，无扩展要求，SDK 摘要和编译配置均不同 | 通过 | 拒绝 |
| major 2，同时要求匹配的 Engine 与 ImGui 扩展 | 拒绝 | 通过 |
| major 2，ImGui 扩展摘要错误 | 拒绝 | 拒绝 |
| 错误 architecture、错误 runtime、旧 schema 1、未知 schema 3、错误协议、缺段、同一描述重复声明 major（7 个模块） | 全部拒绝 | 全部拒绝 |

两个配置各 24 个组合，各有 4 个通过、20 个拒绝。所有通过项恰好写入一次标记，所有拒绝项的标记文件均未创建。交叉 major 拒载诊断包含期望值及实得值。另在一次实际安装中，major 1 ZIP 按原字节写入了隔离目标，major 2 ZIP 被拒后目标包缺席，已有安装清单逐字节一致。逐项结果和模块 SHA-256 位于本次制品目录的 `evidence/NativeAbiGate-{RelWithDebInfo,Release}.json` 及 `evidence/installer-commit.json`。

## 运行结果

| 检查 | 变更前 0.4.0 | Gate A 工作树 |
| --- | --- | --- |
| macOS arm64 RelWithDebInfo，AngelScript ON，全量 CTest | 125/125 | 126/126 |
| 同平台 Release，AngelScript OFF，全量 CTest | 114/114 | 115/115 |
| C ABI 布局及调用约定 | 七个 Clang 目标的 C11 断言通过 | 同样通过，另外逐字段对比本机 139 个公开记录布局，一致 |
| 动态导出及旧入口 | 两种配置的 `BML_*` 动态导出均为 187 个；`BML.h` 中有 144 个声明；14 个返回地址调用点 | 两个宿主的全部 2,013 个动态导出名称均与基线一致，14 个调用点保留 |
| 独立 SDK 消费 | 安装、移动 SDK 后构建纯 C、C++、独立 provider/consumer 和扩展示例 | 两种配置均通过；实际 Player 中 consumer 打开 provider 并读到 `42` |
| 真实 SDL Player | 变更前和归档恢复后各通过一次 | ON、OFF 均加载合规样本并拒载另一 major；各运行 120 个逻辑帧、120 个物理帧、119 次渲染，7 个输入阶段，卸载成功、退出码 0 |
| Headless UI | — | 独立打开 `BML_BUILD_UI_AUTOMATION`，`BuiAutomationTest` 1/1 |

Windows 补充用 Zig 编译 PE 主程序及带构造器的 DLL，使用生产 `ModAbi.cpp`、`Module.cpp` 和 Win32 路径实现，分别设置 x86 Virtools 与 x64 SDL 测试描述。在 Wine 的隔离前缀中，每个架构均跑了 1→1、1→2、2→1、2→2 四组。两个匹配项均执行构造器并成功查询导出，两个交叉项均以状态 2 退出并报告 major 不符，构造器标记为空。这里的 PE 测试宿主不包含 CK 引擎。记录位于 `evidence/windows-pe32.json` 和 `evidence/windows-pe.json`。[生产装载入口](../../src/Platform/ModAbi.cpp) · [Player 探针](../../tests/player/sdl/RunPostProcessTest.py)

两套全量测试均启用 `BML_BUILD_TESTS`、`BML_BUILD_MODS` 和 updater。旧版 Release 首次试用 `BUILD_SHARED_LIBS=ON` 时，移动后的 SDK 缺少 `libonig.5.dylib`，原始失败保存在 `evidence/baseline-off-ctest.log`。上表及归档采用项目发布配置 `BUILD_SHARED_LIBS=OFF`，私有依赖静态链接，Player 和 Mod 宿主仍为动态链接。复跑时应错开桌面 Player 与 updater 集成测试。一次并跑中，updater 检测到 Player 正在运行，按设计拒绝回滚；日志保存在 `evidence/candidate-off-player-overlap.log`。

## 恢复点与复验

恢复源为 `39b7a366ff9aec649223e39dfd22247aef537301`，产品版本 0.4.0，AppleClang 21.0.0。恢复归档位于工作区的 `dist/gate-a-39b7a366/rollback-macos-arm64-0.4.0.tar.gz`，SHA-256 为 `757d4d50d1a60bbb78e5ad8979b76742d243d9f24af6ff5d98225e6572273fdb`。这是本地制品，Git 中的本记录提供固定摘要。归档含两套已安装 SDK、宿主、模板、工具、脚本声明、12 个内置 Mod 的交付物、外部消费者二进制和匹配的 SDL Player。清单 `baseline/SHA256SUMS` 覆盖 545 个文件条目；`baseline/inventory/` 保存构建参数、子模块提交、导出名称、布局和调用点。测试用的两个 major 样本单列于 `baseline/admission-samples/`。游戏关卡与商业资源由本地游戏副本提供。重新编译选择 Engine 的消费者时，按 SDK 的 CMake 包要求提供匹配的 CK2、VxMath、SDL 开发包。

从仓库根目录重放回滚演练，使用新的目标目录。以下命令采用 macOS 的 `shasum`，`GAME` 指向具有原版资源的本地游戏目录。

```sh
repo="$PWD"
artifacts="$repo/dist/gate-a-39b7a366"
restore="$(mktemp -d)"
(cd "$artifacts" && shasum -a 256 -c rollback-macos-arm64-0.4.0.tar.gz.sha256)
tar -xzf "$artifacts/rollback-macos-arm64-0.4.0.tar.gz" -C "$restore"
base="$restore/baseline"
(cd "$base" && shasum -a 256 -c SHA256SUMS)
for asset in "3D Entities" Textures Sounds Text base.cmo Database.tdb; do
    cp -R "${GAME:?set GAME to the game asset directory}/$asset" "$base/runtime/"
done
python3 -B tests/player/sdl/RunPostProcessTest.py \
    --runtime "$base/runtime" --probe "$base/SdlPostProcessProbe.bmodp" \
    --mods-from "$base/consumer-mods" --abi-gate-samples "$base/admission-samples" \
    --expect-mod BMLCExample --expect-mod example.friendly \
    --expect-mod test.interface-provider --expect-mod test.interface-consumer \
    --expect-mod test.extended --without-script-consumers --repeat 1 \
    --output "$restore/player-result"
```

本次已从归档实际解压，核对整包和文件摘要，在新 Player 进程中完成上述演练。恢复后的唯一构造器标记为 `AbiGateOld`，旧宿主按其原始诊断拒绝 `AbiGateNext`。原始结果保存在 `evidence/player-restore/admission.json`。复跑候选矩阵可在开启 Mods、Tests 且使用动态宿主的本机构建中执行 `ctest --test-dir <build> -C <configuration> -R '^NativeAbiGateTest$' --output-on-failure`。任何入口判断分歧、错误构造器标记、独立消费者加载失败或恢复探针未干净退出，均应停止该平台放行，恢复同一归档的宿主、SDK、工具和 Mod。
