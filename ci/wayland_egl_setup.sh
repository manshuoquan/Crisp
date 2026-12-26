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
    local card driver name node outputs render_owner="" render_driver=""
    local with_outputs=() without_outputs=()
    devices=$(ls /dev/dri 2>/dev/null | tr '\n' ' ')
    if compgen -G '/dev/dri/renderD*' >/dev/null 2>&1; then
        render_list=$(ls /dev/dri/renderD* | xargs -n1 basename | tr '\n' ' ')
        render_dev=$(readlink -f "/sys/class/drm/$(printf '%s' "$render_list" | awk '{print $1}')/device" 2>/dev/null || true)
        if [ -n "$render_dev" ]; then
            render_owner=$(basename "$render_dev")
            render_driver=$(grep '^DRIVER=' "$render_dev/uevent" 2>/dev/null | cut -d= -f2 || true)
        fi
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
    _crisp_notice "[dri] devices=[$devices] render=[${render_list:-none}] render_owner=[${render_owner:-none}/${render_driver:-none}] kms_cards=[$CRISP_WAYLAND_KMS_CARDS] drivers=[$drivers]"
    if [ -n "$render_list" ]; then
        for node in /dev/dri/card* /dev/dri/renderD*; do
            [ -e "$node" ] && sudo chmod 666 "$node" 2>/dev/null || true
        done
        return 0
    fi
    return 1
}

# Virtual KMS drivers such as vkms may expose only a primary card node and no
# renderD* node, while Mesa's dmabuf-only Wayland EGL path looks for a render
# node to create its GBM device. Alias the KMS card as renderD128 so Mesa opens
# the same DRM device Weston is presenting on.
crisp_wayland_alias_render_node() {
    if compgen -G '/dev/dri/renderD*' >/dev/null 2>&1; then
        return 0
    fi
    local card="${CRISP_WAYLAND_KMS_CARD:-card0}"
    [ -e "/dev/dri/$card" ] || return 1
    sudo ln -sf "$card" /dev/dri/renderD128
    _crisp_notice "[render-alias] /dev/dri/renderD128 -> $card"
}

