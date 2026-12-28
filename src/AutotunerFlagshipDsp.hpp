#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace vsworld {

// ---------------------------------------------------------------------------
// Flagship X-Limit JI Autotuner DSP Engine:
// - Built-in X-Limit tuning presets (5-Limit..19-Limit, Bohlen-Pierce, 31-EDO)
// - Microtonal harmonic & comma transposition (±Oct, ±3/2, ±5/4, ±81/80, ±64/63)
// - Adaptive Just Intonation with Common-Tone Comma Memory & Root Gravity
// - Automatic Virtual Fundamental (Acoustic Chord Root) Finder
// - Exact Monzo Ratio Formatter & Scala (.scl) Exporter
// - Fast zero-std::exp Retune Slew & Vibrato Pass-Through
// ---------------------------------------------------------------------------

static constexpr int AUTOTUNER_NUM_GENS = 8;

struct AutotunerTuningPreset {
	const char* shortName;
	const char* fullName;
	int tenneyMetric; // 0 = 2:1 Oct, 2 = 3:1 Tritave
	int h[AUTOTUNER_NUM_GENS];
	int s[AUTOTUNER_NUM_GENS];
	int lb[AUTOTUNER_NUM_GENS];
	int ub[AUTOTUNER_NUM_GENS];
	float guessBounds; // Max Guess window in +-cents (EDOs need less than half a step, or Guess skips to a wrong neighbor)
};

static constexpr int NUM_AUTOTUNER_PRESETS = 10;

inline const std::array<AutotunerTuningPreset, NUM_AUTOTUNER_PRESETS>& getAutotunerPresets() {
	static const std::array<AutotunerTuningPreset, NUM_AUTOTUNER_PRESETS> presets{{
		{
			"5-LIM CHROM", "5-Limit Chromatic (18 pure tones, default)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -2, -1, 0, 0, 0, 0, 0 },
			{ 30,  3,  1, 0, 0, 0, 0, 0 },
			50.f
		},
		{
			"7-LIM LAT", "7-Limit Lattice (pure 7/4 harmonic sevenths)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -2, -1, -1, 0, 0, 0, 0 },
			{ 30,  2,  1,  1, 0, 0, 0, 0 },
			50.f
		},
		{
			"11-LIM LAT", "11-Limit Lattice (neutral 11/9 thirds & 11/8)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -2, -1, -1, 0, 0, 0, 0 },
			{ 30,  2,  1,  1, 1, 0, 0, 0 },
			50.f
		},
		{
			"13-LIM LAT", "13-Limit Lattice (tridecimal 13/8 & 13/10)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -1, -1, 0, 0, 0, 0, 0 },
			{ 30,  2,  1, 1, 1, 1, 0, 0 },
			50.f
		},
		{
			"19-LIM LAT", "19-Limit Lattice (full 8-prime X-Limit)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -1, -1, 0, 0, 0, 0, 0 },
			{ 30,  2,  1, 1, 1, 1, 1, 1 },
			50.f
		},
		{
			"PYTHAGOREAN", "Pythagorean Major (pure 3/2 fifths)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -1, 0, 0, 0, 0, 0, 0 },
			{ 30,  5, 0, 0, 0, 0, 0, 0 },
			50.f
		},
		{
			"BOHLEN-P 3:1", "Bohlen-Pierce (3:1 Tritave non-octave)", 2,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{  0, -15, -2, -1, 0, 0, 0, 0 },
			{  0,  15,  2,  1, 0, 0, 0, 0 },
			50.f
		},
		{
			"SEPT BLUES", "Septimal Blues (sweet 5/4 + 7/4 otonal)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-30, -1, 0, 0, 0, 0, 0, 0 },
			{ 30,  2, 1, 1, 0, 0, 0, 0 },
			50.f
		},
		{
			"31-EDO", "31-EDO Rational Approximation (meantone)", 0,
			{ 2, 995, 5, 7, 11, 13, 17, 19 },
			{ 1, 973, 1, 1,  1,  1,  1,  1 },
			{-30, -15, 0, 0, 0, 0, 0, 0 },
			{ 30,  15, 0, 0, 0, 0, 0, 0 },
			19.f
		},
		{
			"HARM 1..16", "Overtone Series (1..16 pure harmonics)", 0,
			{ 2, 3, 5, 7, 11, 13, 17, 19 },
			{ 1, 1, 1, 1,  1,  1,  1,  1 },
			{-10, 0, 0, 0, 0, 0, 0, 0 },
			{ 10, 2, 1, 1, 1, 1, 0, 0 },
			50.f
		}
	}};
	return presets;
}

static constexpr int NUM_AUTOTUNER_TRANSPOSE = 13;

