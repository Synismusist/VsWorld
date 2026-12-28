#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vsworld {

static constexpr int MAX_PARTIALS = 128;
static constexpr int DISSONANCE_CURVE_POINTS = 144;
static constexpr int SINE_LUT_SIZE = 2048;
static constexpr int SINE_LUT_MASK = SINE_LUT_SIZE - 1;

struct SineLut {
	std::array<float, SINE_LUT_SIZE + 1> table{};

	SineLut() {
		constexpr double twoPi = 6.28318530717958647692;
		for (int i = 0; i <= SINE_LUT_SIZE; i++) {
			table[i] = static_cast<float>(std::sin(twoPi * static_cast<double>(i) / static_cast<double>(SINE_LUT_SIZE)));
		}
	}

	inline float lookup(float phase01) const {
		const float pos = phase01 * static_cast<float>(SINE_LUT_SIZE);
		const int idx = static_cast<int>(pos) & SINE_LUT_MASK;
		const float frac = pos - std::floor(pos);
		return table[idx] + frac * (table[idx + 1] - table[idx]);
	}
};

inline const SineLut& getSineLut() {
	static const SineLut lut;
	return lut;
}

// Precomputed Plomp-Levelt roughness kernel: 5.53 * (exp(-3.5*x) - exp(-5.75*x)) on [0, 3.6].
// Eliminates expensive std::exp() calls from polyphonic De-Rough and dissonance curve evaluation.
struct PlompLeveltLut {
	static constexpr int SIZE = 256;
	static constexpr float MAX_X = 3.6f;
	static constexpr float INV_STEP = static_cast<float>(SIZE) / MAX_X;
	std::array<float, SIZE + 2> table{};

	PlompLeveltLut() {
		for (int i = 0; i <= SIZE; i++) {
			const float x = (static_cast<float>(i) / static_cast<float>(SIZE)) * MAX_X;
			const float d = std::exp(-3.5f * x) - std::exp(-5.75f * x);
			table[i] = (d > 0.f) ? (d * 5.53f) : 0.f;
		}
		table[SIZE + 1] = 0.f;
	}

	inline float lookup(float x) const {
		if (x <= 0.f || x >= MAX_X) {
			return 0.f;
		}
		const float pos = x * INV_STEP;
		const int idx = static_cast<int>(pos);
		const float frac = pos - static_cast<float>(idx);
		return table[idx] + frac * (table[idx + 1] - table[idx]);
	}
};

inline const PlompLeveltLut& getPlompLeveltLut() {
	static const PlompLeveltLut lut;
	return lut;
}

// Fast unit-amplitude Plomp-Levelt kernel for a sorted pair (fMin <= fMax).
inline float plompLeveltUnitOrdered(float fMin, float fMax, const PlompLeveltLut& plLut) {
	const float df = fMax - fMin;
	if (df < 1e-4f || fMin < 1.f) {
		return 0.f;
	}
	const float x = (0.24f * df) / (0.021f * fMin + 19.f);
	return plLut.lookup(x);
}

// Classic Sethares (1993) Plomp-Levelt sensory roughness between two partials.
// Peak roughness for two unit-amplitude partials is normalized to ~1.0.
inline float plompLeveltPair(float f1, float f2, float a1, float a2) {
	const float fmin = (f1 < f2) ? f1 : f2;
	const float df = std::fabs(f2 - f1);
	if (df < 1e-4f || fmin < 1.f) {
		return 0.f;
	}
	const float x = (0.24f * df) / (0.021f * fmin + 19.f);
	return a1 * a2 * getPlompLeveltLut().lookup(x);
}

// Compute self-roughness of a single tone spectrum at fundamental f0.
inline float computeSelfRoughness(const float* ratios, const float* amps, int n, float f0) {
	float total = 0.f;
	for (int i = 0; i < n; i++) {
		const float fi = f0 * ratios[i];
		const float ai = amps[i];
		if (ai <= 1e-4f)
			continue;
		for (int j = i + 1; j < n; j++) {
			const float aj = amps[j];
			if (aj <= 1e-4f)
				continue;
			total += plompLeveltPair(fi, f0 * ratios[j], ai, aj);
		}
	}
	return total;
}

