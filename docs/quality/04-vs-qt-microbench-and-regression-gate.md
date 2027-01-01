# D：vs Qt 微基准与确定性回归门禁（2026-01-01）

> 版本：**rev.1（本地验证通过）**
> 基线：`docs/quality/03`（分配与长稳门禁）已 `DEPLOYED_OK`；P2 #9 单线程分发视图已落地（`67ab9d4`）。
> 目标：评估 `docs/quality/03` 的「不引入 benchmark 二进制 / 不设置依赖机器速度的耗时阈值」约束，
> 并给出可复现的 vs Qt 对照基准与机器无关的确定性回归门禁。

---

## 1. 约束评估与决定

`docs/quality/03` 的约束继续成立，并划分为两条互不混淆的轨道：

1. **CI 门禁只允许确定性计数（机器无关）**：分配次数、payload 拷贝/移动次数、
   回调调用次数、trace 记录数、COW 快照指针与版本号等。这些量在任何机器、
   任何负载下都应精确相等，失败即真实回归。
2. **vs Qt 微基准仅本地/按需运行**：不注册 CTest、不进 CI 门禁、不做任何
   耗时断言；只有「调用次数精确匹配」作为确定性 PASS/FAIL 条件，耗时中位数
   仅打印供人工对照。

因此不改变默认构建与 CI 配置：新增 `CRISP_BUILD_BENCHMARKS` 选项，默认 `OFF`。

## 2. 范围

1. 确定性回归门禁：新增 `tests/event/test_perf_gate.cpp`（编入 `event_tests`）：
   - `perf_gate_send_deterministic_work_budget`
   - `perf_gate_broadcast_deterministic_work_budget`
   - 断言：热路径 `operator new` 计数增量为 0（复用 `test_allocation.cpp` 的共享
     计数器）、payload 拷贝/移动次数为 0、handler/observer 调用次数精确、
     trace 记录数精确、分发不触发 COW 重新发布（`tables()` 指针与 `version`
     不变）。
2. 可选 vs Qt 微基准：新增 `bench/bench_event_vs_qt.cpp` 与 `bench/CMakeLists.txt`：
   - `CMake` 选项 `CRISP_BUILD_BENCHMARKS`（默认 `OFF`），仅在 `Qt6_FOUND` 时
     构建 `bench_event_vs_qt`；不调用 `add_test`。
   - 对照项：
     - `send (1 receiver)`：CRISP `CtDispatcher::send` vs Qt
       `QCoreApplication::sendEvent` 到单个 `QObject`；
     - `broadcast (4 receivers)`：CRISP `CtDispatcher::broadcast` vs Qt
       `QCoreApplication::sendEvent` 到 4 个 `QObject`。
   - 配对轮次打印 `ns/op` 中位数与 `crisp/qt` 比值；唯一退出码判定是调用次数
     精确匹配（确定性）。
3. `docs/quality/03` 增加交叉引用，明确 CI 约束不变、本地基准归属 `04`。

## 3. 边界

- 不修改库热路径，不新增库端探针或计数器；确定性计数完全来自测试侧
  （payload 自计数、`operator new` 覆盖、既有 `tables()`/`trace()` 可观测面）。
- 微基准的 Qt 侧使用 `QObject::event()` 重写，不引入 `Q_OBJECT`/moc
  （遵守「无构建期代码生成」原则）。
- 不修改任何 GitHub Actions workflow，不新增 CTest target，不引入耗时阈值。

## 4. 验收标准

1. `event_tests` 全绿（含 2 个新门禁用例）。
2. 默认配置（`CRISP_BUILD_BENCHMARKS=OFF`）全量 `ctest` 21/21 全绿，且不构建
   `bench_event_vs_qt`。
3. `-DCRISP_BUILD_BENCHMARKS=ON` 时本地构建并运行 `bench_event_vs_qt`，打印配对
   中位数与 `deterministic invocation-count check: PASS`，退出码 0。
4. 回写 `docs/status.md` §8.1 与 `README.md`（文档索引 / 质量说明 / 选项说明）。

## 5. 实现回写（2026-01-01）

1. 新增 `tests/event/test_perf_gate.cpp` 并在 `tests/event/CMakeLists.txt` 编入
   `event_tests`：覆盖 `send` 与 `broadcast` 的零分配、零 payload 拷贝/移动、
   回调与 trace 精确计数、快照指针/版本不变。
2. 新增 `bench/bench_event_vs_qt.cpp` / `bench/CMakeLists.txt`，根 CMake 增加
   `CRISP_BUILD_BENCHMARKS`（默认 OFF）门控；微基准不注册 CTest。
3. 本地验证（Windows MinGW 8.1 / 32 位 Release，Qt 6.2.4）：
   - `event_tests` 72/72 全绿（原 70 + 2 个新门禁）；
   - `bench_event_vs_qt.exe` 输出
     `[bench] send (1 receiver) crisp=314.8 ns/op qt=123.1 ns/op` 与
     `[bench] broadcast (4 receivers) crisp=894.4 ns/op qt=495.3 ns/op`，
     `deterministic invocation-count check: PASS`，退出码 0（数值仅作本地参考，
     不构成性能承诺）；
   - 默认配置全量 `ctest` 21/21 全绿。
