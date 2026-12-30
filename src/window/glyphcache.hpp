#pragma once

namespace qs::window {

// Call before creating a window.
void installGlyphCache();
// Whether windows draw with Qt's GPU renderer. Call after installGlyphCache().
bool usesDefaultRenderer();

} // namespace qs::window
