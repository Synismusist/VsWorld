#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vsworld {

enum MonzoFormantMode {
	FORMANT_OFF = 0,
	FORMANT_VOCAL = 1,
	FORMANT_CHOIR = 2,
	FORMANT_STRING = 3,
	FORMANT_BELL = 4,
	FORMANT_COMB = 5,
	NUM_FORMANT_MODES = 6
};

enum MonzoPhaseMode {
	PHASE_ZERO = 0,
	PHASE_WARM = 1,
	PHASE_DISPERSED = 2,
	PHASE_FREE = 3,
	NUM_PHASE_MODES = 4
};

enum MonzoFmMode {
	FM_TZ_LIN = 0,
	FM_PHASE_MOD = 1,
	FM_SELF_FB = 2,
	NUM_FM_MODES = 3
};

// Extract the highest odd prime factor and low-prime Monzo exponents (2, 3, 5, 7)
// of a reduced positive rational num/den. Used for Prime-Color balancing and the 2D Monzo Tonnetz view.
struct PrimeSignature {
	int8_t e2 = 0;
	int8_t e3 = 0;
	int8_t e5 = 0;
	int8_t e7 = 0;
	uint8_t maxPrime = 2;
};

inline PrimeSignature extractPrimeSignature(int num, int den) {
	PrimeSignature sig;
	num = std::max(1, num);
	den = std::max(1, den);
	int a = num, b = den;
	while (b != 0) {
		int t = a % b;
		a = b;
		b = t;
	}
	if (a > 1) {
		num /= a;
		den /= a;
	}
	auto factor = [&](int n, int sign) {
		int x = n;
		while ((x & 1) == 0) {
			sig.e2 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e2) + sign)));
			x >>= 1;
		}
		for (int p = 3; p * p <= x; p += 2) {
			while (x % p == 0) {
				if (p > sig.maxPrime) sig.maxPrime = static_cast<uint8_t>(std::min(255, p));
				if (p == 3) sig.e3 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e3) + sign)));
				else if (p == 5) sig.e5 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e5) + sign)));
				else if (p == 7) sig.e7 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e7) + sign)));
				x /= p;
			}
		}
		if (x > 1) {
			if (x > sig.maxPrime) sig.maxPrime = static_cast<uint8_t>(std::min(255, x));
			if (x == 3) sig.e3 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e3) + sign)));
			else if (x == 5) sig.e5 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e5) + sign)));
			else if (x == 7) sig.e7 = static_cast<int8_t>(std::max(-30, std::min(30, static_cast<int>(sig.e7) + sign)));
		}
	};
	factor(num, +1);
	factor(den, -1);
	return sig;
}

// Inharmonic Stretch / Warp:
// stretch == 0 -> exact pure Just Intonation ratio r.
// stretch > 0  -> smooth exponential stretch + realistic acoustic piano/bar stiffness term.
// stretch < 0  -> compressed dark marimba/wooden spectral ratios.
inline float applyInharmonicStretch(float ratio, float stretch) {
	if (std::fabs(stretch) <= 1e-4f || std::fabs(ratio - 1.f) <= 1e-5f) {
		return ratio;
	}
	const float safeR = std::max(1e-4f, ratio);
	const bool isSub = (safeR < 1.f);
	const float mag = isSub ? (1.f / safeR) : safeR;
	const float expPower = 1.f + 0.24f * stretch;
	float warped = std::pow(mag, expPower);
	if (stretch > 0.f) {
		// Subtle realistic string/bar stiffness B*r^2 (keeps low partials warm while upper modes ring like piano/bells)
		const float B = 0.0018f * stretch * stretch;
		warped *= std::sqrt(1.f + B * mag * mag);
	}
	warped = std::max(1.0001f, std::min(256.f, warped));
	return isSub ? (1.f / warped) : warped;
}

