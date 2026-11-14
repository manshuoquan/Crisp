// ct_render_device_factory.cpp - device factory (crisp::rhi).
//
// Single creation entry point. On failure it returns nullptr and sets `err`;
// no exception crosses the RHI boundary, including allocation failure.
// See docs/ui/11-rhi-architecture.md section 4.1.

#include <new>

#include "ct_render_device.h"
#include "ct_render_device_ref.h"
#include "null/ct_render_device_null.h"

namespace crisp::rhi {

std::unique_ptr<CtRenderDevice> createRenderDevice(
    const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (desc.surfaceSize.width <= 0 || desc.surfaceSize.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }

    switch (desc.api) {
    case CtRhiApi::kNull:
        return std::unique_ptr<CtRenderDevice>(
            new (std::nothrow) CtRenderDeviceNull(desc.surfaceSize));
    case CtRhiApi::kRef:
        return std::unique_ptr<CtRenderDevice>(
            new (std::nothrow) CtRenderDeviceRef(desc.surfaceSize));
    case CtRhiApi::kD3D11:
    case CtRhiApi::kOpenGL:
    default:
        // RHI2/RHI4 add these backends; until then the request is refused
        // so the caller degrades to PixelBuffer instead of crashing.
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }
}

} // namespace crisp::rhi
