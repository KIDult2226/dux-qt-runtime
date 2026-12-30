#include "framecontents.hpp"
#include <algorithm>
#include <initializer_list>
#include <optional>

#include <qpoint.h>
#include <qrect.h>
#include <qtypes.h>
#include <span>

namespace qs::wayland::render {

QRect FrameContents::repaintArea(const QRect& changed) const {
	if (!this->stale) return {};

	const auto clip = changed | *this->stale;
	// Heuristic: a clip over most of the buffer is drawn whole.
	const auto area = static_cast<qint64>(clip.width()) * clip.height();
	const auto whole = static_cast<qint64>(this->size.width()) * this->size.height();
	return area * 2 > whole ? QRect() : clip;
}

QRect FrameContents::copyArea(const QRect& clip) const {
	if (clip.isEmpty() || !this->stale) return {QPoint(), this->size};
	return clip | *this->stale;
}

void FrameContents::complete(
    std::span<FrameContents* const> all,
    std::initializer_list<const FrameContents*> drawn,
    const std::optional<QRect>& changed
) {
	for (auto* contents: all) {
		if (std::ranges::find(drawn, contents) != drawn.end()) contents->stale = QRect();
		else if (!changed || !contents->matches(**drawn.begin())) contents->stale.reset();
		else if (contents->stale) *contents->stale |= *changed;
	}
}

} // namespace qs::wayland::render