struct AutotunerTransposeOpt {
	const char* shortName;
	const char* menuName;
	double octShift;
};

inline const std::array<AutotunerTransposeOpt, NUM_AUTOTUNER_TRANSPOSE>& getAutotunerTransposeOpts() {
	// Precomputed exact log2 ratios for microtonal harmonic & comma transposition
	static const std::array<AutotunerTransposeOpt, NUM_AUTOTUNER_TRANSPOSE> opts{{
		{ "0 (OFF)",  "0 (No transpose)",                       0.0 },
		{ "+1 OCT",   "+1 Octave (+2/1, +1200.0c)",             1.0 },
		{ "-1 OCT",   "-1 Octave (-2/1, -1200.0c)",            -1.0 },
		{ "+3/2",     "+Pure Fifth (+3/2, +702.0c)",            0.5849625007211562 },
		{ "-3/2",     "-Pure Fifth (-3/2, -702.0c)",           -0.5849625007211562 },
		{ "+4/3",     "+Pure Fourth (+4/3, +498.0c)",           0.4150374992788438 },
		{ "-4/3",     "-Pure Fourth (-4/3, -498.0c)",          -0.4150374992788438 },
		{ "+5/4",     "+Pure Maj 3rd (+5/4, +386.3c)",          0.32192809488736235 },
		{ "-5/4",     "-Pure Maj 3rd (-5/4, -386.3c)",         -0.32192809488736235 },
		{ "+81/80",   "+Syntonic Comma (+81/80, +21.5c)",       0.01792190799732761 },
		{ "-81/80",   "-Syntonic Comma (-81/80, -21.5c)",      -0.01792190799732761 },
		{ "+64/63",   "+Septimal Comma (+64/63, +27.3c)",       0.02272007650027495 },
		{ "-64/63",   "-Septimal Comma (-64/63, -27.3c)",      -0.02272007650027495 }
	}};
	return opts;
}

inline int autotunerIgnoredPrimeForMetric(int metric) {
	switch (metric) {
		case 0: return 2;
		case 2: return 3;
		case 3: return 5;
		case 4: return 7;
		case 5: return 11;
		case 6: return 13;
		case 7: return 17;
		case 8: return 19;
		default: return 0; // 1 = Full Tenney
	}
}

inline double autotunerEquaveOctForMetric(int metric) {
	const int p = autotunerIgnoredPrimeForMetric(metric);
	return (p >= 2) ? std::log2(static_cast<double>(p)) : 1.0;
}

// Convert a prime-factorization vector (with prime values and exponents) into a reduced
// octave/equave-folded ratio "num/den" (e.g., "5/4", "7/4", "11/8").
// Falls back to exact cents ("+386c") if num or den would overflow 99999.
inline std::string formatMonzoRatioEquave(
	const int* primes,
	const int16_t* exps,
	int numPrimes,
	int equavePrime,
	double pitchOct
) {
	const int eqP = (equavePrime >= 2) ? equavePrime : 2;
	const double eqOct = std::log2(static_cast<double>(eqP));
	// Compute reduced ratio ignoring eqP first, then multiply/divide by eqP to land in [1, eqP)
	double numD = 1.0;
	double denD = 1.0;
	int64_t num = 1;
	int64_t den = 1;
	bool overflow = false;

	auto mulSafe = [&](int64_t& acc, int p, int count) {
		for (int i = 0; i < count; i++) {
			if (acc > 999999LL / std::max(1, p)) {
				overflow = true;
				return;
			}
			acc *= p;
		}
	};

	for (int i = 0; i < numPrimes; i++) {
		const int p = primes[i];
		const int e = static_cast<int>(exps[i]);
		if (e == 0 || p <= 1 || p == eqP) continue;
		if (e > 0) {
			mulSafe(num, p, e);
			numD *= std::pow(static_cast<double>(p), e);
		}
		else {
			mulSafe(den, p, -e);
			denD *= std::pow(static_cast<double>(p), -e);
		}
	}

	if (!overflow) {
		// Fold into [1, eqP) using exact integer multiplications by eqP
		while (num < den && !overflow) {
			if (num > 999999LL / eqP) { overflow = true; break; }
			num *= eqP;
		}
		while (num >= den * eqP && !overflow) {
			if (den > 999999LL / eqP) { overflow = true; break; }
			den *= eqP;
		}
		// Reduce by gcd
		int64_t a = num, b = den;
		while (b != 0) { int64_t t = a % b; a = b; b = t; }
		if (a > 1) { num /= a; den /= a; }
	}

	char buf[32];
	if (!overflow && num <= 9999 && den <= 9999) {
		std::snprintf(buf, sizeof(buf), "%lld/%lld", static_cast<long long>(num), static_cast<long long>(den));
		return std::string(buf);
	}
	// Fallback: exact folded cents within [0, 1200*eqOct)
	double folded = pitchOct - std::floor(pitchOct / eqOct) * eqOct;
	if (folded < 0.0) folded += eqOct;
	std::snprintf(buf, sizeof(buf), "%.0fc", folded * 1200.0);
	return std::string(buf);
}

