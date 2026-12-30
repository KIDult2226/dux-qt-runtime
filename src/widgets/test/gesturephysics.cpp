#include <cmath>
#include <limits>

#include <qtest.h>
#include <qtestcase.h>

#include "../overscroller.hpp"
#include "../springvalue.hpp"
#include "../stretchedgeeffect.hpp"
#include "../touchresampler.hpp"
#include "../velocitytracker.hpp"

using namespace qs::widgets;

class TestGesturePhysics: public QObject {
	Q_OBJECT;

private slots:
	void velocityTrackerFitsRecentSamples();
	void velocityTrackerPrunesAndClamps();
	void touchResamplerInterpolatesOntoCadence();
	void touchResamplerStartsNewGestureAfterGap();
	void overScrollerFlingMatchesSpline();
	void overScrollerOverscrollSpringsBack();
	void overScrollerStickyCurveIsBounded();
	void overScrollerSpringBackFromOutside();
	void stretchEdgeEffectPullsAndRebounds();
	void springValueCarriesVelocity();
	void springValueMatchesAnalyticStep();
	void springValueReducedMotionAndTimer();
};

void TestGesturePhysics::velocityTrackerFitsRecentSamples() {
	auto tracker = VelocityTracker();
	tracker.setMaxVelocity(0);
	tracker.addSample(0, QPointF(0, 0));
	tracker.addSample(16, QPointF(160, 20));
	tracker.addSample(32, QPointF(320, 40));
	QVERIFY(tracker.isTracking());
	QVERIFY(tracker.hasVelocity());
	QVERIFY(std::abs(tracker.velocityX() - 10000.0) < 0.01);
	QVERIFY(std::abs(tracker.velocityY() - 1250.0) < 0.01);
	tracker.addSample(48, QPointF(480, 60));
	QVERIFY(std::abs(tracker.velocityX() - 10000.0) < 0.01);
	QVERIFY(std::abs(tracker.velocityY() - 1250.0) < 0.01);
	tracker.reset();
	QVERIFY(!tracker.isTracking());
	QCOMPARE(tracker.velocityX(), 0.0);
}

void TestGesturePhysics::velocityTrackerPrunesAndClamps() {
	auto tracker = VelocityTracker();
	QCOMPARE(tracker.horizonMs(), 100);
	tracker.addSample(0, QPointF(0, 0));
	tracker.addSample(50, QPointF(50, 0));
	tracker.addSample(250, QPointF(50, 0));
	QCOMPARE(tracker.velocityX(), 0.0);

	auto clamped = VelocityTracker();
	clamped.addSample(0, QPointF(0, 0));
	clamped.addSample(10, QPointF(1000, 0));
	QVERIFY(std::abs(clamped.velocityX() - clamped.maxVelocity()) < 0.01);
	clamped.setMaxVelocity(100);
	QVERIFY(std::abs(clamped.velocityX() - 100.0) < 0.01);
}

void TestGesturePhysics::touchResamplerInterpolatesOntoCadence() {
	auto resampler = TouchResampler();
	resampler.setIntervalMs(10);
	auto first = resampler.process(0, QPointF(0, 0));
	QCOMPARE(first.size(), std::size_t(1));
	QCOMPARE(first[0].timeMs, qint64(0));
	QVERIFY(resampler.isActive());

	auto second = resampler.process(25, QPointF(100, 0));
	QCOMPARE(second.size(), std::size_t(2));
	QCOMPARE(second[0].timeMs, qint64(10));
	QCOMPARE(second[0].position.x(), 40.0);
	QCOMPARE(second[1].timeMs, qint64(20));
	QCOMPARE(second[1].position.x(), 80.0);

	auto last = resampler.finish();
	QCOMPARE(last.size(), std::size_t(1));
	QCOMPARE(last[0].timeMs, qint64(25));
	QCOMPARE(last[0].position.x(), 100.0);
	QVERIFY(!resampler.isActive());
	QVERIFY(resampler.finish().empty());

	// The QML entry point returns maps and a constant velocity stays on its line.
	auto qml = TouchResampler();
	qml.setIntervalMs(8);
	QVERIFY(qml.addSample(0, 0, 0).size() == 1);
	const auto points = qml.addSample(96, 48, 20);
	QCOMPARE(points.size(), 2);
	for (const auto& point: points) {
		const auto map = point.toMap();
		const auto time = map.value(QStringLiteral("time")).toDouble();
		QVERIFY(std::abs(map.value(QStringLiteral("x")).toDouble() - time * 4.8) < 1e-6);
		QVERIFY(std::abs(map.value(QStringLiteral("y")).toDouble() - time * 2.4) < 1e-6);
	}
}

