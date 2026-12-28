#pragma once

#include "VsWorldExpander.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace vsworld {

static constexpr int CS_MAX_STEPS = 16;
static constexpr int CS_MAX_CANDS = 16;
static constexpr int CS_MAX_SCALE_NOTES = 12;
static constexpr int CS_MAX_CHORD_NOTES = 6;

enum TuningSystem {
	TUNING_12TET = 0,
	TUNING_5LIM = 1,
	TUNING_7LIM = 2,
	TUNING_11LIM = 3,
	TUNING_13LIM = 4,
	TUNING_BP = 5,
	TUNING_FREE_XLIM = 6,
	NUM_TUNING_SYSTEMS = 7
};

enum QuantMode {
	QUANT_NEAREST = 0,
	QUANT_DEGREE = 1,
	QUANT_CHORD_ONLY = 2,
	QUANT_NO_AVOID = 3,
	NUM_QUANT_MODES = 4
};

enum ChordQuality {
	CHORD_MAJ7 = 0,
	CHORD_MIN7,
	CHORD_DOM7,
	CHORD_MIN7B5,
	CHORD_DIM7,
	CHORD_DOM7B9,
	CHORD_DOM7ALT,
	CHORD_MINMAJ7,
	CHORD_MAJ,
	CHORD_MIN,
	CHORD_SUS4,
	CHORD_AUG,
	CHORD_7LIM_OTONAL,
	CHORD_7LIM_UTONAL,
	CHORD_SUBMINOR,
	CHORD_11LIM_NEUTRAL,
	NUM_CHORD_QUALITIES
};

enum ScaleFamily {
	FAM_DIATONIC = 0,
	FAM_MELODIC_MINOR,
	FAM_HARMONIC_MINOR,
	FAM_HARMONIC_MAJOR,
	FAM_SYMMETRIC,
	FAM_XLIM_MICRO,
	FAM_BP_TRITAVE,
	FAM_FREE_LATTICE,
	NUM_SCALE_FAMILIES
};

struct JiPitch {
	int num = 1;
	int den = 1;
	float oct = 0.f; // log2(ratio) in [0, equaveOct)
	int pc12 = 0;    // nearest 12-TET pitch class [0..11] for circle/display
};

inline int64_t gcd64(int64_t a, int64_t b) {
	if (a < 0) a = -a;
	if (b < 0) b = -b;
	while (b != 0) {
		int64_t t = a % b;
		a = b;
		b = t;
	}
	return (a == 0) ? 1 : a;
}

inline void reduceFoldRatio(int64_t& n, int64_t& d, int eqPrime) {
	if (n <= 0) n = 1;
	if (d <= 0) d = 1;
	int64_t g = gcd64(n, d);
	n /= g;
	d /= g;
	if (eqPrime < 2) eqPrime = 2;
	while (n >= d * eqPrime) {
		if (n % eqPrime == 0) n /= eqPrime;
		else d *= eqPrime;
	}
	while (n < d) {
		if (d % eqPrime == 0) d /= eqPrime;
		else n *= eqPrime;
	}
	g = gcd64(n, d);
	n /= g;
	d /= g;
}

inline float tenneyHeightRatio(int64_t n, int64_t d, int tenneyMetric) {
	if (n <= 0 || d <= 0) return 0.f;
	int64_t g = gcd64(n, d);
	n /= g;
	d /= g;
	const int ignored = ignoredPrimeForTenneyMetric(tenneyMetric);
	auto factorCost = [&](int64_t x) -> float {
		float cost = 0.f;
		while ((x & 1) == 0) {
			if (ignored != 2) cost += 1.f;
			x >>= 1;
		}
		for (int64_t p = 3; p * p <= x; p += 2) {
			while (x % p == 0) {
				if (p != ignored) cost += std::log2(static_cast<float>(p));
				x /= p;
			}
		}
		if (x > 1 && x != ignored) {
			cost += std::log2(static_cast<float>(x));
		}
		return cost;
	};
	return factorCost(n) + factorCost(d);
}

inline float equaveOctFor(int tuning, int tenneyMetric) {
	if (tuning == TUNING_BP || (tuning == TUNING_FREE_XLIM && tenneyMetric == 2)) {
		return std::log2(3.f);
	}
	return 1.f;
}

inline int equavePrimeFor(int tuning, int tenneyMetric) {
	if (tuning == TUNING_BP || (tuning == TUNING_FREE_XLIM && tenneyMetric == 2)) {
		return 3;
	}
	return 2;
}

inline float wrapOct(float x, float eqOct) {
	float r = std::fmod(x, eqOct);
	if (r < 0.f) r += eqOct;
	if (r >= eqOct - 1e-6f) r = 0.f;
	return r;
}

inline float circularOctDist(float a, float b, float eqOct) {
	float d = std::fabs(a - b);
	if (d > eqOct * 0.5f) d = eqOct - d;
	return d;
}

inline float tenneyPitchDist(const JiPitch& a, const JiPitch& b, int tenneyMetric, float eqOct) {
	if (circularOctDist(a.oct, b.oct, eqOct) < 0.0085f) {
		// Within ~10 cents (exact match or unison): 0 harmonic transition cost
		return 0.f;
	}
	int64_t n = static_cast<int64_t>(a.num) * static_cast<int64_t>(b.den);
	int64_t d = static_cast<int64_t>(a.den) * static_cast<int64_t>(b.num);
	return tenneyHeightRatio(n, d, tenneyMetric);
}

inline JiPitch makeJiPitch(int64_t num, int64_t den, int eqPrime, bool snap12Tet = false, int forcedPc = -1) {
	reduceFoldRatio(num, den, eqPrime);
	JiPitch p;
	p.num = static_cast<int>(num);
	p.den = static_cast<int>(den);
	const float eqOct = std::log2(static_cast<float>(eqPrime));
	if (snap12Tet && eqPrime == 2) {
		int pc = (forcedPc >= 0) ? (forcedPc % 12)
			: (static_cast<int>(std::round(std::log2(static_cast<double>(num) / static_cast<double>(den)) * 12.0)) % 12 + 12) % 12;
		p.pc12 = pc;
		p.oct = static_cast<float>(pc) / 12.f;
	}
	else {
		p.oct = wrapOct(static_cast<float>(std::log2(static_cast<double>(num) / static_cast<double>(den))), eqOct);
		const int nSteps = (eqPrime == 3) ? 13 : 12;
		p.pc12 = (static_cast<int>(std::round((p.oct / eqOct) * static_cast<float>(nSteps))) % nSteps + nSteps) % nSteps;
	}
	return p;
}