// Automatic Virtual Fundamental / Acoustic Chord Root Finder:
// Given active voices' solved pitches (in V/Oct) and their prime exponents, identifies the
// true acoustic chord root even across arbitrary inversions (e.g. E-G-C -> C, F-A-C-D -> D),
// folded cleanly into the bass register at or just below the lowest active voice.
inline float computeVirtualChordRoot(
	int activeCount,
	const float* voiceVolts,
	const int16_t* const* voicePrimeExps,
	const float* uniqueLog2,
	int numPrimes,
	double equaveOct
) {
	if (activeCount <= 0) {
		return 0.f;
	}
	float minV = voiceVolts[0];
	for (int i = 1; i < activeCount; i++) {
		if (voiceVolts[i] < minV) minV = voiceVolts[i];
	}
	if (activeCount == 1) {
		return std::max(-4.f, std::min(4.f, voiceVolts[0]));
	}

	// Evaluate each active voice as a candidate root by minimizing total Tenney distance
	// from that voice to all other active voices (overtone-favoring: positive prime differences
	// cost slightly less than subharmonic negative differences, so C-E-G picks C and C-Eb-G picks C!).
	int bestIdx = 0;
	float bestScore = 1e30f;
	for (int r = 0; r < activeCount; r++) {
		float score = 0.f;
		bool hasFifth = false;
		bool hasMinThird = false;
		bool hasMajThird = false;
		bool hasMajSixth = false;
		const int16_t* expR = voicePrimeExps[r];
		for (int j = 0; j < activeCount; j++) {
			if (j == r) continue;
			const int16_t* expJ = voicePrimeExps[j];
			float pairD = 0.f;
			for (int p = 0; p < numPrimes; p++) {
				const int diff = static_cast<int>(expJ[p]) - static_cast<int>(expR[p]);
				// Gently favor overtone intervals above the root (diff > 0 -> 0.92x, diff < 0 -> 1.08x)
				const float w = (diff >= 0) ? 0.92f : 1.08f;
				pairD += uniqueLog2[p] * static_cast<float>(std::abs(diff)) * w;
			}
			score += pairD;

			// Tenney distance alone would pick the fifth of a minor triad (C-Eb-G -> G), so look at the
			// octave-reduced interval above the candidate as well (+-30c covers JI, Pythagorean and EDO sizes).
			const float iv = voiceVolts[j] - voiceVolts[r];
			const float cents = (iv - std::floor(iv)) * 1200.f;
			if (std::fabs(cents - 701.96f) <= 30.f) hasFifth = true;
			else if (std::fabs(cents - 315.64f) <= 30.f) hasMinThird = true;
			else if (std::fabs(cents - 386.31f) <= 30.f) hasMajThird = true;
			else if (std::fabs(cents - 884.36f) <= 30.f) hasMajSixth = true;
		}
		if (hasFifth) {
			score -= 3.5f; // A fifth above the candidate is the strongest root cue
			if (hasMinThird || hasMajThird) {
				score -= 3.5f; // Complete triad: still finds the root when the lattice can only tune it roughly
			}
			if (hasMajThird && hasMajSixth) {
				score += 4.5f; // Major sixth chord = inverted minor seventh (F-A-C-D -> D)
			}
		}
		// Slight tie-breaker favoring lower bass voice when scores are equal (e.g. symmetric tritone/augmented)
		score += (voiceVolts[r] - minV) * 0.04f;
		if (score < bestScore) {
			bestScore = score;
			bestIdx = r;
		}
	}

	// Fold winning root into the bass register: at or just below the lowest active voice
	double rootV = static_cast<double>(voiceVolts[bestIdx]);
	const double eq = std::max(0.25, equaveOct);
	while (rootV > static_cast<double>(minV) + 1e-4) {
		rootV -= eq;
	}
	while (rootV < static_cast<double>(minV) - eq + 1e-4) {
		rootV += eq;
	}
	return static_cast<float>(std::max(-4.0, std::min(4.0, rootV)));
}

// Adaptive Just Intonation Engine (Common-Tone Comma Memory + Root Gravity):
// Eliminates syntonic-comma jumps across chord progressions (C -> Am -> Dm -> G -> C) while
// preventing runaway cumulative drift via smooth Root Gravity.
struct AdaptiveJiState {
	double driftOct = 0.0;
	int prevCount = 0;
	std::array<double, 16> prevPitches{};

