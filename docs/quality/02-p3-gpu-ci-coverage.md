# P3：GPU CI 实机覆盖（2026-11-28）

> 版本：**rev.2（远端 CI 全绿，DEPLOYED_OK）**
> 背景：RHI7 的 T4/T5 逐像素对照在本地 MinGW 8.1 全绿，但既有
> `.github/workflows/ci.yml` 的 `build` job 关闭了两个 `CRISP_RHI_*` 选项，
> GPU 目标既不被构建也不被注册；`portable.yml` / `quality.yml` 同样关闭 GPU。
> 目标：把 GPU 后端纳入远端 CI，同时保留“无设备时 77-skip、有设备时失败优先”的契约，
> 不把 core-only `build` job 重新暴露给历史工具链回归。

---

## 1. 范围

1. 保留现有 `build` job 不变（core-only，最小工具链面）。
2. 新增两个独立 job，均使用 `windows-latest` + MSYS2 MINGW64 + Ninja + `g++`，
   均显式 `CMAKE_DISABLE_FIND_PACKAGE_Qt6=ON`：
   - `gpu-d3d11`：`CRISP_RHI_D3D11=ON` / `CRISP_RHI_OPENGL=OFF`，
     构建并运行 `rhi_d3d11_tests`（覆盖 D3D11 G1 / G1-sRGB / staging 格式失效）。
   - `gpu-opengl`：`CRISP_RHI_D3D11=OFF` / `CRISP_RHI_OPENGL=ON`，
     构建并运行 `rhi_gl_tests` 与 `rhi_gl_present_tests`（覆盖 GL G1 / G1-sRGB /
     窗口 present 与 1-v 镜像）。
3. `ci/ci_step.sh` 在命令成功时解析 CTest 的 `***Skipped` 行，以
   `::notice::` 输出跳过目标名，避免无设备 runner “静默全绿”。

## 2. 边界与契约

- D3D11 设备创建保留 HARDWARE → WARP 回退；runner 无适配器时由 WARP 提供真实覆盖，
  仍按既有 `SKIP_RETURN_CODE 77` 处理。
- OpenGL 依赖桌面会话与 GL 3.3 驱动；GitHub hosted runner 可能不具备，届时允许
  77-skip，但构建与注册必须成功，跳过目标由 `::notice::` 明示。它是已知覆盖限制，
  不视为失败；需要真实覆盖时应改用自托管 runner 或软件 GL。
- 每个 GPU job 在 Build 前检查 `CTestTestfile.cmake` 中是否注册了目标测试；
  缺失即失败，防止拼写错误或选项漂移导致“零测试通过”。
- 不启用 Qt，不引入新依赖，不修改 `portable.yml` / `quality.yml` 的 GPU 开关。

## 3. 验收标准

1. 本地等价验证：分别以 `CRISP_RHI_D3D11=ON/OFF` + `CRISP_RHI_OPENGL=OFF/ON`
   配置、构建并运行对应 ctest 目标，全部通过；本地全量（Qt+GPU）仍 18/18。
   core-only CI job 只做核心回归，不以 18/18 为验收数。
2. `ci/ci_step.sh` 能对模拟的 `***Skipped` 输出发出 `::notice::`，且失败路径的
   `::error::` 注解保持原样。
3. workflow 无语法错误，新增 job 名称与目标测试注册检查可见。
4. 回写 `docs/quality/01`、README 与 `docs/status.md` 的 CI 说明。

---

## 4. 实现回写（2026-11-28）

1. `.github/workflows/ci.yml` 保留 `build` job 不变，新增 `gpu-d3d11` 与
   `gpu-opengl` 两个独立 job；均带目标注册检查，避免零测试通过。
2. `ci/ci_step.sh` 在成功路径输出 `::notice::` 跳过目标，失败路径 `::error::`
   注解保持原样。
3. 本地等价验证：`CRISP_RHI_D3D11=ON/OPENGL=OFF` 与 `D3D11=OFF/OPENGL=ON`
   分别配置、构建并运行目标 ctest，结果分别为 `rhi_d3d11_tests` 1/1、
   `rhi_gl_tests` + `rhi_gl_present_tests` 2/2 全通过；本地全量仍 18/18。
4. `ci_step.sh` 的 `::notice::` 只在 `Test` / `Repeat` 标签下触发，已用模拟
   跳过输出验证；失败路径 `::error::` 与退出码保持不变。
5. 远端 CI（`be66fd9`）三个 workflow 全部 SUCCESS：
   CI #19（run `46140700006`）、Portable #19（run `46140700032`）、
   Quality #19（run `46140700070`）。本轮未改动 `portable.yml` /
   `quality.yml` 的 GPU 开关。

---

DEPLOYED_OK