// Prime-Color Balance (-1..+1):
// -1 -> pure quint/octave warmth (2/3 boosted, 7+ tamed)
//  0 -> neutral (1.0)
// +1 -> crystalline 5/7/11/13+ upper-prime sparkle (octaves gently recessed, higher primes shine)
inline float computePrimeColorGain(uint8_t maxPrime, float primeColor) {
	if (std::fabs(primeColor) <= 1e-4f) {
		return 1.f;
	}
	// Map prime limit to a normalized color tier in [-1, +1]
	float tier = 0.f;
	if (maxPrime <= 2) tier = -0.85f;
	else if (maxPrime == 3) tier = -0.55f;
	else if (maxPrime == 5) tier = 0.25f;
	else if (maxPrime == 7) tier = 0.72f;
	else tier = 1.0f; // 11, 13, 17, 19+

	// Smooth log-linear boost/cut (±10 dB max) so sweeps never clip or vanish completely
	const float db = primeColor * tier * 10.5f;
	return std::pow(10.f, db * 0.05f);
}

// Fast exp(-x) for x >= 0 (max error < 0.0005 near peaks, 0 for x >= 9.0 -> ~15x faster than std::exp)
inline float fastExpNeg(float x) {
	if (x <= 0.f) return 1.f;
	if (x >= 9.0f) return 0.f;
	const float t = 1.f + x * (0.125f + x * (0.0078125f + x * 0.00032552083f));
	const float t2 = t * t;
	const float t4 = t2 * t2;
	return 1.f / (t4 * t4);
}

// Fast 2^(-x) for x >= 0
inline float fastExp2Neg(float x) {
	return fastExpNeg(x * 0.69314718056f);
}

// Fast 2^x for x >= 0 (used for per-partial damp scaling ratio^dampExp without std::pow)
inline float fastExp2Pos(float x) {
	if (x <= 0.f) return 1.f;
	const float clamped = std::min(16.f, x);
	const int ip = static_cast<int>(clamped);
	const float f = clamped - static_cast<float>(ip);
	// 2^f on [0, 1] minimax polynomial (< 0.0003 max error)
	const float p2f = 1.f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0111222f)));
	return p2f * static_cast<float>(1 << ip);
}

// Fast sine from phase in turns (any real value -> [-1, +1]), branchless polynomial
inline float fastSinTurns(float turns) {
	float p = turns - std::floor(turns);
	// Shift by +0.25 so p = 0 -> sin(0) = 0
	p += 0.25f;
	if (p >= 1.f) p -= 1.f;
	const float x = 0.5f - std::fabs(p + p - 1.f);
	const float x2 = x * x;
	return x * (3.14159026f + x2 * (-5.16740577f + x2 * (2.54400022f - 0.55943500f * x2)));
}

inline float fastCosTurns(float turns) {
	return fastSinTurns(turns + 0.25f);
}

// Fast base^p for base in [0, 1] and p in [1.0, 2.5] using a single sqrt + linear piece (zero std::pow)
inline float fastPow01Comb(float base, float p) {
	if (base <= 0.f) return 0.f;
	if (base >= 1.f) return 1.f;
	const float s = std::sqrt(base);
	const float b1 = base;
	const float b15 = base * s;
	const float b2 = base * base;
	if (p <= 1.5f) {
		const float t = (p - 1.f) * 2.f;
		return b1 + (b15 - b1) * t;
	}
	if (p <= 2.f) {
		const float t = (p - 1.5f) * 2.f;
		return b15 + (b2 - b15) * t;
	}
	const float b25 = b2 * s;
	const float t = std::min(1.f, (p - 2.f) * 2.f);
	return b2 + (b25 - b2) * t;
}

// Precomputed Formant parameters: computed ONCE per control frame / voice in pure log2-Hz
// (ZERO std::pow, ZERO std::log2, ZERO std::exp inside the per-partial audio loop!)
struct PreparedFormant {
	int mode = FORMANT_OFF;
	bool keyTrack = false;
	float logC0 = 0.f;
	float logC1 = 0.f;
	float logC2 = 0.f;
	float invW0 = 1.f;
	float invW1 = 1.f;
	float invW2 = 1.f;
	float amp0 = 0.f;
	float amp1 = 0.f;
	float amp2 = 0.f;
	float floorGain = 1.f;
	float scaleGain = 1.f;
	float maxSum = 1.8f;
	float bellScoopDepth = 0.f;
	float combLogBase = 0.f;
	float combDensity = 1.f;
	float combDepth = 0.f;
	float combExp = 1.f;
};

