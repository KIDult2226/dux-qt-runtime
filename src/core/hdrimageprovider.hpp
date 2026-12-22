#pragma once

#include <qquickimageprovider.h>

class HdrImageProvider: public QQuickImageProvider {
public:
	HdrImageProvider(): QQuickImageProvider(QQuickImageProvider::Image) {}

	QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
};
