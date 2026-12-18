# RTLzz V2 Code Index

本索引仅收录 RTLzz 子项目 `src/` 目录下的 C++ 源文件和头文件。V2 编译流程如下。

`S0 Clang18 AST -> S1 API norm -> S2 validate -> S3 statementize -> S4 CFG -> S5 unroll -> S6 inline -> S7 flatten -> S8 op norm -> S9 SSA -> S10 predicate -> S11 BEIR -> BEOPT -> optional automatic pipeline -> RTL (native or CIRCT HW/Comb/Seq)`

## Public API

### `src/rtlzz.hpp`
- `RtlDebugMode::TextAndStructured` 同时返回报告和结构化位置。`RtlSignalDebugInfo` 的 `origin_locs`、`rtl_port_name`、`rtl_aliases` 分别给出原始位置、SV 端口名和 CIRCT 别名。
- 公开 API 声明；实现和内部配置转换位于 `src/rtlzz.cpp`，公开头文件仅依赖标准库。
- 提供 `rtlzz::CompileOptions`、`rtlzz::CompileResult`、强类型 `PipelineOperation` 和 `PipelineReport`。
- `CompileOptions::port_stages` 按端口名指定从 0 开始的计算级，未指定的输入、输出分别位于首级和末级。
- `CompileOptions::decomp` 控制可选宽算术拆分。`PipelineReport::intact_delay` 和 `decompositions` 记录原图估算和选定的分块或分段。
- 流水线配置直接展开于 `CompileOptions`：N 个内部寄存器级、时钟、相对运算成本和时序容差（默认 5%）；N=0 保留组合路径。可选 reset 配置指定名称、极性和输入初值；`input_valid_name` / `output_valid_name` 成对指定 bool 标量端口，输出由后端独占驱动。
- `PipelineReport::output_reset_values` 按端口名返回低位 limb 在前的初值；数组按 row-major 顺序逐元素独立补齐 limb。
- `CompileOptions::progress_callback` 是可选状态回调，逐阶段报告 frontend、逐轮报告 backend optimizer；未设置时 API 保持静默。
- 提供 `compileToRtl`、`compileToBeir`、`compileToPortMetadata`，内部全部调用 `pipelinev2`。

### `src/rtlzz.cpp`
- 实现公开编译函数、调试结果转换和参数校验；将 `CompileOptions` 中展开的流水线字段转换为内部 `pipeline::Options`。
- 单向包含公开头文件与内部 pipeline 头文件，避免公开 API 与后端之间的双向头文件依赖。

## Pipeline V2

### `src/pipelinev2/PipelineV2.h`
- 声明 `PipelineConfig`、`PipelineResult`、`OutputKind` 和 `compile`。
- `OutputKind` 当前为 `Rtl`、`Beir`、`PortMetadata`。
- `PipelineConfig::progress_callback` 由嵌入工具提供，用于报告 frontend 当前阶段和 backend 当前优化轮次。

### `src/pipelinev2/PipelineV2.cpp`
- 调试模式在 S11 之后、BEOPT 之前保存来源图。RTL 发射后合并 CIRCT 别名，再按模式输出文本或结构化信息。
- 串接完整 V2 pipeline。
- 每个前端阶段成功后更新错误诊断回调，再释放已不需要的上游 IR。BEIR 优化期间保留 S11 原始程序，用于优化失败时的调试输出。
- 在 S0 至 S11 每个 frontend 阶段开始前触发可选进度回调，并转发 BEIR optimizer 的实际轮次。
- 在 S7 后可提前输出端口 metadata。
- 在 S11 后调用 BEIR optimizer，再输出 BEIR 文本或 SystemVerilog。
- 校验流水线配置，在 BEOPT 后按需调度、物化、求值复位状态并通过 native 或 CIRCT 发射时序 RTL，汇集报告和时钟／复位 metadata；两后端共用同一调度及物化模型。

## Shared V2 AST And Types

### `src/v2/V2Types.h`
- 定义 V2 surface type model：`TypeInfo`、`ParamDecl`、`ParamDirection`、`ParamPassingKind`、struct metadata。
- 当前定宽硬件整数统一表示为无符号存储 `Int<N>`；signedness 作为后续 operation operand view 传播。

### `src/v2/V2AST.h`
- 定义 S0 surface AST：`Expr`、`Stmt`、`FunctionAST`。
- 覆盖 literal、var、binary/unary、call、cast、ternary、field/array access、Int hardware surface ops、control-flow statements。

## Debug Support

