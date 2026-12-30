#include "copyfence.hpp"
#include <utility>

#include <qnamespace.h>
#include <qobject.h>
#include <qquickwindow.h>
#include <qsocketnotifier.h>
#include <qtmetamacros.h>
#include <unistd.h>

#include "dmabuf.hpp"

namespace qs::wayland::buffer {

CopyFence::~CopyFence() {
	if (this->fence != -1) close(this->fence);
}

CopyFence* CopyFence::ofSync(QQuickWindow* window) {
	// The GUI thread waits for each sync, so there is never more than one.
	static CopyFence* current = nullptr;
	if (current) return current;

	current = new CopyFence();
	current->moveToThread(window->thread());

	QObject::connect(
	    window,
	    &QQuickWindow::afterSynchronizing,
	    current,
	    [] {
		    auto* self = std::exchange(current, nullptr);
		    self->fence = dmabuf::createNativeFence();
		    QMetaObject::invokeMethod(self, &CopyFence::watch, Qt::QueuedConnection);
	    },
	    static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::SingleShotConnection)
	);

	return current;
}

void CopyFence::watch() {
	if (this->fence == -1) {
		this->finish(false);
		return;
	}

	auto* notifier = new QSocketNotifier(this->fence, QSocketNotifier::Read, this);
	QObject::connect(notifier, &QSocketNotifier::activated, this, [this, notifier] {
		notifier->setEnabled(false);
		this->finish(true);
	});
}

void CopyFence::finish(bool ok) {
	emit this->passed(ok);
	this->deleteLater();
}

} // namespace qs::wayland::buffer
