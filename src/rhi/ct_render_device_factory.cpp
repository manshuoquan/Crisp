// ct_render_device_factory.cpp - device factory (crisp::rhi).
//
// Single creation entry point. On failure it returns nullptr and sets `err`;
// no exception crosses the RHI boundary, including allocation failure.
// See docs/ui/11-rhi-architecture.md section 4.1.

#include <memory>
#include <utility>

#include "ct_render_device.h"
#include "ct_render_device_ref.h"

#ifdef CRISP_RHI_D3D11
#include "d3d11/ct_render_device_d3d11.h"
#endif
#ifdef CRISP_RHI_OPENGL
#include "gl/ct_render_device_gl.h"
#endif
#include "null/ct_render_device_null.h"

namespace crisp::rhi {

namespace {

/// Allocate with matched new/delete so sanitizers do not report mismatches.
/// No exception may cross the noexcept factory boundary.
template <typename T, typename... Args>
std::unique_ptr<T> makeNoThrow(Args&&... args) noexcept {
    try {
        return std::make_unique<T>(std::forward<Args>(args)...);
    } catch (...) {
        return nullptr;
    }
}

} // namespace

CtRhiError CtRenderDevice::registerSurface(const CtRhiSurfaceHandle& h,
                                           CtRhiSurfaceId& outId) noexcept {
    outId = kNoSurfaceId;
    const CtRhiError err = attachSurface(h);
    if (err != CtRhiError::kOk)
        return err;
    outId = kPrimarySurfaceId;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDevice::unregisterSurface(CtRhiSurfaceId id) noexcept {
    if (id != kPrimarySurfaceId)
        return CtRhiError::kUnsupportedOperation;
    detachSurface();
    return CtRhiError::kOk;
}

CtRhiError CtRenderDevice::selectSurface(CtRhiSurfaceId id) noexcept {
    if (id == kPrimarySurfaceId)
        return CtRhiError::kOk;
    if (id == kNoSurfaceId) {
        detachSurface();
        return CtRhiError::kOk;
    }
    return CtRhiError::kUnsupportedOperation;
}

CtRhiSurfaceId CtRenderDevice::activeSurface() const noexcept {
    return kNoSurfaceId;
}

std::unique_ptr<CtRenderDevice> createRenderDevice(
    const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (desc.surfaceSize.width <= 0 || desc.surfaceSize.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }

    if (desc.api == CtRhiApi::kNull) {
        auto dev = makeNoThrow<CtRenderDeviceNull>(desc.surfaceSize);
        if (!dev)
            err = CtRhiError::kOutOfDeviceMemory;
        return dev;
    }

    if (desc.api == CtRhiApi::kRef) {
        auto dev = makeNoThrow<CtRenderDeviceRef>(desc.surfaceSize);
        if (!dev) {
            err = CtRhiError::kOutOfDeviceMemory;
            return nullptr;
        }
        // The reference device collapses to a zero-sized (unusable) target
        // when its backing store could not be allocated. That is a CREATION
        // failure, not a working device that draws nothing.
        auto* ref = static_cast<CtRenderDeviceRef*>(dev.get());
        if (ref->width() <= 0 || ref->height() <= 0) {
            err = CtRhiError::kOutOfDeviceMemory;
            return nullptr;
        }
        return dev;
    }

#ifdef CRISP_RHI_D3D11
    if (desc.api == CtRhiApi::kD3D11) {
        // RHI2: a real device, or a clean failure the caller can degrade on.
        return CtRenderDeviceD3D11::create(desc, err);
    }
#endif

#ifdef CRISP_RHI_OPENGL
    if (desc.api == CtRhiApi::kOpenGL) {
        // RHI4: a real device, or a clean failure the caller can degrade on.
        return CtRenderDeviceGl::create(desc, err);
    }
#endif

    err = CtRhiError::kDeviceCreationFailed;
    return nullptr;
}

} // namespace crisp::rhi