### `src/debug/DebugLoc.h`
- `inlined_at` 共享嵌套调用链。S6 克隆缓存的子图时追加外层调用点并复用相同栈帧。
- 定义源位置 `DebugLoc`。

### `src/debug/RTLZZException.h`
- 声明 `ErrorContext`、`RTLZZException`、`ErrorContextGuard`。
- 支持阶段、文件、位置和消息组成的异常上下文栈。

### `src/debug/RTLZZException.cpp`
- 实现 debug context stack、异常格式化与 guard push/pop。

## S0 Clang18 production frontend

`src/pipelinev2/PipelineV2.cpp` 使用 `src/s0clang18/s018bridge.cpp` 的 `buildS0ProgramWithClang18` 进入生产流水线。`src/s0clang18/s014init.cpp` 处理显式 `{}`、聚合和数组初始化，保留无初始化器声明的区别；S7 将显式空构造展平为各叶子的零赋值。

| 文件 | 职责 |
| --- | --- |
| `src/s0clang18/s0clang18.hpp` | 定义前端分步执行选项、阶段编号和中间状态，生成 lambda 捕获参数及其传递方式。 |
| `src/s0clang18/s001session.hpp` / `src/s0clang18/s001session.cpp` | 建立 Clang 解析会话，管理 AST 和源码上下文。 |
| `src/s0clang18/s002sourceloc.hpp` / `src/s0clang18/s002sourceloc.cpp` | 将源码位置和范围转换为调试位置。 |
| `src/s0clang18/s003ports.hpp` / `src/s0clang18/s003ports.cpp` | 收集端口 pragma 和全局端口声明。 |
| `src/s0clang18/s004top.hpp` / `src/s0clang18/s004top.cpp` | 匹配并选择顶层函数。 |
| `src/s0clang18/s005semantic.hpp` / `src/s0clang18/s005semantic.cpp` | 按 Clang 声明建立语义实体索引。 |
| `src/s0clang18/s006type.hpp` / `src/s0clang18/s006type.cpp` | 将 Clang 类型转换为前端类型。 |
| `src/s0clang18/s007consteval.hpp` / `src/s0clang18/s007consteval.cpp` | 求值常量、整数和布尔表达式。 |
| `src/s0clang18/s008record.hpp` / `src/s0clang18/s008record.cpp` | 收集结构体字段和构造函数信息。 |
| `src/s0clang18/s009reachability.hpp` / `src/s0clang18/s009reachability.cpp` | 构建从顶层函数可达的调用图，为 Clang 已解析的重载分配唯一名称。 |
| `src/s0clang18/s010templates.hpp` / `src/s0clang18/s010templates.cpp` | 解析函数模板特化及其参数绑定。 |
| `src/s0clang18/s011lambdas.hpp` / `src/s0clang18/s011lambdas.cpp` | 识别 lambda 捕获及其声明，区分同名局部变量，记录按值捕获的副本并转发嵌套调用需要的捕获参数。 |
| `src/s0clang18/s012expr.hpp` / `src/s0clang18/s012expr.cpp` | 构建表达式和左值节点，解析构造调用和 lambda 捕获实参。 |
| `src/s0clang18/s013stmt.hpp` / `src/s0clang18/s013stmt.cpp` | 构建语句、复合语句和函数体。在声明处生成捕获副本，保留复合赋值的单一左值。 |
| `src/s0clang18/s014init.hpp` / `src/s0clang18/s014init.cpp` | 区分初始化形式并构建聚合初始化。 |
| `src/s0clang18/s015calls.hpp` / `src/s0clang18/s015calls.cpp` | 绑定普通调用、成员调用和内置 API。 |
| `src/s0clang18/s016portlift.hpp` / `src/s0clang18/s016portlift.cpp` | 分析全局端口依赖并提升为隐式参数。 |
| `src/s0clang18/s017validate.hpp` / `src/s0clang18/s017validate.cpp` | 校验前端 AST 并收集诊断。 |
| `src/s0clang18/s018bridge.hpp` / `src/s0clang18/s018bridge.cpp` | 组织 Clang 前端各阶段，生成 S0Program。 |

## S0 compatibility AST / native builder

以下 native builder 入口仍供兼容与阶段测试使用，生产编译入口使用上述 Clang18 前端。

### `src/s0ast/S0AST.h`
- 声明 S0 parse result、diagnostic、S0 internal program shape，以及 `parseProgram`、`surfaceAST`、`debugPrint`。

### `src/s0ast/S0AST.cpp`
- S0 program debug print、surface AST access、从 native builder 结果构造 `S0Program`。

### `src/s0ast/S0NativeASTBuilder.h`
- 声明 libclang native AST builder 入口与构建结果。