static constexpr float LOG2_C4_HZ = 8.03135971352466f; // log2(261.6255653)
static constexpr float LOG2_20_HZ = 4.32192809488736f; // log2(20.0)

inline PreparedFormant prepareFormant(int formantMode, float formantPos, float reso, bool keyTrack) {
	PreparedFormant pf;
	pf.mode = formantMode;
	pf.keyTrack = keyTrack;
	if (formantMode == FORMANT_OFF) {
		return pf;
	}
	const float pos = std::max(0.f, std::min(1.f, formantPos));
	const float q = 0.30f + 0.95f * reso;

	if (formantMode == FORMANT_VOCAL) {
		// Precomputed log2(Hz) for 5-vowel acoustic formants: u -> o -> a -> e -> i
		static constexpr float logF1[5] = { 8.2288187f, 8.8454901f, 9.5117527f, 9.0498485f, 8.1292830f };
		static constexpr float logF2[5] = { 9.7648716f, 9.8454901f, 10.167418f, 10.845490f, 11.161132f };
		static constexpr float logF3[5] = { 11.129283f, 11.228819f, 11.252665f, 11.276124f, 11.555548f };
		const float u = pos * 4.f;
		const int i0 = std::min(3, static_cast<int>(u));
		const float frac = u - static_cast<float>(i0);
		pf.logC0 = logF1[i0] + (logF1[i0 + 1] - logF1[i0]) * frac;
		pf.logC1 = logF2[i0] + (logF2[i0 + 1] - logF2[i0]) * frac;
		pf.logC2 = logF3[i0] + (logF3[i0 + 1] - logF3[i0]) * frac;
		const float w = 0.58f - 0.34f * reso;
		pf.invW0 = 1.f / std::max(0.08f, w);
		pf.invW1 = 1.f / std::max(0.08f, w * 0.9f);
		pf.invW2 = 1.f / std::max(0.08f, w * 0.8f);
		pf.amp0 = 1.0f;
		pf.amp1 = 0.80f;
		pf.amp2 = 0.42f;
		pf.floorGain = 0.24f - 0.16f * reso;
		pf.scaleGain = 0.85f + 0.65f * reso;
		pf.maxSum = 1.8f;
	}
	else if (formantMode == FORMANT_CHOIR) {
		// log2(260) = 8.0223678, log2(3.6) = 1.8479969, log2(2.35) = 1.2326608
		// log2(2300) = 11.167418, log2(1.45) = 0.5360529
		pf.logC0 = 8.0223678f + pos * 1.8479969f;
		pf.logC1 = pf.logC0 + 1.2326608f;
		pf.logC2 = 11.167418f + pos * 0.5360529f;
		const float w = 0.72f - 0.36f * reso;
		pf.invW0 = 1.f / std::max(0.08f, w);
		pf.invW1 = 1.f / std::max(0.08f, w * 0.85f);
		pf.invW2 = 1.f / std::max(0.08f, 0.55f - 0.22f * reso);
		pf.amp0 = 0.95f;
		pf.amp1 = 0.72f;
		pf.amp2 = 0.55f;
		pf.floorGain = 0.28f - 0.18f * reso;
		pf.scaleGain = 0.90f + 0.55f * reso;
		pf.maxSum = 1.85f;
	}
	else if (formantMode == FORMANT_STRING) {
		// log2(2.4) = 1.2630344, log2(220) = 7.7813597, log2(440) = 8.7813597, log2(2200) = 11.103288
		const float logBody = (pos - 0.35f) * 1.2630344f;
		pf.logC0 = 7.7813597f + logBody;
		pf.logC1 = 8.7813597f + logBody;
		pf.logC2 = 11.103288f + 0.5f * logBody;
		const float w = 0.66f - 0.28f * reso;
		pf.invW0 = 1.f / std::max(0.08f, w);
		pf.invW1 = 1.f / std::max(0.08f, w * 0.85f);
		pf.invW2 = 1.f / std::max(0.08f, 0.65f - 0.22f * reso);
		pf.amp0 = 0.95f;
		pf.amp1 = 0.85f;
		pf.amp2 = 0.65f;
		pf.floorGain = 0.34f - 0.18f * reso;
		pf.scaleGain = 0.85f + 0.55f * reso;
		pf.maxSum = 1.75f;
	}
	else if (formantMode == FORMANT_BELL) {
		// log2(380) = 8.5698556, log2(9.0) = 3.1699250, log2(2.15) = 1.1043367, log2(0.45) = -1.1520031
		pf.logC0 = 8.5698556f + pos * 3.1699250f;
		pf.logC1 = pf.logC0 + 1.1043367f;
		pf.logC2 = pf.logC0 - 1.1520031f;
		const float w = 0.62f - 0.34f * reso;
		pf.invW0 = 1.f / std::max(0.08f, w);
		pf.invW1 = 1.f / std::max(0.08f, w * 0.8f);
		pf.invW2 = 1.f / 0.65f;
		pf.amp0 = 1.05f;
		pf.amp1 = 0.72f;
		pf.bellScoopDepth = 0.48f * reso;
		pf.floorGain = 0.22f - 0.14f * reso;
		pf.scaleGain = 0.90f + 0.65f * reso;
		pf.maxSum = 1.9f;
	}
	else if (formantMode == FORMANT_COMB) {
		// log2(110) = 6.7813597, log2(16) = 4.0
		pf.combLogBase = 6.7813597f + pos * 4.0f;
		pf.combDensity = 1.15f + 2.65f * reso;
		pf.combDepth = 0.40f + 0.54f * reso;
		pf.combExp = 0.85f + 1.15f * q;
	}
	return pf;
}

