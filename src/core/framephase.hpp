#pragma once

#include <cstdint>
#include <cstdlib>
#include <unordered_map>

namespace qs::core {

// Locks each window's frame times to the cadence its frames arrive at, so animation time follows
// the display instead of the jitter in frame callback delivery.
//
// When the compositor reports presentation feedback through wp_presentation, its real
// presented timestamps and refresh interval supersede the delivery-time estimate.
class FramePhase {
public:
	static constexpr std::int64_t MIN_PERIOD = 1000000;  // 1 ms
	static constexpr std::int64_t MAX_PERIOD = 100000000; // 100 ms

	// The time to animate a frame at that started at now. The nominal period only seeds the lock:
	// the cadence is measured, since outputs do not always refresh at the rate they report.
	[[nodiscard]] std::int64_t lock(const void* window, std::int64_t now, std::int64_t nominal) {
		auto& state = this->windows[window];
		const auto effectiveNominal = state.refresh ? state.refresh : nominal;
		if (state.nominal != effectiveNominal) state.resetLock(effectiveNominal, now);

		if (state.hasPresented) {
			const auto period = state.presentedPeriod
			                      ? state.presentedPeriod
			                      : (state.refresh
			                             ? state.refresh
			                             : (state.period ? state.period : effectiveNominal));
			if (period > 0) {
				// Animate the frame being started at the next refresh after the last presented
				// frame. Feedback can lag a frame behind, which must not repeat animation time.
				auto locked = state.presentedLast + period;
				if (state.hasLast) {
					if (locked <= state.last) locked = state.last + period;
				}
				if (now > locked + period / 2) {
					const auto fromNow =
					    state.presentedLast
					    + (roundSteps(now - state.presentedLast, period) + 1) * period;
					locked = std::max(locked, fromNow);
				}
				state.last = locked;
				state.hasLast = true;
				state.misses = 0;
				return locked;
			}
		}

		const auto period = state.period ? state.period : effectiveNominal;
		const auto steps = roundSteps(now - state.last, period);
		// The cadence outlives a pause or a repeated frame, the phase does not.
		if (steps < 1 || steps > MAX_STEPS) {
			state.rephase(now);
			return now;
		}

		const auto predicted = state.last + steps * period;
		const auto error = now - predicted;
		const auto onCadence = std::abs(error) <= period / LOCK_DIVISOR;

		if (!state.period) {
			if (!onCadence) {
				state.rephase(now);
				return now;
			}

			state.last = now;
			state.hasLast = true;
			state.steps += steps;
			if (state.steps >= MEASURE_STEPS) state.period = (now - state.first) / state.steps;
			return now;
		}

		if (!onCadence) {
			// One late start still lands on its refresh. More means the cadence is gone, as with
			// variable refresh or a throttled surface, so follow the real time again.
			if (++state.misses < MAX_MISSES) {
				state.last = predicted;
				state.hasLast = true;
				return predicted;
			}

			state.resetLock(effectiveNominal, now);
			return now;
		}

		state.misses = 0;
		state.last = predicted + error / PHASE_DIVISOR;
		state.hasLast = true;
		state.period += error / (PERIOD_DIVISOR * steps);
		return state.last;
	}

	// Real presentation timestamp and refresh interval from wp_presentation_feedback.
	// presented and refresh are in the same nanosecond clock as lock()'s now.
	void presented(const void* window, std::int64_t presented, std::int64_t refresh) {
		auto& state = this->windows[window];
		if (refresh >= MIN_PERIOD && refresh <= MAX_PERIOD && state.refresh != refresh) {
			state.refresh = refresh;
			// refresh_ns is authoritative; discard a period measured against the old one.
			state.presentedFirst = 0;
			state.presentedSteps = 0;
			state.presentedPeriod = 0;
		}

		const auto period = state.presentedPeriod
		                      ? state.presentedPeriod
		                      : (state.refresh
		                             ? state.refresh
		                             : (state.period ? state.period
		                                             : (state.nominal ? state.nominal : 0)));
		if (state.hasPresented) {
			const auto delta = presented - state.presentedLast;
			const auto reference = period > 0 ? period : delta;
			const auto steps = reference > 0 ? (delta + reference / 2) / reference : 0;
			if (delta > 0 && steps >= 1 && steps <= MAX_STEPS) {
				if (!state.refresh) {
					if (!state.presentedFirst) state.presentedFirst = state.presentedLast;
					state.presentedSteps += steps;
					if (state.presentedSteps >= MEASURE_STEPS) {
						const auto measured = (presented - state.presentedFirst) / state.presentedSteps;
						if (measured >= MIN_PERIOD && measured <= MAX_PERIOD) {
							state.presentedPeriod = measured;
						}
						state.presentedFirst = presented;
						state.presentedSteps = 0;
					}
				}
			} else {
				state.presentedFirst = 0;
				state.presentedSteps = 0;
			}
		} else {
			state.hasLast = false;
		}

		state.hasPresented = true;
		state.presentedLast = presented;
		state.discards = 0;
	}

	// A committed frame that was not presented. Leave the presentation cadence untouched and
	// fall back to frame delivery timing if every frame is being discarded.
	void discarded(const void* window) {
		auto it = this->windows.find(window);
		if (it == this->windows.end()) return;

		auto& state = it->second;
		if (++state.discards < MAX_DISCARDS) return;

		state.hasPresented = false;
		state.presentedPeriod = 0;
		state.presentedFirst = 0;
		state.presentedSteps = 0;
		state.discards = 0;
		state.resetLock(state.nominal, state.last);
	}

	void forget(const void* window) { this->windows.erase(window); }

private:
	static constexpr std::int64_t MAX_STEPS = 4;
	static constexpr std::int64_t MEASURE_STEPS = 8;
	static constexpr std::int64_t LOCK_DIVISOR = 4;
	static constexpr std::int64_t PHASE_DIVISOR = 8;
	static constexpr std::int64_t PERIOD_DIVISOR = 256;
	static constexpr int MAX_MISSES = 2;
	static constexpr int MAX_DISCARDS = 2;

	static std::int64_t roundSteps(std::int64_t delta, std::int64_t period) {
		if (delta >= 0) return (delta + period / 2) / period;
		return -((-delta + period / 2) / period);
	}

	struct Window {
		std::int64_t nominal = 0;
		std::int64_t last = 0;
		std::int64_t first = 0;
		std::int64_t steps = 0;
		std::int64_t period = 0;
		int misses = 0;
		bool hasLast = false;

		// wp_presentation feedback on the same monotonic timeline as lock().
		bool hasPresented = false;
		std::int64_t presentedLast = 0;
		std::int64_t presentedFirst = 0;
		std::int64_t presentedSteps = 0;
		std::int64_t presentedPeriod = 0;
		std::int64_t refresh = 0;
		int discards = 0;

		void resetLock(std::int64_t newNominal, std::int64_t now) {
			this->nominal = newNominal;
			this->last = now;
			this->first = now;
			this->steps = 0;
			this->period = 0;
			this->misses = 0;
			this->hasLast = false;
		}

		void rephase(std::int64_t now) {
			this->last = now;
			this->first = now;
			this->steps = 0;
			this->misses = 0;
			this->hasLast = false;
		}
	};

	std::unordered_map<const void*, Window> windows;
};

} // namespace qs::core
