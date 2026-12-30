#pragma once

#include <cstdlib>
#include <cctype>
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
// - Mirror: reflections of the lattice (negative harmony, P / R / L, single primes)
// - Automatic Virtual Fundamental (Acoustic Chord Root) Finder
// - Exact Monzo Ratio Formatter & Scala (.scl) Exporter
// ---------------------------------------------------------------------------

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

// Mirror axes. The fader axis is fixed to the root: the root and the note n semitones above it swap places (7 = negative harmony).
// The other three follow the played triad and lead to its neighbors with two common tones.
static constexpr int MIRROR_NEGATIVE = 7;
enum AutotunerMirrorFollow {
	FOLLOW_OFF = 0,
	FOLLOW_P = 1, // keeps the fifth:       C <-> Cm
	FOLLOW_R = 2, // keeps the major third: C <-> Am
	FOLLOW_L = 3, // keeps the minor third: C <-> Em
	NUM_MIRROR_FOLLOWS = 4
};

enum AutotunerMirrorVoicing {
	VOICING_CHORD = 0,   // The mirrored notes are dealt out so that every voice moves as little as possible
	VOICING_NOTE = 1,    // Every note plays its own reflection, in the octave nearest to its key
	VOICING_INVERSION = 2, // Real inversion: up becomes down
	NUM_MIRROR_VOICINGS = 3
};

// Finds a triad among pitch classes (semitones, folded) and returns the two notes that stay in place.
// With several triads (seventh chords) the one on the lowest played root wins: classes come sorted by pitch, bass first.
inline bool findTriadAxis(int follow, int n, const int* semis, int& a, int& b) {
	for (int i = 0; i < n; i++) {
		int third = -1, fifth = -1;
		bool major = false;
		for (int j = 0; j < n; j++) {
			const int d = ((semis[j] - semis[i]) % 12 + 12) % 12;
			if (d == 7) fifth = j;
			else if (d == 4) { third = j; major = true; }
			else if (d == 3 && !major) third = j;
		}
		if (fifth < 0 || third < 0) continue;
		if (follow == FOLLOW_P) { a = i; b = fifth; }
		else if ((follow == FOLLOW_R) == major) { a = i; b = third; }
		else { a = third; b = fifth; }
		return true;
	}
	return false;
}

// Deals n mirrored pitch classes out to n played ones with as little movement as possible. Common tones stay where they are,
// the rest is sorted around the circle and rotated to the shortest total distance.
// from / to: pitches folded into [0, eq). Result: assigned[i] = index into to.
inline void assignMirroredClasses(int n, const double* from, const double* to, double eq, int* assigned) {
	constexpr double COMMON_OCT = 30.0 / 1200.0; // A comma apart is still the same note
	std::array<int, 16> f{}, t{};
	std::array<bool, 16> used{};
	auto distance = [&](int x, int y) {
		const double d = to[y] - from[x];
		return std::fabs(d - eq * std::round(d / eq));
	};
	int nf = 0;
	for (int i = 0; i < n; i++) {
		int best = -1;
		for (int j = 0; j < n; j++) {
			if (!used[j] && distance(i, j) < COMMON_OCT && (best < 0 || distance(i, j) < distance(i, best))) best = j;
		}
		if (best >= 0) {
			assigned[i] = best;
			used[best] = true;
		}
		else f[nf++] = i;
	}
	int nt = 0;
	for (int j = 0; j < n; j++) {
		if (!used[j]) t[nt++] = j;
	}
	std::sort(f.begin(), f.begin() + nf, [&](int x, int y) { return from[x] < from[y]; });
	std::sort(t.begin(), t.begin() + nt, [&](int x, int y) { return to[x] < to[y]; });
	double bestCost = 1e30;
	int bestRot = 0;
	for (int rot = 0; rot < nf; rot++) {
		double cost = 0.0;
		for (int i = 0; i < nf; i++) cost += distance(f[i], t[(i + rot) % nf]);
		if (cost < bestCost - 1e-9) {
			bestCost = cost;
			bestRot = rot;
		}
	}
	for (int i = 0; i < nf; i++) assigned[f[i]] = t[(i + bestRot) % nf];
}

static constexpr float AUTOTUNER_BEAT_OCTAVES = 6.6438562f; // log2(10 Hz / 0.1 Hz), the whole way of the Beat fader

// Beat fader -> 0.1 .. 10 Hz
inline float autotunerBeatHz(float x) {
	return (x < 0.005f) ? 0.f : 0.1f * std::pow(100.f, std::min(1.f, x));
}

// Note values for the Beat fader while a clock is patched, from slow to fast. One clock pulse is a quarter note.
struct AutotunerBeatRatio {
	const char* label;
	const char* shortLabel;
	const char* hint;
	float perClock;
};

static constexpr int NUM_AUTOTUNER_BEAT_RATIOS = 18;

