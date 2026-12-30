#include "hdrimageprovider.hpp"

#include <cmath>

#include <qbytearray.h>
#include <qfile.h>
#include <qfloat16.h>
#include <qimage.h>
#include <qlogging.h>
#include <qsize.h>
#include <qstring.h>
#include <qendian.h>
#include <qtypes.h>

namespace {

constexpr qsizetype HEADER_SIZE = 24;
constexpr qsizetype PIXEL_BYTES = 6;

quint32 readU32(const QByteArray& data, qsizetype offset) {
	return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(data.constData() + offset));
}

} // namespace

QImage HdrImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
	Q_UNUSED(requestedSize);

	const QByteArray pathBytes = QByteArray::fromBase64(id.toUtf8(), QByteArray::Base64UrlEncoding);
	const QString path = QString::fromUtf8(pathBytes);
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		qWarning() << "hdr image provider: cannot open" << path;
		return QImage();
	}
	const QByteArray data = file.readAll();
	if (data.size() < HEADER_SIZE || data.mid(0, 8) != QByteArrayLiteral("DGHR16\x00\x00")) {
		qWarning() << "hdr image provider: bad header" << path;
		return QImage();
	}
	const quint32 width = readU32(data, 8);
	const quint32 height = readU32(data, 12);
	const float scale = qFromLittleEndian<float>(reinterpret_cast<const uchar*>(data.constData() + 16));
	if (width == 0 || height == 0 || width > 16384 || height > 16384 || scale <= 0.0f
	    || data.size() < HEADER_SIZE + qsizetype(width) * qsizetype(height) * PIXEL_BYTES) {
		qWarning() << "hdr image provider: bad dimensions" << path << width << height << scale;
		return QImage();
	}

	QImage image(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGBA16FPx4);
	if (image.isNull()) return image;
	const auto* src = reinterpret_cast<const uchar*>(data.constData() + HEADER_SIZE);
	auto* dst = reinterpret_cast<qfloat16*>(image.bits());
	const qsizetype pixels = qsizetype(width) * qsizetype(height);
	const float inv = scale / 65535.0f;
	auto encode = [](float v) -> float {
		if (v <= 0.0f) return 0.0f;
		if (v <= 0.0031308f) return 12.92f * v;
		return 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
	};
	for (qsizetype i = 0; i < pixels; i++) {
		const auto* px = src + i * PIXEL_BYTES;
		const quint16 r = qFromLittleEndian<quint16>(px);
		const quint16 g = qFromLittleEndian<quint16>(px + 2);
		const quint16 b = qFromLittleEndian<quint16>(px + 4);
		dst[i * 4 + 0] = qfloat16(encode(static_cast<float>(r) * inv));
		dst[i * 4 + 1] = qfloat16(encode(static_cast<float>(g) * inv));
		dst[i * 4 + 2] = qfloat16(encode(static_cast<float>(b) * inv));
		dst[i * 4 + 3] = qfloat16(1.0f);
	}
	if (size) *size = image.size();
	return image;
}