### `src/s0ast/S0NativeASTBuilder.cpp`
- 使用 libclang 解析 VUL-style C++。
- 完成 top/helper/lambda 抽取、scope/name 解析、类型识别、struct metadata、表达式/语句 surface AST 构造。
- 要求源级 top 为无参数 `void` 函数；收集文件级全局端口变量及 `#pragma input_port/output_port` 方向声明，并收敛为后续阶段使用的内部 `ParamDecl`。
- helper/lambda 可直接访问全局端口；通过 Clang 声明身份区分同名遮蔽，沿调用图传播端口依赖，再提升为隐式参数并补全调用实参。
- 收集源文件内实际使用的函数模板特化并赋予独立 helper 身份，使特化后的常量模板参数、端口依赖和调用关系进入正常 inline 流程。
- 区分无初始化的 `std::array` 声明与显式 `= {}` aggregate 初始化；前者不隐式补零，读取未定义值由 SSA 明确报错。
- 拒绝未标注全局变量、无对应变量或重复冲突的端口 pragma、带初始化器或不受支持类型的全局端口。
- 直接产出 V2 `FunctionAST`，不依赖其他 AST builder。

### `src/s0ast/S0VulRecognizers.h`
- 声明 VUL/fixint 类型和 API 识别辅助枚举与函数。

### `src/s0ast/S0VulTypeRecognizer.cpp`
- 识别 `Int<N>`、bool、标准整数、array、struct 等 V2 支持类型，按 Clang 规范类型区分整数别名与记录类型。

### `src/s0ast/S0VulOpRecognizer.cpp`
- 识别 fixint 相关 API/operator surface form，供 S0 AST builder 构造 V2 AST。

## S1 API Normalization

### `src/s1apinorm/S1NormedAST.h`
- 定义 S1 收敛后的 AST：独立 `Construct` statement，decl 无 init/init_args，hardware ops 一等化。

### `src/s1apinorm/S1APINorm.h`
- 声明 S1 normalize API、error/result/debug print。

### `src/s1apinorm/S1APINorm.cpp`
- 将 Int API call lowering 为 S1 hardware op。
- 将所有变量声明规范化为单纯 `Decl`，并按原 init 形式追加 assign/construct/call 等语义节点。

## S2 Validate

### `src/s2validate/S2Validate.h`
- 声明 S2 validator option/result/error。

### `src/s2validate/S2Validate.cpp`
- 校验 V2 支持的 C++ 子集。
- 检查名字、作用域、调用解析、helper/lambda/struct metadata、递归、非法参数和非法引用/指针/aggregate 端口。

## S3 Statementize

### `src/s3statementize/S3Statementize.h`
- 定义 statementized IR、symbol id、scope/debug metadata、statement-level call/construct/op。
- 从此阶段开始 symbol id 要求为 function 内唯一。

### `src/s3statementize/S3Statementize.cpp`
- 提升复杂表达式中的 call、副作用、构造和求值顺序敏感表达式。赋值先计算右侧，再计算一次左侧地址。
- 生成显式临时变量和顺序 statement，附加 operand-level signed view。

## S4 CFG

### `src/s4cfg/S4CFG.h`
- 定义 per-function CFG、basic block、edge、terminator、loop region metadata。
- loop region 抽象为 pre-test/post-test，并显式记录 init、condition、condition prelude、body 等 block。

### `src/s4cfg/S4CFG.cpp`
- 将 S3 顺序语句和结构化控制流 lowering 为 CFG。
- block 中只保留顺序语句和 statement-level call，控制流由 edge/terminator 表达。

### `src/s4cfg/S4LowerFunctionExits.cpp`
- 统一函数 return value slot 和 return exit。

## S5 Unroll

### `src/s5unroll/S5Unroll.h`
- 声明 loop unroll result/options/debug print。

### `src/s5unroll/S5Unroll.cpp`
- 静态分析并完全展开当前硬件子集支持的循环。按计数器存储位宽更新，按整数提升后的位宽和符号比较边界。
- 支持 pre-test/post-test loop、nested loop、dynamic continue，以及 dynamic break 的 enable-flag masking。
- clone loop body 时为声明变量重新分配 function 内唯一 symbol id。
- 每次展开独立复制分支、switch 和返回值中的数组下标，再代入本次迭代值。

## S6 Inline

### `src/s6inline/S6Inline.h`
- 声明 CFG-level inline result/options/debug print。

