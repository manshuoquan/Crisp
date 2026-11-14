#pragma once

// ct_extended_style_metrics.h - UI6 extended-control metrics (crisp::ui).
//
// NEUTRAL home for the extended-control SIZE constants: the style layer
// (CtBasicStyle) and the controls (CtCheckBox/CtComboBox/CtScrollBar) both
// read them from here, so
//   (a) the style header never includes a control header (layer inversion),
//   (b) the default style values cannot drift from the controls' fallbacks.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

namespace crisp::ui {

/// (UI6) Fixed checkbox box edge (px). The style's
/// CtExtendedControlStyle::checkBoxBoxSizePx defaults to this, and the
/// control falls back to it when a style leaves the field at zero.
inline constexpr int kCheckBoxBoxSizePx = 16;

/// (UI6) Gap between the checkbox box and its label text (px).
inline constexpr int kCheckBoxTextGapPx = 6;

/// (UI6) Fixed combo drop-down arrow square edge (px).
inline constexpr int kComboBoxArrowWidthPx = 16;

/// (UI6) Gap between the combo's header text and the arrow (px).
inline constexpr int kComboBoxTextArrowGapPx = 6;

/// (UI6) Fixed scroll-bar cross-axis thickness (px).
inline constexpr int kScrollBarThicknessPx = 16;

} // namespace crisp::ui
