#include "touchresampler.hpp"
#include <algorithm>
#include <cmath>

namespace qs::widgets {

TouchResampler::TouchResampler(QObject* parent): QObject(parent) {}

void TouchResampler::reset() {
	this->mActive = false;
	this->mLastTimeMs = 0;
	this->mLastEmittedTimeMs = 0;
	this->mNextTimeMs = 0;
	this->mLastPosition = {};
	emit this->activeChanged();
}

void TouchResampler::setActive(bool active) {
	if (this->mActive == active) return;
	this->mActive = active;
	emit this->activeChanged();
}

std::vector<TouchResampler::Sample> TouchResampler::process(qint64 timeMs, QPointF position) {
	if (!std::isfinite(static_cast<double>(position.x()))
	    || !std::isfinite(static_cast<double>(position.y())))
		return {};

	std::vector<Sample> output;
	const auto interval = this->mIntervalMs;
	const auto gap = this->mMaxGapMs;
	const auto outsideGesture = !this->mActive || timeMs < this->mLastTimeMs
	                         || (gap > 0 && timeMs - this->mLastTimeMs > gap) || interval <= 0.5
	                         || !std::isfinite(static_cast<double>(interval));

	if (outsideGesture) {
		this->mActive = true;
		this->mLastTimeMs = timeMs;
		this->mLastEmittedTimeMs = timeMs;
		this->mLastPosition = position;
		this->mNextTimeMs = static_cast<double>(timeMs) + std::max(0.5, interval);
		output.push_back({timeMs, position});
		emit this->activeChanged();
		return output;
	}

	if (timeMs == this->mLastTimeMs) {
		this->mLastPosition = position;
		return output;
	}

	const auto previousTime = this->mLastTimeMs;
	const auto previousPosition = this->mLastPosition;
	const auto span = static_cast<double>(timeMs - previousTime);
	const auto tolerance = 1e-6;

	while (this->mNextTimeMs <= static_cast<double>(timeMs) + tolerance) {
		const auto alpha = std::clamp((this->mNextTimeMs - previousTime) / span, 0.0, 1.0);
		const auto interpolated = previousPosition + (position - previousPosition) * alpha;
		const auto sampleTime = static_cast<qint64>(std::llround(this->mNextTimeMs));
		output.push_back({sampleTime, interpolated});
		this->mLastEmittedTimeMs = sampleTime;
		this->mNextTimeMs += std::max(0.5, interval);
	}

	this->mLastTimeMs = timeMs;
	this->mLastPosition = position;
	return output;
}

std::vector<TouchResampler::Sample> TouchResampler::finish() {
	std::vector<Sample> output;
	if (this->mActive && this->mLastEmittedTimeMs < this->mLastTimeMs)
		output.push_back({this->mLastTimeMs, this->mLastPosition});
	if (this->mActive) {
		this->mActive = false;
		this->mLastTimeMs = 0;
		this->mLastEmittedTimeMs = 0;
		this->mNextTimeMs = 0;
		this->mLastPosition = {};
		emit this->activeChanged();
	}
	return output;
}

QVariantList TouchResampler::toVariantList(const std::vector<Sample>& samples) {
	auto list = QVariantList();
	list.reserve(static_cast<qsizetype>(samples.size()));
	for (const auto& sample: samples) {
		list.append(
		    QVariantMap {
		        {QStringLiteral("x"), sample.position.x()},
		        {QStringLiteral("y"), sample.position.y()},
		        {QStringLiteral("time"), static_cast<double>(sample.timeMs)},
		    }
		);
	}
	return list;
}

QVariantList TouchResampler::addSample(qreal x, qreal y, double timeMs) {
	if (!std::isfinite(static_cast<double>(timeMs))) return {};
	return toVariantList(this->process(static_cast<qint64>(std::llround(timeMs)), QPointF(x, y)));
}

QVariantList TouchResampler::flush() { return toVariantList(this->finish()); }

void TouchResampler::setIntervalMs(qreal intervalMs) {
	if (!std::isfinite(static_cast<double>(intervalMs)) || intervalMs <= 0) return;
	if (this->mIntervalMs == intervalMs) return;
	this->mIntervalMs = intervalMs;
	emit this->intervalMsChanged();
}

void TouchResampler::setMaxGapMs(qreal maxGapMs) {
	if (!std::isfinite(static_cast<double>(maxGapMs)) || maxGapMs <= 0) return;
	if (this->mMaxGapMs == maxGapMs) return;
	this->mMaxGapMs = maxGapMs;
	emit this->maxGapMsChanged();
}

} // namespace qs::widgets