# Ensure a seat daemon provides /run/seatd.sock for Weston's libseat-backed
# drm-backend. GitHub-hosted runners ship neither logind nor seatd, so even
# root Weston cannot acquire DRM master without this. Idempotent.
crisp_wayland_start_seatd() {
    if [ -S /run/seatd.sock ]; then
        _crisp_notice "[seatd] /run/seatd.sock already present"
        return 0
    fi
    if ! command -v seatd >/dev/null 2>&1; then
        sudo apt-get install -y seatd >/dev/null || return 1
    fi
    sudo nohup seatd -n -b /run/seatd.sock > seatd.log 2>&1 < /dev/null &
    local i
    for i in $(seq 1 40); do
        [ -S /run/seatd.sock ] && break
        sleep 0.25
    done
    if [ -S /run/seatd.sock ]; then
        sudo chmod 666 /run/seatd.sock 2>/dev/null || true
        _crisp_notice "[seatd] /run/seatd.sock ready"
        return 0
    fi
    _crisp_error "seatd failed to create /run/seatd.sock: $(tail -n 3 seatd.log 2>/dev/null | tr '\n' ';')"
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
    local args_list=() entry sudo_prefix args pid i started=0 err try_diag=""

    # drm-backend uses libseat even under sudo; without a seat daemon every
    # drm-backend attempt dies at seatd.c:64 before modesetting.
    crisp_wayland_start_seatd || true

    # Try drm-backend.so on each candidate card (KMS-output cards first) under
    # sudo: CI has no logind/seatd, so only root may DRM_SET_MASTER on a card.
    # Then fall back to headless GL renderers as an unprivileged user.
    for card in ${CRISP_WAYLAND_KMS_CARDS:-}; do
        args_list+=("sudo|--backend=drm-backend.so --renderer=gl --drm-device=$card --shell=kiosk")
    done
    args_list+=(
        "|--backend=headless --renderer=gl --width=1920 --height=1080"
        "|--backend=headless-backend.so --renderer=gl --width=1920 --height=1080"
        "|--backend=headless-backend.so --use-gl --width=1920 --height=1080"
    )

    for entry in "${args_list[@]}"; do
        sudo_prefix="${entry%%|*}"
        args="${entry#*|}"
        echo "Trying: ${sudo_prefix:+$sudo_prefix }weston $args"
        rm -f "$socket" "$socket.lock"
        : > "$log"
        # shellcheck disable=SC2086
        # sudo resets XDG_RUNTIME_DIR; keep the socket in our runtime dir so
        # the readiness probe and clients use the same path.
        $sudo_prefix env XDG_RUNTIME_DIR="$CRISP_WAYLAND_RUNTIME" \
            nohup weston $args --socket="$CRISP_WAYLAND_DISPLAY" --idle-time=0 \
            > "$log" 2>&1 &
        pid=$!
        for i in $(seq 1 60); do
            if [ -S "$socket" ]; then break; fi
            if ! kill -0 "$pid" 2>/dev/null; then break; fi
            sleep 0.5
        done
        if [ -S "$socket" ] && grep -qE 'Using GL renderer|GL renderer: ' "$log"; then
            # A root-owned socket must be writable by the unprivileged client.
            if [ -n "$sudo_prefix" ]; then
                sudo chmod 666 "$socket" 2>/dev/null || true
            fi
            _crisp_notice "weston GL renderer active: $args (sudo=${sudo_prefix:+yes})"
            CRISP_WAYLAND_WESTON_PID="$pid"
            started=1
            break
        fi
        # Skip libseat's benign seatd probe noise and capture the decisive
        # tail of this attempt (fatal mode/seat/master errors are emitted last).
        err=$(grep -ivE 'seatd\.c:64|Could not connect to socket /run/seatd' "$log" \
            | tail -n 6 | cut -c1-140 | tr '\r' ' ' | tr '\n' '|' || true)
        try_diag="$try_diag [${args%% --*}|sudo=${sudo_prefix:+yes}]: ${err:-no-socket}"
        sudo kill "$pid" 2>/dev/null || kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
        echo "--- weston.log for: $args ---"
        cat "$log" || true
    done

    _crisp_notice "[weston-try]$try_diag"
    if [ "$started" -ne 1 ]; then
        _crisp_error "weston never came up on the GL renderer"
        return 1
    fi
    local globals
    globals=$(wayland-info 2>/dev/null \
        | grep -E 'wl_compositor|zwp_linux_dmabuf_v1|wl_drm|wl_seat' \
        | sed -E "s/.*interface: '([^']+)'.*/\1/" | tr '\n' ' ' || true)
    _crisp_notice "[wayland-globals] $globals"
    if [ "$CRISP_WAYLAND_REQUIRE_DRM" -eq 1 ]; then
        # Use here-strings instead of pipes: under `set -o pipefail`, grep -q
        # can close the pipe early and make printf die of SIGPIPE, reversing
        # the intended gate result.
        if ! grep -qE 'wl_drm|zwp_linux_dmabuf_v1' <<< "$globals"; then
            _crisp_error "no wl_drm or zwp_linux_dmabuf_v1 global: Mesa Wayland EGL has no buffer path"
            return 1
        fi
        if grep -q 'wl_drm' <<< "$globals"; then
            _crisp_notice "[wayland-globals] wl_drm present: Mesa GBM path available"
        else
            _crisp_notice "[wayland-globals] dmabuf-only compositor: verifying via eglinfo"
        fi
    fi
    return 0
}

# Verify Mesa EGL_PLATFORM=wayland initializes cleanly via eglinfo. Emit ONE
# compact notice with the decisive lines so the 10-annotation cap is respected.
crisp_wayland_verify_egl() {
    local out summary
    out=$(EGL_LOG_LEVEL=debug EGL_PLATFORM=wayland LIBGL_ALWAYS_SOFTWARE=1 \
        GALLIUM_DRIVER=llvmpipe timeout 30s eglinfo 2>&1 || true)
    summary=$(printf '%s\n' "$out" \
        | grep -iE 'EGL version|EGL vendor|OpenGL|EGL_NOT_INITIALIZED|gbm device|surfaceless swrast|error' \
        | head -n 6 | tr '\r' ' ' | tr '\n' ';' | cut -c1-600 || true)
    _crisp_notice "[eglinfo] $summary"
    if grep -qE 'EGL_NOT_INITIALIZED|failed to create gbm device' <<< "$out"; then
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
