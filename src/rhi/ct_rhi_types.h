#pragma once

// ct_rhi_types.h - RHI value types and the single error channel
// (crisp::rhi).
//
// DEPENDENCY RULE (docs/ui/11-rhi-architecture.md section 3.2 / section 9):
// this header MUST NOT include any crisp::ui header, <windows.h>, <d3d11.h>
// or <GL/*>. The device layer has to compile and be testable on its own.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>

namespace crisp::rhi {

// ---------------------------------------------------------------------------
// Geometry (RHI-local: deliberately NOT crisp::ui::CtRect / CtSize)
// ---------------------------------------------------------------------------

/// Integer rectangle in device pixels. The device layer must not depend on
/// the UI types, so it carries its own.
struct CtRhiRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

/// Integer size in device pixels.
struct CtRhiSize {
    int width = 0;
    int height = 0;
};

// ---------------------------------------------------------------------------
// Device identity, capabilities, errors
// ---------------------------------------------------------------------------

/// The backend behind a device.
enum class CtRhiApi : std::uint8_t {
    kNull = 0, ///< headless capture device (tests, no GPU)
    kRef = 1,  ///< CPU reference rasterizer (pixel comparisons)
    kD3D11 = 2,
    kOpenGL = 3,
};

/// Optional capabilities. NOTE: compute is a NON-GOAL, so there is no
/// kCompute bit (see the architecture doc section 1.2).
enum class CtRhiFeature : std::uint32_t {
    kNone = 0,
    kTextureReadback = 1u << 0, ///< readRenderTarget() works
    kMsaa = 1u << 1,            ///< multisample targets (future)
};

inline CtRhiFeature operator|(CtRhiFeature a, CtRhiFeature b) noexcept {
    return static_cast<CtRhiFeature>(static_cast<std::uint32_t>(a) |
                                     static_cast<std::uint32_t>(b));
}

inline bool hasFeature(CtRhiFeature set, CtRhiFeature bit) noexcept {
    return (static_cast<std::uint32_t>(set) &
            static_cast<std::uint32_t>(bit)) != 0;
}

/// THE single failure channel. No exception crosses the RHI boundary, and
/// resource factories report failure through an out-parameter of this type.
enum class CtRhiError : std::uint8_t {
    kOk = 0,
    kDeviceCreationFailed = 1,
    kUnsupportedFormat = 2,
    kOutOfDeviceMemory = 3,
    kSurfaceNotAttached = 4,
    kSwapChainFailure = 5,
    kTargetSizeInvalid = 6,
    kReadbackUnsupported = 7,
    kResourceLimit = 8,
    kNotInitialized = 9,
    // RHI4 (OpenGL): the off-screen backend refuses surface attachment with
    // a dedicated code instead of misreporting a swap-chain/format failure.
    kUnsupportedOperation = 10,
};

/// Stable, printable name (tests and the trace use it).
const char* toString(CtRhiError e) noexcept;

/// A native window handle, interpreted by the backend (HWND, GL context...).
/// The RHI never owns the window; UI3's CtPlatformWindow does. The owner must
/// keep the handle valid until detach/unregister or device destruction.
struct CtRhiSurfaceHandle {
    void* native = nullptr;
};

/// Device creation parameters.
struct CtRhiDeviceDesc {
    CtRhiApi api = CtRhiApi::kNull;
    CtRhiSize surfaceSize{};
    bool enableDebugLayer = false;
    int swapInterval = 1;
};

} // namespace crisp::rhi
