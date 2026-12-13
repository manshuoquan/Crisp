// ct_wayland_window_handle.cpp - Wayland native-window POD validation.

#include "ct_wayland_window_handle.h"

namespace crisp::platform {
namespace {

// Reject obviously bogus small addresses before touching the pointed-to POD.
// Real handles come from process heap/storage and are far above this bound.
constexpr std::uintptr_t kMinValidHandleAddress = 0x10000u;

} // namespace

bool isValidWaylandWindowHandle(const void* handle) noexcept {
    if (handle == nullptr)
        return false;

    // reinterpret_cast is required only to inspect the raw pointer value;
    // no object is dereferenced before alignment and range checks succeed.
    const auto address = reinterpret_cast<std::uintptr_t>(handle);
    if (address % alignof(CtWaylandWindowHandle) != 0)
        return false;
    if (address < kMinValidHandleAddress)
        return false;

    const auto* typed = static_cast<const CtWaylandWindowHandle*>(handle);
    if (typed->m_magic != kWaylandWindowHandleMagic)
        return false;
    return typed->m_surface != nullptr;
}

} // namespace crisp::platform
