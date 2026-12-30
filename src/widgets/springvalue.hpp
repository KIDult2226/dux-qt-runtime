#pragma once

#include <qelapsedtimer.h>
#include <qobject.h>
#include <qqmlintegration.h>
#include <qtimer.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace qs::widgets {

///! A damped spring scalar with analytic stepping and velocity-carrying retargets.
/// Matches the QML SpringMotion definition: stiffness/damping/mass are absolute
/// coefficients, and advance() uses the exact closed-form damped oscillator.
class SpringValue: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	Q_PROPERTY(qreal value READ value NOTIFY valueChanged);
	Q_PROPERTY(qreal target READ target WRITE setTarget NOTIFY targetChanged);
	Q_PROPERTY(qreal velocity READ velocity NOTIFY velocityChanged);
	Q_PROPERTY(qreal stiffness READ stiffness WRITE setStiffness NOTIFY stiffnessChanged);
	Q_PROPERTY(qreal damping READ damping WRITE setDamping NOTIFY dampingChanged);
	Q_PROPERTY(qreal mass READ mass WRITE setMass NOTIFY massChanged);
	Q_PROPERTY(
	    qreal positionEpsilon READ positionEpsilon WRITE setPositionEpsilon NOTIFY
	        positionEpsilonChanged
	);
	Q_PROPERTY(
	    qreal velocityEpsilon READ velocityEpsilon WRITE setVelocityEpsilon NOTIFY
	        velocityEpsilonChanged
	);
	Q_PROPERTY(int settleDurationMs READ settleDurationMs NOTIFY settleDurationMsChanged);
	Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged);
	Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY reduceMotionChanged);
	Q_PROPERTY(bool autoAdvance READ autoAdvance WRITE setAutoAdvance NOTIFY autoAdvanceChanged);
	Q_PROPERTY(bool running READ running NOTIFY runningChanged);
	Q_PROPERTY(bool settled READ settled NOTIFY settledChanged);

public:
	explicit SpringValue(QObject* parent = nullptr);
	~SpringValue() override = default;
	Q_DISABLE_COPY_MOVE(SpringValue);

	Q_INVOKABLE void snapTo(qreal value);
	Q_INVOKABLE void retarget(qreal target);
	Q_INVOKABLE void retargetWithVelocity(qreal target, qreal velocity);
	Q_INVOKABLE void advanceMs(qreal milliseconds);
	void advanceSeconds(double seconds);

	[[nodiscard]] bool isSettled() const;
	[[nodiscard]] qreal value() const { return this->mValue; }
	[[nodiscard]] qreal target() const { return this->mTarget; }
	void setTarget(qreal target);
	[[nodiscard]] qreal velocity() const { return this->mVelocity; }

	[[nodiscard]] qreal stiffness() const { return this->mStiffness; }
	void setStiffness(qreal stiffness);
	[[nodiscard]] qreal damping() const { return this->mDamping; }
	void setDamping(qreal damping);
	[[nodiscard]] qreal mass() const { return this->mMass; }
	void setMass(qreal mass);
	[[nodiscard]] qreal positionEpsilon() const { return this->mPositionEpsilon; }
	void setPositionEpsilon(qreal epsilon);
	[[nodiscard]] qreal velocityEpsilon() const { return this->mVelocityEpsilon; }
	void setVelocityEpsilon(qreal epsilon);
	[[nodiscard]] int settleDurationMs() const { return this->mSettleDurationMs; }

	[[nodiscard]] bool enabled() const { return this->mEnabled; }
	void setEnabled(bool enabled);
	[[nodiscard]] bool reduceMotion() const { return this->mReduceMotion; }
	void setReduceMotion(bool reduceMotion);
	[[nodiscard]] bool autoAdvance() const { return this->mAutoAdvance; }
	void setAutoAdvance(bool autoAdvance);
	[[nodiscard]] bool running() const { return this->mRunning; }
	[[nodiscard]] bool settled() const { return !this->mRunning; }

signals:
	void valueChanged();
	void targetChanged();
	void velocityChanged();
	void stiffnessChanged();
	void dampingChanged();
	void massChanged();
	void positionEpsilonChanged();
	void velocityEpsilonChanged();
	void settleDurationMsChanged();
	void enabledChanged();
	void reduceMotionChanged();
	void autoAdvanceChanged();
	void runningChanged();
	void settledChanged();
	void finished();

private slots:
	void tick();

private:
	void setValueAndVelocity(qreal value, qreal velocity);
	void updateSettleDuration();
	void setRunning(bool running);
	void startTimer();
	void stopTimer();

	qreal mValue = 0;
	qreal mTarget = 0;
	qreal mVelocity = 0;
	qreal mStiffness = 100;
	qreal mDamping = 16;
	qreal mMass = 1;
	qreal mPositionEpsilon = 0.01;
	qreal mVelocityEpsilon = 0.01;
	int mSettleDurationMs = 0;
	bool mEnabled = true;
	bool mReduceMotion = false;
	bool mAutoAdvance = true;
	bool mRunning = false;
	QTimer mTimer;
	QElapsedTimer mClock;
};

} // namespace qs::widgets
