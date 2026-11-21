#pragma once

// rhi_present_skip.h - cross-TU skip flag for the RHI5 present suite
// (doc 13 section 7 / review B-NEW-1).
//
// The flag lives as a file-local static inside test_rhi_gl_present.cpp and is
// exposed through this accessor. gl_present_main.cpp (a DIFFERENT translation
// unit) calls it; reading a file-local static directly across TUs is illegal
// (internal linkage), so the accessor is the single source of truth.

#ifdef CRISP_RHI_OPENGL

namespace crisp::test {

/// True when at least one window-present case was skipped due to an
/// ENVIRONMENT condition (no GL device / window creation failed on headless
/// desktops). Present API failures are real failures and never set this flag.
bool headlessSkipped() noexcept;

} // namespace crisp::test

#endif // CRISP_RHI_OPENGL