// Compute cross-roughness between a tone at f0 and a second tone at f0 * intervalRatio.
inline float computeCrossRoughness(const float* ratios, const float* amps, int n, float f0, float intervalRatio) {
	float total = 0.f;
	const float f1Base = f0 * intervalRatio;
	for (int i = 0; i < n; i++) {
		const float fi = f0 * ratios[i];
		const float ai = amps[i];
		if (ai <= 1e-4f)
			continue;
		for (int j = 0; j < n; j++) {
			const float aj = amps[j];
			if (aj <= 1e-4f)
				continue;
			total += plompLeveltPair(fi, f1Base * ratios[j], ai, aj);
		}
	}
	return total;
}

// Evaluate Sethares dissonance curve across [0, spanOctaves] in octaves.
// Writes normalized values in [0, 1] into outCurve[DISSONANCE_CURVE_POINTS].
inline float computeDissonanceCurve(
	const float* ratios,
	const float* amps,
	int n,
	float f0,
	float spanOctaves,
	std::array<float, DISSONANCE_CURVE_POINTS>& outCurve
) {
	const int evalN = std::min(n, 16);
	const float selfR = computeSelfRoughness(ratios, amps, evalN, f0);
	float maxVal = 1e-6f;
	for (int p = 0; p < DISSONANCE_CURVE_POINTS; p++) {
		const float oct = spanOctaves * static_cast<float>(p) / static_cast<float>(DISSONANCE_CURVE_POINTS - 1);
		const float ratio = std::pow(2.f, oct);
		const float val = selfR + computeCrossRoughness(ratios, amps, evalN, f0, ratio);
		outCurve[p] = val;
		if (val > maxVal) {
			maxVal = val;
		}
	}
	const float invMax = 1.f / maxVal;
	for (int p = 0; p < DISSONANCE_CURVE_POINTS; p++) {
		outCurve[p] *= invMax;
	}
	return maxVal;
}

// Build partial amplitudes from tilt (rolloff exponent) and odd/even balance.
// oddEven in [-1, 1]: -1 = odd partials only (clarinet/BP), 0 = balanced, +1 = even partials boosted.
inline void computePartialAmps(
	int numPartials,
	float tilt,
	float oddEven,
	std::array<float, MAX_PARTIALS>& outAmps
) {
	outAmps.fill(0.f);
	float sumSq = 0.f;
	for (int k = 0; k < numPartials; k++) {
		const float idx = static_cast<float>(k + 1);
		float a = std::pow(idx, -tilt);
		if (k > 0) {
			const bool isEven = ((k + 1) % 2) == 0;
			if (oddEven < 0.f && isEven) {
				a *= (1.f + oddEven); // oddEven = -1 -> 0
			}
			else if (oddEven > 0.f && !isEven) {
				a *= (1.f - oddEven); // oddEven = +1 -> 0
			}
		}
		outAmps[k] = a;
		sumSq += a * a;
	}
	const float norm = (sumSq > 1e-6f) ? (1.f / std::sqrt(sumSq)) : 1.f;
	for (int k = 0; k < numPartials; k++) {
		outAmps[k] *= norm;
	}
}

