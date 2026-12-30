#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace qs::widgets {

///! Android-style fling scroller with a viscous spline and edge rebound.
/// A fling follows the AOSP SplineOverScroller distance/duration curve
/// (INFLEXION = 0.35, deceleration rate log(0.78)/log(0.9)); crossing a bound
/// drops into the reduced sticky overscroll and then springs back.
class OverScroller: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(qreal x READ x NOTIFY positionChanged);
	Q_PROPERTY(qreal y READ y NOTIFY positionChanged);
	Q_PROPERTY(qreal velocityX READ velocityX NOTIFY velocityChanged);
	Q_PROPERTY(qreal velocityY READ velocityY NOTIFY velocityChanged);
	Q_PROPERTY(bool finished READ isFinished NOTIFY finishedChanged);
	Q_PROPERTY(qreal friction READ friction WRITE setFriction NOTIFY frictionChanged);
	Q_PROPERTY(
	    qreal physicalCoeff READ physicalCoeff WRITE setPhysicalCoeff NOTIFY physicalCoeffChanged
	);
	Q_PROPERTY(
	    bool overscrollEnabled READ overscrollEnabled WRITE setOverscrollEnabled NOTIFY
	        overscrollEnabledChanged
	);
	Q_PROPERTY(
	    qreal overFlingFactor READ overFlingFactor WRITE setOverFlingFactor NOTIFY
	        overFlingFactorChanged
	);
	Q_PROPERTY(qreal maxOverfling READ maxOverfling WRITE setMaxOverfling NOTIFY maxOverflingChanged);
	Q_PROPERTY(qreal stickiness READ stickiness WRITE setStickiness NOTIFY stickinessChanged);
	Q_PROPERTY(qreal stickyRange READ stickyRange WRITE setStickyRange NOTIFY stickyRangeChanged);
	Q_PROPERTY(
	    qreal springStiffness READ springStiffness WRITE setSpringStiffness NOTIFY springChanged
	);
	Q_PROPERTY(qreal springDamping READ springDamping WRITE setSpringDamping NOTIFY springChanged);

public:
	explicit OverScroller(QObject* parent = nullptr);
	~OverScroller() override = default;
	Q_DISABLE_COPY_MOVE(OverScroller);

	/// Starts a spline fling. A negative nowMs uses the wall clock.
	Q_INVOKABLE void fling(
	    qreal startX,
	    qreal startY,
	    qreal velocityX,
	    qreal velocityY,
	    qreal minX,
	    qreal maxX,
	    qreal minY,
	    qreal maxY,
	    qreal nowMs = -1
	);
	/// Springs an out-of-bounds position back to the nearest bound.
	Q_INVOKABLE void springBack(
	    qreal startX,
	    qreal startY,
	    qreal minX,
	    qreal maxX,
	    qreal minY,
	    qreal maxY,
	    qreal nowMs = -1
	);
	/// Advances to nowMs and returns whether the scroller is still running.
	Q_INVOKABLE bool update(qreal nowMs = -1);
	Q_INVOKABLE bool computeScrollOffset(qreal nowMs = -1);
	Q_INVOKABLE void abortAnimation();

	/// The sticky drag curve: positions inside bounds are unchanged, while
	/// excess is compressed smoothly toward stickiness * stickyRange.
	Q_INVOKABLE [[nodiscard]] qreal stickyPosition(qreal value, qreal min, qreal max) const;
	/// The unconstrained fling distance for a velocity, in pixels.
	Q_INVOKABLE [[nodiscard]] qreal flingDistance(qreal velocity) const;
	/// The spline duration for a velocity, in milliseconds.
	Q_INVOKABLE [[nodiscard]] qreal flingDurationMs(qreal velocity) const;

	[[nodiscard]] qreal x() const { return this->mX; }
	[[nodiscard]] qreal y() const { return this->mY; }
	[[nodiscard]] qreal velocityX() const { return this->mVelocityX; }
	[[nodiscard]] qreal velocityY() const { return this->mVelocityY; }
	[[nodiscard]] bool isFinished() const { return this->mMode == Mode::Idle; }

	[[nodiscard]] qreal friction() const { return this->mFriction; }
	void setFriction(qreal friction);
	[[nodiscard]] qreal physicalCoeff() const { return this->mPhysicalCoeff; }
	void setPhysicalCoeff(qreal physicalCoeff);
	[[nodiscard]] bool overscrollEnabled() const { return this->mOverscrollEnabled; }
	void setOverscrollEnabled(bool enabled);
	[[nodiscard]] qreal overFlingFactor() const { return this->mOverFlingFactor; }
	void setOverFlingFactor(qreal factor);
	[[nodiscard]] qreal maxOverfling() const { return this->mMaxOverfling; }
	void setMaxOverfling(qreal distance);
	[[nodiscard]] qreal stickiness() const { return this->mStickiness; }
	void setStickiness(qreal stickiness);
	[[nodiscard]] qreal stickyRange() const { return this->mStickyRange; }
	void setStickyRange(qreal range);
	[[nodiscard]] qreal springStiffness() const { return this->mSpringStiffness; }
	void setSpringStiffness(qreal stiffness);
	[[nodiscard]] qreal springDamping() const { return this->mSpringDamping; }
	void setSpringDamping(qreal damping);

signals:
	void positionChanged();
	void velocityChanged();
	void finishedChanged();
	void frictionChanged();
	void physicalCoeffChanged();
	void overscrollEnabledChanged();
	void overFlingFactorChanged();
	void maxOverflingChanged();
	void stickinessChanged();
	void stickyRangeChanged();
	void springChanged();

private:
	enum class Mode : quint8 {
		Idle,
		Spline,
		Spring,
	};

	struct Axis {
		qreal start = 0;
		qreal target = 0;
		qreal velocity = 0;
		qreal minimum = 0;
		qreal maximum = 0;
		qreal durationMs = 0;
		qreal springStart = 0;
		qreal springTarget = 0;
		qreal springVelocity = 0;
	};

	struct Curve {
		qreal durationMs = 0;
		qreal velocity = 0;
		Axis x;
		Axis y;
	};

	void finishAnimation();
	qint64 resolveNow(qreal nowMs) const;
	void evaluateSpringAt(qreal now);

	Mode mMode = Mode::Idle;
	qint64 mSplineStartMs = 0;
	Curve mCurve;
	qint64 mSpringStartMs = 0;
	Axis mSpringX;
	Axis mSpringY;

	qreal mX = 0;
	qreal mY = 0;
	qreal mVelocityX = 0;
	qreal mVelocityY = 0;

	qreal mFriction = 0.015;
	qreal mPhysicalCoeff = 155000;
	bool mOverscrollEnabled = true;
	qreal mOverFlingFactor = 0.35;
	qreal mMaxOverfling = 180;
	qreal mStickiness = 0.55;
	qreal mStickyRange = 180;
	qreal mSpringStiffness = 450;
	qreal mSpringDamping = 38.08;
};

} // namespace qs::widgets