	void reset() {
		driftOct = 0.0;
		prevCount = 0;
	}

	// Update comma drift when a new chord/note set is solved.
	// solvedRawPitches[] are the solved pitches BEFORE adding driftOct (in absolute V/Oct).
	void onChordSolved(
		int activeCount,
		const double* solvedRawPitches,
		float memoryAmt
	) {
		const float mem = std::max(0.f, std::min(1.f, memoryAmt));

		if (mem <= 0.005f) {
			driftOct = 0.0;
			prevCount = std::min(activeCount, 16);
			for (int i = 0; i < prevCount; i++) prevPitches[i] = solvedRawPitches[i];
			return;
		}

		// Find common tones between the new chord (at current drift) and previous chord's tuned pitches
		if (prevCount > 0 && activeCount > 0) {
			double sumComma = 0.0;
			int matchCount = 0;
			constexpr double COMMON_TONE_WINDOW_OCT = 42.0 / 1200.0; // ±42c catches 81/80 (21.5c), 64/63 (27.3c)
			for (int i = 0; i < activeCount; i++) {
				const double curPitch = solvedRawPitches[i] + driftOct;
				double bestDiff = 1e9;
				for (int j = 0; j < prevCount; j++) {
					const double d = prevPitches[j] - curPitch;
					if (std::fabs(d) < std::fabs(bestDiff)) {
						bestDiff = d;
					}
				}
				if (std::fabs(bestDiff) <= COMMON_TONE_WINDOW_OCT) {
					sumComma += bestDiff;
					matchCount++;
				}
			}
			if (matchCount > 0) {
				const double avgComma = sumComma / static_cast<double>(matchCount);
				driftOct += avgComma * static_cast<double>(mem);
			}
		}

		// Hard safety clamp (±300 cents)
		driftOct = std::max(-0.25, std::min(0.25, driftOct));

		// Remember the tuned pitches (including updated drift) for the next chord change
		prevCount = std::min(activeCount, 16);
		for (int i = 0; i < prevCount; i++) {
			prevPitches[i] = solvedRawPitches[i] + driftOct;
		}
	}

	// Root Gravity: pulls the drift back toward 0 over time, independent of how often chords are re-solved.
	// Calibrated so that one chord every 2 s loses up to 55% of its drift per chord at 100% gravity.
	void applyGravity(double seconds, float gravityAmt) {
		const double grav = std::max(0.0, std::min(1.0, static_cast<double>(gravityAmt)));
		if (driftOct == 0.0 || grav <= 0.0 || seconds <= 0.0) return;
		double next = driftOct * std::exp(0.5 * seconds * std::log(1.0 - 0.55 * grav));
		if (std::fabs(next) < 1e-9) next = 0.0;
		// The sounding chord moves with the drift, so its remembered pitches have to move too
		for (int i = 0; i < prevCount; i++) {
			prevPitches[i] += next - driftOct;
		}
		driftOct = next;
	}
};

// Export the currently active 1-equave tuning circle angles to a standard Scala (.scl) file.
inline bool exportTuningToScalaFile(
	const std::string& path,
	const std::string& description,
	const std::vector<float>& foldedAnglesOct,
	int equavePrime
) {
	FILE* f = std::fopen(path.c_str(), "wb");
	if (!f) return false;

	const int eqP = (equavePrime >= 2) ? equavePrime : 2;
	const double eqOct = std::log2(static_cast<double>(eqP));
	std::vector<double> cents;
	cents.reserve(foldedAnglesOct.size() + 1);
	for (float a : foldedAnglesOct) {
		double c = static_cast<double>(a) * 1200.0;
		if (c > 0.05 && c < eqOct * 1200.0 - 0.05) {
			cents.push_back(c);
		}
	}
	std::sort(cents.begin(), cents.end());
	// Deduplicate within 0.05 cents
	std::vector<double> uniq;
	for (double c : cents) {
		if (uniq.empty() || std::fabs(c - uniq.back()) > 0.05) {
			uniq.push_back(c);
		}
	}

	std::fprintf(f, "! Exported from V's World X-Limit JI Autotuner\n");
	std::fprintf(f, "%s\n", description.empty() ? "V's World X-Limit Just Intonation" : description.c_str());
	std::fprintf(f, " %u\n!\n", static_cast<unsigned>(uniq.size() + 1));
	for (double c : uniq) {
		std::fprintf(f, " %.4f\n", c);
	}
	std::fprintf(f, " %d/1\n", eqP);
	std::fclose(f);
	return true;
}

} // namespace vsworld
