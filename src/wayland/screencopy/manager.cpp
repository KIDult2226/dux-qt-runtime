#include "manager.hpp"
#include <cstdint>

#include <qguiapplication.h>
#include <qguiapplication_platform.h>
#include <qobject.h>
#include <qtmetamacros.h>
#include <wayland-client-protocol.h>

#include "build.hpp"

#if SCREENCOPY_ICC || SCREENCOPY_WLR
#include "../../core/qmlscreen.hpp"
#endif

#if SCREENCOPY_ICC
#include "image_copy_capture/image_copy_capture.hpp"
#endif

#if SCREENCOPY_WLR
#include "wlr_screencopy/wlr_screencopy.hpp"
#endif

#if SCREENCOPY_HYPRLAND_TOPLEVEL
#include "../toplevel/qml.hpp"
#include "hyprland_screencopy/hyprland_screencopy.hpp"
#endif

#if SCREENCOPY_ICC_TOPLEVEL
#include "../toplevel/ext_qml.hpp"
#include "../toplevel/ext_toplevel.hpp"
#endif

namespace qs::wayland::screencopy {

ScreencopyContext::~ScreencopyContext() {
	if (this->takingBack) wl_callback_destroy(this->takingBack);
}

void ScreencopyContext::takeBackFrontbuffer() {
	if (this->takingBack) return;

	static const wl_callback_listener listener = {
	    .done = [](void* data, wl_callback* callback, uint32_t /*time*/) {
		    auto* self = static_cast<ScreencopyContext*>(data);
		    wl_callback_destroy(callback);
		    self->takingBack = nullptr;
		    self->mSwapchain.takeBackFrontbuffer();
		    emit self->frontbufferTakenBack();
	    },
	};

	this->cancelFrame();
	this->mSwapchain.setReuseFrontbuffer(false);

	// Captures are drawn while the compositor handles requests or repaints, so it is done with the
	// buffer when it answers.
	auto* display = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display();
	this->takingBack = wl_display_sync(display);
	wl_callback_add_listener(this->takingBack, &listener, this);
}

ScreencopyContext* ScreencopyManager::createContext(QObject* object, bool paintCursors) {
	if (auto* screen = qobject_cast<QuickshellScreenInfo*>(object)) {
		if (screen->screen == nullptr) return nullptr;

#if SCREENCOPY_ICC
		{
			auto* manager = icc::IccOutputSourceManager::instance();
			if (manager->isActive() && icc::IccManager::instance()->isActive()) {
				return manager->captureOutput(screen->screen, paintCursors);
			}
		}
#endif
#if SCREENCOPY_WLR
		{
			auto* manager = wlr::WlrScreencopyManager::instance();
			if (manager->isActive()) {
				return manager->captureOutput(screen->screen, paintCursors);
			}
		}
#endif
#if SCREENCOPY_HYPRLAND_TOPLEVEL
	} else if (auto* toplevel = qobject_cast<toplevel::Toplevel*>(object)) {
		auto* manager = hyprland::HyprlandScreencopyManager::instance();
		if (manager->isActive()) {
			return manager->captureToplevel(toplevel->implHandle(), paintCursors);
		}
#endif
#if SCREENCOPY_ICC_TOPLEVEL
	} else if (auto* toplevel = qobject_cast<toplevel::ExtToplevel*>(object)) {
		auto* manager = icc::IccToplevelSourceManager::instance();
		if (ScreencopyManager::canCaptureExtToplevels()) {
			return manager->captureToplevel(toplevel->implHandle()->object(), paintCursors);
		}
#endif
	}

	return nullptr;
}

bool ScreencopyManager::canCaptureToplevels() {
#if SCREENCOPY_HYPRLAND_TOPLEVEL
	return hyprland::HyprlandScreencopyManager::instance()->isActive();
#else
	return false;
#endif
}

bool ScreencopyManager::canCaptureExtToplevels() {
#if SCREENCOPY_ICC_TOPLEVEL
	return icc::IccManager::instance()->isActive()
	    && icc::IccToplevelSourceManager::instance()->isActive();
#else
	return false;
#endif
}

} // namespace qs::wayland::screencopy
