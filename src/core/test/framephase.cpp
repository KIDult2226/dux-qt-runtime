#include "framephase.hpp"
#include <cstdint>
#include <vector>

#include <qtest.h>
#include <qtestcase.h>

#include "../framephase.hpp"

namespace {
constexpr std::int64_t PERIOD_120 = 8'333'333;
constexpr std::int64_t PERIOD_60 = 16'666'666;
} // namespace

void TestFramePhase::callbackCadence() {
	qs::core::FramePhase phase;
	const int window = 1;
	auto t0 = 1'000'000'000LL;
	auto first = phase.lock(&window, t0, PERIOD_60);
	QCOMPARE(first, t0);

	std::int64_t previous = first;
	for (int i = 1; i <= 20; ++i) {
		// Simulate +/- 1 ms of frame callback delivery jitter.
		const auto jitter = (i % 2 == 0 ? 1'000'000LL : -1'000'000LL);
		const auto now = t0 + i * PERIOD_60 + jitter;
		const auto locked = phase.lock(&window, now, PERIOD_60);
		QVERIFY2(locked > previous, "animation time must advance");
		QVERIFY2(
		    locked - previous <= PERIOD_60 + PERIOD_60 / 8,
		    "animation time must stay on cadence"
		);
		previous = locked;
	}
}

void TestFramePhase::presentedRefresh120Hz() {
	qs::core::FramePhase phase;
	const int window = 1;
	const auto t0 = 2'000'000'000LL;
	const std::int64_t jitter[] = {200'000, 3'500'000, 900'000, 3'900'000};

	std::int64_t previous = 0;
	for (int i = 0; i < 12; ++i) {
		const auto presented = t0 + i * PERIOD_120;
		phase.presented(&window, presented, PERIOD_120);
		const auto locked = phase.lock(&window, presented + jitter[i % 4], PERIOD_60);
		if (i > 0) {
			QCOMPARE(locked - previous, PERIOD_120);
		}
		previous = locked;
	}
}

void TestFramePhase::presentedMeasuredPeriod() {
	qs::core::FramePhase phase;
	const int window = 1;
	constexpr auto PERIOD_83 = 12'000'000LL;
	const auto t0 = 3'000'000'000LL;

	auto previous = 0LL;
	bool measured = false;
	for (int i = 0; i < 24; ++i) {
		const auto presented = t0 + i * PERIOD_83;
		phase.presented(&window, presented, 0);
		const auto locked = phase.lock(&window, presented + 500'000, PERIOD_60);
		if (measured) QCOMPARE(locked - previous, PERIOD_83);
		// After MEASURE_STEPS presented intervals, lock uses the measured cadence.
		if (i >= 9) measured = true;
		previous = locked;
	}
}

void TestFramePhase::discardedFallsBack() {
	qs::core::FramePhase phase;
	const int window = 1;
	const auto t0 = 4'000'000'000LL;
	phase.presented(&window, t0, PERIOD_120);
	auto locked = phase.lock(&window, t0 + 500'000, PERIOD_60);
	QCOMPARE(locked, t0 + PERIOD_120);

	// A discarded frame does not move the presentation anchor, but cadence still advances.
	phase.discarded(&window);
	locked = phase.lock(&window, t0 + PERIOD_120 + 500'000, PERIOD_60);
	QCOMPARE(locked, t0 + 2 * PERIOD_120);

	// A second discard drops presentation feedback and returns to callback timing.
	phase.discarded(&window);
	const auto now = t0 + 4 * PERIOD_120;
	QCOMPARE(phase.lock(&window, now, PERIOD_120), now);
}

QTEST_MAIN(TestFramePhase)