// 12 canonical 5-limit JI chromatic roots around C = 1/1
static constexpr int ROOT12_NUM[12] = { 1, 16, 9, 6, 5, 4, 45, 3, 8, 5, 9, 15 };
static constexpr int ROOT12_DEN[12] = { 1, 15, 8, 5, 4, 3, 32, 2, 5, 3, 5,  8 };
static const char* ROOT12_NAMES[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

// 13 canonical Bohlen-Pierce tritave steps (ratios inside 3:1)
static constexpr int BP13_NUM[13] = { 1, 27, 25, 9, 7, 75, 5, 9, 49, 15, 7, 63, 25 };
static constexpr int BP13_DEN[13] = { 1, 25, 21, 7, 5, 49, 3, 5, 25,  7, 3, 25,  9 };
static const char* BP13_NAMES[13] = { "C", "C#", "D", "E", "F", "F#", "G", "H", "H#", "J", "A", "B", "B#" };

static const char* CHORD_QUALITY_SHORT[NUM_CHORD_QUALITIES] = {
	"M7", "m7", "7", "m7b5", "dim7", "7b9", "7alt", "mM7",
	"", "m", "sus4", "aug", "7ot", "7ut", "subm", "11nt"
};

static const char* CHORD_QUALITY_LONG[NUM_CHORD_QUALITIES] = {
	"Major 7 (1 3 5 7)",
	"Minor 7 (1 b3 5 b7)",
	"Dominant 7 (1 3 5 b7)",
	"Half-Dim m7b5 (1 b3 b5 b7)",
	"Diminished 7 (1 b3 b5 bb7)",
	"Dom 7b9 (1 3 5 b7 b9)",
	"Altered 7alt (1 3 b7 b9 b13)",
	"Minor-Major 7 (1 b3 5 7)",
	"Major Triad (4:5:6)",
	"Minor Triad (10:12:15)",
	"Sus4 (1 4 5 b7)",
	"Augmented (1 3 #5)",
	"7-Limit Otonal (4:5:6:7)",
	"7-Limit Utonal (1/4:1/5:1/6:1/7)",
	"7-Limit Subminor (6:7:9:10.5)",
	"11-Limit Neutral (1 11/9 3/2 11/6)"
};

struct ProgressionStep {
	int rootIdx = 0;       // 0..11 (or 0..12 in BP)
	int quality = CHORD_MAJ7;
	bool customRecorded = false;
	int customCount = 0;
	std::array<JiPitch, CS_MAX_CHORD_NOTES> customNotes{};
	char pinnedScale[32]{}; // optional manual scale-pill pin (empty = automatic Viterbi)
};

struct ScaleCandidate {
	char name[32]{};
	char parentName[20]{};
	int family = FAM_DIATONIC;
	int rootPc = 0;
	int noteCount = 0;
	std::array<JiPitch, CS_MAX_SCALE_NOTES> notes{}; // sorted ascending by oct
	uint16_t chordMask = 0;   // bit i set if notes[i] is a chord tone
	uint16_t avoidMask = 0;   // bit i set if notes[i] has high Tenney friction against a close chord tone
	float nodeCost = 0.f;     // family preference + internal Tenney fit
};

struct SolvedStep {
	char chordLabel[24]{};
	int chordCount = 0;
	std::array<JiPitch, CS_MAX_CHORD_NOTES> chordNotes{};
	std::array<float, CS_MAX_CHORD_NOTES> voicedVolts{}; // smooth voice-led V/Oct around C4=0V
	float rootOct = 0.f;

	int candCount = 0;
	std::array<ScaleCandidate, CS_MAX_CANDS> cands{};
	int chosenIdx = 0;
	int pinnedIdx = -1;            // >= 0 when user manually pinned a scale pill for this step
	int changedFromPrev = 0;       // integer delta count (Δ0, Δ1, Δ2...)
	float edgeCostFromPrev = 0.f;  // Tenney transition cost from prev step
	uint16_t changedNoteMask = 0;  // bits in chosen scale that changed from prev step
};

struct SolvedProgression {
	int length = 4;
	int tuning = TUNING_5LIM;
	int tenneyMetric = 0;
	bool loopMode = true;
	float equaveOct = 1.f;
	float totalTenneyCost = 0.f;
	int totalChangedNotes = 0;
	std::array<SolvedStep, CS_MAX_STEPS> steps{};
};

inline void formatStepChordLabel(const ProgressionStep& st, int tuning, char* out, size_t outSz) {
	if (st.customRecorded) {
		std::snprintf(out, outSz, "REC(%d)", st.customCount);
		return;
	}
	if (tuning == TUNING_BP) {
		int r = ((st.rootIdx % 13) + 13) % 13;
		int q = st.quality % NUM_CHORD_QUALITIES;
		std::snprintf(out, outSz, "%s%s", BP13_NAMES[r], CHORD_QUALITY_SHORT[q]);
		return;
	}
	int r = ((st.rootIdx % 12) + 12) % 12;
	int q = st.quality % NUM_CHORD_QUALITIES;
	std::snprintf(out, outSz, "%s%s", ROOT12_NAMES[r], CHORD_QUALITY_SHORT[q]);
}

// Build exact chord pitches for a progression step in the active tuning system.
inline int buildStepChordPitches(
	const ProgressionStep& st,
	int tuning,
	int tenneyMetric,
	std::array<JiPitch, CS_MAX_CHORD_NOTES>& outNotes,
	float& outRootOct
) {
	const int eqPrime = equavePrimeFor(tuning, tenneyMetric);
	const bool is12Tet = (tuning == TUNING_12TET);

	if (st.customRecorded && st.customCount > 0) {
		int cnt = std::min(st.customCount, CS_MAX_CHORD_NOTES);
		for (int i = 0; i < cnt; i++) {
			outNotes[i] = st.customNotes[i];
		}
		outRootOct = outNotes[0].oct;
		return cnt;
	}

	if (tuning == TUNING_BP) {
		const int r = ((st.rootIdx % 13) + 13) % 13;
		const int64_t rN = BP13_NUM[r];
		const int64_t rD = BP13_DEN[r];
		// Authentic, beat-free Bohlen-Pierce {3, 5, 7} consonant triads (all pure subsets of BP Lambda!)
		// 0: BP Otonal Major  3:5:7   (1/1, 5/3, 7/3) — all intervals >= 435c, zero clusters
		// 1: BP Wide Dominant 5:7:9   (1/1, 7/5, 9/5) — warm harmonic dominant triad
		// 2: BP Utonal Minor 15:21:35 (1/1, 7/5, 7/3) — exact utonal mirror of 3:5:7
		// 3: BP Soft Triad    7:9:15  (1/1, 9/7, 15/7) — pure 5/3 between upper pair
		static const int bpChords[4][3][2] = {
			{ {1,1}, {5,3}, {7,3} },
			{ {1,1}, {7,5}, {9,5} },
			{ {1,1}, {7,5}, {7,3} },
			{ {1,1}, {9,7}, {15,7} }
		};
		int bank = 0;
		switch (st.quality) {
			case CHORD_MAJ7:
			case CHORD_MAJ:
			case CHORD_AUG:
			case CHORD_7LIM_OTONAL:
				bank = 0; break;
			case CHORD_DOM7:
			case CHORD_DOM7B9:
			case CHORD_DOM7ALT:
			case CHORD_SUS4:
				bank = 1; break;
			case CHORD_MIN7:
			case CHORD_MIN:
			case CHORD_MINMAJ7:
			case CHORD_7LIM_UTONAL:
			case CHORD_SUBMINOR:
				bank = 2; break;
			default:
				bank = 3; break;
		}
		outRootOct = makeJiPitch(rN, rD, 3, false).oct;
		for (int i = 0; i < 3; i++) {
			outNotes[i] = makeJiPitch(rN * bpChords[bank][i][0], rD * bpChords[bank][i][1], 3, false);
		}
		return 3;
	}

	const int r = ((st.rootIdx % 12) + 12) % 12;
	const int64_t rN = ROOT12_NUM[r];
	const int64_t rD = ROOT12_DEN[r];
	const bool use7LimDom = (tuning == TUNING_7LIM || tuning == TUNING_11LIM || tuning == TUNING_13LIM || tuning == TUNING_FREE_XLIM);

	struct RatioDef { int n; int d; int pcOff; };
	std::array<RatioDef, CS_MAX_CHORD_NOTES> defs{};
	int cnt = 0;

	switch (st.quality) {
		case CHORD_MAJ7:
			defs = {{ {1,1,0}, {5,4,4}, {3,2,7}, {15,8,11} }}; cnt = 4; break;
		case CHORD_MIN7:
			defs = {{ {1,1,0}, {6,5,3}, {3,2,7}, {9,5,10} }}; cnt = 4; break;
		case CHORD_DOM7:
			if (use7LimDom) {
				defs = {{ {1,1,0}, {5,4,4}, {3,2,7}, {7,4,10} }};
			} else {
				defs = {{ {1,1,0}, {5,4,4}, {3,2,7}, {9,5,10} }};
			}
			cnt = 4; break;
		case CHORD_MIN7B5:
			defs = {{ {1,1,0}, {6,5,3}, {64,45,6}, {9,5,10} }}; cnt = 4; break;
		case CHORD_DIM7:
			defs = {{ {1,1,0}, {6,5,3}, {64,45,6}, {5,3,9} }}; cnt = 4; break;
		case CHORD_DOM7B9:
			defs = {{ {1,1,0}, {5,4,4}, {3,2,7}, {9,5,10}, {16,15,1} }}; cnt = 5; break;
		case CHORD_DOM7ALT:
			defs = {{ {1,1,0}, {5,4,4}, {8,5,8}, {9,5,10}, {16,15,1} }}; cnt = 5; break;
		case CHORD_MINMAJ7:
			defs = {{ {1,1,0}, {6,5,3}, {3,2,7}, {15,8,11} }}; cnt = 4; break;
		case CHORD_MAJ:
			defs = {{ {1,1,0}, {5,4,4}, {3,2,7} }}; cnt = 3; break;
		case CHORD_MIN:
			defs = {{ {1,1,0}, {6,5,3}, {3,2,7} }}; cnt = 3; break;
		case CHORD_SUS4:
			defs = {{ {1,1,0}, {4,3,5}, {3,2,7}, {9,5,10} }}; cnt = 4; break;
		case CHORD_AUG:
			defs = {{ {1,1,0}, {5,4,4}, {25,16,8} }}; cnt = 3; break;
		case CHORD_7LIM_OTONAL:
			defs = {{ {1,1,0}, {5,4,4}, {3,2,7}, {7,4,10} }}; cnt = 4; break;
		case CHORD_7LIM_UTONAL:
			defs = {{ {1,1,0}, {7,6,3}, {7,5,6}, {7,4,10} }}; cnt = 4; break;
		case CHORD_SUBMINOR:
			defs = {{ {1,1,0}, {7,6,3}, {3,2,7}, {7,4,10} }}; cnt = 4; break;
		case CHORD_11LIM_NEUTRAL:
			defs = {{ {1,1,0}, {11,9,3}, {3,2,7}, {11,6,10} }}; cnt = 4; break;
		default:
			defs = {{ {1,1,0}, {5,4,4}, {3,2,7} }}; cnt = 3; break;
	}

	outRootOct = makeJiPitch(rN, rD, eqPrime, is12Tet, r).oct;
	for (int i = 0; i < cnt; i++) {
		outNotes[i] = makeJiPitch(rN * defs[i].n, rD * defs[i].d, eqPrime, is12Tet, (r + defs[i].pcOff) % 12);
	}
	return cnt;
}

// Evaluate chord containment, chord/avoid masks, and internal Tenney fit of a candidate scale.
inline bool evaluateScaleForChord(
	ScaleCandidate& cand,
	const std::array<JiPitch, CS_MAX_CHORD_NOTES>& chord,
	int chordCount,
	int chordQuality,
	int tuning,
	int tenneyMetric,
	float eqOct
) {
	// Tolerance: exact 12-TET pc match in 12-TET; tight ~18c for explicitly microtonal chords (7/11-limit)
	// so 11-limit neutral (347c) never falsely matches 5-limit minor (316c); ~28c in 5-limit to bridge 21.5c syntonic comma.
	const bool is12Tet = (tuning == TUNING_12TET);
	const bool isMicroChord = (chordQuality >= CHORD_7LIM_OTONAL);
	const float tolOct = is12Tet ? 0.02f : (isMicroChord ? 0.017f : 0.028f);
	const float commaTol = isMicroChord ? 0.010f : 0.022f;

	cand.chordMask = 0;
	cand.avoidMask = 0;

	// 1. Check superset containment: every chord note must exist in the scale
	float matchPenalty = 0.f;
	for (int c = 0; c < chordCount; c++) {
		int bestIdx = -1;
		float bestDist = 1e9f;
		for (int s = 0; s < cand.noteCount; s++) {
			float d = circularOctDist(chord[c].oct, cand.notes[s].oct, eqOct);
			if (d < bestDist) {
				bestDist = d;
				bestIdx = s;
			}
		}
		if (bestIdx < 0 || bestDist > tolOct) {
			return false;
		}
		cand.chordMask |= static_cast<uint16_t>(1u << bestIdx);
		if (bestDist > commaTol) {
			matchPenalty += (bestDist - commaTol) * 32.f;
		}
	}

	// 2. Compute internal Tenney chord-scale fit & avoid-note mask
	float fitSum = 0.f;
	int nonChordCnt = 0;
	for (int s = 0; s < cand.noteCount; s++) {
		if ((cand.chordMask >> s) & 1u)
			continue;
		nonChordCnt++;
		float minCentsOct = 1e9f;
		float sumHd = 0.f;
		bool harshRub = false;
		for (int c = 0; c < chordCount; c++) {
			float dOct = circularOctDist(cand.notes[s].oct, chord[c].oct, eqOct);
			float hd = tenneyPitchDist(cand.notes[s], chord[c], tenneyMetric, eqOct);
			sumHd += hd;
			if (dOct < minCentsOct) minCentsOct = dOct;
			// Classic avoid note: a minor 2nd (<= 115c) above a chord tone with high Tenney tension
			float above = wrapOct(cand.notes[s].oct - chord[c].oct, eqOct);
			if (above > 0.03f && above < 0.105f && hd > 3.2f) {
				harshRub = true;
			}
		}
		if (harshRub) {
			cand.avoidMask |= static_cast<uint16_t>(1u << s);
		}
		fitSum += (chordCount > 0) ? (sumHd / static_cast<float>(chordCount)) : 0.f;
	}

	const float avgFit = (nonChordCnt > 0) ? (fitSum / static_cast<float>(nonChordCnt)) : 0.f;
	cand.nodeCost += matchPenalty + avgFit * 0.08f;
	return true;
}

// Compute Tenney Harmonic-Distance transition cost + exact integer changed-tone count from prev -> next.
inline void computeScaleTransition(
	const ScaleCandidate& prev,
	const ScaleCandidate& next,
	int tenneyMetric,
	float eqOct,
	float& outTenneyCost,
	int& outChangedCount,
	uint16_t& outChangedMask
) {
	float cost = 0.f;
	int changed = 0;
	uint16_t mask = 0;
	const float commonTol = 0.022f; // ~26.4 cents: syntonic comma (21.5c) counts as same diatonic pitch; 7/4 vs 9/5 (49c) & semitones (100c) count as real changes!

	for (int j = 0; j < next.noteCount; j++) {
		bool isCommon = false;
		float minHd = 1e9f;
		for (int i = 0; i < prev.noteCount; i++) {
			if (circularOctDist(next.notes[j].oct, prev.notes[i].oct, eqOct) < commonTol) {
				isCommon = true;
				minHd = 0.f;
				break;
			}
			float hd = tenneyPitchDist(next.notes[j], prev.notes[i], tenneyMetric, eqOct);
			if (hd < minHd) {
				minHd = hd;
			}
		}
		if (!isCommon) {
			changed++;
			mask |= static_cast<uint16_t>(1u << j);
			// Combine base accidental step (1.0) + normalized Tenney harmonic distance (0.35 * minHd)
			// Guarantees 0 changes = 0.0, fewer changed tones win (matching Felix Roos),
			// while Tenney distance breaks ties & smoothly scores microtonal modulations!
			cost += 1.0f + 0.35f * std::min(minHd, 12.f);
		}
	}

	outTenneyCost = cost;
	outChangedCount = changed;
	outChangedMask = mask;
}

// Build candidate chord-scales for a single step in the progression.
inline int generateStepCandidates(
	const ProgressionStep& step,
	const std::array<JiPitch, CS_MAX_CHORD_NOTES>& chord,
	int chordCount,
	int tuning,
	int tenneyMetric,
	float colorBias,
	bool allowMelMin,
	bool allowHarmMin,
	bool allowSym,
	std::array<ScaleCandidate, CS_MAX_CANDS>& outCands
) {
	const int eqPrime = equavePrimeFor(tuning, tenneyMetric);
	const float eqOct = equaveOctFor(tuning, tenneyMetric);
	const bool is12Tet = (tuning == TUNING_12TET);
	std::vector<ScaleCandidate> pool;
	pool.reserve(64);

	auto sortAndPush = [&](ScaleCandidate& sc) {
		std::sort(sc.notes.begin(), sc.notes.begin() + sc.noteCount, [](const JiPitch& a, const JiPitch& b) {
			return a.oct < b.oct;
		});
		const int qEff = step.customRecorded ? CHORD_MAJ7 : step.quality;
		if (evaluateScaleForChord(sc, chord, chordCount, qEff, tuning, tenneyMetric, eqOct)) {
			pool.push_back(sc);
		}
	};

	// --- Case A: Bohlen-Pierce (3:1 Tritave) Modes ---
	if (tuning == TUNING_BP) {
		struct BpTemplate { const char* name; int cnt; int n[9]; int d[9]; float pen; };
		static const BpTemplate bpTpls[4] = {
			{ "BP LAMBDA", 9, {1, 25, 9, 7, 5, 9, 15, 7, 25}, {1, 21, 7, 5, 3, 5, 7, 3, 9}, 0.00f },
			{ "BP ALPHA",  9, {1, 27, 9, 7, 75, 5, 15, 7, 63}, {1, 25, 7, 5, 49, 3, 7, 3, 25}, 0.15f },
			{ "BP GAMMA",  9, {1, 25, 9, 75, 5, 9, 49, 7, 25}, {1, 21, 7, 49, 3, 5, 25, 3, 9}, 0.15f },
			{ "BP DELTA",  9, {1, 27, 25, 7, 5, 9, 15, 63, 25}, {1, 25, 21, 5, 3, 5, 7, 25, 9}, 0.25f }
		};
		for (int t = 0; t < 4; t++) {
			for (int k = 0; k < 13; k++) {
				ScaleCandidate sc;
				sc.family = FAM_BP_TRITAVE;
				sc.rootPc = k;
				sc.noteCount = bpTpls[t].cnt;
				sc.nodeCost = bpTpls[t].pen * (1.f - colorBias * 0.7f);
				std::snprintf(sc.name, sizeof(sc.name), "%s %s", BP13_NAMES[k], bpTpls[t].name);
				std::snprintf(sc.parentName, sizeof(sc.parentName), "%s BP", BP13_NAMES[k]);
				for (int i = 0; i < sc.noteCount; i++) {
					sc.notes[i] = makeJiPitch(
						static_cast<int64_t>(BP13_NUM[k]) * bpTpls[t].n[i],
						static_cast<int64_t>(BP13_DEN[k]) * bpTpls[t].d[i],
						3, false
					);
				}
				sortAndPush(sc);
			}
		}
	}
	// --- Case B: Free Emergent X-Limit Tenney Lattice Scales ---
	else if (tuning == TUNING_FREE_XLIM) {
		// Build a compact X-Limit pitch pool around {2,3,5,7,11} (or {3,5,7} if metric == 3:1)
		struct LatPt { JiPitch p; float baseH; };
		std::vector<LatPt> lat;
		lat.reserve(256);
		auto addLat = [&](int64_t n, int64_t d) {
			JiPitch jp = makeJiPitch(n, d, eqPrime, false);
			for (const auto& ex : lat) {
				if (circularOctDist(ex.p.oct, jp.oct, eqOct) < 0.01f)
					return;
			}
			lat.push_back({jp, tenneyHeightRatio(jp.num, jp.den, tenneyMetric)});
		};
		if (eqPrime == 3) {
			for (int e5 = -2; e5 <= 2; e5++) {
				for (int e7 = -2; e7 <= 2; e7++) {
					int64_t n = 1, d = 1;
					for (int i = 0; i < std::abs(e5); i++) (e5 > 0 ? n : d) *= 5;
					for (int i = 0; i < std::abs(e7); i++) (e7 > 0 ? n : d) *= 7;
					addLat(n, d);
				}
			}
		}
		else {
			for (int e3 = -2; e3 <= 2; e3++) {
				for (int e5 = -1; e5 <= 1; e5++) {
					for (int e7 = -1; e7 <= 1; e7++) {
						int64_t n = 1, d = 1;
						for (int i = 0; i < std::abs(e3); i++) (e3 > 0 ? n : d) *= 3;
						for (int i = 0; i < std::abs(e5); i++) (e5 > 0 ? n : d) *= 5;
						for (int i = 0; i < std::abs(e7); i++) (e7 > 0 ? n : d) *= 7;
						addLat(n, d);
					}
				}
			}
			addLat(11, 8); addLat(16, 11); addLat(11, 9); addLat(18, 11); addLat(11, 6); addLat(12, 11);
		}

		// 1. Emergent Chord-Independent Tenney-Ball Parent Scales!
		//    Each parent scale is computed live as the N lattice points with minimal total Tenney
		//    distance to a small generator attractor (e.g. {1/1, 3/2, 5/4}), then transposed across
		//    all roots so consecutive chords can share the exact same emergent X-Limit scale (Δ=0!).
		struct AttractorDef {
			const char* tag;
			int targetNotes;
			int seedCnt;
			int sn[4];
			int sd[4];
			float basePen;
		};
		static const AttractorDef octAttractors[6] = {
			{ "5-OT",  7, 4, {1, 5, 3, 15}, {1, 4, 2, 8},  0.00f }, // Otonal 5-limit Tenney ball (emerges exact diatonic major!)
			{ "5-HM",  7, 4, {1, 6, 3, 15}, {1, 5, 2, 8},  0.22f }, // Minor + leading-tone Tenney ball (emerges exact harmonic minor!)
			{ "7-OT",  7, 4, {1, 5, 3, 7},  {1, 4, 2, 4},  0.14f }, // Septimal otonal Tenney ball
			{ "7-UT",  7, 4, {1, 7, 3, 7},  {1, 6, 2, 4},  0.18f }, // Septimal subminor/utonal Tenney ball
			{ "11-NT", 7, 4, {1, 11, 3, 11},{1, 9, 2, 6},  0.20f }, // Undecimal neutral Tenney ball
			{ "RAD",   7, 1, {1, 1, 1, 1},  {1, 1, 1, 1},  0.24f }  // Pure single-center radial Tenney ball
		};
		static const AttractorDef triAttractors[3] = {
			{ "3-OT",  9, 3, {1, 5, 7, 1},  {1, 3, 5, 1},  0.00f }, // Otonal tritave Tenney ball
			{ "3-UT",  9, 3, {1, 9, 15, 1}, {1, 5, 7, 1},  0.15f }, // Utonal tritave Tenney ball
			{ "3-RAD", 9, 1, {1, 1, 1, 1},  {1, 1, 1, 1},  0.20f }  // Radial tritave Tenney ball
		};

		const AttractorDef* attrList = (eqPrime == 3) ? triAttractors : octAttractors;
		const int attrCnt = (eqPrime == 3) ? 3 : 6;
		const int numRoots = (eqPrime == 3) ? 13 : 12;
		const float minStepOct = (eqPrime == 3) ? 0.090f : 0.070f;

		for (int ai = 0; ai < attrCnt; ai++) {
			const auto& ad = attrList[ai];
			std::array<JiPitch, 4> seeds{};
			for (int s = 0; s < ad.seedCnt; s++) {
				seeds[s] = makeJiPitch(ad.sn[s], ad.sd[s], eqPrime, false);
			}

			// Score all lattice points by sum of Tenney distances to attractor seeds (100% template-free!)
			struct ScoredPt { JiPitch p; float score; };
			std::vector<ScoredPt> ranked;
			ranked.reserve(lat.size());
			for (const auto& lp : lat) {
				float scVal = 0.f;
				for (int s = 0; s < ad.seedCnt; s++) {
					scVal += tenneyPitchDist(lp.p, seeds[s], tenneyMetric, eqOct);
				}
				ranked.push_back({lp.p, scVal});
			}
			std::sort(ranked.begin(), ranked.end(), [](const ScoredPt& a, const ScoredPt& b) {
				return a.score < b.score;
			});

			// Collect emergent parent pitch set around 1/1 (seeding attractor tones first)
			std::array<JiPitch, CS_MAX_SCALE_NOTES> baseSet{};
			int baseCnt = 0;
			for (int s = 0; s < ad.seedCnt && baseCnt < ad.targetNotes; s++) {
				baseSet[baseCnt++] = seeds[s];
			}
			for (const auto& sp : ranked) {
				if (baseCnt >= ad.targetNotes) break;
				bool tooClose = false;
				for (int j = 0; j < baseCnt; j++) {
					if (circularOctDist(sp.p.oct, baseSet[j].oct, eqOct) < minStepOct) {
						tooClose = true;
						break;
					}
				}
				if (!tooClose) {
					baseSet[baseCnt++] = sp.p;
				}
			}

			// Transpose the emergent parent ball across all roots K so every chord in a progression
			// can discover shared Δ=0 parent scales!
			for (int k = 0; k < numRoots; k++) {
				const int64_t rN = (eqPrime == 3) ? BP13_NUM[k] : ROOT12_NUM[k];
				const int64_t rD = (eqPrime == 3) ? BP13_DEN[k] : ROOT12_DEN[k];
				const char* rName = (eqPrime == 3) ? BP13_NAMES[k] : ROOT12_NAMES[k];

				ScaleCandidate sc;
				sc.family = FAM_FREE_LATTICE;
				sc.rootPc = k % 12;
				sc.noteCount = baseCnt;
				sc.nodeCost = ad.basePen * (1.f - colorBias * 0.7f);
				std::snprintf(sc.name, sizeof(sc.name), "XLIM %s %s", rName, ad.tag);
				std::snprintf(sc.parentName, sizeof(sc.parentName), "%s %s", rName, ad.tag);
				for (int i = 0; i < baseCnt; i++) {
					sc.notes[i] = makeJiPitch(rN * baseSet[i].num, rD * baseSet[i].den, eqPrime, false);
				}
				sortAndPush(sc);
			}
		}

		// 2. Local chord-seeded emergent Tenney candidates as fallback/extension for exotic or custom chords
		if (pool.size() < 4) {
			std::vector<JiPitch> centers;
			for (int c = 0; c < chordCount; c++) centers.push_back(chord[c]);
			const int64_t crN = chord[0].num, crD = chord[0].den;
			const int shifts[4][2] = { {3,2}, {4,3}, {5,4}, {7,4} };
			for (int s = 0; s < 4; s++) {
				centers.push_back(makeJiPitch(crN * shifts[s][0], crD * shifts[s][1], eqPrime, false));
			}
			const int targetCnt = (eqPrime == 3) ? 9 : 7;
			for (size_t ci = 0; ci < centers.size() && pool.size() < 12; ci++) {
				const JiPitch& ctr = centers[ci];
				ScaleCandidate sc;
				sc.family = FAM_FREE_LATTICE;
				sc.rootPc = ctr.pc12;
				sc.noteCount = 0;
				sc.nodeCost = 0.35f + 0.04f * static_cast<float>(ci);
				std::snprintf(sc.name, sizeof(sc.name), "XLIM %d/%d", ctr.num, ctr.den);
				std::snprintf(sc.parentName, sizeof(sc.parentName), "%d/%d LAT", ctr.num, ctr.den);
				for (int c = 0; c < chordCount && sc.noteCount < targetCnt; c++) {
					sc.notes[sc.noteCount++] = chord[c];
				}
				struct ScoredPt { JiPitch p; float score; };
				std::vector<ScoredPt> cands;
				cands.reserve(lat.size());
				for (const auto& lp : lat) {
					JiPitch tp = makeJiPitch(static_cast<int64_t>(ctr.num) * lp.p.num,
						static_cast<int64_t>(ctr.den) * lp.p.den, eqPrime, false);
					float scVal = tenneyPitchDist(tp, ctr, tenneyMetric, eqOct);
					for (int c = 0; c < chordCount; c++) {
						scVal += 0.35f * tenneyPitchDist(tp, chord[c], tenneyMetric, eqOct);
					}
					cands.push_back({tp, scVal});
				}
				std::sort(cands.begin(), cands.end(), [](const ScoredPt& a, const ScoredPt& b) {
					return a.score < b.score;
				});
				for (const auto& sp : cands) {
					if (sc.noteCount >= targetCnt) break;
					bool tooClose = false;
					for (int j = 0; j < sc.noteCount; j++) {
						if (circularOctDist(sp.p.oct, sc.notes[j].oct, eqOct) < minStepOct) {
							tooClose = true;
							break;
						}
					}
					if (!tooClose) {
						sc.notes[sc.noteCount++] = sp.p;
					}
				}
				sortAndPush(sc);
			}
		}
	}
	// --- Case C: 12-TET, 5-Limit JI, 7-Limit JI, 11-Limit JI, 13-Limit JI ---
	else {
		const int chordRootPc = step.customRecorded ? chord[0].pc12 : (((step.rootIdx % 12) + 12) % 12);

		// Helper to emit a 7-note (or N-note) parent scale across all 12 parent keys K
		struct ParentScaleDef {
			int family;
			const char* parentTag;
			int cnt;
			int n[8];
			int d[8];
			int pc[8];
			float basePen;
			const char* modeNames[8];
		};

		// Exact 5-limit JI parent scales (all modes of key K share the EXACT same 7 ratios -> Δ=0!)
		static const ParentScaleDef classicParents[5] = {
			{
				FAM_DIATONIC, "MAJ", 7,
				{1, 9, 5, 4, 3, 5, 15, 1}, {1, 8, 4, 3, 2, 3, 8, 1}, {0, 2, 4, 5, 7, 9, 11, 0},
				0.00f,
				{"IONIAN", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN", "AEOLIAN", "LOCRIAN", ""}
			},
			{
				FAM_MELODIC_MINOR, "MM", 7,
				{1, 9, 6, 4, 3, 5, 15, 1}, {1, 8, 5, 3, 2, 3, 8, 1}, {0, 2, 3, 5, 7, 9, 11, 0},
				0.35f,
				{"MEL MIN", "DORIAN b2", "LYD AUG", "LYD DOM", "MIXO b6", "LOCRIAN #2", "ALTERED", ""}
			},
			{
				FAM_HARMONIC_MINOR, "HM", 7,
				{1, 9, 6, 4, 3, 8, 15, 1}, {1, 8, 5, 3, 2, 5, 8, 1}, {0, 2, 3, 5, 7, 8, 11, 0},
				0.42f,
				{"HARM MIN", "LOCRIAN 6", "IONIAN #5", "DORIAN #4", "PHRYG DOM", "LYDIAN #2", "SUPERLOC", ""}
			},
			{
				FAM_SYMMETRIC, "WT", 6,
				{1, 9, 5, 45, 8, 9, 1, 1}, {1, 8, 4, 32, 5, 5, 1, 1}, {0, 2, 4, 6, 8, 10, 0, 0},
				0.65f,
				{"WHOLE TONE", "WHOLE TONE", "WHOLE TONE", "WHOLE TONE", "WHOLE TONE", "WHOLE TONE", "", ""}
			},
			{
				FAM_SYMMETRIC, "DIM", 8,
				{1, 16, 6, 5, 45, 3, 5, 9}, {1, 15, 5, 4, 32, 2, 3, 5}, {0, 1, 3, 4, 6, 7, 9, 10},
				0.60f,
				{"HW DIM", "WH DIM", "HW DIM", "WH DIM", "HW DIM", "WH DIM", "HW DIM", "WH DIM"}
			}
		};

		for (int pIdx = 0; pIdx < 5; pIdx++) {
			const auto& def = classicParents[pIdx];
			if (def.family == FAM_MELODIC_MINOR && !allowMelMin) continue;
			if (def.family == FAM_HARMONIC_MINOR && !allowHarmMin) continue;
			if (def.family == FAM_SYMMETRIC && !allowSym) continue;

			const int maxKeys = (def.family == FAM_SYMMETRIC) ? (def.cnt == 6 ? 2 : 3) : 12;
			for (int k = 0; k < maxKeys; k++) {
				ScaleCandidate sc;
				sc.family = def.family;
				sc.rootPc = chordRootPc;
				sc.noteCount = def.cnt;
				sc.nodeCost = def.basePen * (1.f - colorBias * 0.75f);

				int modeDegree = -1;
				for (int i = 0; i < def.cnt; i++) {
					int notePc = (k + def.pc[i]) % 12;
					if (notePc == chordRootPc) modeDegree = i;
					sc.notes[i] = makeJiPitch(
						static_cast<int64_t>(ROOT12_NUM[k]) * def.n[i],
						static_cast<int64_t>(ROOT12_DEN[k]) * def.d[i],
						2, is12Tet, notePc
					);
				}
				const char* mName = (modeDegree >= 0 && def.modeNames[modeDegree][0])
					? def.modeNames[modeDegree]
					: def.parentTag;
				std::snprintf(sc.name, sizeof(sc.name), "%s %s", ROOT12_NAMES[chordRootPc], mName);
				std::snprintf(sc.parentName, sizeof(sc.parentName), "%s %s", ROOT12_NAMES[k], def.parentTag);
				sortAndPush(sc);
			}
		}

		// X-Limit Microtonal Scale Families (7-Limit, 11-Limit, 13-Limit)
		if (tuning >= TUNING_7LIM && tuning <= TUNING_13LIM) {
			struct MicroTpl { int minTuning; const char* tag; int cnt; int n[7]; int d[7]; float pen; };
			static const MicroTpl microTpls[] = {
				{ TUNING_7LIM,  "7-OTONAL",  7, {1, 8, 5, 4, 3, 5, 7},   {1, 7, 4, 3, 2, 3, 4},  0.18f },
				{ TUNING_7LIM,  "7-UTONAL",  7, {1, 8, 7, 4, 7, 8, 7},   {1, 7, 6, 3, 5, 5, 4},  0.22f },
				{ TUNING_7LIM,  "7-BLUES",   7, {1, 7, 5, 4, 7, 3, 7},   {1, 6, 4, 3, 5, 2, 4},  0.24f },
				{ TUNING_7LIM,  "SUBMIN",    7, {1, 9, 7, 4, 3, 8, 7},   {1, 8, 6, 3, 2, 5, 4},  0.22f },
				{ TUNING_11LIM, "11-NEUT",   7, {1, 9, 11, 4, 3, 11, 7}, {1, 8, 9, 3, 2, 6, 4},  0.20f },
				{ TUNING_11LIM, "11-ACOUST", 7, {1, 9, 5, 11, 3, 5, 7},  {1, 8, 4, 8, 2, 3, 4},  0.20f },
				{ TUNING_13LIM, "13-OTONAL", 7, {1, 9, 5, 11, 3, 13, 7}, {1, 8, 4, 8, 2, 8, 4},  0.22f },
				{ TUNING_13LIM, "13-MINOR",  7, {1, 13, 6, 4, 3, 13, 7}, {1, 12, 5, 3, 2, 8, 4}, 0.25f }
			};
			for (const auto& mt : microTpls) {
				if (tuning < mt.minTuning) continue;
				// Gently favor scale families matching the explicitly selected higher prime limit (11-Limit / 13-Limit)
				// while staying well below 1.0 so fewer changed tones (Δ) always still wins.
				float limBonus = 0.f;
				if (tuning == TUNING_13LIM && mt.minTuning == TUNING_13LIM) limBonus = -0.65f;
				else if (tuning == TUNING_11LIM && mt.minTuning == TUNING_11LIM) limBonus = -0.25f;
				for (int k = 0; k < 12; k++) {
					ScaleCandidate sc;
					sc.family = FAM_XLIM_MICRO;
					sc.rootPc = k;
					sc.noteCount = mt.cnt;
					sc.nodeCost = mt.pen * (1.f - colorBias * 0.8f) + limBonus;
					std::snprintf(sc.name, sizeof(sc.name), "%s %s", ROOT12_NAMES[k], mt.tag);
					std::snprintf(sc.parentName, sizeof(sc.parentName), "%s %s", ROOT12_NAMES[k], mt.tag);
					for (int i = 0; i < mt.cnt; i++) {
						sc.notes[i] = makeJiPitch(
							static_cast<int64_t>(ROOT12_NUM[k]) * mt.n[i],
							static_cast<int64_t>(ROOT12_DEN[k]) * mt.d[i],
							2, false
						);
					}
					sortAndPush(sc);
				}
			}
		}
	}

	// Fallback if a wild custom chord matches no template: construct a minimal chord-superset scale
	if (pool.empty()) {
		ScaleCandidate sc;
		sc.family = FAM_FREE_LATTICE;
		sc.rootPc = chord[0].pc12;
		sc.noteCount = 0;
		sc.nodeCost = 1.f;
		std::snprintf(sc.name, sizeof(sc.name), "CHORD SCALE");
		std::snprintf(sc.parentName, sizeof(sc.parentName), "CUSTOM");
		for (int c = 0; c < chordCount && sc.noteCount < CS_MAX_SCALE_NOTES; c++) {
			sc.notes[sc.noteCount++] = chord[c];
		}
		std::sort(sc.notes.begin(), sc.notes.begin() + sc.noteCount, [](const JiPitch& a, const JiPitch& b) {
			return a.oct < b.oct;
		});
		sc.chordMask = static_cast<uint16_t>((1u << sc.noteCount) - 1u);
		pool.push_back(sc);
	}

	// Keep the top CS_MAX_CANDS distinct candidates by nodeCost
	std::sort(pool.begin(), pool.end(), [](const ScaleCandidate& a, const ScaleCandidate& b) {
		return a.nodeCost < b.nodeCost;
	});

	int kept = 0;
	for (const auto& sc : pool) {
		if (kept >= CS_MAX_CANDS) break;
		// Skip exact duplicate pitch sets
		bool dup = false;
		for (int j = 0; j < kept; j++) {
			if (outCands[j].noteCount == sc.noteCount) {
				bool same = true;
				for (int i = 0; i < sc.noteCount; i++) {
					if (circularOctDist(outCands[j].notes[i].oct, sc.notes[i].oct, eqOct) > 0.01f) {
						same = false;
						break;
					}
				}
				if (same) {
					dup = true;
					break;
				}
			}
		}
		if (!dup) {
			outCands[kept++] = sc;
		}
	}
	return kept;
}

// Solve the entire progression using global Viterbi Shortest-Path (with optional circular loop wrap-around)
// and smooth octave/equave chord voice-leading.
inline void solveChordScaleProgression(
	const std::array<ProgressionStep, CS_MAX_STEPS>& prog,
	int length,
	int tuning,
	int tenneyMetric,
	float colorBias,
	bool loopMode,
	bool voiceLead,
	bool allowMelMin,
	bool allowHarmMin,
	bool allowSym,
	SolvedProgression& out
) {
	length = std::max(1, std::min(length, CS_MAX_STEPS));
	out.length = length;
	out.tuning = tuning;
	out.tenneyMetric = (tuning == TUNING_BP) ? 2 : tenneyMetric;
	out.loopMode = loopMode;
	out.equaveOct = equaveOctFor(tuning, out.tenneyMetric);

	// 1. Build chords & candidate scales for every step
	for (int t = 0; t < length; t++) {
		auto& ss = out.steps[t];
		formatStepChordLabel(prog[t], tuning, ss.chordLabel, sizeof(ss.chordLabel));
		ss.chordCount = buildStepChordPitches(prog[t], tuning, out.tenneyMetric, ss.chordNotes, ss.rootOct);
		ss.candCount = generateStepCandidates(
			prog[t], ss.chordNotes, ss.chordCount,
			tuning, out.tenneyMetric, colorBias,
			allowMelMin, allowHarmMin, allowSym,
			ss.cands
		);
		ss.chosenIdx = 0;
		ss.pinnedIdx = -1;
		if (prog[t].pinnedScale[0] != '\0') {
			for (int k = 0; k < ss.candCount; k++) {
				if (std::strcmp(ss.cands[k].name, prog[t].pinnedScale) == 0) {
					ss.pinnedIdx = k;
					break;
				}
			}
		}
		ss.changedFromPrev = 0;
		ss.edgeCostFromPrev = 0.f;
		ss.changedNoteMask = 0;
	}

	// 2. Global Viterbi Dynamic Programming (open chain or circular loop, honoring manual scale pins)
	if (length == 1) {
		out.steps[0].chosenIdx = (out.steps[0].pinnedIdx >= 0) ? out.steps[0].pinnedIdx : 0;
		out.totalTenneyCost = out.steps[0].cands[out.steps[0].chosenIdx].nodeCost;
		out.totalChangedNotes = 0;
	}
	else {
		const int K0 = out.steps[0].candCount;
		const int pin0 = out.steps[0].pinnedIdx;
		float bestGlobalCost = 1e30f;
		std::array<int, CS_MAX_STEPS> bestPath{};

		const int s0Begin = (loopMode && pin0 >= 0) ? pin0 : 0;
		const int s0End = loopMode ? ((pin0 >= 0) ? (pin0 + 1) : K0) : 1;
		for (int s0 = s0Begin; s0 < s0End; s0++) {
			std::array<std::array<float, CS_MAX_CANDS>, CS_MAX_STEPS> dp{};
			std::array<std::array<int, CS_MAX_CANDS>, CS_MAX_STEPS> parent{};
			for (int t = 0; t < length; t++) {
				dp[t].fill(1e20f);
				parent[t].fill(0);
			}

			if (loopMode) {
				dp[0][s0] = out.steps[0].cands[s0].nodeCost;
			}
			else if (pin0 >= 0) {
				dp[0][pin0] = out.steps[0].cands[pin0].nodeCost;
			}
			else {
				for (int i = 0; i < K0; i++) {
					dp[0][i] = out.steps[0].cands[i].nodeCost;
				}
			}

			for (int t = 1; t < length; t++) {
				const int prevK = out.steps[t - 1].candCount;
				const int curK = out.steps[t].candCount;
				const int curPin = out.steps[t].pinnedIdx;
				const int jBegin = (curPin >= 0) ? curPin : 0;
				const int jEnd = (curPin >= 0) ? (curPin + 1) : curK;
				for (int j = jBegin; j < jEnd; j++) {
					float bestVal = 1e20f;
					int bestPrev = 0;
					for (int i = 0; i < prevK; i++) {
						if (dp[t - 1][i] >= 1e19f) continue;
						float eCost = 0.f;
						int chg = 0;
						uint16_t mask = 0;
						computeScaleTransition(out.steps[t - 1].cands[i], out.steps[t].cands[j],
							out.tenneyMetric, out.equaveOct, eCost, chg, mask);
						const float total = dp[t - 1][i] + eCost + out.steps[t].cands[j].nodeCost;
						if (total < bestVal) {
							bestVal = total;
							bestPrev = i;
						}
					}
					dp[t][j] = bestVal;
					parent[t][j] = bestPrev;
				}
			}

			// Evaluate end state (with wrap-around edge to s0 in loopMode)
			const int lastK = out.steps[length - 1].candCount;
			float runBest = 1e20f;
			int runEnd = 0;
			for (int i = 0; i < lastK; i++) {
				if (dp[length - 1][i] >= 1e19f) continue;
				float total = dp[length - 1][i];
				if (loopMode) {
					float wrapCost = 0.f;
					int wrapChg = 0;
					uint16_t wrapMask = 0;
					computeScaleTransition(out.steps[length - 1].cands[i], out.steps[0].cands[s0],
						out.tenneyMetric, out.equaveOct, wrapCost, wrapChg, wrapMask);
					total += wrapCost;
				}
				if (total < runBest) {
					runBest = total;
					runEnd = i;
				}
			}

			if (runBest < bestGlobalCost) {
				bestGlobalCost = runBest;
				int cur = runEnd;
				for (int t = length - 1; t >= 0; t--) {
					bestPath[t] = cur;
					cur = parent[t][cur];
				}
			}
		}

		// Record winning path & edge transitions
		out.totalTenneyCost = 0.f;
		out.totalChangedNotes = 0;
		for (int t = 0; t < length; t++) {
			out.steps[t].chosenIdx = bestPath[t];
		}
		for (int t = 0; t < length; t++) {
			int prevT = (t == 0) ? (loopMode ? (length - 1) : -1) : (t - 1);
			if (prevT >= 0) {
				const auto& prevSc = out.steps[prevT].cands[out.steps[prevT].chosenIdx];
				const auto& curSc = out.steps[t].cands[out.steps[t].chosenIdx];
				computeScaleTransition(prevSc, curSc, out.tenneyMetric, out.equaveOct,
					out.steps[t].edgeCostFromPrev, out.steps[t].changedFromPrev, out.steps[t].changedNoteMask);
				out.totalTenneyCost += out.steps[t].edgeCostFromPrev;
				out.totalChangedNotes += out.steps[t].changedFromPrev;
			}
		}
	}

	// 3. Lock winning scale's chord-tone slots to exact chord pitches so Melody Out and Chord Out
	//    ALWAYS share 0.0-cent unison (eliminates 21.5c syntonic-comma beating between chord & melody!).
	const float eq = out.equaveOct;
	for (int t = 0; t < length; t++) {
		auto& ss = out.steps[t];
		const int wIdx = std::max(0, std::min(ss.chosenIdx, ss.candCount - 1));
		auto& winSc = ss.cands[wIdx];
		for (int c = 0; c < ss.chordCount; c++) {
			int bestIdx = -1;
			float bestD = 1e9f;
			for (int s = 0; s < winSc.noteCount; s++) {
				float d = circularOctDist(ss.chordNotes[c].oct, winSc.notes[s].oct, eq);
				if (d < bestD) {
					bestD = d;
					bestIdx = s;
				}
			}
			if (bestIdx >= 0 && bestD < 0.04f) {
				winSc.notes[bestIdx] = ss.chordNotes[c];
			}
		}
	}

	// 4. Musical Bass + Cluster-Free Upper-Structure Voice Leading around C3 (bass) & C4..E5 (upper voices)
	//    Voice 0 = warm root in bass [-1.0*eq, 0.0); upper voices (1..N-1) = sorted, smooth, zero minor-2nd clusters!
	std::array<float, CS_MAX_CHORD_NOTES> prevUpper{};
	int prevUpperCnt = 0;
	float prevBass = -0.5f * eq;

	for (int t = 0; t < length; t++) {
		auto& ss = out.steps[t];
		if (ss.chordCount <= 0) continue;

		// Bass voice (index 0): warm register using exact integer equave shifts (keeps 3:5:7 BP ratios exact!)
		const bool isTritave = (eq > 1.25f);
		float bassBase = isTritave
			? ((ss.chordNotes[0].oct > 0.65f) ? (ss.chordNotes[0].oct - eq) : ss.chordNotes[0].oct)
			: (ss.chordNotes[0].oct - eq);
		if (t > 0 && voiceLead && !isTritave) {
			float altLo = bassBase - eq; // [-2*eq, -eq)
			if (altLo >= -1.25f * eq && std::fabs(altLo - prevBass) < std::fabs(bassBase - prevBass)) {
				bassBase = altLo;
			}
		}
		ss.voicedVolts[0] = bassBase;
		prevBass = bassBase;

		const int uCnt = ss.chordCount - 1;
		if (uCnt <= 0) continue;

		// Gather upper chord pitch classes (notes 1..chordCount-1)
		std::array<float, CS_MAX_CHORD_NOTES> uOct{};
		for (int i = 0; i < uCnt; i++) {
			uOct[i] = ss.chordNotes[i + 1].oct;
		}

		auto sortSmall = [](std::array<float, CS_MAX_CHORD_NOTES>& arr, int n) {
			for (int i = 1; i < n; i++) {
				float key = arr[i];
				int j = i - 1;
				while (j >= 0 && arr[j] > key) {
					arr[j + 1] = arr[j];
					j--;
				}
				arr[j + 1] = key;
			}
		};

		if (!voiceLead || t == 0) {
			// Clean open root-position upper voicing with zero semitone clusters
			std::array<float, CS_MAX_CHORD_NOTES> placed{};
			float curMin = isTritave ? (bassBase + 0.25f) : std::max(0.0f, bassBase + 0.55f * eq);
			for (int i = 0; i < uCnt; i++) {
				float v = uOct[i];
				while (v >= curMin + eq) v -= eq;
				while (v < curMin) v += eq;
				placed[i] = v;
				curMin = v + 0.14f * eq; // ensure at least ~170c spacing (no b9/m2 cluster!)
			}
			sortSmall(placed, uCnt);
			for (int i = 0; i < uCnt; i++) {
				ss.voicedVolts[i + 1] = placed[i];
				prevUpper[i] = placed[i];
			}
			prevUpperCnt = uCnt;
		}
		else {
			// Search clean sorted inversions in warm mid register minimizing voice motion & avoiding clusters
			const int maxMask = 1 << uCnt; // each upper note can sit in two adjacent equaves
			float bestScore = 1e20f;
			std::array<float, CS_MAX_CHORD_NOTES> bestPlaced{};
			for (int i = 0; i < uCnt; i++) bestPlaced[i] = uOct[i];
			const float maxTopV = isTritave ? 1.55f : (1.45f * eq);
			const float minGapAboveBass = isTritave ? 0.25f : (0.40f * eq);
			const float targetCenter = isTritave ? 0.50f : (0.55f * eq);

			for (int m = 0; m < maxMask; m++) {
				std::array<float, CS_MAX_CHORD_NOTES> cand{};
				for (int i = 0; i < uCnt; i++) {
					float baseU = uOct[i];
					if (isTritave && baseU > 1.0f) baseU -= eq;
					cand[i] = baseU + (((m >> i) & 1) ? eq : 0.f);
				}
				sortSmall(cand, uCnt);

				// Keep upper structure in comfortable mid register above bass
				if (cand[0] < bassBase + minGapAboveBass || cand[uCnt - 1] > maxTopV)
					continue;

				// Heavily penalize harsh minor-2nd clusters (< 155 cents) between adjacent upper voices
				float clusterPen = 0.f;
				for (int i = 0; i + 1 < uCnt; i++) {
					float gap = cand[i + 1] - cand[i];
					if (gap < 0.13f * eq) {
						clusterPen += 4.0f;
					}
				}

				// Voice-leading distance between sorted previous upper voices and sorted candidate voices
				float moveCost = 0.f;
				for (int i = 0; i < uCnt; i++) {
					float target = prevUpper[std::min(i, std::max(0, prevUpperCnt - 1))];
					moveCost += std::fabs(cand[i] - target);
				}
				// Gentle center gravity so chords stay warm and cohesive
				float center = 0.5f * (cand[0] + cand[uCnt - 1]);
				float regCost = 0.25f * std::fabs(center - targetCenter);
				float spreadCost = 0.12f * (cand[uCnt - 1] - cand[0]);

				float total = moveCost + clusterPen + regCost + spreadCost;
				if (total < bestScore) {
					bestScore = total;
					bestPlaced = cand;
				}
			}

			// Fallback if all masks were filtered by range
			if (bestScore >= 1e19f) {
				float curMin = isTritave ? (bassBase + 0.25f) : std::max(0.0f, bassBase + 0.50f * eq);
				for (int i = 0; i < uCnt; i++) {
					float v = uOct[i];
					while (v >= curMin + eq) v -= eq;
					while (v < curMin) v += eq;
					bestPlaced[i] = v;
					curMin = v + 0.14f * eq;
				}
				sortSmall(bestPlaced, uCnt);
			}

			for (int i = 0; i < uCnt; i++) {
				ss.voicedVolts[i + 1] = bestPlaced[i];
				prevUpper[i] = bestPlaced[i];
			}
			prevUpperCnt = uCnt;
		}
	}
}

// Quantize an incoming V/Oct melody pitch onto the active chord-scale.
inline float quantizeToChordScale(
	float vin,
	const ScaleCandidate& scale,
	int quantMode,
	float eqOct,
	int& outScaleIdx
) {
	if (scale.noteCount <= 0) {
		outScaleIdx = -1;
		return vin;
	}

	// Build allowed note subset based on QuantMode
	std::array<int, CS_MAX_SCALE_NOTES> allowed{};
	int allowCnt = 0;
	for (int i = 0; i < scale.noteCount; i++) {
		if (quantMode == QUANT_CHORD_ONLY && ((scale.chordMask >> i) & 1u) == 0u)
			continue;
		if (quantMode == QUANT_NO_AVOID && ((scale.avoidMask >> i) & 1u) != 0u)
			continue;
		allowed[allowCnt++] = i;
	}
	if (allowCnt == 0) {
		for (int i = 0; i < scale.noteCount; i++) allowed[allowCnt++] = i;
	}

	if (quantMode == QUANT_DEGREE) {
		// Map 12-TET diatonic white-key / semitone steps evenly onto the N active scale degrees per equave
		const float eqNum = std::floor(vin / eqOct);
		const float frac = (vin - eqNum * eqOct) / eqOct; // [0, 1)
		const int deg = std::max(0, std::min(allowCnt - 1, static_cast<int>(std::floor(frac * static_cast<float>(allowCnt)))));
		const int sIdx = allowed[deg];
		outScaleIdx = sIdx;
		return eqNum * eqOct + scale.notes[sIdx].oct;
	}

	// Nearest Pitch (Nearest / Chord Only / No Avoid)
	const float eqNum = std::floor(vin / eqOct);
	const float fracOct = vin - eqNum * eqOct;
	float bestV = vin;
	float bestD = 1e9f;
	int bestIdx = allowed[0];

	for (int k = 0; k < allowCnt; k++) {
		const int idx = allowed[k];
		const float nOct = scale.notes[idx].oct;
		for (int shift = -1; shift <= 1; shift++) {
			const float cand = nOct + static_cast<float>(shift) * eqOct;
			const float d = std::fabs(cand - fracOct);
			if (d < bestD) {
				bestD = d;
				bestV = eqNum * eqOct + cand;
				bestIdx = idx;
			}
		}
	}
	outScaleIdx = bestIdx;
	return bestV;
}

// Fill the active 8-generator lattice parameters for the X-Limit Monzo VCO expander.
inline void fillExpanderLatticeForTuning(
	int tuning,
	int tenneyMetric,
	std::array<int, EXPANDER_NUM_GENERATORS>& h,
	std::array<int, EXPANDER_NUM_GENERATORS>& s,
	std::array<int, EXPANDER_NUM_GENERATORS>& lb,
	std::array<int, EXPANDER_NUM_GENERATORS>& ub
) {
	h = {{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	s = {{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	lb.fill(0);
	ub.fill(0);

	if (tuning == TUNING_BP || (tuning == TUNING_FREE_XLIM && tenneyMetric == 2)) {
		// Rich odd-only Bohlen-Pierce {3, 5, 7} tritave lattice (zero even 2:1 harmonics!)
		h = {{ 3, 5, 7, 11, 13, 17, 19, 2 }};
		lb = {{ -5, -3, -2, 0, 0, 0, 0, 0 }};
		ub = {{  5,  3,  2, 0, 0, 0, 0, 0 }};
		return;
	}

	switch (tuning) {
		case TUNING_12TET:
		case TUNING_5LIM:
			lb = {{ -5, -2, -1, 0, 0, 0, 0, 0 }};
			ub = {{  5,  2,  1, 0, 0, 0, 0, 0 }};
			break;
		case TUNING_7LIM:
			lb = {{ -5, -2, -1, -1, 0, 0, 0, 0 }};
			ub = {{  5,  2,  1,  1, 0, 0, 0, 0 }};
			break;
		case TUNING_11LIM:
		case TUNING_FREE_XLIM:
			lb = {{ -5, -2, -1, -1, -1, 0, 0, 0 }};
			ub = {{  5,  2,  1,  1,  1, 0, 0, 0 }};
			break;
		case TUNING_13LIM:
			lb = {{ -5, -2, -1, -1, -1, -1, 0, 0 }};
			ub = {{  5,  2,  1,  1,  1,  1, 0, 0 }};
			break;
		default:
			lb = {{ -5, -2, -1, 0, 0, 0, 0, 0 }};
			ub = {{  5,  2,  1, 0, 0, 0, 0, 0 }};
			break;
	}
}

// Factory progression presets (Felix Roos's Jazz examples + X-Limit Microtonal progressions)
struct ProgressionPreset {
	const char* name;
	int tuning;
	int length;
	int roots[16];
	int quals[16];
};

inline const std::array<ProgressionPreset, 7>& getFactoryProgressions() {
	static const std::array<ProgressionPreset, 7> presets = {{
		{
			"Hello 2-5-1 (Dm7 G7 Cmaj7 A7b9)", TUNING_5LIM, 4,
			{ 2, 7, 0, 9 },
			{ CHORD_MIN7, CHORD_DOM7, CHORD_MAJ7, CHORD_DOM7B9 }
		},
		{
			"Chromatic Bass Descent", TUNING_5LIM, 8,
			{ 1, 1, 0, 11, 10, 3, 8, 7 },
			{ CHORD_MAJ7, CHORD_MINMAJ7, CHORD_MIN7, CHORD_DIM7, CHORD_MIN7, CHORD_DOM7, CHORD_MAJ7, CHORD_DOM7ALT }
		},
		{
			"Major Thirds Cycle", TUNING_5LIM, 8,
			{ 11, 2, 7, 10, 3, 9, 2, 7 },
			{ CHORD_MAJ7, CHORD_DOM7, CHORD_MAJ7, CHORD_DOM7, CHORD_MAJ7, CHORD_MIN7, CHORD_DOM7, CHORD_MAJ7 }
		},
		{
			"Minor Circle of Fifths", TUNING_5LIM, 8,
			{ 0, 5, 10, 3, 9, 2, 7, 7 },
			{ CHORD_MIN7, CHORD_DOM7, CHORD_MAJ7, CHORD_MAJ7, CHORD_MIN7B5, CHORD_DOM7B9, CHORD_MIN7, CHORD_DOM7B9 }
		},
		{
			"7-Limit Septimal Drift (Otonal/Utonal)", TUNING_7LIM, 4,
			{ 0, 3, 5, 7 },
			{ CHORD_7LIM_OTONAL, CHORD_7LIM_UTONAL, CHORD_7LIM_OTONAL, CHORD_SUBMINOR }
		},
		{
			"11-Limit Neutral Modal", TUNING_11LIM, 4,
			{ 0, 2, 5, 7 },
			{ CHORD_11LIM_NEUTRAL, CHORD_SUBMINOR, CHORD_11LIM_NEUTRAL, CHORD_7LIM_OTONAL }
		},
		{
			"Bohlen-Pierce Tritave (3:1)", TUNING_BP, 4,
			{ 0, 4, 6, 9 },
			{ CHORD_MAJ7, CHORD_MIN7, CHORD_DOM7, CHORD_MIN7B5 }
		}
	}};
	return presets;
}

} // namespace vsworld
