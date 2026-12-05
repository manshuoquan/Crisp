# CRISP P2：质量硬化与 CI 矩阵规范

> 版本：**rev.2**（rev.1 架构审查 PASS；实现审计发现 sanitizer 环境变量无效，rev.2 修正并加硬校验）
> 基线：P1 `docs/portability/01-non-win32-host-architecture.md` 已 `DEPLOYED_OK`；
> 当前本地 Windows `ctest 18/18`，`thread_tests 58`。
> 目标：把已落地的跨平台能力持续化，并用 sanitizer / 多配置 CI / 重复测试捕获回归。
> 状态：架构审查 rev.2 PASS；实现/审计/审查闭合，GitHub Actions CI/Portable/Quality
> 三个 workflow 在 `8c7724c` 全绿，**DEPLOYED_OK**；后续 GPU 实机覆盖见
> `docs/quality/02-p3-gpu-ci-coverage.md`。

---

## 0. 背景与问题

P1 让 Linux headless 可以配置、构建、运行核心测试与 Qt 侧 dual-run，但存在三类残余风险：

1. **Linux CI 结果尚未本地可验证**：P1 只交付 workflow，真实结果需 GitHub Actions 日志确认。
2. **并发/内存缺陷覆盖不足**：MT4 work-stealing、`CtPromise<T>`、事件 COW 分发表都以手写测试为主，缺少 sanitizer 验证。
3. **配置单一**：当前只有 Windows MinGW 默认配置和 Linux 单配置 Debug/Release 未固定；编译期常量或 NDEBUG 行为差异可能漏检。

P2 只做质量硬化，不新增业务功能，不更改 RHI/事件/线程的公开 API。

---

## 1. 原则

1. **功能冻结**：P2 不引入新里程碑特性；若修复缺陷，必须附回归用例。
2. **分层验证**：普通 CI 保证功能；sanitizer job 保证内存/UB；repeat job 抓偶发；严格告警 job 抓代码质量。
3. **可判定失败**：任何 job 失败必须能定位到具体 target/测试；不用 skip 掩盖配置错误。
4. **Windows 主线不回归**：现有 Windows `ctest 18/18` 必须保持全绿。
5. **不引入新依赖**：仅使用 GCC/Clang/CTest/CMake 已有能力；不引入 lcov/catch 等外部框架。

---

## 2. 范围矩阵

| 轨道 | 内容 | 平台 | 是否必需 |
|------|------|------|----------|
| T0 | 确认 P1 `Portable` job 真实通过 | ubuntu-22.04 | 必需 |
| T1 | ASan + UBSan core 测试 | ubuntu-22.04 | 必需 |
| T2 | Debug / Release 双配置矩阵 | ubuntu-22.04 | 必需 |
| T3 | GCC / Clang 双编译器矩阵 | ubuntu-22.04 | 必需 |
| T4 | 重复运行核心并发测试 | ubuntu-22.04 | 必需 |
| T5 | `-Werror` 严格告警 | ubuntu-22.04 | 可选 / 视噪声决定 |
| T6 | Windows CI（MSYS2 MINGW64）：core-only job + P3 独立 GPU job；本地 MinGW 全量回归 | windows-latest / 本地 MinGW 8.1 | 必需 |
| T7 | TSan | Linux | 可选 / 单独评估 |

> T1 只覆盖 `event_tests` / `thread_tests` / `ui_tests` / `rhi_tests` /
> `ui6_builder_tests` / `ui6_golden_tests`。Qt/dual 目标暂不纳入 sanitizer，
> 避免第三方 Qt 内部噪声掩盖项目缺陷。

---

## 3. 设计裁决

### D1：CI job 结构

保留 `.github/workflows/portable.yml` 的常规 job；新增独立 workflow
`.github/workflows/quality.yml`：

- 触发：`on: push(branches: [main, master])` + `pull_request`。
- 并发：按 workflow + ref 分组，`cancel-in-progress: true`，避免 force-push/PR 同步重复占 runner。
- 依赖：三个 job 都先执行 `sudo apt-get update && sudo apt-get install -y
  cmake ninja-build g++ clang qt6-base-dev`。
- 每个 job 使用独立构建目录（`build-sanitize` / `build-matrix-${{ compiler }}-${{
  build_type }}` / `build-repeat`），避免 artifacts 相互污染。

三个 job 的核心命令：

