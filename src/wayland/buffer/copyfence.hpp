#pragma once

#include <qobject.h>
#include <qquickwindow.h>
#include <qtclasshelpermacros.h>
#include <qtmetamacros.h>

namespace qs::wayland::buffer {

// Tells when the GPU has finished what a window's sync asked for, like copies of buffers. One
// fence serves everything in that sync. Only for OpenGL. Deletes itself.
class CopyFence: public QObject {
	Q_OBJECT;

public:
	~CopyFence() override;
	Q_DISABLE_COPY_MOVE(CopyFence);

	// The fence of the sync that is running. Call from updatePaintNode().
	static CopyFence* ofSync(QQuickWindow* window);

signals:
	// Emitted once, on the GUI thread. If not ok there was no fence, and the GPU may still be busy.
	void passed(bool ok);

private:
	explicit CopyFence() = default;

	void watch();
	void finish(bool ok);

	int fence = -1;
};

} // namespace qs::wayland::buffer