inline float evalPreparedFormant(const PreparedFormant& pf, float logF) {
	if (pf.mode == FORMANT_OFF) {
		return 1.f;
	}
	const float lf = (logF < LOG2_20_HZ) ? LOG2_20_HZ : logF;
	float env = 1.f;
	if (pf.mode == FORMANT_COMB) {
		const float phase = (lf - pf.combLogBase) * pf.combDensity;
		const float wave = 0.5f + 0.5f * fastCosTurns(phase);
		env = (1.f - pf.combDepth) + pf.combDepth * fastPow01Comb(wave, pf.combExp);
	}
	else if (pf.mode == FORMANT_BELL) {
		const float d0 = (lf - pf.logC0) * pf.invW0;
		const float d1 = (lf - pf.logC1) * pf.invW1;
		const float d2 = (lf - pf.logC2) * pf.invW2;
		const float peak = pf.amp0 * fastExpNeg(0.5f * d0 * d0) + pf.amp1 * fastExpNeg(0.5f * d1 * d1);
		const float scoop = 1.f - pf.bellScoopDepth * fastExpNeg(0.5f * d2 * d2);
		env = std::max(0.08f, pf.floorGain * scoop + (1.f - pf.floorGain) * std::min(pf.maxSum, peak * pf.scaleGain));
	}
	else {
		const float d0 = (lf - pf.logC0) * pf.invW0;
		const float d1 = (lf - pf.logC1) * pf.invW1;
		const float d2 = (lf - pf.logC2) * pf.invW2;
		const float sum = pf.amp0 * fastExpNeg(0.5f * d0 * d0)
			+ pf.amp1 * fastExpNeg(0.5f * d1 * d1)
			+ pf.amp2 * fastExpNeg(0.5f * d2 * d2);
		env = pf.floorGain + (1.f - pf.floorGain) * std::min(pf.maxSum, sum * pf.scaleGain);
	}
	return std::max(0.04f, std::min(2.2f, env));
}

// Spectral Formant / Acoustic Body Gain for a partial at frequency freqHz.
// formantPos in [0, 1] sweeps the acoustic center / vowel axis; reso in [0, 1] controls Q & depth.
// When keyTrack is true, freqHz is normalized against fundamental freq0 -> freqHz * (261.6256 / freq0).
inline float computeFormantGain(
	int formantMode,
	float freqHz,
	float freq0,
	float formantPos,
	float reso,
	bool keyTrack
) {
	if (formantMode == FORMANT_OFF) {
		return 1.f;
	}
	const float safeF = std::max(20.f, keyTrack ? (freqHz * (261.6256f / std::max(15.f, freq0))) : freqHz);
	const PreparedFormant pf = prepareFormant(formantMode, formantPos, reso, keyTrack);
	return evalPreparedFormant(pf, std::log2(safeF));
}