### `src/s6inline/S6Inline.cpp`
- 在 CFG 层 clone callee CFG、绑定参数、重命名局部、连接 return blocks 到 caller continuation。
- 每个调用者单独维护已用符号名。单次正向遍历同时处理新追加的续接块，内联完成后统一重建前驱和后继。`testv2/s6inline_test.cpp` 覆盖连续调用、名称冲突和控制流边。
- 支持 helper/lambda、多级调用、重载、loop body 内调用和递归检测。绑定数组元素引用时保存调用点的下标，只重映射被调用函数内部的下标。
- 参数重新绑定时为赋值、构造和扩宽 cast 保留源操作数的有符号视图。等宽和窄化 cast 继续按位复制或截断。
- `ConstRef` 的 lvalue 实参直接绑定为 caller lvalue alias；全局输入端口提升出的只读聚合参数不会在每个 helper 调用点复制并于 S7 重复展平。rvalue const-ref 仍创建独立存储。

## S7 Flatten

### `src/s7flatten/S7Flatten.h`
- 定义收窄后的 `FlattenedCFG` 与 `S7FlattenedProgram`。
- 只保留 scalar leaf symbol、flattened op、flattened stmt、flattened terminator、port group metadata。
- `FlattenOptions::max_leaf_symbols` 默认 `0`，表示不施加人为 leaf-symbol 数量上限；可为不可信输入显式设置资源上限。

### `src/s7flatten/S7Flatten.cpp`
- 将 struct、array、aggregate init/copy、field access、array access、动态索引读写 lowering 为 scalar leaf、lookup 或 guarded write。
- 聚合构造参数允许来自动态数组元素：先逐 leaf materialize lookup 临时值，再写入构造目标，保持完整的源求值先于目标写入。
- leaf-symbol 计数使用无溢出的 `size_t` 边界判断；默认仅受地址空间与内部 `SymbolId` 表示范围约束。
- 维护输入/输出端口的原始数组形态和展开后的 leaf signal 列表。

## S8 Operation Normalize

### `src/s8opnorm/S8Norm.h`
- 定义 normalized scalar operation IR、literal limb 表示、operation signed view metadata。

### `src/s8opnorm/S8Norm.cpp`
- 规范化 Int/builtin 整数语义、宽度扩展/截断、cast、slice、bit、concat、repeat、reduce、比较和算术。
- 混合有符号和无符号的大小比较先分别做符号扩展和零扩展，再以统一位宽做有符号比较。
- 将字面常量解析为 `vector<uint64_t> + valid_width`。
- 对常量除数 div/mod 做 lowering；二次幂转截取/移位，其他常量使用乘法/移位序列。

### `src/s8opnorm/S81StateUpgrade.hpp` / `src/s8opnorm/S81StateUpgrade.cpp`
- S8 结束、S9 SSA 前的分支局部组合计算提升：从最深分支向外处理，复制定义为带 `__s81_state_up_` 前缀的新临时信号，并递归重命名单前驱后代中的使用。
- 仅提升无副作用、总定义的 Assign/静态组合 Op；动态读写、数组查找、端口写入、重定义或跨分支合流可见的值均保守保留在原分支中。

## S9 SSA

### `src/s9ssa/S9SSA.h`
- 定义 scalar CFG SSA IR、value id、operand、phi/merge、statement 和 terminator。

### `src/s9ssa/S9SSA.cpp`
- 对 S8 scalar CFG 做 SSA conversion。
- 利用已验证无环的 CFG，在逆拓扑序中一次计算有序的块入口活跃符号。按剩余后继数回收或移交 SSA 环境，并保留出口环境供端口取值。`testv2/s9ssa_test.cpp` 覆盖共享 switch 目标、不可达前驱和跨块合流。
- 插入/表示 phi 或等价 merge，拆分 lookup write 到逐元素 mux/guarded value。

## S10 Predicate

### `src/s10predicate/S10Predicate.h`
- 定义 predicate-lowered value graph、definitions、final values 和 debug output。

### `src/s10predicate/S10Predicate.cpp`
- 将 SSA control/data merge lowering 为 predicate/value dependencies。用所在块的执行条件保护 switch 比较和默认分支。
- 内部包含只读 verify/simplify 子阶段，检查 S10 输出结构一致性。
- 只读校验中的布尔表达式通过稳定节点 ID 规范化 `And/Or`、hash-consing 复用节点；结构等价比较缓存节点对，蕴含缓存先于结构比较和 BDD 查询，以避免深层共享 guard DAG 的指数重复遍历。
- 对提前退出后的控制流汇合，校验器在共享布尔表达式中合并互补的分支，保留其他退出路径。BDD 节点和 apply 缓存合计最多 524,288 项。达到上限后释放该次校验的 BDD，对当前和后续未命中的查询调用 `impliesBySat`。仅编码两个 guard 可达的子图，只有 `使用条件 && !定义条件` 不可满足时才通过。该过程只读，不改变生成的谓词图。