void TestGesturePhysics::touchResamplerStartsNewGestureAfterGap() {
	auto resampler = TouchResampler();
	resampler.setIntervalMs(10);
	resampler.setMaxGapMs(50);
	QCOMPARE(resampler.process(0, QPointF(0, 0)).size(), std::size_t(1));
	auto next = resampler.process(100, QPointF(10, 10));
	QCOMPARE(next.size(), std::size_t(1));
	QCOMPARE(next[0].timeMs, qint64(100));
	QCOMPARE(next[0].position.x(), 10.0);
}

void TestGesturePhysics::overScrollerFlingMatchesSpline() {
	auto scroller = OverScroller();
	const auto distance2000 = scroller.flingDistance(2000);
	const auto duration2000 = scroller.flingDurationMs(2000);
	QVERIFY(distance2000 > 0);
	QVERIFY(scroller.flingDistance(4000) > distance2000);
	QVERIFY(scroller.flingDurationMs(4000) > duration2000);
	// The spline's average speed is INFLEXION * initial speed.
	QVERIFY(std::abs(distance2000 / (duration2000 / 1000.0) - 0.35 * 2000) < 1e-6);

	scroller.fling(0, 0, 2000, 0, 0, 5000, 0, 0, 0);
	QVERIFY(!scroller.isFinished());
	QCOMPARE(scroller.x(), 0.0);
	QVERIFY(std::abs(scroller.velocityX() - 2000) < 1e-6);
	QVERIFY(scroller.update(0));
	const auto early = scroller.x();
	QVERIFY(scroller.update(duration2000 * 0.5));
	const auto middle = scroller.x();
	QVERIFY(middle > early);
	QVERIFY(scroller.velocityX() > 0 && scroller.velocityX() < 2000);
	QVERIFY(!scroller.update(duration2000 + 1));
	QVERIFY(scroller.isFinished());
	QVERIFY(std::abs(scroller.x() - distance2000) < 0.5);
	QCOMPARE(scroller.velocityX(), 0.0);
}

void TestGesturePhysics::overScrollerOverscrollSpringsBack() {
	auto scroller = OverScroller();
	scroller.fling(0, 0, 2000, 0, 0, 100, 0, 0, 0);
	QVERIFY(!scroller.isFinished());
	auto peak = 0.0;
	for (auto now = 0; now <= 6000; now += 16) {
		scroller.update(now);
		peak = std::max(peak, scroller.x());
	}
	QVERIFY(peak > 100);
	QVERIFY(scroller.isFinished());
	QVERIFY(std::abs(scroller.x() - 100) < 0.05);

	auto clamped = OverScroller();
	clamped.setOverscrollEnabled(false);
	clamped.fling(0, 0, 2000, 0, 0, 100, 0, 0, 0);
	QVERIFY(!clamped.update(clamped.flingDurationMs(2000) + 1));
	QVERIFY(std::abs(clamped.x() - 100) < 0.05);
}

void TestGesturePhysics::overScrollerStickyCurveIsBounded() {
	auto scroller = OverScroller();
	QCOMPARE(scroller.stickyPosition(50, 0, 100), 50.0);
	const auto slight = scroller.stickyPosition(120, 0, 100);
	const auto strong = scroller.stickyPosition(1000, 0, 100);
	const auto far = scroller.stickyPosition(100000, 0, 100);
	QVERIFY(slight > 100 && slight < 120);
	QVERIFY(strong > slight && strong < far);
	QVERIFY(far < 100 + scroller.stickiness() * scroller.stickyRange() + 1);
	const auto below = scroller.stickyPosition(-120, 0, 100);
	QVERIFY(below < 0 && below > -120);
	QVERIFY(std::abs(below - (-39.6)) < 0.01);
}

void TestGesturePhysics::overScrollerSpringBackFromOutside() {
	auto scroller = OverScroller();
	scroller.springBack(150, -20, 0, 100, 0, 100, 0);
	QVERIFY(!scroller.isFinished());
	QCOMPARE(scroller.x(), 150.0);
	QCOMPARE(scroller.y(), -20.0);
	QVERIFY(scroller.update(16));
	QVERIFY(scroller.x() < 150);
	QVERIFY(scroller.y() > -20);
	for (auto now = 32; now <= 5000; now += 16) scroller.update(now);
	QVERIFY(scroller.isFinished());
	QVERIFY(std::abs(scroller.x() - 100) < 0.05);
	QVERIFY(std::abs(scroller.y()) < 0.05);
}

