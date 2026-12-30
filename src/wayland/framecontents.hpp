#pragma once

#include <initializer_list>
#include <optional>

#include <qrect.h>
#include <qsize.h>
#include <span>

namespace qs::wayland::render {

// How much of its window's last frame a buffer or texture holds.
struct FrameContents {
	QSize size;
	bool alpha = false;
	bool hdr = false;
	// Around the pixels the scene changed since this was drawn; unset until it holds a frame.
	std::optional<QRect> stale;

	[[nodiscard]] bool matches(const FrameContents& other) const {
		return this->size == other.size && this->alpha == other.alpha && this->hdr == other.hdr;
	}

	// What to redraw here when the scene changed in `changed`, empty for everything.
	[[nodiscard]] QRect repaintArea(const QRect& changed) const;
	// What to copy here from a texture that was redrawn in `clip`, which is empty for everything.
	[[nodiscard]] QRect copyArea(const QRect& clip) const;

	// Each of `drawn` holds a new frame. `changed` is unset when all of it changed.
	static void complete(
	    std::span<FrameContents* const> all,
	    std::initializer_list<const FrameContents*> drawn,
	    const std::optional<QRect>& changed
	);
};

} // namespace qs::wayland::render