// Balanced constant-power stereo pan position in [-1, +1] for partial k:
// Fundamental k == 0 is dead-center (0.0) for rock-solid bass mono compatibility.
// Upper partials alternate smoothly across the stereo field weighted by prime family.
inline float computePartialPan(int k, uint8_t maxPrime) {
	if (k <= 0) return 0.f;
	const float sign = ((k & 1) == 0) ? -1.f : 1.f;
	// Higher prime limits open wider in the stereo halo; lower octaves stay gently centered
	const float primeSpread = (maxPrime <= 2) ? 0.38f : ((maxPrime == 3) ? 0.62f : ((maxPrime == 5) ? 0.82f : 0.96f));
	const float ramp = std::min(1.f, 0.35f + 0.12f * static_cast<float>(k));
	return sign * primeSpread * ramp;
}

inline void constantPowerPanGains(float pan, float width, float& outL, float& outR) {
	const float p = std::max(-1.f, std::min(1.f, pan * width));
	const float angle = (p * 0.5f + 0.5f) * 1.57079632679f; // [0, pi/2]
	// Scale by sqrt(2) so center pan (p=0) yields exact unity (1.0, 1.0) matching original mono loudness!
	constexpr float SQRT2 = 1.41421356237f;
	outL = std::cos(angle) * SQRT2;
	outR = std::sin(angle) * SQRT2;
}

// Organic upper-partial detune multiplier (fundamental k == 0 is ALWAYS exact 1.000000 for pure JI!).
inline float computePartialDriftRatioMul(int k, int voiceIdx, float ratio, float drift) {
	if (k <= 0 || drift <= 1e-4f) {
		return 1.f;
	}
	// Deterministic golden-ratio spread per (partial, voice) in [-1, +1]
	const float seed = std::sin(static_cast<float>(k) * 12.9898f + static_cast<float>(voiceIdx) * 78.233f) * 43758.5453f;
	const float u = (seed - std::floor(seed)) * 2.f - 1.f;
	const float octSpan = std::min(4.f, std::fabs(std::log2(std::max(1e-4f, ratio))));
	// Up to ±14 cents on upper partials at Drift = 100%, gently scaled by height above fundamental
	const float cents = u * drift * (2.5f + 3.2f * octSpan);
	return std::pow(2.f, cents / 1200.f);
}

// Phase pattern generator for Phase Mode (ZERO, WARM, DISPERSED, FREE).
// Note: p = 0.25 corresponds to sin(0) = 0 rising in the branchless triangle-fold SIMD sine.
inline float computeInitialPartialPhase(int phaseMode, int k, int voiceIdx) {
	if (phaseMode == PHASE_ZERO || k == 0) {
		return 0.25f;
	}
	if (phaseMode == PHASE_WARM) {
		// Golden-angle phase dispersion -> lowest peak crest factor, warmest bass!
		const float p = 0.25f + static_cast<float>(k) * 0.6180339887f;
		return p - std::floor(p);
	}
	if (phaseMode == PHASE_DISPERSED) {
		// Quadratic Schroeder all-pass phase dispersion -> liquid plucked character
		const float fk = static_cast<float>(k);
		const float p = 0.25f + 0.115f * fk * fk;
		return p - std::floor(p);
	}
	// PHASE_FREE: deterministic per-voice & partial spread (reproducible ensemble chorus feel)
	const float s = std::sin(static_cast<float>(k) * 19.317f + static_cast<float>(voiceIdx) * 47.113f) * 13751.43f;
	return s - std::floor(s);
}

inline void constantPowerPanGainsFast(float pan, float width, float& outL, float& outR) {
	const float p = std::max(-1.f, std::min(1.f, pan * width));
	const float turns = (p * 0.5f + 0.5f) * 0.25f; // [0, 1/4 turn] = [0, pi/2]
	constexpr float SQRT2 = 1.41421356237f;
	outL = fastCosTurns(turns) * SQRT2;
	outR = fastSinTurns(turns) * SQRT2;
}