void TestGesturePhysics::stretchEdgeEffectPullsAndRebounds() {
	auto effect = StretchEdgeEffect();
	QVERIFY(effect.isFinished());
	effect.pullBy(10);
	const auto small = effect.stretch();
	QVERIFY(small > 0);
	QVERIFY(std::abs(small - effect.maxStretch() * 10 / (10 + effect.pullResistance())) < 1e-9);
	effect.pullBy(90);
	const auto medium = effect.stretch();
	QVERIFY(medium > small && medium < effect.maxStretch());
	effect.pullBy(100000);
	QVERIFY(effect.stretch() < effect.maxStretch());
	QVERIFY(effect.stretch() > medium);
	QCOMPARE(effect.pullDistance(), 100100.0);

	effect.release(0, 0);
	QVERIFY(effect.isAnimating());
	QVERIFY(effect.advance(16));
	QVERIFY(std::abs(effect.stretch()) < effect.maxStretch());
	QVERIFY(!effect.advance(5000));
	QVERIFY(effect.isFinished());
	QCOMPARE(effect.stretch(), 0.0);
	QCOMPARE(effect.pullDistance(), 0.0);

	effect.pullBy(-40);
	QVERIFY(effect.stretch() < 0);
	effect.reset();
	QCOMPARE(effect.stretch(), 0.0);
	QCOMPARE(effect.pullDistance(), 0.0);
}

void TestGesturePhysics::springValueCarriesVelocity() {
	auto spring = SpringValue();
	spring.setAutoAdvance(false);
	spring.setStiffness(100);
	spring.setDamping(16);
	spring.snapTo(0);
	QVERIFY(spring.settled());
	spring.retargetWithVelocity(100, 500);
	QCOMPARE(spring.target(), 100.0);
	QCOMPARE(spring.velocity(), 500.0);
	QVERIFY(spring.running());
	QVERIFY(spring.settleDurationMs() > 0);
	spring.advanceMs(16);
	QVERIFY(spring.value() > 0);
	QVERIFY(spring.running());
	for (auto i = 0; i < 500 && spring.running(); ++i) spring.advanceMs(16);
	QVERIFY(spring.settled());
	QCOMPARE(spring.value(), 100.0);
	QCOMPARE(spring.velocity(), 0.0);
}

void TestGesturePhysics::springValueMatchesAnalyticStep() {
	auto spring = SpringValue();
	spring.setAutoAdvance(false);
	spring.setStiffness(380);
	spring.setDamping(31.2);
	spring.setMass(1);
	spring.snapTo(0);
	spring.retarget(100);
	spring.advanceSeconds(0.1);
	// Closed form: target + c0 * (start - target) + c1 * velocity.
	const auto omegaSquared = 380.0;
	const auto decay = 31.2 / 2;
	const auto discriminant = decay * decay - omegaSquared;
	QVERIFY(discriminant < 0);
	const auto frequency = std::sqrt(-discriminant);
	const auto envelope = std::exp(-decay * 0.1);
	const auto sine = std::sin(frequency * 0.1) / frequency;
	const auto b = envelope * sine;
	const auto c0 = envelope * std::cos(frequency * 0.1) + decay * b;
	const auto expected = 100 + c0 * (0 - 100);
	QVERIFY(std::abs(spring.value() - expected) < 1e-9);
}

void TestGesturePhysics::springValueReducedMotionAndTimer() {
	auto spring = SpringValue();
	spring.setAutoAdvance(false);
	spring.setReduceMotion(true);
	spring.retargetWithVelocity(50, 500);
	QVERIFY(spring.settled());
	QCOMPARE(spring.value(), 50.0);
	QCOMPARE(spring.velocity(), 0.0);

	auto live = SpringValue();
	live.setStiffness(150);
	live.setDamping(22);
	live.retarget(10);
	QVERIFY(live.running());
	QTRY_VERIFY_WITH_TIMEOUT(live.settled(), 4000);
	QCOMPARE(live.value(), 10.0);
}

QTEST_GUILESS_MAIN(TestGesturePhysics)
#include "gesturephysics.moc"
