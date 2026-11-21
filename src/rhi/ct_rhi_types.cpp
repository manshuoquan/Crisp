#include "ct_rhi_types.h"

namespace crisp::rhi {

const char* toString(CtRhiError e) noexcept {
    switch (e) {
    case CtRhiError::kOk: return "ok";
    case CtRhiError::kDeviceCreationFailed: return "device-creation-failed";
    case CtRhiError::kUnsupportedFormat: return "unsupported-format";
    case CtRhiError::kOutOfDeviceMemory: return "out-of-device-memory";
    case CtRhiError::kSurfaceNotAttached: return "surface-not-attached";
    case CtRhiError::kSwapChainFailure: return "swap-chain-failure";
    case CtRhiError::kTargetSizeInvalid: return "target-size-invalid";
    case CtRhiError::kReadbackUnsupported: return "readback-unsupported";
    case CtRhiError::kResourceLimit: return "resource-limit";
    case CtRhiError::kNotInitialized: return "not-initialized";
    case CtRhiError::kUnsupportedOperation: return "unsupported-operation";
    }
    return "unknown";
}

} // namespace crisp::rhi