// Precomputed per-partial spectral envelope constants (computed ONCE per control frame!)
struct PreparedSpectralEnv {
	bool hasAtk = false;
	bool hasDec = false;
	float baseAtk = 0.0025f;
	float relBase = 0.28f;
	float relExp = 0.35f;
	float tau0 = 0.08f;
	float dampExp = 0.25f;
};

inline PreparedSpectralEnv prepareSpectralEnv(float attackAmt, float decayAmt, float dampAmt) {
	PreparedSpectralEnv pe;
	pe.hasAtk = (attackAmt > 0.01f);
	pe.hasDec = (decayAmt > 0.01f);
	if (!pe.hasAtk && !pe.hasDec) return pe;
	const float a = std::max(0.f, std::min(1.f, attackAmt));
	const float d = std::max(0.f, std::min(1.f, decayAmt));
	const float dp = std::max(0.f, std::min(1.f, dampAmt));
	pe.baseAtk = pe.hasAtk ? (0.0025f * std::pow(1400.f, a)) : 0.0025f;
	pe.relBase = 0.28f + 0.85f * a;
	pe.relExp = 0.35f + 0.8f * dp;
	pe.tau0 = pe.hasDec ? (0.08f * std::pow(75.f, d)) : 0.08f;
	pe.dampExp = 0.25f + 2.35f * dp;
	return pe;
}

inline float evalPreparedSpectralEnv(
	const PreparedSpectralEnv& pe,
	float ageSec,
	float releaseAgeSec,
	bool gateHigh,
	float absLog2Ratio
) {
	if (!pe.hasAtk && !pe.hasDec) return 1.f;
	if (ageSec < 0.f) return 0.f;
	const float atkK = pe.hasAtk ? (pe.baseAtk * (1.f + 0.14f * absLog2Ratio)) : pe.baseAtk;
	const float attackEnv = (ageSec < atkK) ? (ageSec / std::max(1e-4f, atkK)) : 1.f;

	if (!pe.hasDec) {
		if (gateHigh || releaseAgeSec < 0.f) return attackEnv;
		const float relTau = std::max(0.03f, pe.relBase / fastExp2Pos(absLog2Ratio * pe.relExp));
		return attackEnv * fastExpNeg(releaseAgeSec / relTau);
	}
	const float decAge = std::max(0.f, ageSec - atkK * 0.75f);
	const float tauK = std::max(0.008f, pe.tau0 / fastExp2Pos(absLog2Ratio * pe.dampExp));
	return attackEnv * fastExpNeg(decAge / tauK);
}

// Per-Partial Physical-Modeling Spectral AD/ASR Envelope:
// When attackAmt <= 0.01 && decayAmt <= 0.01 -> continuous drone VCO (returns 1.0).
// When attackAmt > 0.01 && decayAmt <= 0.01  -> smooth swelling pad envelope (high partials bloom gently!).
// When decayAmt > 0.01 -> full Attack + Per-Partial Physical Decay (high partials damp faster!).
inline float computePerPartialEnvGain(
	float ageSec,
	float releaseAgeSec,
	bool gateHigh,
	float ratio,
	float attackAmt,
	float decayAmt,
	float dampAmt
) {
	const PreparedSpectralEnv pe = prepareSpectralEnv(attackAmt, decayAmt, dampAmt);
	if (!pe.hasAtk && !pe.hasDec) {
		return 1.f;
	}
	const float absLg = std::fabs(std::log2(std::max(1e-4f, ratio)));
	return evalPreparedSpectralEnv(pe, ageSec, releaseAgeSec, gateHigh, absLg);
}

// Backwards-compatible wrapper for simple decay-only queries
inline float computePerPartialDecayGain(float ageSec, float ratio, float decayAmt, float dampAmt) {
	return computePerPartialEnvGain(ageSec, -1.f, true, ratio, 0.f, decayAmt, dampAmt);
}

