# Wayland EGL present: CI setup decision record

Saved after 14 environment-debugging commits on 2026-12-20 (`f9e5003`..`8c07b85`)
for the `linux-gl-wayland-present` job in `.github/workflows/portable.yml`.
Goal: never repeat those 14 trials. Use `ci/wayland_egl_setup.sh` as the single
reusable setup snippet.

## Root cause

Mesa's `EGL_PLATFORM=wayland` backend needs a GBM device to satisfy
`eglInitialize()`. Creating that GBM device requires a DRM/KMS render node
(`/dev/dri/renderD*`) plus a compositor that exposes the legacy `wl_drm`
global (Weston `drm-backend.so` on a KMS card, e.g. `vkms`).

On GitHub-hosted `ubuntu-24.04` runners:

- `/dev/dri` contains only `card0` (`driver=simple-framebuffer`) and `card1`;
  there is **no `renderD*` node**.
- `modprobe vkms` / `modprobe vgem` do not create a usable KMS render node.
- Headless Weston (`--backend=headless --renderer=gl`) exposes
  `zwp_linux_dmabuf_v1` and `wl_compositor`, but **no `wl_drm`**.
- Mesa logs `EGL user error 0x3001 (EGL_NOT_INITIALIZED)` +
  `DRI2: failed to create gbm device`, then falls back to surfaceless swrast
  without DRM. `CtGlPlatformEgl::supportsSurfaces()` is false,
  `attachSurface()` fails, and `rhi_gl_wayland_present_tests` segfaults.

Therefore a **real** Wayland GL window-present test cannot pass on
GitHub-hosted runners. It is an environment limitation, not a code defect.

## What to use instead

Run `linux-gl-wayland-present` on a self-hosted runner (or VM/container with
`--device /dev/dri` and `vkms` loaded) where:

1. `/sys/class/drm/card*/device/uevent` reports `DRIVER=vkms` and
   `/dev/dri/renderD*` exists;
2. Weston starts with `--backend=drm-backend.so --renderer=gl --device=<card>`;
3. `wayland-info` lists `wl_drm`;
4. `EGL_PLATFORM=wayland eglinfo` initializes without `EGL_NOT_INITIALIZED`.

`ci/wayland_egl_setup.sh` checks all four and emits `::notice::` / `::error::`
diagnostics so a failure is attributable in one CI run.

## Ruled out (do not retry these)

| Attempt | Commits | Result |
|---------|---------|--------|
| Weston GL renderer / ubuntu-24.04 | `f9e5003`, `848eabc` | Weston up on headless GL, no `wl_drm` |
| `eglGetDisplay` fallback in EGL TU | `0b2d04f` | Still `0x3001` |
| `MESA_LOADER_DRIVER_OVERRIDE=llvmpipe`/`kms_swrast`, no override | `672207c`, `d59a5ba`, `fdbd887` | gbm device still fails |
| `modprobe vgem` render node | `e118d67`, `7a26b42` | No KMS card, no `wl_drm` |
| `modprobe vkms` + drm-backend on vkms card | `ad2770f` | `vkms card: none` on GH runner |
| Enumerate all `/sys/class/drm/card*` for drm-backend | `8c07b85` | Regression: tried `simple-framebuffer`, Weston failed to start; reverted |

## Local verification note

All local build trees (`build`, `build-b1`, `build-asan`, `build-debug`) use
`CRISP_UI_WAYLAND=OFF`; `rhi_gl_wayland_present_tests` is registered only when
`CRISP_UI_WAYLAND=ON`, so local 21/21 ctest never covered it. GitHub Actions is
the only environment that has actually run this target.
