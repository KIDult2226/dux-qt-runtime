#include "velocitytracker.hpp"
#include <algorithm>
#include <cmath>

namespace qs::widgets {

namespace {
constexpr qreal MIN_DENOMINATOR = 1e-9;
}

VelocityTracker::VelocityTracker(QObject* parent): QObject(parent) {}

void VelocityTracker::reset() {
	if (this->mSamples.empty() && this->mCachedVelocity.isNull()) return;
	this->mSamples.clear();
	this->emitVelocityChanged();
	emit this->trackingChanged();
}

void VelocityTracker::addSample(qint64 timeMs, QPointF position) {
	if (!std::isfinite(static_cast<double>(position.x()))
	    || !std::isfinite(static_cast<double>(position.y())))
		return;

	if (!this->mSamples.empty() && timeMs < this->mSamples.back().timeMs) {
		// A clock reset starts a new gesture instead of producing a negative span.
		this->mSamples.clear();
	}
	this->mSamples.push_back({timeMs, position});
	this->prune(timeMs);
	if (this->mSamples.size() > 64)
		this->mSamples.erase(this->mSamples.begin(), this->mSamples.end() - 64);
	this->emitVelocityChanged();
}

void VelocityTracker::addSample(qreal x, qreal y, double timeMs) {
	if (!std::isfinite(static_cast<double>(timeMs))) return;
	this->addSample(static_cast<qint64>(std::llround(timeMs)), QPointF(x, y));
}

void VelocityTracker::prune(qint64 nowMs) {
	const auto horizonMs = std::max<qint64>(1, static_cast<qint64>(this->mHorizonMs));
	this->mSamples.erase(
	    std::remove_if(
	        this->mSamples.begin(),
	        this->mSamples.end(),
	        [nowMs, horizonMs](const Sample& sample) { return nowMs - sample.timeMs > horizonMs; }
	    ),
	    this->mSamples.end()
	);
}

QVector2D VelocityTracker::velocity() const {
	if (this->mSamples.size() < 2) return {};

	const auto reference = this->mSamples.front().timeMs;
	auto n = 0.0;
	auto sumT = 0.0;
	auto sumT2 = 0.0;
	auto sumX = 0.0;
	auto sumY = 0.0;
	auto sumTX = 0.0;
	auto sumTY = 0.0;

	for (const auto& sample: this->mSamples) {
		const auto t = static_cast<double>(sample.timeMs - reference);
		const auto x = static_cast<double>(sample.position.x());
		const auto y = static_cast<double>(sample.position.y());
		n += 1;
		sumT += t;
		sumT2 += t * t;
		sumX += x;
		sumY += y;
		sumTX += t * x;
		sumTY += t * y;
	}

	auto denominator = n * sumT2 - sumT * sumT;
	auto vx = 0.0;
	auto vy = 0.0;
	if (denominator > MIN_DENOMINATOR) {
		vx = (n * sumTX - sumT * sumX) / denominator * 1000;
		vy = (n * sumTY - sumT * sumY) / denominator * 1000;
	} else {
		const auto& first = this->mSamples.front();
		const auto& last = this->mSamples.back();
		const auto span = static_cast<double>(last.timeMs - first.timeMs);
		if (span > 0) {
			vx = static_cast<double>(last.position.x() - first.position.x()) / span * 1000;
			vy = static_cast<double>(last.position.y() - first.position.y()) / span * 1000;
		}
	}

	if (!std::isfinite(vx)) vx = 0;
	if (!std::isfinite(vy)) vy = 0;

	auto result = QVector2D(static_cast<float>(vx), static_cast<float>(vy));
	if (this->mMaxVelocity > 0) {
		const auto magnitude = static_cast<double>(result.length());
		if (magnitude > this->mMaxVelocity)
			result *= static_cast<float>(this->mMaxVelocity / magnitude);
	}
	return result;
}

qreal VelocityTracker::velocityX() const { return this->velocity().x(); }
qreal VelocityTracker::velocityY() const { return this->velocity().y(); }

bool VelocityTracker::hasVelocity() const {
	const auto current = this->velocity();
	return std::abs(static_cast<double>(current.x())) > 0.1
	    || std::abs(static_cast<double>(current.y())) > 0.1;
}

void VelocityTracker::setMaxVelocity(qreal maxVelocity) {
	if (maxVelocity < 0 || !std::isfinite(static_cast<double>(maxVelocity))) return;
	if (this->mMaxVelocity == maxVelocity) return;
	this->mMaxVelocity = maxVelocity;
	emit this->maxVelocityChanged();
	this->emitVelocityChanged();
}

void VelocityTracker::setHorizonMs(qint32 horizonMs) {
	if (horizonMs < 1 || this->mHorizonMs == horizonMs) return;
	this->mHorizonMs = horizonMs;
	emit this->horizonMsChanged();
	if (!this->mSamples.empty()) this->prune(this->mSamples.back().timeMs);
	this->emitVelocityChanged();
}

void VelocityTracker::emitVelocityChanged() {
	const auto next = this->velocity();
	if (qFuzzyCompare(1 + next.x(), 1 + this->mCachedVelocity.x())
	    && qFuzzyCompare(1 + next.y(), 1 + this->mCachedVelocity.y()))
	{
		return;
	}
	this->mCachedVelocity = next;
	emit this->velocityChanged();
}

} // namespace qs::widgets
