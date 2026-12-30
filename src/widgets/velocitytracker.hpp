#pragma once

#include <vector>

#include <qobject.h>
#include <qpoint.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>
#include <qtypes.h>
#include <qvector2d.h>

namespace qs::widgets {

///! Estimates the velocity of a pointer gesture from recent position samples.
/// Fits a least-squares line to samples inside a sliding time horizon, in
/// pixels per second, with an optional magnitude clamp.
class VelocityTracker: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(qreal velocityX READ velocityX NOTIFY velocityChanged);
	Q_PROPERTY(qreal velocityY READ velocityY NOTIFY velocityChanged);
	Q_PROPERTY(QVector2D velocity READ velocity NOTIFY velocityChanged);
	Q_PROPERTY(qreal maxVelocity READ maxVelocity WRITE setMaxVelocity NOTIFY maxVelocityChanged);
	Q_PROPERTY(qint32 horizonMs READ horizonMs WRITE setHorizonMs NOTIFY horizonMsChanged);
	Q_PROPERTY(bool tracking READ isTracking NOTIFY trackingChanged);
	Q_PROPERTY(bool hasVelocity READ hasVelocity NOTIFY velocityChanged);

public:
	struct Sample {
		qint64 timeMs;
		QPointF position;
	};

	explicit VelocityTracker(QObject* parent = nullptr);
	~VelocityTracker() override = default;
	Q_DISABLE_COPY_MOVE(VelocityTracker);

	Q_INVOKABLE void reset();
	void addSample(qint64 timeMs, QPointF position);
	Q_INVOKABLE void addSample(qreal x, qreal y, double timeMs);

	[[nodiscard]] qreal velocityX() const;
	[[nodiscard]] qreal velocityY() const;
	[[nodiscard]] QVector2D velocity() const;
	[[nodiscard]] bool isTracking() const { return !this->mSamples.empty(); }
	[[nodiscard]] bool hasVelocity() const;

	[[nodiscard]] qreal maxVelocity() const { return this->mMaxVelocity; }
	void setMaxVelocity(qreal maxVelocity);
	[[nodiscard]] qint32 horizonMs() const { return this->mHorizonMs; }
	void setHorizonMs(qint32 horizonMs);

signals:
	void velocityChanged();
	void maxVelocityChanged();
	void horizonMsChanged();
	void trackingChanged();

private:
	void prune(qint64 nowMs);
	void emitVelocityChanged();

	std::vector<Sample> mSamples;
	qreal mMaxVelocity = 8000;
	qint32 mHorizonMs = 100;
	QVector2D mCachedVelocity;
};

} // namespace qs::widgets
