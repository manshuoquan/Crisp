# Wayland EGL present: CI setup decision record

Consolidated diagnosis for the `linux-gl-wayland-present` job in
`.github/workflows/portable.yml`. Use `ci/wayland_egl_setup.sh` as the single
reusable setup snippet. Goal: never repeat the environment-debugging trials.

## Resolved environment steps (GitHub-hosted ubuntu-24.04, kernel 7.0.0-1020-azure)

The following were real blockers and are now fixed in the reusable snippet:

1. Missing kernel modules: install `linux-modules-extra-$(uname -r)` with
   fallback `linux-modules-extra-azure`, then `modprobe vkms`.
2. `libseat` had no seat daemon: install and start `seatd -n -b /run/seatd.sock`
   before Weston. `sudo weston` alone cannot satisfy `libseat`; without seatd
   every drm-backend attempt dies at `seatd.c:64`. With seatd, Weston logs
   `[libseat/backend/seatd.c:212] Enabling seat` and
   `libseat: session control granted`.
3. Weston's DRM device option is `--drm-device=CARD`, not `--device=CARD`.
4. `sudo` resets `XDG_RUNTIME_DIR`; pass it via `sudo env XDG_RUNTIME_DIR=...`
   so Weston creates its socket where the readiness probe and clients look.
5. Under `set -o pipefail`, `printf ... | grep -q` can fail via SIGPIPE and
   invert the EGL gate. Use here-strings (`grep -q ... <<< "$out"`) so
   `EGL_NOT_INITIALIZED` truly fails setup.

With these fixed, Weston starts on the GL renderer via
`--backend=drm-backend.so --renderer=gl --drm-device=card0 --shell=kiosk`
under sudo, and `wayland-info` reports
`wl_compositor wl_seat zwp_linux_dmabuf_v1`.

## Remaining host capability wall

Mesa's `EGL_PLATFORM=wayland` backend (`dri2_initialize_wayland_dmabuf`) needs
a DRM **render node** (`/dev/dri/renderD*`) to create a GBM device via
`gbm_create_device()`. Modern Weston (13.x) no longer advertises the legacy
`wl_drm` global, so Mesa cannot obtain the compositor's `/dev/dri/card*` device
name from the protocol. On this GitHub-hosted kernel:

- `vkms` is the only KMS-capable virtual driver (card0, 2 outputs) but it
  creates **no `renderD*` node** (`render=[none]` after removing `vgem`).
- `vgem` creates `renderD128` but is not a KMS/GBM-capable driver
  (`ERROR: DRM device 'card2' is not a KMS device`), so `gbm_create_device()`
  fails with `EGL user error 0x3001 (EGL_NOT_INITIALIZED) ... DRI2: failed to
  create gbm device`, followed by `0x3009 (EGL_BAD_MATCH) in eglCreateContext`.

Thus no DRM device on the runner is simultaneously KMS-capable (for Weston
drm-backend / Wayland present) and exposes a GBM-capable render node (for Mesa
Wayland EGL clients). This is an environment limitation, not a code defect.
The `--no-tests=error` and no-`***Skipped` gates are intentionally kept strict;
do not relax them in the workflow.

## Adopted solution: self-hosted runner

`linux-gl-wayland-present` in `.github/workflows/portable.yml` now targets
`runs-on: [self-hosted, linux, x64, crisp-wayland-gbm]`, so it is no longer
scheduled on GitHub-hosted runners. Register a Linux runner with the
`crisp-wayland-gbm` label where:

1. `/dev/dri/renderD*` belongs to a KMS/GBM-capable driver
   (e.g. a real GPU with `kms_swrast`, or `vkms` with `DRIVER_RENDER`);
2. `seatd` is running (the snippet starts it if absent) and `sudo` is available
   for DRM master / socket permissions;
3. Weston starts with `--backend=drm-backend.so --renderer=gl --drm-device=<card>`
   (headless GL fallback also works once a GBM-capable renderD node exists);
4. `EGL_PLATFORM=wayland eglinfo` initializes without `EGL_NOT_INITIALIZED`.

Kernel virtual-module bring-up (`linux-modules-extra` + `modprobe vkms` +
`rmmod vgem`) runs only when no `/dev/dri/renderD*` node is present, so a
real-GPU host is left untouched. All other 15 jobs remain on GitHub-hosted
runners. The `--no-tests=error` and no-`***Skipped` gates are unchanged.

`ci/wayland_egl_setup.sh` checks these conditions and emits `::notice::` /
`::error::` diagnostics so any failure is attributable in one CI run.