### `src/logic/CnfSolver.hpp`
- 单元传播只访问刚被赋为假的文字所属子句，决策时跳过当前路径上之前已满足的子句前缀，回溯时恢复扫描位置。无预算限制的校验先试探各变量的正反取值，只将可推出矛盾的取值排除。
- S10 和 BEIR 谓词优化共用的 CNF 编码与 DPLL 求解器，支持单元传播、显式栈回溯和多次假设查询。S10 使用完整搜索。BEIR 优化保留搜索节点预算，超限返回未知。
- `testv2/cnf_solver_test.cpp` 穷举三变量子句集合及部分赋值，检查预算、回溯和多次查询。`testv2/s10predicate_test.cpp` 检查按字段分组的 18 槽提前退出条件能否覆盖读取。`testv2/fixtures/coverage/rob_early_exit.logic.cpp` 对 16 槽 ROB 的提前退出扫描做 C++ 与 RTL 差分测试。

## S11 BEIR

### `src/s11beir/S11BEIR.h`
- 声明 S10 到 BEIR conversion result/options/debug summary。

### `src/s11beir/S11BEIR.cpp`
- 将 S10 value graph 直接构造成 `beir::Program`。
- 恢复 V2 端口 metadata，数组端口保持 BEIR 原生 array port 形态。
- 将 lookup 转为 BEIR array lookup，保留后端识别常量查找表的机会。

## Backend BEIR And RTL

### `src/backend/beir.hpp`
- `MutableProgram::program()` 提供只读视图。原地改写用 `editDriver`，需要追加临时节点时用 `editWithTemps`，完整替换用 `replaceDriver`。回调以返回值报告修改，追加节点后须按 ID 重新获取原图引用。
- `Program::driverOf`、`sameType`、`identicalOperand` 提供通用查找与结构比较。代数规则中的值等价有单独的判定。
- 定义 BEIR program、signal、port、operand、operation、mutable program API；`OperationKind::Case` 使用 `[condition, value, ..., default]` 布局并采用首个真条件优先语义。

### `src/backend/beir.cpp`
- `topologicalOrder` 按需缓存稳定拓扑序，`ensureValueFacts` 复用该顺序。图改动后下次请求会重算，当前遍历保留原顺序。`liveNodes` 和 `useCounts` 返回快照，后者包含可观察节点的外部引用。`uses` 按需建立反向边，保留重复操作数的槽位，追加和替换驱动时增量维护。
- `appendTemp` 通过名称索引避免冲突。`driverChanged` 同步类型和调试信息，触发分析失效。`mergeDuplicates` 批量合并 CSE 来源，`replaceAliases` 在记录直接来源后压缩链并保留各段符号视图。
- `Program::captureSources` 在优化前按 `Signal::source_id` 保存原始位置、调用链及输入边。`MutableProgram::replaceAliases` 记录直接合并边，DCE 压缩仅重排运行图的节点编号。
- BEIR text dump、validation、operation/type helpers、mutable builder 实现；Ite/Case 位值分析按结果位宽合并所有可达分支的已知位，常量条件可裁掉不可达结果并继续常量化。

### `src/backend/beopt.hpp`
- 声明 BEIR optimizer options、可选逐轮回调和 `optimizeProgram`。

### `src/backend/beopt.cpp`
- 串接 BEIR optimization passes，并在固定点循环每轮开始时触发可选逐轮回调。
- 布尔归一化参与主固定点和谓词下沉后的受限清理；随后单向执行互斥 mux 到 Case 的展平、再次布尔归一化及结合树平衡，并对新结构重新执行常量、代数、位宽、Assign、CSE、DCE 清理。
- `Options` 暴露 max_predicate_iterations、max_predicate_formulas、max_predicate_atoms、max_mux_branches、max_tree_leaves、max_bit_range_updates、max_bit_compose_pieces；谓词证明默认每次查询最多使用 16384 个可达公式、512 个原子。`--beopt mux/no-mux`、`balance/no-balance`、`bit-updates/no-bit-updates` 与 `boolean/no-boolean` 分别控制结构 pass，all/none 同时管理它们。

### `src/backend/beopt_constant.hpp`
- 常量传播、常量折叠和 literal 简化。

