#include "framephase.hpp"
#include <cstdint>
#include <cstdlib>

#include <qtest.h>
#include <qtestcase.h>

#include "../framephase.hpp"

namespace {
constexpr std::int64_t PERIOD_120 = 8'333'333;
constexpr std::int64_t PERIOD_60 = 16'666'666;
constexpr std::int64_t PERIOD_83 = 12'000'000;
} // namespace

void TestFramePhase::callbackCadence() {
	qs::core::FramePhase phase;
	const int window = 1;
	const auto t0 = 1'000'000'000LL;
	const auto first = phase.lock(&window, t0, PERIOD_60);
	QCOMPARE(first, t0);

	auto previous = first;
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
	const std::int64_t jitter[] = {200'000, -500'000, 300'000, -200'000};

	auto previous = 0LL;
	for (int i = 0; i < 16; ++i) {
		const auto presented = t0 + i * PERIOD_120;
		phase.presented(&window, presented, PERIOD_120);
		const auto locked = phase.lock(&window, presented + jitter[i % 4], PERIOD_60);
		if (i > 0) {
			const auto delta = locked - previous;
			QVERIFY2(delta > 0, "animation time must advance");
			QVERIFY2(
			    std::abs(delta - PERIOD_120) <= PERIOD_120 / 8,
			    "refresh_ns must keep lock on the 120Hz cadence"
			);
		}
		previous = locked;
	}
}

void TestFramePhase::presentedMeasuredPeriod() {
	qs::core::FramePhase phase;
	const int window = 1;
	const auto t0 = 3'000'000'000LL;

	// Present at 83.3Hz without refresh_ns; the measured presented period seeds the lock.
	for (int i = 0; i < 10; ++i) {
		phase.presented(&window, t0 + i * PERIOD_83, 0);
	}

	auto previous = 0LL;
	for (int i = 0; i < 12; ++i) {
		const auto now = t0 + 10 * PERIOD_83 + i * PERIOD_83;
		const auto locked = phase.lock(&window, now, PERIOD_60);
		if (i > 2) {
			QVERIFY2(
			    std::abs((locked - previous) - PERIOD_83) <= PERIOD_83 / 8,
			    "measured presented period must drive the lock"
			);
		}
		previous = locked;
	}
}

void TestFramePhase::discardedFallsBack() {
	qs::core::FramePhase phase;
	const int window = 1;
	const auto t0 = 4'000'000'000LL;
	auto previous = phase.lock(&window, t0, PERIOD_120);
	phase.presented(&window, t0, PERIOD_120);

	previous = phase.lock(&window, t0 + PERIOD_120, PERIOD_120);
	QVERIFY2(previous > t0, "lock should advance");

	// Delayed/batched presentation feedback must not jump animation time forward.
	phase.presented(&window, t0 + 100 * PERIOD_120, PERIOD_120);
	const auto afterBurst = phase.lock(&window, t0 + 2 * PERIOD_120, PERIOD_120);
	QVERIFY2(afterBurst - previous <= PERIOD_120 * 2, "feedback burst must not jump time");

	// Discarded frames do not move the lock backwards or stall it.
	phase.discarded(&window);
	auto locked = phase.lock(&window, t0 + 3 * PERIOD_120, PERIOD_120);
	QVERIFY2(locked > afterBurst, "lock should advance after discard");
	phase.discarded(&window);
	locked = phase.lock(&window, t0 + 4 * PERIOD_120, PERIOD_120);
	QVERIFY2(locked > afterBurst, "lock should keep advancing after repeated discards");
}

QTEST_MAIN(TestFramePhase)