inline const std::array<AutotunerBeatRatio, NUM_AUTOTUNER_BEAT_RATIOS>& getAutotunerBeatRatios() {
	static const std::array<AutotunerBeatRatio, NUM_AUTOTUNER_BEAT_RATIOS> ratios{{
		{"off", "off", "clock", 0.f},
		{"4 bars", "4 bars", "clock", 1.f / 16.f},
		{"2 bars", "2 bars", "clock", 1.f / 8.f},
		{"1/1 dotted", "1/1.", "dotted", 1.f / 6.f},
		{"1/1", "1/1", "clock", 1.f / 4.f},
		{"1/2 dotted", "1/2.", "dotted", 1.f / 3.f},
		{"1/1 triplet", "1/1T", "triplet", 3.f / 8.f},
		{"1/2", "1/2", "clock", 1.f / 2.f},
		{"1/4 dotted", "1/4.", "dotted", 2.f / 3.f},
		{"1/2 triplet", "1/2T", "triplet", 3.f / 4.f},
		{"1/4 (once per clock)", "1/4", "clock", 1.f},
		{"1/8 dotted", "1/8.", "dotted", 4.f / 3.f},
		{"1/4 triplet", "1/4T", "triplet", 3.f / 2.f},
		{"1/8", "1/8", "clock", 2.f},
		{"1/16 dotted", "1/16.", "dotted", 8.f / 3.f},
		{"1/8 triplet", "1/8T", "triplet", 3.f},
		{"1/16", "1/16", "clock", 4.f},
		{"1/16 triplet", "1/16T", "triplet", 6.f}
	}};
	return ratios;
}

inline int autotunerBeatRatioIndex(float x) {
	return static_cast<int>(std::round(std::max(0.f, std::min(1.f, x)) * (NUM_AUTOTUNER_BEAT_RATIOS - 1)));
}

// CV on top of the fader: the note value closest to the rate it asks for. Off counts as one octave below the slowest one.
inline int autotunerBeatRatioIndex(float x, float cvOct) {
	const int idx = autotunerBeatRatioIndex(x);
	if (std::fabs(cvOct) < 1e-4f) return idx;
	const auto& ratios = getAutotunerBeatRatios();
	const float slowest = std::log2(ratios[1].perClock);
	const float want = ((idx == 0) ? slowest - 1.f : std::log2(ratios[idx].perClock)) + cvOct;
	if (want < slowest - 0.5f) return 0;
	int best = 1;
	for (int i = 2; i < NUM_AUTOTUNER_BEAT_RATIOS; i++) {
		if (std::fabs(std::log2(ratios[i].perClock) - want) < std::fabs(std::log2(ratios[best].perClock) - want)) best = i;
	}
	return best;
}

// Lower case, without spaces, decimal comma -> point
inline std::string normalizeTypedValue(const std::string& text) {
	std::string t;
	for (char c : text) {
		if (c == ',') t += '.';
		else if (!std::isspace(static_cast<unsigned char>(c))) t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	return t;
}

// Value typed for the Beat fader: a rate in Hz, or a note value (1/8, 1/8. or 1/8d, 1/8T) while it takes a clock.
// Returns the fader position, or -1 if the text makes no sense.
inline float parseAutotunerBeat(const std::string& text, bool clock) {
	const std::string t = normalizeTypedValue(text);
	if (t == "off") return 0.f;
	if (clock) {
		const auto& ratios = getAutotunerBeatRatios();
		for (int i = 0; i < NUM_AUTOTUNER_BEAT_RATIOS; i++) {
			const std::string name = normalizeTypedValue(ratios[i].shortLabel);
			if (t == name || t == normalizeTypedValue(ratios[i].label) || (name.back() == '.' && t == name.substr(0, name.size() - 1) + "d")) {
				return static_cast<float>(i) / (NUM_AUTOTUNER_BEAT_RATIOS - 1);
			}
		}
		return -1.f;
	}
	char* end = nullptr;
	const float hz = std::strtof(t.c_str(), &end);
	if (end == t.c_str() || !std::isfinite(hz) || (*end && std::string(end) != "hz")) return -1.f;
	if (hz <= 0.f) return 0.f;
	return std::max(0.005f, std::min(1.f, std::log2(hz / 0.1f) / AUTOTUNER_BEAT_OCTAVES)); // Below 0.005 is off
}

// Pitch offset that makes a pure interval m/n above the reference beat at beatHz. The nth partial of this voice meets the
// mth partial of the reference, so the voice has to be beatHz / n sharp: every interval then beats at the same rate.
// diffExp: prime exponents relative to the reference voice, pitchDiff: in octaves. Equaves that are missing in the
// exponents (ignored by the metric, or added by the mirror voicing) are found in the pitch.
inline double autotunerBeatOffsetOct(double beatHz, double pitchV, double pitchDiff,
	const int* primes, const int* diffExp, int numPrimes, int equavePrime) {
	const int equave = (equavePrime > 1) ? equavePrime : 2;
	double rest = pitchDiff;
	double equaves = 0.0;
	double denominator = 1.0;
	for (int p = 0; p < numPrimes; p++) {
		rest -= diffExp[p] * std::log2(static_cast<double>(primes[p]));
		if (primes[p] == equave) equaves += diffExp[p];
		else if (diffExp[p] < 0) denominator *= std::pow(static_cast<double>(primes[p]), -diffExp[p]);
	}
	equaves += std::round(rest / std::log2(static_cast<double>(equave)));
	if (equaves < 0.0) denominator *= std::pow(static_cast<double>(equave), -equaves);
	const double freq = 261.6255653 * std::exp2(pitchV);
	// Very low voices would need audible mistuning for fast beats
	return std::min(50.0 / 1200.0, std::log2(1.0 + beatHz / (denominator * freq)));
}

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