### `src/backend/beopt_algebraic.hpp`
- 代数化简；支持 Ite 的常量条件和等值分支折叠；Case 会删除恒假分支、在恒真分支处截断后续分支，并折叠全部结果相同的选择。

### `src/backend/beopt_boolean.hpp`
- 单次蕴含查询的边对记录使用局部哈希表，查询结束时通过 `std::pmr::monotonic_buffer_resource` 批量释放。
- 同一 DAG 在查询间按有向边对复用已完成的蕴含检查，最多缓存 65,536 项。输入关系变更会使缓存失效，搜索预算耗尽的查询不会写入共享缓存。`testv2/beopt_boolean_test.cpp` 验证重复查询、补边和关系更新。
- 输入关系证明后保存内存快照；AIG 优化完成、真值表之前单独拓扑重建一轮，按稳定输入标识重传播蕴含/互斥关系并化简，不重复证明。
- Boolean DAG 构建后证明输入之间的互斥、蕴含、等价/互补关系：先用比较运算符规则证明常量 Eq/Ne 等关系，一般输入对不设对数上限，按三级驱动锥公共信号索引筛选，并使用叶子比较约束的局部布尔枚举证明；支持共享操作数的六种比较、交换操作数及无符号常量阈值关系。关系随重建共享，用于 AND/OR 常量化、冗余条件删除及等价输入合并；未知结果不改写。
- 局部代数扫描后、真值表前执行最多 3 轮 AIG 重建和平衡：AND/补边统一表示常量、反相及 OR；拓扑重建传播常量和合并相同表达式。仅展开单扇出、非输出边界区域（深度最多 8、叶子最多 64），按到达深度优先合并，仅接受严格降深的平衡改写。
- DAG 导入后、真值表前增加最多 4 轮拓扑扫描，检查深度 3 驱动锥的幂等、互补及吸收模式，无变化提前退出；复用常量/互补项/MUX 规则，XOR 统一输入极性并化简互补数据臂。补边直接实现双重否定、德摩根归一化，避免双向展开。
- 所有标量一位信号统一导入多输入、多输出 AND/补边 DAG；Assign、NOT、AND/OR/XOR、一位 Eq/Ne、ITE 和合法 Case 导入为内部逻辑，Case 保留首真优先语义。多位操作产生的一位结果及不支持的操作作为不透明输入，外部消费者和可观察端口标为输出。
- 图内执行常量传播、规范化结构共享及有界局部代数化简；单扇出且不跨输出边界的局部区域进行精确真值表改写，最多 16 输入、8 层、256 个内部节点，全 pass 真值表分析预算为 268435456 个行/节点工作单位，仅接受 AND 节点数下降的替换。
- 统一重建各输出并再次合并共享结构，只发射可达节点；尽量复用原有信号避免重复运行不断生成临时节点。pass 自带 BEIR DCE，不依赖外部 CSE/Constant/DCE 开关。

### `src/backend/beopt_assign_chains.hpp`
- assignment chain 简化。

### `src/backend/beopt_cse.hpp`
- common subexpression elimination。

### `src/backend/beopt_dce.hpp`
- 调用 `MutableProgram::removeDeadNodes`，按可观察根计算存活集并压缩节点，同时重映射操作数、端口元素和调试引用。

### `testv2/beir_dag_test.cpp`
- 覆盖重复消费边、存活计数、图增长、拓扑序与位值失效、端口及调试引用重映射、别名链符号视图和环检测。

### `src/backend/beopt_predicate.hpp`
- 同一边界需要验证两个极性且预算充足时，共用一次可达公式提取与 CNF 编码，保留两个方向独立的搜索预算。
- predicate/guard 相关 BEIR 优化。
- `PredicateRelations::implies/isExclusive` 对调用者统一返回 Proven/Unknown；详细查询另区分 Proven、Counterexample 和 ResourceLimit。SAT/DPLL 证明按单次查询可达的公式数、原子数以及每个极性的搜索节点数限制资源，超限只使该查询返回 Unknown，不停止后续节点或更小子树的证明。
- 下沉从候选 Ite 沿消费者遍历至首个 Ite 数据臂，逐使用位置收集启用条件，要求全部条件蕴含候选 guard 的同一极性。直接输出、条件端口、Case/Call 边界保守放弃；候选及消费者边遍历预算在分析期间生效，超限不授权改写。按驱动图逆拓扑顺序处理 Ite，成功后立即提交 Assign、更新 use 边并清空证明缓存，使上游候选能穿过已消除的下游选择；不再调用全路径 demand-context/support 分析。

