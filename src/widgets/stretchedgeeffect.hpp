#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace qs::widgets {

///! Pull and rebound state for an Android-style stretch edge effect.
/// Pulling accumulates a signed distance and maps it nonlinearly to a bounded
/// stretch fraction. Releasing runs a damped spring back to zero.
class StretchEdgeEffect: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(qreal stretch READ stretch NOTIFY stretchChanged);
	Q_PROPERTY(qreal pullDistance READ pullDistance NOTIFY pullDistanceChanged);
	Q_PROPERTY(qreal velocity READ velocity NOTIFY velocityChanged);
	Q_PROPERTY(qreal maxStretch READ maxStretch WRITE setMaxStretch NOTIFY maxStretchChanged);
	Q_PROPERTY(
	    qreal pullResistance READ pullResistance WRITE setPullResistance NOTIFY pullResistanceChanged
	);
	Q_PROPERTY(
	    qreal springStiffness READ springStiffness WRITE setSpringStiffness NOTIFY springChanged
	);
	Q_PROPERTY(qreal springDamping READ springDamping WRITE setSpringDamping NOTIFY springChanged);
	Q_PROPERTY(bool animating READ isAnimating NOTIFY animatingChanged);
	Q_PROPERTY(bool finished READ isFinished NOTIFY animatingChanged);

public:
	explicit StretchEdgeEffect(QObject* parent = nullptr);
	~StretchEdgeEffect() override = default;
	Q_DISABLE_COPY_MOVE(StretchEdgeEffect);

	Q_INVOKABLE void pullBy(qreal deltaDistance);
	Q_INVOKABLE void release(qreal velocityPxPerSecond = 0, qreal nowMs = -1);
	/// Advances toward the rebound and returns whether it is still animating.
	Q_INVOKABLE bool advance(qreal nowMs = -1);
	Q_INVOKABLE void reset();

	[[nodiscard]] qreal stretch() const { return this->mStretch; }
	[[nodiscard]] qreal pullDistance() const { return this->mPullDistance; }
	[[nodiscard]] qreal velocity() const { return this->mVelocity; }
	[[nodiscard]] bool isAnimating() const { return this->mAnimating; }
	[[nodiscard]] bool isFinished() const { return !this->mAnimating; }

	[[nodiscard]] qreal maxStretch() const { return this->mMaxStretch; }
	void setMaxStretch(qreal maxStretch);
	[[nodiscard]] qreal pullResistance() const { return this->mPullResistance; }
	void setPullResistance(qreal resistance);
	[[nodiscard]] qreal springStiffness() const { return this->mSpringStiffness; }
	void setSpringStiffness(qreal stiffness);
	[[nodiscard]] qreal springDamping() const { return this->mSpringDamping; }
	void setSpringDamping(qreal damping);

signals:
	void stretchChanged();
	void pullDistanceChanged();
	void velocityChanged();
	void maxStretchChanged();
	void pullResistanceChanged();
	void springChanged();
	void animatingChanged();
	void finished();

private:
	qreal stretchForPull(qreal pull) const;
	qint64 resolveNow(qreal nowMs) const;
	void updateStretch(qreal nextStretch);
	qreal springCoefficient(qreal seconds, int index) const;

	qreal mStretch = 0;
	qreal mPullDistance = 0;
	qreal mVelocity = 0;
	qreal mMaxStretch = 0.30;
	qreal mPullResistance = 180;
	qreal mSpringStiffness = 420;
	qreal mSpringDamping = 34.8; // 2 * 0.85 * sqrt(420)
	bool mAnimating = false;
	qint64 mSpringStartMs = 0;
	qreal mSpringStartStretch = 0;
	qreal mSpringStartVelocity = 0;
};

} // namespace qs::widgets
