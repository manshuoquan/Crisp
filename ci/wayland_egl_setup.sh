#!/usr/bin/env bash
# ci/wayland_egl_setup.sh - reusable headless Weston + Wayland EGL setup.
#
# Purpose (P0-3): consolidate the 14 environment-debugging commits (2026-12-20)
# into ONE reusable, self-diagnosing snippet. Source this file to call its
# functions, or run it directly to perform the full setup and preflight check.
#
# HARDWARE PRECONDITION (the root cause of all 14 failed CI attempts):
#   Mesa's EGL_PLATFORM=wayland backend calls eglInitialize() -> GBM device
#   creation, which REQUIRES a usable DRM/KMS render node (/dev/dri/renderD*)
#   and a compositor exposing `wl_drm` (Weston drm-backend.so on a KMS card
#   such as vkms). A headless Weston exposes only `zwp_linux_dmabuf_v1`, so
#   Mesa falls back to surfaceless swrast without a DRM fd, eglInitialize()
#   returns EGL_NOT_INITIALIZED (0x3001, "DRI2: failed to create gbm device"),
#   CtGlPlatformEgl::supportsSurfaces() becomes false, and window-present
#   tests fail and segfault.
#
#   GitHub-hosted ubuntu-24.04 runners have /dev/dri with only
#   card0 (driver=simple-framebuffer) + card1 and NO renderD* node, and
#   modprobe vkms/vgem does not create a KMS render node. Therefore a REAL
#   Wayland GL window-present test CANNOT pass on those runners. Use a
#   self-hosted runner (or VM/container with --device /dev/dri and vkms
#   loaded) whose /sys/class/drm/card*/device/uevent reports DRIVER=vkms
#   and which exposes /dev/dri/renderD*.
#
# Environment variables:
#   XDG_RUNTIME_DIR              (default /tmp/crisp-wayland-runtime)
#   WAYLAND_DISPLAY              (default crisp-wayland)
#   CRISP_WAYLAND_REQUIRE_DRM    (default 1; set 0 only for GL-compositor
#                                 bring-up diagnostics, NOT for present tests)
#
# Usage from a workflow step:
#   source ci/wayland_egl_setup.sh
#   crisp_wayland_probe
#   crisp_wayland_start_weston || { echo "::error::Weston EGL unavailable"; exit 1; }
#   crisp_wayland_verify_egl || { echo "::error::Mesa Wayland EGL unusable"; exit 1; }

CRISP_WAYLAND_REQUIRE_DRM="${CRISP_WAYLAND_REQUIRE_DRM:-1}"
CRISP_WAYLAND_RUNTIME="${XDG_RUNTIME_DIR:-/tmp/crisp-wayland-runtime}"
CRISP_WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-crisp-wayland}"

# Emit a GitHub Actions annotation without failing on non-GHA hosts.
_crisp_notice() { printf '::notice::%s\n' "$*"; }
_crisp_error()  { printf '::error::%s\n' "$*" >&2; }

# Probe DRM cards, render nodes, and the uevent driver of each card. Collect
# every real card (excluding connector children like card0-Virtual-1) and sort
# those with KMS outputs first: Weston's drm-backend.so + --shell=kiosk needs a
# card with a connector, while a pure render node (vgem) has none. Modern
# kernels may register vkms as "faux_driver", so driver names are advisory.
# Returns 0 when at least one renderD* node exists, 1 otherwise. Emits ONE
# compact notice to stay under a GitHub Actions step's 10-annotation cap.
crisp_wayland_probe() {
    local devices render_list="" drivers="" render_dev card_dev
    local card driver name node outputs
    local with_outputs=() without_outputs=()
    devices=$(ls /dev/dri 2>/dev/null | tr '\n' ' ')
    if compgen -G '/dev/dri/renderD*' >/dev/null 2>&1; then
        render_list=$(ls /dev/dri/renderD* | xargs -n1 basename | tr '\n' ' ')
        render_dev=$(readlink -f "/sys/class/drm/$(printf '%s' "$render_list" | awk '{print $1}')/device" 2>/dev/null || true)
    fi
    for card in /sys/class/drm/card*; do
        [ -e "$card/device/uevent" ] || continue
        name=$(basename "$card")
        [[ "$name" =~ ^card[0-9]+$ ]] || continue
        driver=$(grep '^DRIVER=' "$card/device/uevent" 2>/dev/null | cut -d= -f2 || true)
        outputs=$(find /sys/class/drm -maxdepth 1 -mindepth 1 -name "${name}-*" 2>/dev/null | wc -l)
        drivers="$drivers $name:${driver:-unknown}/out=${outputs}"
        card_dev=$(readlink -f "$card/device" 2>/dev/null || true)
        if [ "$outputs" -gt 0 ]; then
            with_outputs+=("$name")
        elif [ -n "$render_dev" ] && [ "$card_dev" = "$render_dev" ]; then
            without_outputs=("$name" "${without_outputs[@]}")
        else
            without_outputs+=("$name")
        fi
    done
    CRISP_WAYLAND_KMS_CARDS="${with_outputs[*]:-} ${without_outputs[*]:-}"
    CRISP_WAYLAND_KMS_CARD="${with_outputs[0]:-${without_outputs[0]:-}}"
    _crisp_notice "[dri] devices=[$devices] render=[${render_list:-none}] kms_cards=[$CRISP_WAYLAND_KMS_CARDS] drivers=[$drivers]"
    if [ -n "$render_list" ]; then
        for node in /dev/dri/card* /dev/dri/renderD*; do
            [ -e "$node" ] && sudo chmod 666 "$node" 2>/dev/null || true
        done
        return 0
    fi
    return 1
}