### `src/backend/beopt_width.hpp`
- 按有符号数使用的信号和折叠后的正整数字面量保留符号位，避免缩窄后再扩展时把正数解释为负数。
- width 相关优化和裁剪；支持 operand signed view 影响的扩展语义；Case 的结果宽度取所有分支值与默认值的合并需求，条件保持一位，结果需求反向传播到每个值分支。

### `src/backend/pipeline.hpp` / `src/backend/pipeline.cpp`
- 独立流水线 IR 保留组合 BEIR、节点阶段、物化图及寄存器 D/Q 边界表。
- `Graph` 将端口级数固定在每个元素节点上。调度和代价评估均检查固定级数，拒绝未知端口、越界级数和逆向数据依赖。
- `minimumDelay` 二分搜索可行的最长级延迟，供候选比较与最终调度复用。`build` 在启用 `decomp` 时先选择计算图，再在生产者与消费者允许的级数范围内移动节点以减少寄存器位数。
- 对齐数据、条件、索引和数组依赖，共享延迟链，常量不插寄存器；物化后不运行组合 BEOPT。
- 数据物化后生成独立 valid 链，各数据寄存器由来源阶段 valid 使能，直接 valid 引用重定向至计算阶段节点；valid 每周期推进，报告包含完整链位数。
- 报告各级估计延迟和寄存器位数；输出保持外部寄存器 D wire，N 个内部级对应外部输出采样 N+1 周期。

### `src/backend/pipeline_delay.hpp` / `src/backend/pipeline_delay.cpp`
- `pipelineOperationName` 提供操作的配置名。`validateDelayModel` 检查 `PipelineDelayModel` 的操作和系数。`estimateDelay` 按固定权重覆盖、用户规则、内置默认值的顺序选择代价。
- `cost` 按位宽、树深度、输入数、选择级、乘法规模、压缩级和扇出计算代价。`multiplyOperand` 还原前端扩展之前的有效输入，供估算和分块复用。

### `src/backend/pipeline_decomp.hpp` / `src/backend/pipeline_decomp.cpp`
- `select` 识别乘法前的扩展，按代价选择候选运算，并调用全图调度回调比较原图、联合拆分和逐点调整的结果。
- `variants` 提供矩形乘法分块和等宽或不等宽进位分段。`Builder::multiply` 生成含符号位处理、对齐和截断的部分积加法树。`Builder::add` 生成加法、减法和单比特带进位加法的分段进位链。
- `rewrite` 追加临时节点，保留原节点编号、端口和扇出，返回调试报告中的拆分说明。

### `src/backend/pipeline_valid.hpp` / `src/backend/pipeline_valid.cpp`
- 在 frontend 中校验 valid 端口名、bool 标量类型和方向，禁止用户访问由后端独占的 valid 输出。
- 为该输出提供常量占位定义以通过 SSA；实际 valid 驱动仅在寄存器物化后生成，数据输出仍要求完整定义。

### `src/backend/pipeline_reset.cpp`
- 以任意位宽 APInt 沿调度／物化 DAG 求值输入初值，不改写图；设置各 `Register::reset_values` 和 `PipelineReport::output_reset_values`。
- 数组元素按 row-major 顺序独立补齐 limb；诊断缺失／非法初值和未定义的复位计算，支持零内部级数输出初值报告。

### `src/backend/rtl_names.hpp`
- 共享 RTL 标识符规范化和 SystemVerilog 时钟关键字校验。

### `src/backend/rtlgen.hpp`
- 声明 SystemVerilog emitter。

### `src/backend/rtlgen.cpp`
- `SourceResolver` 回溯合并与消除的定义，并沿临时节点找到保留的使用者。流水线拆分与寄存器继承 `source_id`。`signalLines` 一次索引 RTL 标识符，`collectDebugSignals` 与 `formatDebugReport` 共享同一批结构化记录。
- 将 BEIR program emit 为 synthesizable SystemVerilog。流水线重载按寄存器表发射非阻塞 `always_ff`，可选同步复位／保持分支直接使用字面量；常量表识别不跨寄存器边界。
- 加减法显式对齐结果位宽。乘法分别按左右操作数的 signed view 扩展/截断到结果位宽，再以无符号位模式相乘并显式截断，保证混合符号语义不依赖 BEOPT。
- 支持 scalar/array ports、BEIR lookup、assign/operation lowering。符号扩展通过静态位选提取符号位，兼容未折叠的字面量。
- 原生 BEIR Case 输出为带完整 default 的 `always_comb unique case (1'b1)`，向 RTL 工具声明分支条件互斥；省略位宽适配后的赋值表达式与 default 完全相同的分支。

