#include "stretchedgeeffect.hpp"
#include <algorithm>
#include <cmath>

#include <qdatetime.h>

namespace qs::widgets {

namespace {
constexpr qreal STRETCH_EPSILON = 1e-4;
constexpr qreal VELOCITY_EPSILON = 1e-3;
constexpr qreal MAX_SECONDS = 4.0;
constexpr qreal MAX_RELEASE_VELOCITY = 12.0;
} // namespace

StretchEdgeEffect::StretchEdgeEffect(QObject* parent): QObject(parent) {}

qreal StretchEdgeEffect::stretchForPull(qreal pull) const {
	if (pull == 0 || this->mPullResistance <= 0) return 0;
	const auto distance = std::abs(pull);
	const auto magnitude = this->mMaxStretch * distance / (distance + this->mPullResistance);
	return pull > 0 ? magnitude : -magnitude;
}

void StretchEdgeEffect::updateStretch(qreal nextStretch) {
	if (qFuzzyCompare(1 + this->mStretch, 1 + nextStretch)) return;
	this->mStretch = nextStretch;
	emit this->stretchChanged();
}

void StretchEdgeEffect::pullBy(qreal deltaDistance) {
	if (!std::isfinite(static_cast<double>(deltaDistance))) return;
	if (this->mAnimating) {
		this->mAnimating = false;
		emit this->animatingChanged();
	}
	this->mPullDistance += deltaDistance;
	if (this->mPullDistance == 0) this->mPullDistance = 0; // normalize -0
	this->mVelocity = 0;
	emit this->pullDistanceChanged();
	emit this->velocityChanged();
	this->updateStretch(this->stretchForPull(this->mPullDistance));
}

qreal StretchEdgeEffect::springCoefficient(qreal seconds, int index) const {
	if (seconds <= 0) return index == 0 || index == 3 ? 1.0 : 0.0;
	const auto omegaSquared = std::max(0.0, this->mSpringStiffness);
	const auto decay = std::max(0.0, this->mSpringDamping) / 2;
	const auto discriminant = decay * decay - omegaSquared;
	const auto tolerance = 1e-10 * std::max(1.0, omegaSquared);
	if (discriminant > tolerance) {
		const auto root = std::sqrt(discriminant);
		const auto slow = -omegaSquared / (decay + root);
		const auto fast = -decay - root;
		const auto slowExp = std::exp(slow * seconds);
		const auto fastExp = std::exp(fast * seconds);
		const auto divisor = slow - fast;
		const auto b = (slowExp - fastExp) / divisor;
		switch (index) {
		case 0: return (-fast * slowExp + slow * fastExp) / divisor;
		case 1: return b;
		case 2: return -omegaSquared * b;
		default: return (slow * slowExp - fast * fastExp) / divisor;
		}
	}
	const auto envelope = std::exp(-decay * seconds);
	auto cosine = 1.0;
	auto sine = seconds;
	if (discriminant < -tolerance) {
		const auto frequency = std::sqrt(-discriminant);
		cosine = std::cos(frequency * seconds);
		sine = std::sin(frequency * seconds) / frequency;
	}
	const auto b = envelope * sine;
	switch (index) {
	case 0: return envelope * cosine + decay * b;
	case 1: return b;
	case 2: return -omegaSquared * b;
	default: return envelope * cosine - decay * b;
	}
}

qint64 StretchEdgeEffect::resolveNow(qreal nowMs) const {
	if (std::isfinite(static_cast<double>(nowMs)) && nowMs >= 0)
		return static_cast<qint64>(std::llround(nowMs));
	return QDateTime::currentMSecsSinceEpoch();
}

void StretchEdgeEffect::release(qreal velocityPxPerSecond, qreal nowMs) {
	if (this->mStretch == 0 && this->mPullDistance == 0 && !this->mAnimating) return;
	auto mappedVelocity = 0.0;
	if (std::isfinite(static_cast<double>(velocityPxPerSecond))) {
		const auto scale = this->mPullResistance > 0 ? this->mMaxStretch / this->mPullResistance : 0.01;
		mappedVelocity =
		    std::clamp(velocityPxPerSecond * scale, -MAX_RELEASE_VELOCITY, MAX_RELEASE_VELOCITY);
	}
	this->mSpringStartStretch = this->mStretch;
	this->mSpringStartVelocity = mappedVelocity;
	this->mSpringStartMs = this->resolveNow(nowMs);
	this->mVelocity = this->mSpringStartVelocity;
	emit this->velocityChanged();
	const auto wasAnimating = this->mAnimating;
	this->mAnimating = true;
	if (!wasAnimating) emit this->animatingChanged();
}

bool StretchEdgeEffect::advance(qreal nowMs) {
	if (!this->mAnimating) return false;
	const auto elapsed =
	    std::max<qreal>(0, static_cast<qreal>(this->resolveNow(nowMs) - this->mSpringStartMs));
	const auto seconds = std::min(elapsed / 1000.0, MAX_SECONDS);
	const auto c0 = this->springCoefficient(seconds, 0);
	const auto c1 = this->springCoefficient(seconds, 1);
	const auto c2 = this->springCoefficient(seconds, 2);
	const auto c3 = this->springCoefficient(seconds, 3);
	const auto nextStretch = c0 * this->mSpringStartStretch + c1 * this->mSpringStartVelocity;
	const auto nextVelocity = c2 * this->mSpringStartStretch + c3 * this->mSpringStartVelocity;
	this->mVelocity = nextVelocity;
	emit this->velocityChanged();

	const auto settled =
	    std::abs(nextStretch) <= STRETCH_EPSILON && std::abs(nextVelocity) <= VELOCITY_EPSILON;
	if (settled || seconds >= MAX_SECONDS) {
		this->mStretch = 0;
		this->mPullDistance = 0;
		this->mVelocity = 0;
		this->mAnimating = false;
		emit this->stretchChanged();
		emit this->pullDistanceChanged();
		emit this->velocityChanged();
		emit this->animatingChanged();
		emit this->finished();
		return false;
	}
	this->updateStretch(nextStretch);
	return true;
}

void StretchEdgeEffect::reset() {
	const auto hadAnimation = this->mAnimating;
	const auto changed = this->mStretch != 0 || this->mPullDistance != 0 || this->mVelocity != 0;
	this->mStretch = 0;
	this->mPullDistance = 0;
	this->mVelocity = 0;
	this->mAnimating = false;
	if (changed) {
		emit this->stretchChanged();
		emit this->pullDistanceChanged();
		emit this->velocityChanged();
	}
	if (hadAnimation) emit this->animatingChanged();
	if (changed || hadAnimation) emit this->finished();
}

void StretchEdgeEffect::setMaxStretch(qreal maxStretch) {
	if (!std::isfinite(static_cast<double>(maxStretch)) || maxStretch <= 0
	    || this->mMaxStretch == maxStretch)
		return;
	this->mMaxStretch = maxStretch;
	emit this->maxStretchChanged();
	if (!this->mAnimating) this->updateStretch(this->stretchForPull(this->mPullDistance));
}

void StretchEdgeEffect::setPullResistance(qreal resistance) {
	if (!std::isfinite(static_cast<double>(resistance)) || resistance <= 0
	    || this->mPullResistance == resistance)
		return;
	this->mPullResistance = resistance;
	emit this->pullResistanceChanged();
	if (!this->mAnimating) this->updateStretch(this->stretchForPull(this->mPullDistance));
}

void StretchEdgeEffect::setSpringStiffness(qreal stiffness) {
	if (!std::isfinite(static_cast<double>(stiffness)) || stiffness < 0
	    || this->mSpringStiffness == stiffness)
		return;
	this->mSpringStiffness = stiffness;
	emit this->springChanged();
}

void StretchEdgeEffect::setSpringDamping(qreal damping) {
	if (!std::isfinite(static_cast<double>(damping)) || damping < 0
	    || this->mSpringDamping == damping)
		return;
	this->mSpringDamping = damping;
	emit this->springChanged();
}

} // namespace qs::widgets