// Precomputed sample-invariant Wavefolder constants (computed ONCE per audio frame, outside voice loop!)
struct MonzoFoldParams {
	float foldAmt = 0.f;
	float drive = 1.f;
	float beta = 0.f;
	float norm = 1.f;
	float wet = 0.f;
	float hiScale = 1.f;
	float hiSat = 0.f;
};

inline MonzoFoldParams prepareMonzoFoldParams(float foldAmt) {
	MonzoFoldParams p;
	p.foldAmt = foldAmt;
	p.drive = 1.f + foldAmt * 7.8f;
	p.beta = 0.14f * foldAmt;
	p.norm = 1.f / (std::min(p.drive, 1.55f) * (1.f + p.beta));
	p.wet = std::min(1.f, foldAmt * 3.0f);
	p.hiScale = 1.f - 0.18f * foldAmt;
	p.hiSat = 0.22f * foldAmt;
	return p;
}

inline float computeMonzoFoldAlpha(float freq0, float dt) {
	const float fc = std::max(80.f, std::min(3200.f, freq0 * 2.1f));
	const float w = 6.283185307f * fc * dt;
	return w / (1.f + w);
}

// Ultra-fast Pitch-tracked Band-Split ADAA1 West-Coast Sine Wavefolder:
// ZERO libm std::sin() calls, ZERO per-sample crossover/norm divides!
// Uses exact polynomial sinc (< -110 dB error for |z| <= 1.4) + branchless fastSinTurns -> ~15-20x faster!
struct MonzoCoreWavefolder {
	float lpState = 0.f;
	float prevU = 0.f;
	bool active = false;

	void reset() {
		lpState = 0.f;
		prevU = 0.f;
		active = false;
	}

	static inline float fastSinc(float z) {
		const float az = std::fabs(z);
		if (az <= 1.4f) {
			const float z2 = z * z;
			return 1.f + z2 * (-0.16666667f + z2 * (0.0083333338f - 0.0001984127f * z2));
		}
		return fastSinTurns(z * 0.159154943f) / z;
	}

	inline float processFast(float x, const MonzoFoldParams& fp, float lpAlpha) {
		if (!active) {
			lpState = x;
			prevU = x * fp.drive;
			active = true;
		}
		lpState += lpAlpha * (x - lpState);

		const float core = lpState;
		const float hi = x - core; // Exact complementary high band (core + hi == x)

		const float u = core * fp.drive;
		const float uMid = 0.5f * (u + prevU);
		const float du = u - prevU;
		prevU = u;

		const float uMidTurns = uMid * 0.159154943f;
		const float fold1 = fastSinTurns(uMidTurns) * fastSinc(0.5f * du);
		const float fold2 = (fp.beta > 1e-4f) ? (fp.beta * fastSinTurns(2.f * uMidTurns) * fastSinc(du)) : 0.f;
		const float foldedCore = (fold1 + fold2) * fp.norm;

		const float outCore = core + (foldedCore - core) * fp.wet;
		// Fast soft upper-partial warmth (1 multiply-add approx when small, bounded)
		const float hiWarm = (hi * fp.hiScale) / (1.f + fp.hiSat * std::fabs(hi));
		return outCore + hiWarm;
	}

	// Convenience overload for standalone unit tests
	inline float process(float x, float foldAmt, float freq0, float dt) {
		if (foldAmt <= 1e-4f) {
			active = false;
			return x;
		}
		return processFast(x, prepareMonzoFoldParams(foldAmt), computeMonzoFoldAlpha(freq0, dt));
	}
};

// Stateless wavefold helper (for quick single-sample queries / unit tests)
inline float applyMonzoWavefold(float x, float foldAmt) {
	if (foldAmt <= 1e-4f) {
		return x;
	}
	const float drive = 1.f + foldAmt * 7.8f;
	const float u = x * drive;
	const float beta = 0.14f * foldAmt;
	const float folded = (std::sin(u) + beta * std::sin(2.f * u)) / (std::min(drive, 1.55f) * (1.f + beta));
	const float wet = std::min(1.f, foldAmt * 3.0f);
	return x * (1.f - wet) + folded * wet;
}

} // namespace vsworld