```text
# sanitizers
cmake -S . -B build-sanitize -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF
grep -q 'fsanitize' build-sanitize/CMakeCache.txt
cmake --build build-sanitize --parallel 2
ctest --test-dir build-sanitize --output-on-failure \
  -R '^(event_tests|thread_tests|ui_tests|rhi_tests|ui6_builder_tests|ui6_golden_tests)$'

# matrix (4 combinations)
CC/CXX = gcc/g++ or clang/clang++
cmake -S . -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=<Debug|Release> \
  -DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF
cmake --build <dir> --parallel 2
ctest --test-dir <dir> --output-on-failure

# repeat
cmake -S . -B build-repeat -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF
cmake --build build-repeat --parallel 2
ctest --test-dir build-repeat --output-on-failure \
  --repeat until-fail:5 --no-tests=error \
  -R '^(event_tests|thread_tests|rhi_tests|dual_run_qt|dual_run_bridge|dual_compare)$'
```

三个 job 互不影响；任一失败即整体失败。

### D2：Sanitizer 参数

sanitizer job 在 **configure 之前**通过 GitHub Actions `env:` 注入。CMake 读取的是
`CXXFLAGS` → `CMAKE_CXX_FLAGS_INIT`、`LDFLAGS` → `CMAKE_EXE_LINKER_FLAGS_INIT`；
`CMAKE_CXX_FLAGS` 同名环境变量不会被当作 cache 初值（审计 MUST 修正）：

```yaml
env:
  CXXFLAGS: "-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"
  LDFLAGS: "-fsanitize=address,undefined"
  ASAN_OPTIONS: "detect_leaks=1:halt_on_error=1"
  UBSAN_OPTIONS: "halt_on_error=1:print_stacktrace=1"
```

`grep -q 'fsanitize' build-sanitize/CMakeCache.txt` 作为硬校验，防止 flags 未生效造成假绿。
不修改项目源码/CMake 默认配置，避免污染 Windows/MinGW 主线。第二个及后续 configure
不得复用已缓存的无 sanitizer build dir。

### D3：矩阵维度

矩阵维度固定为：

```yaml
compiler: [gcc, clang]
build_type: [Debug, Release]
```

- `gcc` 使用 `gcc`/`g++`；`clang` 使用 `clang`/`clang++`。
- 两个配置均传 `-DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF`。
- Qt offscreen 仍由 P1 生成的 `CTestCustom.cmake` 提供。

### D4：重复测试

重复运行覆盖并发/分配敏感目标 `event_tests`、`thread_tests`、`rhi_tests`，以及
Qt 双跑三目标 `dual_run_qt` / `dual_run_bridge` / `dual_compare`（C2 修订：
Linux GL job 曾出现 `dual_run_qt` 墙钟抖动，已改同步 `QTimerEvent` 并加入重复门禁）。
UI 与生成器测试是确定性的，不重复，避免浪费 CI 时间。
使用 CTest 内建 `--repeat until-fail:5`；该模式自 CMake 3.17 起可用，ubuntu-22.04
自带 3.22，job 中输出 `cmake --version` 作为证据。不再实现 shell 回退。

### D5：严格告警

先在本地/单次 CI 采集 `-Wall -Wextra -Wpedantic -Werror` 结果。若第三方 Qt 头产生
不可控告警，则只对项目源码启用（`CMAKE_CXX_FLAGS` 对 target 级别精细化需改 CMake，
本版不做），将该轨道降级为 P2.1。本版不把 T5 设为阻塞门。

### D6：Windows 回归

区分三条独立回归线：

- **Windows core-only CI**：`.github/workflows/ci.yml` 的 `build` job 在
  `windows-latest` 上通过 `msys2/setup-msys2` 建立 MINGW64 环境，使用 Ninja +
  `g++`，显式关闭 Qt 探测 (`CMAKE_DISABLE_FIND_PACKAGE_Qt6=ON`) 与两个
  `CRISP_RHI_*` 选项，只做核心测试补充回归。默认生成器/MSVC 与 Qt-on/MINGW64
  前几轮均失败，故 build job 保持最小工具链面。
- **Windows GPU CI（P3）**：同一 workflow 的 `gpu-d3d11` / `gpu-opengl` job 分别
  打开单个 `CRISP_RHI_*` 选项，构建并运行对应 GPU 目标（77-skip 仍允许），
  详见 `docs/quality/02-p3-gpu-ci-coverage.md`。
