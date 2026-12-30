#include "request.hpp"
#include <chrono>
#include <functional>
#include <utility>

#include <qbytearray.h>
#include <qlocalsocket.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qobject.h>
#include <qstring.h>
#include <qtimer.h>

#include "../../../core/logcat.hpp"

namespace qs::hyprland::ipc {

namespace {
// Shared with connection.cpp.
QS_LOGGING_CATEGORY(logHyprlandIpc, "quickshell.hyprland.ipc", QtWarningMsg);
} // namespace

void sendRequest(
    QObject* parent,
    const QString& socketPath,
    const QByteArray& request,
    std::chrono::milliseconds timeout,
    const std::function<void(bool, QByteArray)>& callback
) {
	auto* socket = new QLocalSocket(parent);
	auto* deadline = new QTimer(socket);
	deadline->setSingleShot(true);

	auto finish = [=](QLocalSocket::LocalSocketError error) {
		// Hyprland closes the connection after its reply, which arrives in pieces if it is long.
		// That close is reported as an error too.
		auto reply = error == QLocalSocket::PeerClosedError ? socket->readAll() : QByteArray();

		deadline->stop();
		socket->disconnect();
		socket->deleteLater();

		if (reply.isEmpty()) {
			qCWarning(logHyprlandIpc) << "Error making request:" << error << "request:" << request;
			callback(false, {});
		} else {
			callback(true, std::move(reply));
		}
	};

	QObject::connect(socket, &QLocalSocket::connected, socket, [=] {
		socket->write(request);
		socket->flush();
	});

	QObject::connect(socket, &QLocalSocket::errorOccurred, socket, finish);

	// Hyprland before 0.57 keeps a connection open if the request looks like one for its log, and
	// Qt gives up on a socket with a full queue without an error.
	QObject::connect(deadline, &QTimer::timeout, socket, [=] {
		finish(QLocalSocket::SocketTimeoutError);
	});

	deadline->start(timeout);
	socket->connectToServer(socketPath);
}

} // namespace qs::hyprland::ipc
