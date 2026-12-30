#include "overscroller.hpp"
#include <algorithm>
#include <cmath>

#include <qdatetime.h>

namespace qs::widgets {

namespace {

constexpr qreal DECELERATION_RATE = 2.35820181508; // log(0.78) / log(0.9)
constexpr qreal INFLEXION = 0.35;
constexpr qreal DURATION_EXPONENT = 1.0 / INFLEXION;
constexpr qreal POSITION_EPSILON = 0.05;
constexpr qreal VELOCITY_EPSILON = 0.5;
constexpr qreal MAX_SPRING_SECONDS = 5.0;

qreal clampValue(qreal value, qreal minimum, qreal maximum) {
	if (maximum < minimum) return minimum;
	return std::max(minimum, std::min(maximum, value));
}

qreal splineLog(qreal velocity, qreal friction, qreal physicalCoeff) {
	const auto product = std::max(1e-6, friction * physicalCoeff);
	return std::log(INFLEXION * std::abs(velocity) / product);
}

struct Evaluated {
	qreal position = 0;
	qreal velocity = 0;
};

Evaluated evaluateSplineAxis(
    const qreal start,
    const qreal target,
    const qreal durationMs,
    const qreal elapsedMs
) {
	if (durationMs <= 0) return {target, 0};
	const auto u = clampValue(elapsedMs / durationMs, 0.0, 1.0);
	if (u >= 1.0) return {target, 0};
	const auto remaining = 1.0 - u;
	const auto delta = target - start;
	const auto position = start + delta * (1.0 - std::pow(remaining, DURATION_EXPONENT));
	const auto velocity = delta * DURATION_EXPONENT * std::pow(remaining, DURATION_EXPONENT - 1.0)
	                    / (durationMs / 1000.0);
	return {position, velocity};
}

void springCoefficients(
    qreal stiffness,
    qreal damping,
    qreal seconds,
    qreal& c0,
    qreal& c1,
    qreal& c2,
    qreal& c3
) {
	if (seconds <= 0) {
		c0 = 1;
		c1 = 0;
		c2 = 0;
		c3 = 1;
		return;
	}
	const auto omegaSquared = std::max(0.0, stiffness);
	const auto decay = std::max(0.0, damping) / 2;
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
		c0 = (-fast * slowExp + slow * fastExp) / divisor;
		c1 = b;
		c2 = -omegaSquared * b;
		c3 = (slow * slowExp - fast * fastExp) / divisor;
		return;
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
	c0 = envelope * cosine + decay * b;
	c1 = b;
	c2 = -omegaSquared * b;
	c3 = envelope * cosine - decay * b;
}

} // namespace

OverScroller::OverScroller(QObject* parent): QObject(parent) {}

qint64 OverScroller::resolveNow(qreal nowMs) const {
	if (std::isfinite(static_cast<double>(nowMs)) && nowMs >= 0)
		return static_cast<qint64>(std::llround(nowMs));
	return QDateTime::currentMSecsSinceEpoch();
}

qreal OverScroller::flingDistance(qreal velocity) const {
	if (!std::isfinite(static_cast<double>(velocity)) || velocity == 0) return 0;
	const auto product = std::max(1e-6, this->mFriction * this->mPhysicalCoeff);
	const auto l = splineLog(velocity, this->mFriction, this->mPhysicalCoeff);
	return product * std::exp(DECELERATION_RATE / (DECELERATION_RATE - 1.0) * l);
}

qreal OverScroller::flingDurationMs(qreal velocity) const {
	if (!std::isfinite(static_cast<double>(velocity)) || velocity == 0) return 0;
	const auto l = splineLog(velocity, this->mFriction, this->mPhysicalCoeff);
	return 1000.0 * std::exp(l / (DECELERATION_RATE - 1.0));
}

qreal OverScroller::stickyPosition(qreal value, qreal minimum, qreal maximum) const {
	if (maximum < minimum) return minimum;
	if (value < minimum) {
		const auto excess = minimum - value;
		return minimum - excess * this->mStickiness / (1 + excess / std::max(1e-3, this->mStickyRange));
	}
	if (value > maximum) {
		const auto excess = value - maximum;
		return maximum + excess * this->mStickiness / (1 + excess / std::max(1e-3, this->mStickyRange));
	}
	return value;
}

void OverScroller::fling(
    qreal startX,
    qreal startY,
    qreal velocityX,
    qreal velocityY,
    qreal minX,
    qreal maxX,
    qreal minY,
    qreal maxY,
    qreal nowMs
) {
	this->mCurve = {};
	auto configure = [this](Axis& axis, qreal start, qreal velocity, qreal minimum, qreal maximum) {
		axis = {};
		axis.start = start;
		axis.velocity = velocity;
		axis.minimum = std::min(minimum, maximum);
		axis.maximum = std::max(minimum, maximum);
		if (!std::isfinite(static_cast<double>(velocity)) || velocity == 0
		    || axis.minimum == axis.maximum)
		{
			axis.target = clampValue(start, axis.minimum, axis.maximum);
			return;
		}
		const auto distance = this->flingDistance(velocity);
		const auto rawTarget = start + (velocity > 0 ? distance : -distance);
		auto target = clampValue(rawTarget, axis.minimum, axis.maximum);
		if (this->mOverscrollEnabled) {
			if (rawTarget < axis.minimum && start >= axis.minimum) {
				const auto excess = axis.minimum - rawTarget;
				const auto reduced = excess * this->mOverFlingFactor;
				target = axis.minimum
				       - (this->mMaxOverfling > 0
				              ? this->mMaxOverfling * reduced / (reduced + this->mMaxOverfling)
				              : reduced);
			} else if (rawTarget > axis.maximum && start <= axis.maximum) {
				const auto excess = rawTarget - axis.maximum;
				const auto reduced = excess * this->mOverFlingFactor;
				target = axis.maximum
				       + (this->mMaxOverfling > 0
				              ? this->mMaxOverfling * reduced / (reduced + this->mMaxOverfling)
				              : reduced);
			}
		}
		axis.target = target;
		const auto travel = std::abs(target - start);
		axis.durationMs =
		    travel <= 1e-9 ? 0 : std::max(1.0, 1000.0 * travel / (INFLEXION * std::abs(velocity)));
	};

	configure(this->mCurve.x, startX, velocityX, minX, maxX);
	configure(this->mCurve.y, startY, velocityY, minY, maxY);
	this->mCurve.durationMs = std::max(this->mCurve.x.durationMs, this->mCurve.y.durationMs);
	this->mSplineStartMs = this->resolveNow(nowMs);

	const auto wasFinished = this->isFinished();
	this->mX = startX;
	this->mY = startY;
	this->mVelocityX = 0;
	this->mVelocityY = 0;

	if (this->mCurve.durationMs <= 0) {
		this->mX = this->mCurve.x.target;
		this->mY = this->mCurve.y.target;
		this->mMode = Mode::Idle;
		if (!wasFinished) {
			emit this->positionChanged();
			emit this->velocityChanged();
			emit this->finishedChanged();
		}
		return;
	}

	this->mMode = Mode::Spline;
	if (wasFinished) emit this->finishedChanged();
	const auto x =
	    evaluateSplineAxis(this->mCurve.x.start, this->mCurve.x.target, this->mCurve.x.durationMs, 0);
	const auto y =
	    evaluateSplineAxis(this->mCurve.y.start, this->mCurve.y.target, this->mCurve.y.durationMs, 0);
	this->mX = x.position;
	this->mY = y.position;
	this->mVelocityX = x.velocity;
	this->mVelocityY = y.velocity;
	emit this->positionChanged();
	emit this->velocityChanged();
}

void OverScroller::springBack(
    qreal startX,
    qreal startY,
    qreal minX,
    qreal maxX,
    qreal minY,
    qreal maxY,
    qreal nowMs
) {
	this->mSpringX = {};
	this->mSpringY = {};
	this->mSpringX.minimum = std::min(minX, maxX);
	this->mSpringX.maximum = std::max(minX, maxX);
	this->mSpringY.minimum = std::min(minY, maxY);
	this->mSpringY.maximum = std::max(minY, maxY);
	this->mSpringX.springStart = startX;
	this->mSpringX.springTarget = clampValue(startX, this->mSpringX.minimum, this->mSpringX.maximum);
	this->mSpringY.springStart = startY;
	this->mSpringY.springTarget = clampValue(startY, this->mSpringY.minimum, this->mSpringY.maximum);
	this->mSpringX.springVelocity = 0;
	this->mSpringY.springVelocity = 0;
	this->mSpringStartMs = this->resolveNow(nowMs);
	this->mX = startX;
	this->mY = startY;
	this->mVelocityX = 0;
	this->mVelocityY = 0;

	if (this->mSpringX.springStart == this->mSpringX.springTarget
	    && this->mSpringY.springStart == this->mSpringY.springTarget)
	{
		this->finishAnimation();
		return;
	}

	const auto wasFinished = this->isFinished();
	this->mMode = Mode::Spring;
	if (wasFinished) emit this->finishedChanged();
	emit this->positionChanged();
	emit this->velocityChanged();
}

bool OverScroller::update(qreal nowMs) {
	if (this->mMode == Mode::Idle) return false;
	const auto now = this->resolveNow(nowMs);

	if (this->mMode == Mode::Spline) {
		const auto elapsed = std::max<qreal>(0, static_cast<qreal>(now - this->mSplineStartMs));
		const auto x = evaluateSplineAxis(
		    this->mCurve.x.start,
		    this->mCurve.x.target,
		    this->mCurve.x.durationMs,
		    elapsed
		);
		const auto y = evaluateSplineAxis(
		    this->mCurve.y.start,
		    this->mCurve.y.target,
		    this->mCurve.y.durationMs,
		    elapsed
		);
		this->mX = x.position;
		this->mY = y.position;
		this->mVelocityX = x.velocity;
		this->mVelocityY = y.velocity;
		emit this->positionChanged();
		emit this->velocityChanged();

		if (elapsed < this->mCurve.durationMs) return true;

		const auto outX = this->mCurve.x.target;
		const auto outY = this->mCurve.y.target;
		const auto outsideX = outX < this->mCurve.x.minimum || outX > this->mCurve.x.maximum;
		const auto outsideY = outY < this->mCurve.y.minimum || outY > this->mCurve.y.maximum;
		if (this->mOverscrollEnabled && (outsideX || outsideY)) {
			this->mSpringX = {};
			this->mSpringY = {};
			this->mSpringX.minimum = this->mCurve.x.minimum;
			this->mSpringX.maximum = this->mCurve.x.maximum;
			this->mSpringY.minimum = this->mCurve.y.minimum;
			this->mSpringY.maximum = this->mCurve.y.maximum;
			this->mSpringX.springStart = outX;
			this->mSpringX.springTarget =
			    clampValue(outX, this->mCurve.x.minimum, this->mCurve.x.maximum);
			this->mSpringY.springStart = outY;
			this->mSpringY.springTarget =
			    clampValue(outY, this->mCurve.y.minimum, this->mCurve.y.maximum);
			this->mSpringX.springVelocity = 0;
			this->mSpringY.springVelocity = 0;
			this->mSpringStartMs =
			    this->mSplineStartMs + static_cast<qint64>(std::llround(this->mCurve.durationMs));
			this->mMode = Mode::Spring;
			this->evaluateSpringAt(now);
			emit this->positionChanged();
			emit this->velocityChanged();
			return !this->isFinished();
		}
		this->mX = outX;
		this->mY = outY;
		this->finishAnimation();
		emit this->positionChanged();
		emit this->velocityChanged();
		return false;
	}

	this->evaluateSpringAt(now);
	if (!this->isFinished()) return true;
	emit this->positionChanged();
	emit this->velocityChanged();
	return false;
}

bool OverScroller::computeScrollOffset(qreal nowMs) { return this->update(nowMs); }

void OverScroller::evaluateSpringAt(qreal now) {
	const auto elapsedMs = std::max<qreal>(0, static_cast<qreal>(now - this->mSpringStartMs));
	const auto seconds = std::min(elapsedMs / 1000.0, MAX_SPRING_SECONDS);
	qreal c0, c1, c2, c3;
	springCoefficients(this->mSpringStiffness, this->mSpringDamping, seconds, c0, c1, c2, c3);
	auto evaluate = [&](const Axis& axis) -> Evaluated {
		const auto offset = axis.springStart - axis.springTarget;
		return {
		    axis.springTarget + c0 * offset + c1 * axis.springVelocity,
		    c2 * offset + c3 * axis.springVelocity,
		};
	};
	const auto x = evaluate(this->mSpringX);
	const auto y = evaluate(this->mSpringY);
	this->mX = x.position;
	this->mY = y.position;
	this->mVelocityX = x.velocity;
	this->mVelocityY = y.velocity;

	const auto settled = std::abs(this->mX - this->mSpringX.springTarget) <= POSITION_EPSILON
	                  && std::abs(this->mY - this->mSpringY.springTarget) <= POSITION_EPSILON
	                  && std::abs(this->mVelocityX) <= VELOCITY_EPSILON
	                  && std::abs(this->mVelocityY) <= VELOCITY_EPSILON;
	if (settled || seconds >= MAX_SPRING_SECONDS) {
		this->mX = this->mSpringX.springTarget;
		this->mY = this->mSpringY.springTarget;
		this->finishAnimation();
	}
}

void OverScroller::finishAnimation() {
	const auto wasFinished = this->isFinished();
	this->mMode = Mode::Idle;
	this->mVelocityX = 0;
	this->mVelocityY = 0;
	if (!wasFinished) emit this->finishedChanged();
}

void OverScroller::abortAnimation() {
	if (this->mMode == Mode::Idle) return;
	this->finishAnimation();
	emit this->velocityChanged();
}

void OverScroller::setFriction(qreal friction) {
	if (!std::isfinite(static_cast<double>(friction)) || friction <= 0 || this->mFriction == friction)
		return;
	this->mFriction = friction;
	emit this->frictionChanged();
}

void OverScroller::setPhysicalCoeff(qreal coefficient) {
	if (!std::isfinite(static_cast<double>(coefficient)) || coefficient <= 0
	    || this->mPhysicalCoeff == coefficient)
		return;
	this->mPhysicalCoeff = coefficient;
	emit this->physicalCoeffChanged();
}

void OverScroller::setOverscrollEnabled(bool enabled) {
	if (this->mOverscrollEnabled == enabled) return;
	this->mOverscrollEnabled = enabled;
	emit this->overscrollEnabledChanged();
}

void OverScroller::setOverFlingFactor(qreal factor) {
	if (!std::isfinite(static_cast<double>(factor)) || factor < 0 || this->mOverFlingFactor == factor)
		return;
	this->mOverFlingFactor = factor;
	emit this->overFlingFactorChanged();
}

void OverScroller::setMaxOverfling(qreal distance) {
	if (!std::isfinite(static_cast<double>(distance)) || distance < 0
	    || this->mMaxOverfling == distance)
		return;
	this->mMaxOverfling = distance;
	emit this->maxOverflingChanged();
}

void OverScroller::setStickiness(qreal stickiness) {
	if (!std::isfinite(static_cast<double>(stickiness)) || stickiness <= 0 || stickiness > 1
	    || this->mStickiness == stickiness)
		return;
	this->mStickiness = stickiness;
	emit this->stickinessChanged();
}

void OverScroller::setStickyRange(qreal range) {
	if (!std::isfinite(static_cast<double>(range)) || range <= 0 || this->mStickyRange == range)
		return;
	this->mStickyRange = range;
	emit this->stickyRangeChanged();
}

void OverScroller::setSpringStiffness(qreal stiffness) {
	if (!std::isfinite(static_cast<double>(stiffness)) || stiffness < 0
	    || this->mSpringStiffness == stiffness)
		return;
	this->mSpringStiffness = stiffness;
	emit this->springChanged();
}

void OverScroller::setSpringDamping(qreal damping) {
	if (!std::isfinite(static_cast<double>(damping)) || damping < 0
	    || this->mSpringDamping == damping)
		return;
	this->mSpringDamping = damping;
	emit this->springChanged();
}

} // namespace qs::widgets