- **本地 MinGW 8.1**：按 `README.md` 的 `MinGW Makefiles` 命令执行 `ctest 18/18`；
  这是项目 AGENTS.md 指定的主工具链回归，GPU-on 全量同样在本地执行。

任一 Windows 回归失败均视为 P2 阻塞。

补充（2026-11-29）：Quality #20 的 `clang / Debug` 矩阵曾因 `thread_tests`
时序抖动失败（`globalPopCalls` 对照与任务内 `steals>0` 轮询）。本轮已按
`docs/threading/04` rev.7 改为 gate 确定化 + 主线程终态汇合；本地 Release/Debug
各连续 20 次 `thread_tests` 全绿，`5c47074` 上 CI/Portable/Quality #22 全绿。

### D7：TSan 边界

TSan 对 Qt/OpenGL/Winpthread 兼容噪声较多，且当前主线在 Windows 使用 MinGW 8.1。
P2 只做可行性评估，不纳入必需 job。若未来 MT5 调度改造需要，再单独立项。

---

## 4. 施工清单

| 阶段 | 文件 | 内容 |
|------|------|------|
| B1 | `.github/workflows/quality.yml` | 新增 sanitizers / matrix / repeat 三个 job |
| B1a | `ci/ci_step.sh` | 包装 Configure/Build/Test，失败时把日志尾部写成 `::error::` 注解，便于匿名读取失败细节 |
| B2 | `docs/quality/01-p2-quality-hardening.md` | 本规范，回写审查状态 |
| B3 | `docs/status.md` | 新增 P2 路线状态 |
| B4 | `README.md` | 补质量 CI 说明与 badge（可选） |
| B5 | 回归用例（如有） | 仅在 sanitizer/重复测试发现真实缺陷时新增 |

流程：**架构审查 → 编码（CI YAML）→ 审计 → 审查 → 观察 CI 结果 → 文档回写**。

---

## 5. 验收判据

| ID | 判据 |
|----|------|
| V1 | P1 `Portable` job 在 GitHub Actions 显示成功 |
| V2 | `quality.yml` 三个 job 均可触发且成功 |
| V3 | sanitizer job 对 core 测试无 ASan/UBSan 报告 |
| V4 | 4 个 matrix 组合均 `ctest` 全绿 |
| V5 | repeat job 连续 5 次无 flaky |
| V6 | Windows 本地 `ctest 18/18` 保持全绿 |
| V7 | 无新增 Qt/RHI 平台依赖 |

本地证据：Windows 重新 configure/build 后 Release `ctest` **18/18**、Debug `ctest`
**18/18**，`thread_tests` **58**（Debug 重复 10 次稳定）。Debug 的 4 个 affinity 用例为
`NDEBUG` 占位（Debug 下裸 `assert` 会 abort，项目禁用 mock/death-test 框架），
Release 覆盖降级路径；Debug 18/18 不可解读为这些契约的双份覆盖。
CI 证据：提交 `8c7724c` 上 `CI#11`（2m57s）、`Portable#11`（5m46s）、
`Quality#11`（14m22s）三个 workflow 均 `completed successfully`；本环境为 Windows，
ubuntu job 由 GitHub Actions 执行，结果以 Actions 日志为准。
修复链：MSVC 默认生成器 → MSYS2 MINGW64；Debug `assert` 用例 → `NDEBUG` 守卫；
缺失 `<stdexcept>` / `<climits>` → 显式 include；ASan `alloc-dealloc-mismatch`
→ RHI core 工厂改用 `make_unique` + noexcept guard。

---

## 6. 风险与缓解

| 风险 | 缓解 |
|------|------|
| CI 环境 Qt6 版本差异导致 dual-run 失败 | 沿用 P1 口径：Qt 侧 dual-run 必须跑；若失败按真实缺陷处理，不降级跳过 |
| ASan 与 MinGW/Windows 不兼容 | sanitizer 只在 Linux GCC job 启用，Windows 不改 |
| Clang 对 `-Wall -Wextra` 告警不同 | 矩阵只要求构建和 `ctest` 通过，不启用 `-Werror` |
| 重复测试放大运行时间 | 只重复 3 个并发敏感目标 + 3 个 Qt 双跑目标，最多 5 次；双跑已无墙钟依赖 |
| 第三方 Qt 误报 | sanitizer 不含 Qt/dual 目标 |

---

DEPLOYED_OK
