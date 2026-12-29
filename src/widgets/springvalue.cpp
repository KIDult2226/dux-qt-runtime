#include "springvalue.hpp"
#include <algorithm>
#include <cmath>

#include "../core/spring.hpp"

namespace qs::widgets {

SpringValue::SpringValue(QObject* parent): QObject(parent) {
	this->mTimer.setInterval(8);
	this->mTimer.setTimerType(Qt::PreciseTimer);
	QObject::connect(&this->mTimer, &QTimer::timeout, this, &SpringValue::tick);
}

bool SpringValue::isSettled() const {
	return std::abs(this->mTarget - this->mValue) <= this->mPositionEpsilon
	    && std::abs(this->mVelocity) <= this->mVelocityEpsilon;
}

void SpringValue::setValueAndVelocity(qreal value, qreal velocity) {
	const auto valueChanged = !qFuzzyCompare(1 + this->mValue, 1 + value);
	const auto velocityChanged = !qFuzzyCompare(1 + this->mVelocity, 1 + velocity);
	this->mValue = value;
	this->mVelocity = velocity;
	if (valueChanged) emit this->valueChanged();
	if (velocityChanged) emit this->velocityChanged();
}

void SpringValue::updateSettleDuration() {
	const auto effectiveReduceMotion = this->mReduceMotion;
	const auto tau =
	    effectiveReduceMotion ? 0.0 : 2000.0 * this->mMass / std::max(1.0, this->mDamping);
	auto duration = 0;
	if (tau > 0) {
		const auto distance = std::abs(this->mTarget - this->mValue);
		duration = static_cast<int>(std::lround(
		    std::max(
		        tau * 3.0,
		        tau * std::log(std::max(distance, this->mPositionEpsilon) / this->mPositionEpsilon)
		    )
		));
	}
	if (duration != this->mSettleDurationMs) {
		this->mSettleDurationMs = duration;
		emit this->settleDurationMsChanged();
	}
}

void SpringValue::setRunning(bool running) {
	if (this->mRunning == running) return;
	this->mRunning = running;
	emit this->runningChanged();
	emit this->settledChanged();
	if (running) {
		if (this->mAutoAdvance) this->startTimer();
	} else {
		this->stopTimer();
		emit this->finished();
	}
}

void SpringValue::startTimer() {
	if (!this->mAutoAdvance || !this->mRunning) return;
	this->mClock.restart();
	this->mTimer.start();
}

void SpringValue::stopTimer() { this->mTimer.stop(); }

void SpringValue::tick() {
	if (!this->mRunning || !this->mAutoAdvance) return;
	const auto elapsedMs = this->mClock.isValid() ? this->mClock.restart() : this->mTimer.interval();
	this->advanceSeconds(static_cast<double>(elapsedMs) / 1000.0);
}

void SpringValue::snapTo(qreal value) {
	if (!std::isfinite(static_cast<double>(value))) return;
	const auto targetChanged = !qFuzzyCompare(1 + this->mTarget, 1 + value);
	this->mTarget = value;
	if (targetChanged) emit this->targetChanged();
	this->setValueAndVelocity(value, 0);
	this->mSettleDurationMs = 0;
	emit this->settleDurationMsChanged();
	this->setRunning(false);
}

void SpringValue::retarget(qreal target) { this->retargetWithVelocity(target, this->mVelocity); }

void SpringValue::setTarget(qreal target) { this->retarget(target); }

void SpringValue::retargetWithVelocity(qreal target, qreal velocity) {
	if (!std::isfinite(static_cast<double>(target))) return;
	if (!std::isfinite(static_cast<double>(velocity))) velocity = 0;
	if (!this->mEnabled || this->mReduceMotion) {
		this->snapTo(target);
		return;
	}
	if (this->mTarget == target && !this->mRunning
	    && std::abs(this->mValue - target) <= this->mPositionEpsilon
	    && std::abs(velocity) <= this->mVelocityEpsilon)
	{
		this->snapTo(target);
		return;
	}
	const auto targetChanged = !qFuzzyCompare(1 + this->mTarget, 1 + target);
	this->mTarget = target;
	if (targetChanged) emit this->targetChanged();
	this->setValueAndVelocity(this->mValue, velocity);
	this->updateSettleDuration();
	if (this->isSettled()) {
		this->setValueAndVelocity(target, 0);
		this->setRunning(false);
		return;
	}
	this->setRunning(true);
}

void SpringValue::advanceMs(qreal milliseconds) {
	if (!std::isfinite(static_cast<double>(milliseconds)) || milliseconds <= 0) return;
	this->advanceSeconds(static_cast<double>(milliseconds) / 1000.0);
}

void SpringValue::advanceSeconds(double seconds) {
	if (!this->mEnabled || !this->mRunning || this->mReduceMotion) return;
	if (!std::isfinite(seconds) || seconds <= 0) return;
	const auto matrix =
	    qs::core::springCoefficients(this->mStiffness, this->mDamping, this->mMass, seconds);
	const auto displacement = this->mValue - this->mTarget;
	const auto nextValue = this->mTarget + matrix[0] * displacement + matrix[1] * this->mVelocity;
	const auto nextVelocity = matrix[2] * displacement + matrix[3] * this->mVelocity;
	if (std::abs(this->mTarget - nextValue) <= this->mPositionEpsilon
	    && std::abs(nextVelocity) <= this->mVelocityEpsilon)
	{
		this->setValueAndVelocity(this->mTarget, 0);
		this->setRunning(false);
		return;
	}
	this->setValueAndVelocity(nextValue, nextVelocity);
}

void SpringValue::setStiffness(qreal stiffness) {
	if (!std::isfinite(static_cast<double>(stiffness)) || stiffness < 0
	    || this->mStiffness == stiffness)
		return;
	this->mStiffness = stiffness;
	emit this->stiffnessChanged();
	this->updateSettleDuration();
}

void SpringValue::setDamping(qreal damping) {
	if (!std::isfinite(static_cast<double>(damping)) || damping < 0 || this->mDamping == damping)
		return;
	this->mDamping = damping;
	emit this->dampingChanged();
	this->updateSettleDuration();
}

void SpringValue::setMass(qreal mass) {
	if (!std::isfinite(static_cast<double>(mass)) || mass <= 0 || this->mMass == mass) return;
	this->mMass = mass;
	emit this->massChanged();
	this->updateSettleDuration();
}

void SpringValue::setPositionEpsilon(qreal epsilon) {
	if (!std::isfinite(static_cast<double>(epsilon)) || epsilon <= 0
	    || this->mPositionEpsilon == epsilon)
		return;
	this->mPositionEpsilon = epsilon;
	emit this->positionEpsilonChanged();
	this->updateSettleDuration();
}

void SpringValue::setVelocityEpsilon(qreal epsilon) {
	if (!std::isfinite(static_cast<double>(epsilon)) || epsilon <= 0
	    || this->mVelocityEpsilon == epsilon)
		return;
	this->mVelocityEpsilon = epsilon;
	emit this->velocityEpsilonChanged();
}

void SpringValue::setEnabled(bool enabled) {
	if (this->mEnabled == enabled) return;
	this->mEnabled = enabled;
	emit this->enabledChanged();
	if (!enabled) {
		this->snapTo(this->mTarget);
		return;
	}
	this->retarget(this->mTarget);
}

void SpringValue::setReduceMotion(bool reduceMotion) {
	if (this->mReduceMotion == reduceMotion) return;
	this->mReduceMotion = reduceMotion;
	emit this->reduceMotionChanged();
	if (reduceMotion) this->snapTo(this->mTarget);
	else this->updateSettleDuration();
}

void SpringValue::setAutoAdvance(bool autoAdvance) {
	if (this->mAutoAdvance == autoAdvance) return;
	this->mAutoAdvance = autoAdvance;
	emit this->autoAdvanceChanged();
	if (!autoAdvance) this->stopTimer();
	else if (this->mRunning) this->startTimer();
}

} // namespace qs::widgets