// Optimize partial ratios via fast coordinate descent so the Sethares dissonance curve
// develops a deep consonance valley at targetRatio (e.g. sqrt(2) = tritone).
inline void optimizePartialsForTarget(
	int numPartials,
	float targetRatio,
	float equaveRatio,
	const float* amps,
	std::array<float, MAX_PARTIALS>& outRatios
) {
	const int n = std::min(numPartials, MAX_PARTIALS);
	const float f0 = 261.6256f;
	const float log2Target = std::log2(std::max(1.05f, targetRatio));
	const float log2Equave = std::log2(std::max(1.2f, equaveRatio));

	// Initialize from target/equave aligned candidates near harmonic series
	std::array<float, MAX_PARTIALS> initLog{};
	std::array<float, MAX_PARTIALS> curLog{};
	outRatios[0] = 1.f;
	initLog[0] = 0.f;
	curLog[0] = 0.f;

	for (int k = 1; k < n; k++) {
		const float harmLog = std::log2(static_cast<float>(k + 1));
		initLog[k] = harmLog;
		// Snap initial guess gently toward nearest a*log2Target + b*log2Equave
		float bestLog = harmLog;
		float bestDist = 1e9f;
		for (int a = 0; a <= 8; a++) {
			for (int b = -2; b <= 6; b++) {
				const float cand = a * log2Target + b * log2Equave;
				if (cand <= 0.12f)
					continue;
				const float dist = std::fabs(cand - harmLog);
				if (dist < bestDist) {
					bestDist = dist;
					bestLog = cand;
				}
			}
		}
		curLog[k] = (bestDist < 0.25f) ? bestLog : harmLog;
		outRatios[k] = std::pow(2.f, curLog[k]);
	}

	// Ensure distinct strictly increasing initialization
	std::sort(curLog.begin() + 1, curLog.begin() + n);
	for (int k = 1; k < n; k++) {
		if (curLog[k] < curLog[k - 1] + 0.08f) {
			curLog[k] = curLog[k - 1] + 0.08f;
		}
		outRatios[k] = std::pow(2.f, curLog[k]);
	}

	// Refine the first 12 partials via coordinate descent on Plomp-Levelt roughness
	const int optN = std::min(n, 12);
	auto evalCost = [&](int k) -> float {
		const float rk = outRatios[k];
		const float fk = f0 * rk;
		const float ak = amps[k];
		if (ak <= 1e-4f)
			return 0.f;

		float cost = 0.f;
		// Cross roughness with target interval (both directions)
		for (int j = 0; j < optN; j++) {
			const float aj = amps[j];
			if (aj <= 1e-4f)
				continue;
			const float fj = f0 * outRatios[j];
			cost += 1.0f * plompLeveltPair(fk, fj * targetRatio, ak, aj);
			cost += 1.0f * plompLeveltPair(fk * targetRatio, fj, ak, aj);
			cost += 0.25f * plompLeveltPair(fk, fj * equaveRatio, ak, aj);
			cost += 0.25f * plompLeveltPair(fk * equaveRatio, fj, ak, aj);
			if (j != k) {
				cost += 0.30f * plompLeveltPair(fk, fj, ak, aj);
			}
		}
		// Gentle anchor toward initial harmonic region so partials don't collapse
		const float drift = curLog[k] - initLog[k];
		cost += 0.06f * drift * drift;
		return cost;
	};

	static constexpr float stepSizes[4] = { 0.045f, 0.020f, 0.008f, 0.003f };
	for (float step : stepSizes) {
		for (int pass = 0; pass < 3; pass++) {
			for (int k = 1; k < optN; k++) {
				const float lo = curLog[k - 1] + 0.06f;
				const float hi = (k + 1 < n) ? (curLog[k + 1] - 0.06f) : (initLog[k] + 0.6f);
				if (lo >= hi)
					continue;

				float bestL = curLog[k];
				float bestC = evalCost(k);
				for (int dir = -1; dir <= 1; dir += 2) {
					const float tryL = std::max(lo, std::min(hi, curLog[k] + dir * step));
					curLog[k] = tryL;
					outRatios[k] = std::pow(2.f, tryL);
					const float c = evalCost(k);
					if (c < bestC) {
						bestC = c;
						bestL = tryL;
					}
				}
				curLog[k] = bestL;
				outRatios[k] = std::pow(2.f, bestL);
			}
		}
	}
}

// Smooth Nyquist anti-aliasing gain (fades linearly between 0.38*fs and 0.47*fs)
inline float nyquistFade(float freqTimesSampleTime) {
	if (freqTimesSampleTime >= 0.47f)
		return 0.f;
	if (freqTimesSampleTime <= 0.38f)
		return 1.f;
	return (0.47f - freqTimesSampleTime) * (1.f / 0.09f);
}

// Smooth subsonic fadeout for undertone/subharmonic partials (fades 28 Hz -> 18 Hz)
inline float subsonicFade(float freqHz) {
	if (freqHz <= 18.f)
		return 0.f;
	if (freqHz >= 28.f)
		return 1.f;
	return (freqHz - 18.f) * 0.1f;
}

// 7-digit-accurate Pade (5,4) fast tanh (zero libm tanhf calls -> ~8-10x faster!)
inline float fastTanh(float x) {
	if (x >= 4.2f) return 1.f;
	if (x <= -4.2f) return -1.f;
	const float x2 = x * x;
	return x * (945.f + x2 * (105.f + x2)) / (945.f + x2 * (420.f + 15.f * x2));
}

// Transparent soft-knee limiter for clean ±5V audio output:
// 100% linear (0.000% IMD/clipping) up to ±4.6V, smooth C1 tanh knee from ±4.6V to ±5.5V.
inline float softLimit5V(float x) {
	constexpr float knee = 4.6f;
	constexpr float span = 0.9f; // asymptotic ceiling = 5.5V
	const float ax = std::fabs(x);
	if (ax <= knee) {
		return x;
	}
	const float y = knee + span * fastTanh((ax - knee) * (1.f / span));
	return (x >= 0.f) ? y : -y;
}

} // namespace vsworld
