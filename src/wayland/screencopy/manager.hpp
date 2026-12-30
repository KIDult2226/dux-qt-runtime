#pragma once

#include <qobject.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>
#include <wayland-client-protocol.h>

#include "../buffer/manager.hpp"

namespace qs::wayland::screencopy {

class ScreencopyContext: public QObject {
	Q_OBJECT;

public:
	~ScreencopyContext() override;
	Q_DISABLE_COPY_MOVE(ScreencopyContext);

	[[nodiscard]] buffer::WlBufferSwapchain& swapchain() { return this->mSwapchain; }
	virtual void captureFrame() = 0;
	// Drops the running capture to get back a frontbuffer that is lent to the compositor.
	void takeBackFrontbuffer();

signals:
	void frameCaptured();
	void frontbufferTakenBack();
	void stopped();

protected:
	ScreencopyContext() = default;

	// Does nothing without a running capture.
	virtual void cancelFrame() = 0;

	buffer::WlBufferSwapchain mSwapchain;

private:
	wl_callback* takingBack = nullptr;
};

class ScreencopyManager {
public:
	static ScreencopyContext* createContext(QObject* object, bool paintCursors);

	[[nodiscard]] static bool canCaptureToplevels();
	[[nodiscard]] static bool canCaptureExtToplevels();
};

} // namespace qs::wayland::screencopy
