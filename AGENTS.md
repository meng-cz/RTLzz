# RTLzz 开发指南

RTLzz 把受限的 VUL 风格 C++ 编译为可综合的 SystemVerilog。以下命令均在 RTLzz 仓库根目录执行。先读 [README](README.md) 了解编译器接口，再按 [代码索引](index.ai.md) 定位阶段。输入语言边界见 [可综合语法子集](synthesis-able.md)。

## 代码入口

- `main/main.cpp` 提供 `predicate-expand` 命令行。`src/rtlzz.hpp` 定义公共 API，保持头文件只依赖标准库。`src/rtlzz.cpp` 负责校验参数、转换配置和返回结果。
- `src/pipelinev2/PipelineV2.cpp` 串联各阶段。按出错的最早阶段排查，保留诊断中的阶段名、源码位置和内联调用栈。
- S0 生产入口为 `src/s0clang18/s018bridge.cpp`。`src/s0ast/` 保留兼容构建器和共享 AST 支持。修改语言特性时用实际生产入口验证。
- S1–S7 依次完成 API 规范化、校验、语句化、CFG 构建、展开、内联和展平。`--format portmeta` 在 S7 后导出端口元数据。
- S8–S11 完成运算规范化、SSA、谓词化和 BEIR 降低。`src/backend/beopt.cpp` 组织组合优化，`pipeline*.cpp` 处理可选的流水线调度、算术拆分、复位和 valid。
- `src/backend/rtlgen.cpp` 发射原生 RTL，`circt_bridge.cpp` 通过 `circt-opt` 发射 RTL。两个后端共用调度结果。显式选择 CIRCT 时，保留失败诊断，禁止静默回退。

## 关键约束

- 硬件整数 `Int<N>` 按无符号位模式存储，按操作数视图解释符号。修改运算、折叠和位宽优化时检查混合符号、扩展与截断、进位、重叠位写入和未初始化读取。
- BEIR 改写经 `beir::MutableProgram` 维护驱动、使用边、调试来源和分析缓存。原地修改用 `editDriver`，需要追加临时节点时用 `editWithTemps`。插入前复制所需操作数，插入后按 ID 重新查找。死节点压缩后重新获取 ID 和快照。
- 读取更新后的值分析前调用 `ensureValueFacts()`。谓词证明为未知或超预算时保留原语义。重写、合并和拆分后检查 `origin_locs`，避免丢失可追踪的来源。
- `register_stages=N` 表示 N 道内部寄存器边界，外部寄存器在第 N+1 拍捕获。保持固定的 `port_stages`，对齐数据、条件和索引。验证复位、空泡和末尾排空，寄存器物化后不再运行组合优化。

## 构建与定位

使用 CMake 3.20+ 和 LLVM/Clang 18 开发包。编译器自身使用 C++17，输入默认按 C++20 解析。差分测试还需要 C++20 编译器、Python 3.10+ 和支持 `--timing` 的 Verilator 5，CIRCT 需要 `PATH` 中的 `circt-opt`。

```bash
cmake -S . -B build
cmake --build build --target predicate-expand beir-dag-test -j2
build/testv2/beir-dag-test
build/predicate-expand testv2/fixtures/int_misc.logic.cpp --top hls_main \
  --vullib third_party/vulsim/vullib --format beir -o build/int_misc.beir
python3 scripts/differential_rtl.py testv2/fixtures/int_misc.logic.cpp --top hls_main --cases 32 --edge-cases
```

用 `--beopt none` 对比关闭优化的结果。检查发射器时改用 `--format rtl` 和 `.sv` 输出路径，追加 `--circt` 复现另一后端。定位失败时保留调试文件，`--release` 会关闭 RTL 调试输出。

## 回归与新增用例

- 开发修改后运行 `bash regression.sh`。默认 lite 覆盖完整夹具的生成、端口核对和 lint，并抽取代表性设计进行差分仿真。
- 版本提交前运行 `bash regression.sh full`，覆盖双后端、各阶段测试、完整差分和流水线长序列。缺少 CIRCT 时可用 `--no-circt` 做本地原生检查，报告中注明未覆盖的后端。
- 用 `RTLZZ_JOBS=2` 限制并发。日志在 `build/regression/<level>/`，复制失败日志中的差分命令并加 `--keep` 保留临时文件。详见 [回归说明](scripts/README.md)。
- 阶段测试放在 `testv2/*.cpp` 或 `testv2/clang18/*.cpp`，目标名将文件名中的下划线换成连字符。阶段输入与负例放在 `testv2/unit_fixtures/`。
- 完整设计放在 `testv2/fixtures/**/*.logic.cpp`，使用 `void hls_main()` 和文件级端口 pragma。流水线用例放入 `pipeline_misc/`。小输入域穷举用例在 `scripts/regression.py` 的 `EXHAUSTIVE` 注册输入总数。

## 作为 VUL 子模块

主项目通过 CMake 链接 `predicate-expand-objects`。独立 CLI 和阶段测试需要在本目录配置构建。独立夹具使用 `third_party/vulsim/vullib/`，VUL 生成器使用主项目的运行库。修改头文件或 API 时核对两条路径。

主项目的 `../src/rtlzz_bridge.cpp` 传入端口绑定、调试选项和延迟模型，`../src/pipeline_config.cpp` 读取 `../config/pipeline-delays.json`。独立 RTLzz 直接接受 `CompileOptions`。涉及集成接口时，从本目录构建并验证上层生成器。

```bash
cmake -S .. -B ../build
cmake --build ../build --target vulrtlgen -j2
bash ../regression.sh
```