### `src/backend/circt_bridge.hpp` / `src/backend/circt_bridge.cpp`
- `Lowerer::collectAliases` 通过 MLIR SSA 定义所属的 BEIR 节点和 SV 导出的融合位置追踪重命名的临时信号。
- 组合 BEIR 和物化后的 `pipeline::Program` 共用 Lowerer 及单一 `emitSystemVerilogImpl` 工具调用路径，生成 HW/Comb/Seq；保留 BEOPT 确定的运算位宽，避免二次范围收窄丢失进位。组合优化之后执行 `--lower-seq-compreg-ce --lower-seq-to-sv --lower-comb --canonicalize --cse --hw-legalize-modules --prettify-verilog --export-verilog`。
- 寄存器 Q 预先登记，Seq 时序边界不按组合 Assign 展开；数组寄存器逐元素生成，Lookup/Assign 通过统一数组 SSA 解析访问 Q。控制端口显式收集并参加绑定／数组包装，支持同步复位、宽位初值和 valid 使能。
- 支持标量组合运算、首真优先 Case、Aggregate-backed signal Lookup、动态位/片选择和动态位/片写入；module-body 端口绑定按 row-major 还原全部数组维度（包括单元素数组）；动态操作被 lower 为明确的组合选择网络。
- `--circt` / `CompileOptions::use_circt` 显式启用。CIRCT 缺失、IR 不支持或优化失败均为编译错误，不回退 native emitter；非 release 调用保留输入 MLIR、导出输出和 stderr 以供诊断。
- RTL emission 将全常量 Aggregate 的 Lookup/ArrayAccess 输出为组合 case 查表函数；按元素类型、表长及规范化常量位值建立哈希索引，以完整比较处理哈希冲突，同一模块内相同表复用函数；可追踪赋值及无符号宽度转换链，省略不再被使用的数组，运行时表项保持数组读取。


### `src/backend/beopt_slices.hpp`
- 常量传播后，将范围合法的常量索引 DynamicSlice/DynamicWriteSlice 静态化；静态 WriteSlice 保留范围元数据，交给 bit-range update pass 收集整条更新链。
- 由 width 优化开关控制；未知或越界索引保留原操作。

### `src/backend/beopt_bit_updates.hpp`
- `BitRangeUpdateCoalescingPass` 从输出侧收集单活跃用户的静态 WriteSlice 链，穿透同类型 Assign 别名，并按位区间生成一次扁平 Assign/Concat。
- 重叠区间使用最新写入值，空洞保留原值；共享中间结果、类型或范围不匹配时保守停止。默认最多收集 1024 次更新和 2048 个组合片段，硬上限分别为 4096 和 8192。
- 用户计数仅覆盖可观察输出可达图，避免已折叠、尚未 DCE 的死别名阻止合并；变换后使 value facts 失效。

### `src/backend/beopt_case_guards.hpp`
- 在主优化固定点之后，对 Case 条件建立带补边的共享布尔 DAG，并在保留的路径事实下进行 cofactor 化简；删除条件时不使用该条件本身作为证明前提。
- 将最多 16 位的常量相等/不等译码展开成精确位约束，穿透安全的 Assign/Slice/BitSelect/Trunc/扩展边界，使不同状态译码能裁掉包含数据计算的前序排除条件；其他数据运算保守作为原子；完整位译码在输出时重新合并为单个等值比较。
- 对原生有序 Case 使用原始条件构建平衡前缀 OR，显式排除更早命中的分支；对已经互斥的分支，通过路径化简消除冗余屏蔽。负向路径事实也重建为共享的平衡 OR 前缀加取反。
- 化简保持精确语义及分支互斥，采用有界结构证明（不承诺任意布尔函数的全局最小式）；最终只做代数、CSE、Assign、DCE 清理，避免重新串行化控制前缀。

### `src/backend/beopt_structure.hpp`
- `parallelizeExclusiveMuxes` 遍历等宽 Ite 的 true/false 两臂，收集完整路径谓词并转换为一个有序 Case，保留显式默认值。叶路径在分叉处包含相反条件，结构性保证互斥并保留原优先级语义；共享节点和 signed-view 边界保持为叶子。默认最多 1024 个分叉（硬上限 4096），超限候选不修改。
- `balanceAssociativeTrees` 支持等宽无 signed-view 的 AND/OR/XOR/模加法；默认最多 1024 叶（硬上限 4096），只展开单用户同类节点，不穿越截断/扩展。按到达时间优先合并早到输入，且仅在估计延迟严格下降时重构。
- 两个 pass 按可观察输出遍历活跃图，修改后使 value facts 失效。
