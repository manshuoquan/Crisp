# C：分配与长稳门禁（2026-11-29）

> 版本：**rev.3（远端 CI 全绿，DEPLOYED_OK）**
> 基线：P3 GPU CI `docs/quality/02` 已推送；RHI7 `docs/ui/15` `DEPLOYED_OK`。
> 目标：把“热路径零堆分配”和“格式切换长稳”固化为可重复的测试门禁，
> 不引入 benchmark 二进制、不设置依赖机器速度的耗时阈值。
> 该约束限定 **CI 门禁**；按需构建的本地 vs Qt 微基准与确定性计数门禁见
> `docs/quality/04-vs-qt-microbench-and-regression-gate.md`（默认构建不启用）。

---

## 1. 范围

1. Null 后端：新增 `rhi7_null_hot_frame_path_does_not_allocate`，在
   `beginFrame / uploadVertices / draw / endFrame` 稳态路径上交替使用
   `kRgba8Unorm` 与 `kRgba8UnormSrgb` 目标，验证分配计数增量为 0。
2. Ref 后端：新增 `rhi7_ref_srgb_hot_frame_path_does_not_allocate`，覆盖
   `encodePremultiplied()` 的 sRGB 编码路径；并断言最终字节来自 D1 黄金表。
3. 长稳：新增 `rhi7_ref_long_run_format_toggle_is_stable`，连续 256 次交替
   切换 UNORM / sRGB 目标，验证零分配、format 钩子状态不漂移、像素仍正确。
4. 复用既有 `quality.yml` 的 `--repeat until-fail:5`（覆盖 `rhi_tests`），
   不新增 CTest target，不把平台相关 GPU 目标拉进 Linux CI。

## 2. 边界

- 分配锚点 `rhi_alloc_tracking.cpp` 只统计 `operator new(std::size_t)`；
  本轮测试路径保持在该锚点覆盖范围内，不扩展全局 operator。
- 所有用例先 warm-up 再取分配基线；资源创建在测量区外完成。
- 性能计时仅作后续基线储备，本轮不引入耗时断言，避免 CI 抖动导致假失败。

## 3. 验收标准

1. `rhi_tests` 全绿且用例数从 71 增至 74。
2. `ctest` 全量 18/18；`ctest --repeat until-fail:5 -R '^rhi_tests$'` 全绿。
3. 新增断言能捕获 sRGB 编码路径上的意外分配（测试代码审计复核）。
4. 回写 `docs/status.md` 与 `README.md` 的测试计数与质量说明。

---

## 4. 实现回写（2026-11-29）

1. `tests/rhi/test_rhi_device_null.cpp` 与 `test_rhi_device_ref.cpp` 引入
   `rhi_alloc_tracking.h`，新增三个用例，全部遵守 warm-up → before → loop →
   after → `EXPECT_EQ(after - before, 0u)` 模式。
2. 本地验证：`rhi_tests` 74/74；全量 `ctest` 18/18；`rhi_tests` 连续
   5 次 `--repeat until-fail:5` 全绿。
3. `061d42a` 的 Quality #20 曾因无关的 `clang / Debug` `thread_tests` 抖动失败；
   按 `docs/threading/04` rev.7 修复后，`5c47074` 上 CI #22
   （run `46233802694`）、Portable #22（run `46233802695`）、Quality #22
   （run `46233802730`）全部 SUCCESS，C 的 repeat job 亦全绿。

---

DEPLOYED_OK
