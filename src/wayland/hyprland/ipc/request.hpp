#pragma once

#include <chrono>
#include <functional>

#include <qbytearray.h>
#include <qobject.h>
#include <qstring.h>

namespace qs::hyprland::ipc {

/// Sends one request to Hyprland's request socket. The callback runs exactly once, with the
/// whole reply or with a failure if there is none within the timeout. Destroying the parent
/// drops the request without a callback.
void sendRequest(
    QObject* parent,
    const QString& socketPath,
    const QByteArray& request,
    std::chrono::milliseconds timeout,
    const std::function<void(bool success, QByteArray reply)>& callback
);

} // namespace qs::hyprland::ipc
