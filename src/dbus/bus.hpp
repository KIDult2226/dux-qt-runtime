#pragma once

#include <functional>

#include <qcontainerfwd.h>
#include <qdbusabstractinterface.h>
#include <qdbusconnection.h>
#include <qobject.h>

namespace qs::dbus {

void tryLaunchService(
    QObject* parent,
    QDBusConnection& connection,
    const QString& serviceName,
    const std::function<void(bool)>& callback
);

/// A QDBusInterface that does not introspect the service, which would block until it answers.
class DBusPlainInterface: public QDBusAbstractInterface {
public:
	explicit DBusPlainInterface(
	    const QString& service,
	    const QString& path,
	    const char* interface,
	    const QDBusConnection& connection,
	    QObject* parent
	)
	    : QDBusAbstractInterface(service, path, interface, connection, parent) {}
};

} // namespace qs::dbus