# Start Weston on a GL renderer. Prefers drm-backend.so on a KMS card (the
# only path that exposes wl_drm), then falls back to headless GL renderers.
# On success exports CRISP_WAYLAND_WESTON_PID and prints the active args.
crisp_wayland_start_weston() {
    mkdir -p -m 700 "$CRISP_WAYLAND_RUNTIME"
    chmod 700 "$CRISP_WAYLAND_RUNTIME"
    local socket="$CRISP_WAYLAND_RUNTIME/$CRISP_WAYLAND_DISPLAY"
    local log="weston.log"
    local args_list=() args pid i started=0

    # Try drm-backend.so on each candidate card (KMS-output cards first), then
    # fall back to headless GL renderers.
    # shellcheck disable=SC2086
    for card in ${CRISP_WAYLAND_KMS_CARDS:-}; do
        args_list+=("--backend=drm-backend.so --renderer=gl --device=$card --shell=kiosk")
    done
    args_list+=(
        "--backend=headless --renderer=gl --width=1920 --height=1080"
        "--backend=headless-backend.so --renderer=gl --width=1920 --height=1080"
        "--backend=headless-backend.so --use-gl --width=1920 --height=1080"
    )

    for args in "${args_list[@]}"; do
        echo "Trying: weston $args"
        rm -f "$socket" "$socket.lock"
        : > "$log"
        # shellcheck disable=SC2086
        nohup weston $args --socket="$CRISP_WAYLAND_DISPLAY" --idle-time=0 \
            > "$log" 2>&1 &
        pid=$!
        for i in $(seq 1 60); do
            if [ -S "$socket" ]; then break; fi
            if ! kill -0 "$pid" 2>/dev/null; then break; fi
            sleep 0.5
        done
        if [ -S "$socket" ] && grep -qE 'Using GL renderer|GL renderer: ' "$log"; then
            _crisp_notice "weston GL renderer active: $args"
            CRISP_WAYLAND_WESTON_PID="$pid"
            started=1
            break
        fi
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
        echo "--- weston.log for: $args ---"
        cat "$log" || true
    done

    if [ "$started" -ne 1 ]; then
        _crisp_error "weston never came up on the GL renderer"
        return 1
    fi
    wayland-info 2>/dev/null \
        | grep -E 'wl_compositor|zwp_linux_dmabuf_v1|wl_drm|wl_seat' \
        | sed 's/^/::notice::[wayland-globals] /' || true
    if [ "$CRISP_WAYLAND_REQUIRE_DRM" -eq 1 ]; then
        local globals
        globals=$(wayland-info 2>/dev/null || true)
        if ! printf '%s\n' "$globals" | grep -qE 'wl_drm|zwp_linux_dmabuf_v1'; then
            _crisp_error "no wl_drm or zwp_linux_dmabuf_v1 global: Mesa Wayland EGL has no buffer path"
            return 1
        fi
        if printf '%s\n' "$globals" | grep -q 'wl_drm'; then
            _crisp_notice "[wayland-globals] wl_drm present: Mesa GBM path available"
        else
            _crisp_notice "[wayland-globals] dmabuf-only compositor: verifying via eglinfo"
        fi
    fi
    return 0
}

# Verify Mesa EGL_PLATFORM=wayland initializes cleanly via eglinfo.
crisp_wayland_verify_egl() {
    local out
    out=$(EGL_LOG_LEVEL=debug EGL_PLATFORM=wayland LIBGL_ALWAYS_SOFTWARE=1 \
        GALLIUM_DRIVER=llvmpipe timeout 30s eglinfo 2>&1 || true)
    printf '%s\n' "$out" | head -n 80 \
        | sed -e 's/%/%25/g' -e 's/\r/%0D/g' -e 's/^/::notice::[eglinfo] /' || true
    if printf '%s\n' "$out" | grep -qE 'EGL_NOT_INITIALIZED|failed to create gbm device'; then
        _crisp_error "Mesa Wayland EGL failed to initialize (gbm device unavailable)"
        return 1
    fi
    return 0
}

# Direct invocation: run probe -> weston -> egl verify.
if [ "${BASH_SOURCE[0]}" = "$0" ]; then
    crisp_wayland_probe || true
    crisp_wayland_start_weston || exit 1
    crisp_wayland_verify_egl || exit 1
    _crisp_notice "Wayland EGL setup OK"
fi