### Runner setup checklist

- Install `cmake ninja-build g++ libwayland-dev libxkbcommon-dev
  wayland-protocols libegl1-mesa-dev libgl1-mesa-dev libgl1-mesa-dri weston
  libegl1 libegl-mesa0 libgles2 libgbm1 libdrm2 libopengl0 libwayland-egl1
  libxkbcommon0 xkb-data mesa-utils wayland-utils seatd`, plus the kernel's
  DRM driver and `libgl1-mesa-dri` (provides `kms_swrast_dri.so`).
- Verify `EGL_PLATFORM=wayland LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe
  eglinfo` succeeds before registering the runner.
- The runner should be dedicated to CI: the snippet `chmod 666`s `/dev/dri/*`
  and starts a root-owned Weston on `$XDG_RUNTIME_DIR`.

### Registering the runner

In GitHub repo Settings → Actions → Runners → New self-hosted runner (Linux,
x64), run the downloaded `actions/runner` configurator with the required labels
(the registration token comes from that page):

```bash
./config.sh --url https://github.com/manshuoquan/Crisp \
  --token <RUNNER_TOKEN> --name crisp-gbm-1 \
  --labels crisp-wayland-gbm --unattended
sudo ./svc.sh install && sudo ./svc.sh start
```

The `--labels` value **adds** `crisp-wayland-gbm` to the default
`self-hosted,Linux,X64` labels, satisfying
`runs-on: [self-hosted, linux, x64, crisp-wayland-gbm]`. Do not edit
`portable.yml` to point at GitHub-hosted runners again; running the job without
a GBM-capable render node reproduces the `0x3001` failure documented above.

## Ruled out (do not retry these)

| Attempt | Commits | Result |
|---------|---------|--------|
| Workflow-only renderer/env changes | `f9e5003`, `848eabc` | Weston up on headless GL, no `wl_drm` |
| `eglGetDisplay` fallback in EGL TU | `0b2d04f` | Still `0x3001` |
| `MESA_LOADER_DRIVER_OVERRIDE=llvmpipe`/`kms_swrast`, none | `672207c`, `d59a5ba`, `fdbd887` | gbm device still fails |
| `modprobe vgem` render node | `e118d67`, `7a26b42`, `643f0e1` | renderD128 from vgem, not KMS, no GBM |
| `vkms` + drm-backend on vkms card | `ad2770f` | `vkms card: none` (no modules-extra) |
| Enumerate all `/sys/class/drm/card*` | `8c07b85` | Regression: tried `simple-framebuffer`; reverted |
| `sudo weston` drm-backend without seatd | `86bc66d` | `seatd.c:64`, no `/run/seatd.sock` |
| `--device=cardN` | `25099f4` | `fatal: unhandled option` (correct flag is `--drm-device`) |
| `vgem` removed so only `vkms` remains | `ec7b8d4` | `render=[none]`: vkms creates no render node |
| Symlink `/dev/dri/renderD128 -> card0` | `88f6318` | Ignored by libdrm's sysfs device enumeration |

## CI experiment workflow (branch/PR only)

The trial-and-error commits below (`f9e5003` ... `6263cba`) landed directly on
`main` over two days (12/20 and 12/26), polluting release history with attempts
that were later reverted or superseded. Going forward:

1. Do all CI infrastructure experiments on a dedicated branch / pull request,
   never on `main`. Iterate freely there and record each attempt in the
   "Ruled out" table above as diagnosis progresses.
2. Before merging, squash the PR into 1-2 conclusive commits with durable value:
   a working setup change (e.g. `build: run GL Wayland present on GBM-capable
   self-hosted runner`) plus, when a host capability wall remains, an explicit
   waiver / root-cause record commit. Use `git merge --squash` or GitHub's
   "Squash and merge" so the trial commits do not enter `main` history.
3. Keep the experiment log in the PR discussion and this decision record, not
   in `git log main`. `main` should read as a linear sequence of conclusions.
4. The existing 12/20 and 12/26 trial commits are already pushed and tagged
   under `v1.0`; they are left intact to avoid rewriting published history.

## Local verification note

All local build trees (`build`, `build-b1`, `build-asan`, `build-debug`) use
`CRISP_UI_WAYLAND=OFF`; `rhi_gl_wayland_present_tests` is registered only when
`CRISP_UI_WAYLAND=ON`, so local 21/21 ctest never covered it. GitHub Actions is
the only environment that has actually run this target.
