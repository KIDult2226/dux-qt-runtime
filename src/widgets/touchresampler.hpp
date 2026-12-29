#pragma once

#include <vector>

#include <qobject.h>
#include <qpoint.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>
#include <qtypes.h>
#include <qvariant.h>

namespace qs::widgets {

///! Resamples irregular touch samples onto a steady cadence.
/// Each gesture begins with its raw sample; later intermediate points are
/// linearly interpolated between consecutive raw samples at a fixed interval.
class TouchResampler: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(qreal intervalMs READ intervalMs WRITE setIntervalMs NOTIFY intervalMsChanged);
	Q_PROPERTY(qreal maxGapMs READ maxGapMs WRITE setMaxGapMs NOTIFY maxGapMsChanged);
	Q_PROPERTY(bool active READ isActive NOTIFY activeChanged);

public:
	struct Sample {
		qint64 timeMs;
		QPointF position;
	};

	explicit TouchResampler(QObject* parent = nullptr);
	~TouchResampler() override = default;
	Q_DISABLE_COPY_MOVE(TouchResampler);

	/// Feeds a raw sample and returns the resampled points produced for it.
	std::vector<Sample> process(qint64 timeMs, QPointF position);
	/// Emits the final raw point if the cadence has not reached it yet, then resets.
	std::vector<Sample> finish();
	Q_INVOKABLE void reset();

	Q_INVOKABLE QVariantList addSample(qreal x, qreal y, double timeMs);
	Q_INVOKABLE QVariantList flush();

	[[nodiscard]] qreal intervalMs() const { return this->mIntervalMs; }
	void setIntervalMs(qreal intervalMs);
	[[nodiscard]] qreal maxGapMs() const { return this->mMaxGapMs; }
	void setMaxGapMs(qreal maxGapMs);
	[[nodiscard]] bool isActive() const { return this->mActive; }

signals:
	void intervalMsChanged();
	void maxGapMsChanged();
	void activeChanged();

private:
	static QVariantList toVariantList(const std::vector<Sample>& samples);
	void setActive(bool active);

	qreal mIntervalMs = 8;
	qreal mMaxGapMs = 120;
	bool mActive = false;
	qint64 mLastTimeMs = 0;
	qint64 mLastEmittedTimeMs = 0;
	double mNextTimeMs = 0;
	QPointF mLastPosition;
};

} // namespace qs::widgets
