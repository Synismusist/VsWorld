#include "plugin.hpp"
#include "AutotunerFlagshipDsp.hpp"
#include "VsWorldExpander.hpp"
#include "VsWorldUi.hpp"
#include <osdialog.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <new>
#include <string>
#include <vector>

struct XLimitJIAutotuner : Module {

	static constexpr int NUM_GENERATORS = 8;
	static constexpr int MAX_PRIMES_PER_GEN = 8;
	static constexpr int MAX_UNIQUE_PRIMES = NUM_GENERATORS * MAX_PRIMES_PER_GEN;
	static constexpr int NUM_MONZO_LIMITS = 3;
	static constexpr int PARAM_CHECK_DIV = 32;
	static constexpr int CHORD_MAX_CANDS = 10;
	static constexpr int CHORD_MAX_PAIRS = (PORT_MAX_CHANNELS * (PORT_MAX_CHANNELS - 1)) / 2;
	static constexpr int CHORD_BNB_MAX_VOICES = 6;
	static constexpr int CHORD_BNB_NODE_LIMIT = 2048;

	enum ParamId {
		H0_PARAM,
		H1_PARAM,
		H2_PARAM,
		H3_PARAM,
		H4_PARAM,
		H5_PARAM,
		H6_PARAM,
		H7_PARAM,

		S0_PARAM,
		S1_PARAM,
		S2_PARAM,
		S3_PARAM,
		S4_PARAM,
		S5_PARAM,
		S6_PARAM,
		S7_PARAM,

		LB0_PARAM,
		LB1_PARAM,
		LB2_PARAM,
		LB3_PARAM,
		LB4_PARAM,
		LB5_PARAM,
		LB6_PARAM,
		LB7_PARAM,

		UB0_PARAM,
		UB1_PARAM,
		UB2_PARAM,
		UB3_PARAM,
		UB4_PARAM,
		UB5_PARAM,
		UB6_PARAM,
		UB7_PARAM,

		// Unused legacy Shift slots (kept to preserve ParamId indices for existing presets/patches)
		BUT0_PARAM,
		BUT1_PARAM,
		BUT2_PARAM,
		BUT3_PARAM,
		BUT4_PARAM,
		BUT5_PARAM,
		BUT6_PARAM,
		BUT7_PARAM,

		REMAP_PARAM,
		REMAPKEYS_PARAM,

		GUESS_PARAM,
		GUESSBOUND_PARAM,
		EUCLID_PARAM,

		SPACE_PARAM,
		IMAGE_PARAM,

		NONE_PARAM,
		TENNEY_METRIC_PARAM,

		// Strictly appended! OLD_* are no longer used, they only keep the ids of saved patches stable
		OLD_PRESET_PARAM,
		OLD_TRANSPOSE_PARAM,
		HOLD_PARAM, // Right-click menu
		OLD_RESET_DRIFT_PARAM,
		OLD_CLEAR_MASK_PARAM,
		OLD_PULL_PARAM,
		OLD_MEMORY_PARAM,
		OLD_GRAVITY_PARAM,
		OLD_RETUNE_PARAM,
		OLD_VIBRATO_PARAM,
		OLD_LIMIT_PARAM,
		OLD_PULL_CV_PARAM,
		OLD_MEMORY_CV_PARAM,
		OLD_GRAVITY_CV_PARAM,
		OLD_RETUNE_CV_PARAM,
		OLD_VIBRATO_CV_PARAM,
		OLD_LIMIT_CV_PARAM,
		OLD_TUNING_A_PARAM,
		OLD_TUNING_B_PARAM,
		OLD_FADERS_FIRST_PARAM,
		OLD_FADERS_LAST_PARAM = OLD_FADERS_FIRST_PARAM + 9,

		// Mirror (appended)
		MIRROR_PARAM,
		MIRROR_AXIS_PARAM,
		MIRROR_PRIME_PARAM,
		OLD_COMPLEMENT_SCALE_PARAM,
		MIRROR_AXIS_CV_PARAM,
		MIRROR_PRIME_CV_PARAM,
		MIRROR_QUANTIZE_PARAM,
		MIRROR_MODE_PARAM, // 0 = inversion, 1 = transposition
		OLD_MIRROR_SCALE_PARAM,
		FLOW_PARAM,
		FLOW_CV_PARAM,
		MIRROR_VOICING_PARAM,
		BEAT_PARAM,
		BEAT_CV_PARAM,
		FLOW_RESET_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		VIN_INPUT,
		ROOT_INPUT,
		GATE_INPUT,

		// CV & Trigger inputs (strictly appended!)
		OLD_CV_FIRST_INPUT,
		OLD_CV_LAST_INPUT = OLD_CV_FIRST_INPUT + 5,
		OLD_AB_TRIG_INPUT,
		MIRROR_GATE_INPUT,
		MIRROR_AXIS_INPUT,
		MIRROR_PRIME_INPUT,
		FLOW_INPUT,
		BEAT_INPUT,
		BEAT_CLOCK_INPUT,
		FLOW_RESET_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		VOUT_OUTPUT,

		// Harmonic Intelligence outputs (strictly appended!)
		TRIG_OUTPUT,
		VROOT_OUTPUT,
		OLD_HD_OUTPUT, // OLD_* are no longer used, they only keep the ids of saved patches stable
		OLD_ERROR_OUTPUT,
		OLD_DRIFT_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		BOUNDS0_LIGHT = 0,
		BOUNDS1_LIGHT,
		BOUNDS2_LIGHT,
		BOUNDS3_LIGHT,
		BOUNDS4_LIGHT,
		BOUNDS5_LIGHT,
		BOUNDS6_LIGHT,
		BOUNDS7_LIGHT,
		MONZO_LIGHT,

		REMAP_LIGHT,

		GUESS_LIGHT,

		SPACE_LIGHT,
		IMAGE_LIGHT,

		// LEDs (appended)
		MIRROR_LIGHT,
		MIRROR_QUANTIZE_LIGHT,
		FLOW_RESET_LIGHT,

		LIGHTS_LEN
	};

	enum ProcessMode {
		MODE_DEFAULT = 0,
		MODE_GUESS = 1,
		MODE_REMAP = 2
	};

	enum ChordMode {
		CHORD_OFF = 0,
		CHORD_WITH_ROOT = 1,
		CHORD_FREE = 2
	};

	struct Monzo {
		double pitch = 0.0;
		float tenney = 0.f;
		std::array<int8_t, NUM_GENERATORS> exp{};
	};
	static_assert(sizeof(Monzo) == 24, "Update RAM labels in context menu if sizeof(Monzo) changes");

	static int64_t getMonzoLimitForIndex(int idx) {
		switch (idx) {
			case 1: return 10000000LL;
			case 2: return 100000000LL;
			default: return 1000000LL;
		}
	}

	enum TenneyMetric {
		TENNEY_OCTAVE_EQUIV = 0,
		TENNEY_FULL = 1,
		TENNEY_TRITAVE_EQUIV = 2,
		TENNEY_PRIME5_EQUIV = 3,
		TENNEY_PRIME7_EQUIV = 4,
		TENNEY_PRIME11_EQUIV = 5,
		TENNEY_PRIME13_EQUIV = 6,
		TENNEY_PRIME17_EQUIV = 7,
		TENNEY_PRIME19_EQUIV = 8,
		NUM_TENNEY_METRICS = 9
	};

	std::atomic<int> mMonzoLimitIndex{0};
	std::atomic<int> mTenneyMetric{TENNEY_OCTAVE_EQUIV};
	int mLastBuiltTenneyMetric = -1;
	std::atomic<size_t> mBuiltMonzoCount{0};
	bool mOutOfMemory = false;

	struct ActiveDim {
		int genIdx = 0;
		int start = 0;
		int size = 0;
		double log2Val = 0.0;
		int primeCount = 0;
		std::array<int, MAX_PRIMES_PER_GEN> primeIdx{};
		std::array<int, MAX_PRIMES_PER_GEN> primeExp{};
	};

	struct ChordCandidate {
		double pitch = 0.0;
		float rootTenney = 0.f;
		float tiePenalty = 0.f;
		std::array<int16_t, MAX_UNIQUE_PRIMES> primeExp{};
	};

	// Flow: the tuning of a chord also minimizes the harmonic distance to the chord before it
	struct FlowNote {
		double keyV = 0.0;   // Played key and tuned pitch in volts
		double pitchV = 0.0;
		bool carried = false; // Was already sounding when the chord began
		std::array<int16_t, MAX_UNIQUE_PRIMES> primeExp{};
	};
	struct FlowChord {
		int count = 0;
		std::array<FlowNote, PORT_MAX_CHANNELS> notes{};
	};
	static constexpr float FLOW_MAX_WEIGHT = 8.f; // One unit of distance to the last chord against one unit within the chord
	static constexpr int FLOW_STEPS = 100;
	static constexpr float FLOW_CHORD_SEC = 0.06f; // Notes that begin within this time are one chord
	FlowChord mFlowLast{}; // Chord before the current one
	FlowChord mFlowNow{};  // Current chord
	const FlowChord* mFlowRef = nullptr; // Set while solving
	float mFlowWeight = 0.f;
	int mFlowStep = 0;
	bool mFlowNewChord = false;
	bool mFlowForget = false; // Reset: the next chord starts afresh
	dsp::SchmittTrigger mFlowResetIn{};
	dsp::BooleanTrigger mFlowResetButton{};
	float mFlowChordAge = 1e9f; // Seconds since the current chord began
	double mFlowRootV = 0.0;
	uint64_t mFlowTableVer = 0;
	std::atomic<bool> mUiFlowOn{false};
	std::atomic<float> mUiFlowHd{-1.f}; // Average distance of a note to the last chord, -1 = no chord yet

	// Trig: fires when a voice jumps to another ratio
	std::array<dsp::PulseGenerator, PORT_MAX_CHANNELS> mTrigPulses{};
	std::array<double, PORT_MAX_CHANNELS> mTrigPitch{}; // Last pitch of every voice, relative to the root

	// Beat: detunes the pure chord so that every note beats against the lowest one at the same rate
	std::atomic<int> mUiBeatRatio{0};
	std::atomic<bool> mMirrorTrigMode{false}; // Mirror input: every trigger switches the button, instead of a gate that flips it while high
	dsp::SchmittTrigger mBeatClockIn{};
	double mBeatClockPeriod = 0.0;
	double mBeatClockElapsed = 1e9;
	float mBeatHz = 0.f;
	std::array<double, PORT_MAX_CHANNELS> mBeatOct{};
	double mBeatRefV = 0.0; // Lowest note when the chord was placed
	std::array<int16_t, MAX_UNIQUE_PRIMES> mBeatRefExp{};
	bool mBeatStale = false;
	std::atomic<float> mUiBeatHz{0.f};

	int mVoltageListZeroIdx = 0;

	std::vector<Monzo> mVoltageList;
	std::vector<float> mAngles;
	std::vector<float> mAnglesSpiral;
	double mAnglesEquaveOct = 1.0; // Period covered by mAngles (guarded by mDisplayMutex)

	// Scale prime basis saved for pairwise Tenney chord solving, exact ratios & Virtual Root
	int mNumPrimes = 0;
	std::array<int, MAX_UNIQUE_PRIMES> mUniquePrimes{};
	std::array<float, MAX_UNIQUE_PRIMES> mUniqueLog2{};
	std::array<std::array<int8_t, MAX_UNIQUE_PRIMES>, NUM_GENERATORS> mGenPrimeExp{};

	// Reusable scratch buffers for zero-allocation chord solving
	std::array<std::array<ChordCandidate, CHORD_MAX_CANDS>, PORT_MAX_CHANNELS> mChordCands{};
	std::array<int, PORT_MAX_CHANNELS> mChordCandCounts{};
	std::array<float, CHORD_MAX_PAIRS * CHORD_MAX_CANDS * CHORD_MAX_CANDS> mPairDist{};
	std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS> mSolvedPrimeExps{};

	mutable std::mutex mDisplayMutex;
	std::atomic<uint64_t> mScaleVersion{0};
	std::atomic<uint64_t> mMaskVersion{0};
	std::array<std::atomic<float>, PORT_MAX_CHANNELS> mAnglesUsed{};
	std::atomic<int> mAnglesUsedCount{0};

	// Click-to-mask muted pitch classes (folded in [0, equaveOct), up to 64 entries)
	static constexpr int MAX_MUTED_ANGLES = 64;
	std::vector<float> mMutedAngles;
	std::array<float, MAX_MUTED_ANGLES> mAudioMutedAngles{};
	int mAudioMutedCount = 0;
	uint64_t mAudioMaskVer = 0; // Bumped when the audio thread has actually copied a new mask
	std::atomic<bool> mMaskDirty{false};

	// Live Harmonic HUD telemetry (lock-free + try_lock ratio snapshot)
	std::atomic<float> mUiLiveHd{0.f};

	// Mirror state for the panel
	static constexpr int MAX_MIRROR_PRIMES = 8;
	std::array<std::atomic<int>, MAX_MIRROR_PRIMES> mMirrorPrimes{}; // Primes that can be mirrored alone, ascending
	std::atomic<int> mNumMirrorPrimes{0};
	std::atomic<bool> mUiMirrorOn{false};
	std::atomic<int> mUiMirrorAxis{vsworld::MIRROR_NEGATIVE};
	std::atomic<float> mUiMirrorAxisCents{0.f};  // Distance of the axis from the pure position mUiMirrorAxis
	std::atomic<float> mUiMirrorAxisCv{0.f};     // Semitones
	std::atomic<int> mMirrorFollow{vsworld::FOLLOW_OFF};
	std::atomic<int> mUiMirrorPrime{0};
	std::atomic<float> mUiAxisSum{0.584963f}; // Root to its reflection, in octaves
	std::atomic<int> mUiRootSemi{0};
	std::array<std::atomic<float>, PORT_MAX_CHANNELS> mAnglesPlayed{}; // Tuned notes before the reflection
	std::atomic<int> mAnglesPlayedCount{0};
	// Where the axis stands at every semitone of the fader: the purest pitch near the key. In between it is interpolated, so
	// the axis turns without steps and still hits the pure positions exactly. Written by the audio thread, also read by the panel.
	static constexpr int MAX_AXIS_KEYS = 64;
	static constexpr double AXIS_WINDOW_OCT = 50.0 / 1200.0;
	std::array<std::atomic<double>, MAX_AXIS_KEYS> mAxisKeyPitch{};
	std::atomic<int> mNumAxisKeys{12};
	std::atomic<double> mAxisEquaveOct{1.0};
	// Pure positions of the axis, sorted: the notes under the keys above, then the simplest other notes of the table with some
	// distance to each other. A keyboard always finds the simple ones, the fader reaches those in between as well.
	static constexpr int AXIS_STEPS_PER_OCT = 31;
	static constexpr int MAX_AXIS_STEPS = 136; // Enough for the largest equave (19:1)
	static constexpr double AXIS_STEP_MIN_OCT = 19.0 / 1200.0; // Just below the 19.6 cents between 16/15 and 135/128
	std::array<std::atomic<double>, MAX_AXIS_STEPS> mAxisStepPitch{}; // 0 .. equave
	std::array<std::atomic<int>, MAX_AXIS_STEPS> mAxisStepNum{};      // Ratio, 0 = too long to show
	std::array<std::atomic<int>, MAX_AXIS_STEPS> mAxisStepDen{};
	std::atomic<int> mNumAxisSteps{12};
	std::atomic<uint64_t> mUiHudVersion{0};
	std::string mUiRatioLine;
	std::string mPendingRatioLine;
	bool mHudSnapshotDirty = false;

	std::atomic<bool> mPendingClearMask{false};

	// Output stage state (float64 V/Oct precision!): out = tuned (and mirrored) pitch + pitch-bend
	std::array<double, PORT_MAX_CHANNELS> mSolvedTargetV{}; // Root + lattice pitch, before the mirror
	std::array<double, PORT_MAX_CHANNELS> mPlacedV{};       // After the mirror
	std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS> mPlacedExps{};
	std::array<double, PORT_MAX_CHANNELS> mBendOct{};
	std::array<bool, PORT_MAX_CHANNELS> mBendFrozen{};
	std::array<float, PORT_MAX_CHANNELS> mPrevVin{};
	std::array<float, PORT_MAX_CHANNELS> mBendStillSec{};
	float mLastAvgPairHd = 0.f;

	// Mirror
	dsp::SchmittTrigger mMirrorGate{};
	bool mMirrorOn = false;
	int mMirrorAxis = vsworld::MIRROR_NEGATIVE; // Pure position nearest to the axis
	double mAxisPitch = 7.0 / 12.0;             // Root to its reflection, in octaves
	bool mMirrorQuantized = false;
	bool mMirrorTransposes = false;
	double mShiftPitch = 7.0 / 12.0;            // Transposition: mAxisPitch plus the equaves a CV has gone through
	int mMirrorFollowKey = vsworld::FOLLOW_OFF;
	bool mTelemetryStale = false;
	bool mMirrorButton = false;
	std::array<int, PORT_MAX_CHANNELS> mRootVoices{}; // Voices V-Root was computed from
	int mRootVoiceCount = 0;
	std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, MAX_AXIS_STEPS> mAxisStepExp{};
	int mMirrorPrimeIdx = 0; // 0 = all primes
	int mMirrorVoicingKey = vsworld::VOICING_CHORD;
	bool mHasTriadAxis = false;
	double mTriadAxisPitch = 0.0;
	std::array<int, MAX_UNIQUE_PRIMES> mTriadAxisExp{};
	std::array<float, PORT_MAX_CHANNELS> mNoteAge{};       // Seconds since the note started
	std::array<double, PORT_MAX_CHANNELS> mMirrorSource{}; // Key whose reflection this voice plays
	bool mForceResolve = false;
	std::array<float, PORT_MAX_CHANNELS> mVinSnapAnchor{};
	std::array<double, PORT_MAX_CHANNELS> mOutV{};
	std::array<bool, PORT_MAX_CHANNELS> mPrevGateHigh{};
	float mLiveVRootVolts = 0.f;

	// Cached control-rate flagship params (updated ONLY on ctrlTick -> zero 48 kHz exp/round overhead!)
	bool mCtrlInit = false;
	bool mHoldOn = false;
	uint64_t mCachedMaskVer = 0;

	std::array<int, NUM_GENERATORS> mVoltageSizeList{};
	int64_t mWantedVoltageListSize = 0;

	ParamId mHistoricRemapGuess = NONE_PARAM;

	std::array<float, NUM_GENERATORS * 4> mCurrParams{};
	std::array<float, NUM_GENERATORS * 4> mHistoricParams{};
	bool mScaleBuilt = false;
	std::atomic<bool> mForceParamCheck{true};
	dsp::ClockDivider mParamDivider;

	ProcessMode mActiveMode = MODE_GUESS;
	ChordMode mChordMode = CHORD_WITH_ROOT;
	double mGuessBoundsOct = 50.0 / 1200.0;
	double mRemapKeysPerOct = 12.0;

	// Per-channel quantization cache to skip redundant lookups on steady voltages
	uint64_t mCachedScaleVersion = 0;
	int mCachedMode = -1;
	double mCachedModeParam = -1.0;
	float mCachedRoot = 0.f;
	int mCachedChannels = -1;
	uint16_t mCachedActiveMask = 0;
	bool mCachedGateConnected = false;
	std::array<bool, PORT_MAX_CHANNELS> mChannelValid{};
	std::array<float, PORT_MAX_CHANNELS> mCachedVin{};
	std::array<float, PORT_MAX_CHANNELS> mCachedVout{};
	std::array<float, PORT_MAX_CHANNELS> mCachedHarmonic{};

	// Double-buffered expander messages (pull model for adjacent X-Limit Monzo VCO on either side)
	vsworld::AutotunerExpanderMessage mLeftExpanderMsg[2]{};
	vsworld::AutotunerExpanderMessage mRightExpanderMsg[2]{};
	Module* mLastLeftExpanderMod = nullptr;
	Module* mLastRightExpanderMod = nullptr;
	uint64_t mLastPublishedExpanderVersion = 0;
	float mLastPublishedExpanderRoot = -999.f;
	bool mLastPublishedExpanderGate = false;
	uint16_t mLastPublishedExpanderMask = 0xFFFFu;
	int mLastPublishedExpanderChannels = -1;
	std::array<double, PORT_MAX_CHANNELS> mLastPublishedExpanderVout{};

	static std::string noteName(int semi) {
		static const char* names[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
		return names[((semi % 12) + 12) % 12];
	}

	// Short text for the readout: the two notes that swap places, or where the axis takes a major triad on the root
	bool transposes() const {
		return params[MIRROR_MODE_PARAM].value >= 0.5f;
	}
	int mirrorFollow() const { // Only a reflection can follow the chord
		return transposes() ? static_cast<int>(vsworld::FOLLOW_OFF) : mMirrorFollow.load(std::memory_order_relaxed);
	}
	bool axisIsNegativeHarmony(int step) const {
		return !transposes() && mAxisStepNum[step].load(std::memory_order_relaxed) == 3 && mAxisStepDen[step].load(std::memory_order_relaxed) == 2;
	}
	// The ratio that swaps places with the root
	std::string mirrorAxisText(int step, int follow) const {
		if (follow != vsworld::FOLLOW_OFF) return (follow == vsworld::FOLLOW_P) ? "C > Cm" : (follow == vsworld::FOLLOW_R) ? "C > Am" : "C > Em";
		const int num = mAxisStepNum[step].load(std::memory_order_relaxed), den = mAxisStepDen[step].load(std::memory_order_relaxed);
		return std::string(transposes() ? "1 > " : "1 <> ") + ((num <= 0) ? string::f("%.0fc", mAxisStepPitch[step].load(std::memory_order_relaxed) * 1200.0)
			: (den == 1) ? string::f("%d", num) : string::f("%d/%d", num, den));
	}
	// The two keys that swap places. Only where an octave has 12 of them, Bohlen-Pierce names its notes differently.
	std::string mirrorAxisKeys(int step) const {
		if (mAxisEquaveOct.load(std::memory_order_relaxed) != 1.0) return string::f("%.0fc from root", mAxisStepPitch[step].load(std::memory_order_relaxed) * 1200.0);
		const int root = mUiRootSemi.load(std::memory_order_relaxed);
		return noteName(root) + (transposes() ? " > " : " <> ") + noteName(root + static_cast<int>(std::round(mAxisStepPitch[step].load(std::memory_order_relaxed) * 12.0)));
	}
	std::string mirrorAxisHint(int step, float cents, int follow) const {
		if (follow != vsworld::FOLLOW_OFF) return "follows chord";
		if (std::round(cents) != 0.f) return string::f("%+d cents", static_cast<int>(std::round(cents)));
		return axisIsNegativeHarmony(step) ? "negative harmony" : mirrorAxisKeys(step);
	}
	std::string mirrorAxisTooltip(int step, float cents, int follow) const {
		std::string text = mirrorAxisText(step, follow) + " (" + mirrorAxisHint(step, cents, follow);
		if (follow == vsworld::FOLLOW_OFF && (axisIsNegativeHarmony(step) || std::round(cents) != 0.f)) text += ", " + mirrorAxisKeys(step);
		return text + ")";
	}

	// Position of the axis in semitones -> pitch
	double axisPitchAt(double semis) const {
		const int n = mNumAxisKeys.load(std::memory_order_relaxed);
		const double eq = mAxisEquaveOct.load(std::memory_order_relaxed);
		const double span = eq * 12.0;
		if (semis < 0.0 || semis > span) semis -= span * std::floor(semis / span);
		const int lo = clamp(static_cast<int>(semis), 0, n - 1);
		const bool last = (lo == n - 1); // The last key leads back to the first one, an equave higher
		const double a = mAxisKeyPitch[lo].load(std::memory_order_relaxed);
		const double b = last ? mAxisKeyPitch[0].load(std::memory_order_relaxed) + eq : mAxisKeyPitch[lo + 1].load(std::memory_order_relaxed);
		const double t = clampD((semis - lo) / (last ? span - lo : 1.0), 0.0, 1.0);
		return a + (b - a) * t;
	}
	double axisStepDistance(int step, double pitch) const {
		const double eq = mAxisEquaveOct.load(std::memory_order_relaxed);
		const double d = pitch - mAxisStepPitch[step].load(std::memory_order_relaxed);
		return std::fabs(d - eq * std::round(d / eq));
	}
	// Pure position closest to a pitch
	int nearestAxisStep(double pitch) const {
		const int n = mNumAxisSteps.load(std::memory_order_relaxed);
		const double eq = mAxisEquaveOct.load(std::memory_order_relaxed);
		pitch -= eq * std::floor(pitch / eq);
		int lo = 0, hi = n; // First position above the pitch
		while (lo < hi) {
			const int mid = (lo + hi) / 2;
			if (mAxisStepPitch[mid].load(std::memory_order_relaxed) <= pitch) lo = mid + 1;
			else hi = mid;
		}
		const int above = lo % n, below = (lo + n - 1) % n;
		return (axisStepDistance(above, pitch) <= axisStepDistance(below, pitch) + 1e-9) ? above : below;
	}
	// Inverse of axisPitchAt
	double axisSemisAt(double pitch) const {
		const int n = mNumAxisKeys.load(std::memory_order_relaxed);
		const double eq = mAxisEquaveOct.load(std::memory_order_relaxed);
		const double first = mAxisKeyPitch[0].load(std::memory_order_relaxed);
		pitch = first + (pitch - first) - eq * std::floor((pitch - first) / eq);
		for (int k = 0; k < n; k++) {
			const bool last = (k == n - 1);
			const double a = mAxisKeyPitch[k].load(std::memory_order_relaxed);
			const double b = last ? first + eq : mAxisKeyPitch[k + 1].load(std::memory_order_relaxed);
			if (pitch < b || last) return k + clampD((pitch - a) / std::max(b - a, 1e-9), 0.0, 1.0) * (last ? eq * 12.0 - k : 1.0);
		}
		return 0.0;
	}
	// Fader value for an axis position. The CV shifts the axis on top of the fader.
	float axisFaderValue(double semis) const {
		const double value = (semis - mUiMirrorAxisCv.load(std::memory_order_relaxed)) / mAxisEquaveOct.load(std::memory_order_relaxed);
		return static_cast<float>(value - 12.0 * std::floor(value / 12.0));
	}
	bool axisIsQuantized() {
		return params[MIRROR_QUANTIZE_PARAM].getValue() >= 0.5f || mUiMirrorPrime.load(std::memory_order_relaxed) > 0;
	}

	std::string mirrorPrimeText(int idx) const {
		const int n = mNumMirrorPrimes.load(std::memory_order_relaxed);
		if (idx <= 0 || n <= 0) return "all";
		return string::f("only %d", mMirrorPrimes[std::min(idx, n) - 1].load(std::memory_order_relaxed));
	}

	struct MirrorAxisQuantity : ParamQuantity {
		std::string getDisplayValueString() override {
			auto* m = static_cast<XLimitJIAutotuner*>(module);
			const double eq = m->mAxisEquaveOct.load(std::memory_order_relaxed);
			const double pitch = m->axisPitchAt(getValue() * eq);
			const int step = m->nearestAxisStep(pitch);
			double off = pitch - m->mAxisStepPitch[step].load(std::memory_order_relaxed);
			off -= eq * std::round(off / eq);
			return m->mirrorAxisTooltip(step, m->axisIsQuantized() ? 0.f : static_cast<float>(off * 1200.0), vsworld::FOLLOW_OFF);
		}
		// "7/6", "7:6" or "267c". A plain number is the fader position in semitones.
		void setDisplayValueString(std::string s) override {
			if (s == getDisplayValueString()) return;
			auto* m = static_cast<XLimitJIAutotuner*>(module);
			s = s.substr(0, s.find('('));
			const size_t arrow = s.rfind('>');
			if (arrow != std::string::npos) s = s.substr(arrow + 1);
			double a = 0.0, b = 0.0;
			char sep = 0;
			const int n = std::sscanf(s.c_str(), " %lf %c %lf", &a, &sep, &b);
			const double eq = m->mAxisEquaveOct.load(std::memory_order_relaxed);
			if (n == 3 && (sep == '/' || sep == ':') && a > 0.0 && b > 0.0) setValue(static_cast<float>(m->axisSemisAt(std::log2(a / b)) / eq));
			else if (n == 2 && sep == 'c') setValue(static_cast<float>(m->axisSemisAt(a / 1200.0) / eq));
			else if (n == 1) setValue(static_cast<float>((arrow == std::string::npos) ? a : 0.0)); // "1 <> 1" is the root itself
		}
	};
	bool beatIsClocked() {
		return inputs[BEAT_CLOCK_INPUT].isConnected();
	}
	struct BeatQuantity : ParamQuantity {
		std::string getDisplayValueString() override {
			if (static_cast<XLimitJIAutotuner*>(module)->beatIsClocked()) {
				return vsworld::getAutotunerBeatRatios()[vsworld::autotunerBeatRatioIndex(getValue())].label;
			}
			const float hz = vsworld::autotunerBeatHz(getValue());
			return (hz <= 0.f) ? "off" : string::f("%.2f Hz", hz);
		}
		void setDisplayValueString(std::string s) override {
			const float value = vsworld::parseAutotunerBeat(s, static_cast<XLimitJIAutotuner*>(module)->beatIsClocked());
			if (value >= 0.f) setValue(value);
		}
	};

	struct MirrorPrimeQuantity : ParamQuantity {
		std::string getDisplayValueString() override {
			return static_cast<XLimitJIAutotuner*>(module)->mirrorPrimeText(static_cast<int>(std::round(getValue())));
		}
		// "all", "5" or "only 5"
		void setDisplayValueString(std::string s) override {
			auto* m = static_cast<XLimitJIAutotuner*>(module);
			const std::string t = vsworld::normalizeTypedValue(s);
			for (int i = 0; i <= m->mNumMirrorPrimes.load(std::memory_order_relaxed); i++) {
				const std::string name = vsworld::normalizeTypedValue(m->mirrorPrimeText(i));
				if (t == name || (i > 0 && "only" + t == name)) {
					setValue(static_cast<float>(i));
					return;
				}
			}
		}
	};

	XLimitJIAutotuner() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		static constexpr float defaultHarmonics[NUM_GENERATORS] = {
			2.f, 3.f, 5.f, 7.f, 11.f, 13.f, 17.f, 19.f
		};
		// Default to 5-Limit Chromatic: 2/1 (-30..30), 3/1 (-2..3), 5/1 (-1..1) -> 18 pure 5-limit pitch classes
		static constexpr float defaultLb[NUM_GENERATORS] = {
			-30.f, -2.f, -1.f, 0.f, 0.f, 0.f, 0.f, 0.f
		};
		static constexpr float defaultUb[NUM_GENERATORS] = {
			30.f, 3.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f
		};

		for (int i = 0; i < NUM_GENERATORS; i++) {
			configParam(H0_PARAM + i, 1.f, 1024.f, defaultHarmonics[i], "Harmonic");
			paramQuantities[H0_PARAM + i]->snapEnabled = true;

			configParam(S0_PARAM + i, 1.f, 1024.f, 1.f, "Subharmonic");
			paramQuantities[S0_PARAM + i]->snapEnabled = true;

			configParam(LB0_PARAM + i, -30.f, 30.f, defaultLb[i], "Monzo Range min (steps)");
			paramQuantities[LB0_PARAM + i]->snapEnabled = true;

			configParam(UB0_PARAM + i, -30.f, 30.f, defaultUb[i], "Monzo Range max (steps)");
			paramQuantities[UB0_PARAM + i]->snapEnabled = true;

			configLight(BOUNDS0_LIGHT + i, "Monzo Range invalid (min above max)");
			lights[BOUNDS0_LIGHT + i].setBrightness(0.f);
		}

		configSwitch(REMAP_PARAM, 0.f, 1.f, 0.f, "Remap keyboard inputs to tuning circle steps", {"No", "Yes"});
		configParam(REMAPKEYS_PARAM, 1.f, 100.f, 12.f, "Keyboard keys per octave");
		paramQuantities[REMAPKEYS_PARAM]->snapEnabled = true;

		configSwitch(GUESS_PARAM, 0.f, 1.f, 1.f, "Guess correct pitch by choosing monzo with smallest tenney harmonic distance to root", {"No", "Yes"});
		configParam(GUESSBOUND_PARAM, 1.f, 150.f, 50.f, "Pitch bounds for guessing in +-cents");
		paramQuantities[GUESSBOUND_PARAM]->snapEnabled = true;
		configSwitch(EUCLID_PARAM, 0.f, 2.f, 1.f, "Chord harmony (minimize pairwise Tenney distance)", {"Off (Root only)", "Chord + Root", "Chord Free (No Root)"});

		configSwitch(SPACE_PARAM, 0.f, 1.f, 0.f, "Tuning steps", {"Pitch space", "Frequency space"});
		configSwitch(IMAGE_PARAM, 0.f, 1.f, 0.f, "Tuning circle", {"Circle (1 Octave)", "Spiral (3 Octaves)"});
		configSwitch(TENNEY_METRIC_PARAM, 0.f, static_cast<float>(NUM_TENNEY_METRICS - 1), 0.f, "Tenney metric", {
			"Octave-equivalent (2:1)",
			"Full (all primes)",
			"Tritave-equivalent (3:1)",
			"5:1-equivalent",
			"7:1-equivalent",
			"11:1-equivalent",
			"13:1-equivalent",
			"17:1-equivalent",
			"19:1-equivalent"
		});

		configLight(MONZO_LIGHT, "Monzo overfill");
		lights[MONZO_LIGHT].setBrightness(0.f);

		// Adaptive Intonation & Performance controls
		configSwitch(HOLD_PARAM, 0.f, 1.f, 0.f, "Hold (latch on gate)", {"Off (Track Live)", "Hold (Latch)"});

		auto configOld = [&](int first, int last) {
			for (int i = first; i <= last; i++) configParam(i, -1.f, 1.f, 0.f, "(no longer used)");
		};
		configOld(OLD_PRESET_PARAM, OLD_TRANSPOSE_PARAM);
		configOld(OLD_RESET_DRIFT_PARAM, OLD_FADERS_LAST_PARAM);
		configOld(OLD_COMPLEMENT_SCALE_PARAM, OLD_COMPLEMENT_SCALE_PARAM);

		configSwitch(MIRROR_PARAM, 0.f, 1.f, 0.f, "Mirror", {"Off", "On"});
		configParam<MirrorAxisQuantity>(MIRROR_AXIS_PARAM, 0.f, 12.f, static_cast<float>(vsworld::MIRROR_NEGATIVE), "Mirror axis");
		configParam<MirrorPrimeQuantity>(MIRROR_PRIME_PARAM, 0.f, static_cast<float>(MAX_MIRROR_PRIMES), 0.f, "Mirrored primes");
		paramQuantities[MIRROR_PRIME_PARAM]->snapEnabled = true;
		configParam(MIRROR_AXIS_CV_PARAM, -1.f, 1.f, 0.f, "Axis CV Attenuverter", "%", 0.f, 100.f);
		configParam(MIRROR_PRIME_CV_PARAM, -1.f, 1.f, 0.f, "Prime CV Attenuverter", "%", 0.f, 100.f);

		configSwitch(MIRROR_QUANTIZE_PARAM, 0.f, 1.f, 0.f, "Quantize mirror axis", {"Off (turns freely)", "On (pure positions)"});

		configSwitch(MIRROR_MODE_PARAM, 0.f, 1.f, 0.f, "Axis mode", {"Inversion (mirrors the notes)", "Transposition (shifts the notes)"});

		configLight(MIRROR_QUANTIZE_LIGHT, "Mirror axis quantized");
		configLight(MIRROR_LIGHT, "Mirror Active");

		configInput(VIN_INPUT, "V/Oct");
		configInput(ROOT_INPUT, "Root V/Oct");
		configInput(GATE_INPUT, "Polyphonic Gate (optional — restricts chord solving & display to held voices)");
		for (int i = OLD_CV_FIRST_INPUT; i <= OLD_CV_LAST_INPUT; i++) configInput(i, "(no longer used)");
		configInput(MIRROR_GATE_INPUT, "Mirror gate (flips the Mirror button while high)");
		configInput(MIRROR_AXIS_INPUT, "Mirror axis CV (1V/Oct at 100 %)");
		configInput(MIRROR_PRIME_INPUT, "Mirrored prime CV (one step per volt at 100 %)");
		configSwitch(MIRROR_VOICING_PARAM, 0.f, static_cast<float>(vsworld::NUM_MIRROR_VOICINGS - 1), static_cast<float>(vsworld::VOICING_CHORD), "Mirror voicing",
			{"Keep chord position (least movement)", "Each note on its own (nearest octave)", "Real inversion (up becomes down)"});
		configParam(FLOW_PARAM, 0.f, 1.f, 0.f, "Flow (keeps the tuning close to the last chord)", "%", 0.f, 100.f);
		configParam(FLOW_CV_PARAM, -1.f, 1.f, 0.f, "Flow CV Attenuverter", "%", 0.f, 100.f);
		configInput(FLOW_INPUT, "Flow CV (±10 V)");
		configParam<BeatQuantity>(BEAT_PARAM, 0.f, 1.f, 0.f, "Beat (rate at which the pure chord beats)");
		configParam(BEAT_CV_PARAM, -1.f, 1.f, 0.f, "Beat CV Attenuverter", "%", 0.f, 100.f);
		configInput(BEAT_INPUT, "Beat CV (1V/Oct at 100 %)");
		configInput(OLD_AB_TRIG_INPUT, "(no longer used)");
		configInput(BEAT_CLOCK_INPUT, "Beat clock (one pulse = 1/4)");
		configButton(FLOW_RESET_PARAM, "Flow reset (the next chord is tuned on its own)");
		configInput(FLOW_RESET_INPUT, "Flow reset");

		configOutput(VOUT_OUTPUT, "V/Oct (Tuned X-Limit JI)");
		configOutput(TRIG_OUTPUT, "Trigger when a voice changes its ratio (poly, 10 V, 10 ms)");
		configOutput(VROOT_OUTPUT, "Automatic Virtual Chord Fundamental (Mono V/Oct)");
		for (int o : {OLD_HD_OUTPUT, OLD_ERROR_OUTPUT, OLD_DRIFT_OUTPUT}) configOutput(o, "(no longer used)");

		configBypass(VIN_INPUT, VOUT_OUTPUT);

		leftExpander.producerMessage = &mLeftExpanderMsg[0];
		leftExpander.consumerMessage = &mLeftExpanderMsg[1];
		rightExpander.producerMessage = &mRightExpanderMsg[0];
		rightExpander.consumerMessage = &mRightExpanderMsg[1];

		for (int k = 0; k < MAX_AXIS_KEYS; k++) {
			mAxisKeyPitch[k].store(k / 12.0, std::memory_order_relaxed);
			mAxisStepPitch[k].store(k / 12.0, std::memory_order_relaxed);
		}

		mParamDivider.setDivision(PARAM_CHECK_DIV);
	}

	void toggleMutedAngle(float foldedOct) {
		const double eqOct = vsworld::autotunerEquaveOctForMetric(getTenneyMetric());
		double a = std::fmod(static_cast<double>(foldedOct), eqOct);
		if (a < 0.0) a += eqOct;
		const float af = static_cast<float>(a);
		constexpr float TOL_OCT = 3.5f / 1200.f;
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			for (auto it = mMutedAngles.begin(); it != mMutedAngles.end(); ++it) {
				if (std::fabs(*it - af) <= TOL_OCT) {
					mMutedAngles.erase(it);
					mMaskDirty.store(true, std::memory_order_release);
					mMaskVersion.fetch_add(1, std::memory_order_release);
					return;
				}
			}
			if (static_cast<int>(mMutedAngles.size()) < MAX_MUTED_ANGLES) {
				mMutedAngles.push_back(af);
			}
		}
		mMaskDirty.store(true, std::memory_order_release);
		mMaskVersion.fetch_add(1, std::memory_order_release);
	}

	void clearMutedAngles() {
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			mMutedAngles.clear();
		}
		mMaskDirty.store(true, std::memory_order_release);
		mMaskVersion.fetch_add(1, std::memory_order_release);
	}

	void copyMutedAngles(std::vector<float>& dst) const {
		std::lock_guard<std::mutex> lock(mDisplayMutex);
		dst = mMutedAngles;
	}

	bool isPitchMutedAudio(double pitchOct, double eqOct) const {
		if (mAudioMutedCount <= 0) return false;
		double a = pitchOct - std::floor(pitchOct / eqOct) * eqOct;
		if (a < 0.0) a += eqOct;
		constexpr double TOL = 3.5 / 1200.0;
		for (int i = 0; i < mAudioMutedCount; i++) {
			double d = std::fabs(a - static_cast<double>(mAudioMutedAngles[i]));
			if (d <= TOL || std::fabs(d - eqOct) <= TOL) return true;
		}
		return false;
	}

	void publishExpanderMessage(float rootF, bool gateConnected, uint16_t activeMask, int channels) {
		if (!leftExpander.module && !rightExpander.module) {
			mLastLeftExpanderMod = nullptr;
			mLastRightExpanderMod = nullptr;
			return;
		}
		const uint64_t ver = mScaleVersion.load(std::memory_order_relaxed);
		bool changed = (leftExpander.module != mLastLeftExpanderMod)
			|| (rightExpander.module != mLastRightExpanderMod)
			|| (ver != mLastPublishedExpanderVersion)
			|| (rootF != mLastPublishedExpanderRoot)
			|| (gateConnected != mLastPublishedExpanderGate)
			|| (activeMask != mLastPublishedExpanderMask)
			|| (channels != mLastPublishedExpanderChannels);
		if (!changed) {
			for (int c = 0; c < channels; c++) {
				if (mOutV[c] != mLastPublishedExpanderVout[c]) {
					changed = true;
					break;
				}
			}
		}
		if (!changed) {
			return;
		}
		auto fillMsg = [&](vsworld::AutotunerExpanderMessage* msg) {
			msg->valid = true;
			msg->sourceType = 0;
			msg->scaleVersion = ver;
			msg->tenneyMetric = getTenneyMetric();
			msg->rootVoltage = rootF;
			msg->gateConnected = gateConnected;
			msg->activeMask = activeMask;
			msg->voutChannels = channels;
			msg->hasVoutD = true;
			for (int c = 0; c < channels; c++) {
				msg->voutD[c] = mOutV[c];
				msg->vout[c] = static_cast<float>(mOutV[c]);
			}
			for (int i = 0; i < NUM_GENERATORS; i++) {
				msg->h[i] = static_cast<int>(mCurrParams[i]);
				msg->s[i] = static_cast<int>(mCurrParams[8 + i]);
				msg->lb[i] = static_cast<int>(mCurrParams[16 + i]);
				msg->ub[i] = static_cast<int>(mCurrParams[24 + i]);
			}
		};
		if (leftExpander.module) {
			fillMsg(static_cast<vsworld::AutotunerExpanderMessage*>(leftExpander.producerMessage));
			leftExpander.requestMessageFlip();
		}
		if (rightExpander.module) {
			fillMsg(static_cast<vsworld::AutotunerExpanderMessage*>(rightExpander.producerMessage));
			rightExpander.requestMessageFlip();
		}
		mLastLeftExpanderMod = leftExpander.module;
		mLastRightExpanderMod = rightExpander.module;
		mLastPublishedExpanderVersion = ver;
		mLastPublishedExpanderRoot = rootF;
		mLastPublishedExpanderGate = gateConnected;
		mLastPublishedExpanderMask = activeMask;
		mLastPublishedExpanderChannels = channels;
		for (int c = 0; c < channels; c++) {
			mLastPublishedExpanderVout[c] = mOutV[c];
		}
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		clearMutedAngles();
		mMirrorFollow.store(vsworld::FOLLOW_OFF, std::memory_order_relaxed);
		mHasTriadAxis = false;
		mFlowLast.count = 0;
		mFlowNow.count = 0;
		mFlowForget = false;
		mMirrorTrigMode.store(false, std::memory_order_relaxed);
		mBeatClockPeriod = 0.0;
		mUiFlowHd.store(-1.f, std::memory_order_relaxed);
		mForceParamCheck.store(true, std::memory_order_release);
		mOutOfMemory = false;
		mCachedMode = -1;
		mCachedActiveMask = 0;
		mCachedGateConnected = false;
		mChannelValid.fill(false);
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "monzoLimit", json_integer(getMonzoLimitIndex()));
		json_object_set_new(rootJ, "tenneyMetric", json_integer(getTenneyMetric()));
		json_object_set_new(rootJ, "mirrorFollow", json_integer(mMirrorFollow.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "mirrorTrig", json_boolean(mMirrorTrigMode.load(std::memory_order_relaxed)));
		json_t* mJ = json_array();
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			for (float a : mMutedAngles) json_array_append_new(mJ, json_real(a));
		}
		json_object_set_new(rootJ, "mutedAngles", mJ);
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		json_t* limitJ = json_object_get(rootJ, "monzoLimit");
		if (limitJ) {
			setMonzoLimitIndex(static_cast<int>(json_integer_value(limitJ)));
		}
		json_t* metricJ = json_object_get(rootJ, "tenneyMetric");
		if (metricJ) {
			setTenneyMetric(static_cast<int>(json_integer_value(metricJ)));
		}
		if (json_t* fJ = json_object_get(rootJ, "mirrorFollow")) {
			mMirrorFollow.store(clamp(static_cast<int>(json_integer_value(fJ)), 0, vsworld::NUM_MIRROR_FOLLOWS - 1), std::memory_order_relaxed);
		}
		if (json_t* tJ = json_object_get(rootJ, "mirrorTrig")) {
			mMirrorTrigMode.store(json_boolean_value(tJ), std::memory_order_relaxed);
		}
		// Older patches kept the voicing here, now it is a parameter
		if (json_t* vJ = json_object_get(rootJ, "mirrorVoicing")) {
			params[MIRROR_VOICING_PARAM].setValue(static_cast<float>(clamp(static_cast<int>(json_integer_value(vJ)), 0, vsworld::NUM_MIRROR_VOICINGS - 1)));
		}
		if (json_t* mJ = json_object_get(rootJ, "mutedAngles")) {
			if (json_is_array(mJ)) {
				std::lock_guard<std::mutex> lock(mDisplayMutex);
				mMutedAngles.clear();
				size_t n = std::min(json_array_size(mJ), static_cast<size_t>(MAX_MUTED_ANGLES));
				for (size_t i = 0; i < n; i++) {
					mMutedAngles.push_back(static_cast<float>(json_number_value(json_array_get(mJ, i))));
				}
			}
			mMaskDirty.store(true, std::memory_order_release);
			mMaskVersion.fetch_add(1, std::memory_order_release);
		}
	}

	int getMonzoLimitIndex() const {
		return clamp(mMonzoLimitIndex.load(std::memory_order_relaxed), 0, NUM_MONZO_LIMITS - 1);
	}

	int64_t getVoltageListLimit() const {
		return getMonzoLimitForIndex(getMonzoLimitIndex());
	}

	void setMonzoLimitIndex(int idx) {
		mMonzoLimitIndex.store(clamp(idx, 0, NUM_MONZO_LIMITS - 1), std::memory_order_relaxed);
		mForceParamCheck.store(true, std::memory_order_release);
	}

	int getTenneyMetric() const {
		return clamp(static_cast<int>(std::round(params[TENNEY_METRIC_PARAM].value)), 0, NUM_TENNEY_METRICS - 1);
	}

	void setTenneyMetric(int metric) {
		int clamped = clamp(metric, 0, NUM_TENNEY_METRICS - 1);
		mTenneyMetric.store(clamped, std::memory_order_relaxed);
		params[TENNEY_METRIC_PARAM].setValue(static_cast<float>(clamped));
		mForceParamCheck.store(true, std::memory_order_release);
	}

	size_t getBuiltMonzoCount() const {
		return mBuiltMonzoCount.load(std::memory_order_relaxed);
	}

	bool isDarkTheme() const {
		return vsworld::resolveDark(getGlobalPanelTheme());
	}

	static bool resolveDarkTheme(const XLimitJIAutotuner*) {
		return vsworld::resolveDark(getGlobalPanelTheme());
	}

	float getTuningSpace() {
		return params[SPACE_PARAM].getValue();
	}

	float getCircleMode() {
		return params[IMAGE_PARAM].getValue();
	}

	uint64_t getScaleVersion() const {
		return mScaleVersion.load(std::memory_order_acquire);
	}

	// Returns the period (in octaves) covered by `angles`
	double copyScaleAngles(std::vector<float>& angles, std::vector<float>& anglesSpiral) const {
		std::lock_guard<std::mutex> lock(mDisplayMutex);
		angles = mAngles;
		anglesSpiral = mAnglesSpiral;
		return mAnglesEquaveOct;
	}

	int copyPlayedAngles(std::array<float, PORT_MAX_CHANNELS>& dst) const {
		const int count = clamp(mAnglesPlayedCount.load(std::memory_order_acquire), 0, PORT_MAX_CHANNELS);
		for (int c = 0; c < count; c++) dst[c] = mAnglesPlayed[c].load(std::memory_order_relaxed);
		return count;
	}

	int copyUsedAngles(std::array<float, PORT_MAX_CHANNELS>& dst) const {
		int count = clamp(mAnglesUsedCount.load(std::memory_order_acquire), 0, PORT_MAX_CHANNELS);
		for (int c = 0; c < count; c++) {
			dst[c] = mAnglesUsed[c].load(std::memory_order_relaxed);
		}
		return count;
	}

	static inline double clampD(double value, double minVal, double maxVal) {
		return (value < minVal) ? minVal : (value > maxVal) ? maxVal : value;
	}

	void updateCurrentParams() {
		for (int i = 0; i < NUM_GENERATORS; i++) {
			mCurrParams[i] = params[H0_PARAM + i].getValue();
			mCurrParams[8 + i] = params[S0_PARAM + i].getValue();
			mCurrParams[16 + i] = params[LB0_PARAM + i].getValue();
			mCurrParams[24 + i] = params[UB0_PARAM + i].getValue();
		}

		bool remapOn = params[REMAP_PARAM].getValue() == 1.f;
		bool guessOn = params[GUESS_PARAM].getValue() == 1.f;

		if (remapOn && guessOn) {
			switch (mHistoricRemapGuess) {
			case REMAP_PARAM:
				params[REMAP_PARAM].setValue(0.f);
				remapOn = false;
				break;
			case GUESS_PARAM:
				params[GUESS_PARAM].setValue(0.f);
				guessOn = false;
				break;
			default:
				params[REMAP_PARAM].setValue(0.f);
				params[GUESS_PARAM].setValue(0.f);
				remapOn = false;
				guessOn = false;
				break;
			}
		}

		if (remapOn) {
			mHistoricRemapGuess = REMAP_PARAM;
			mActiveMode = MODE_REMAP;
		}
		else if (guessOn) {
			mHistoricRemapGuess = GUESS_PARAM;
			mActiveMode = MODE_GUESS;
		}
		else {
			mActiveMode = MODE_DEFAULT;
		}

		int chordVal = clamp(static_cast<int>(std::round(params[EUCLID_PARAM].getValue())), 0, 2);
		mChordMode = static_cast<ChordMode>(chordVal);
		mGuessBoundsOct = static_cast<double>(params[GUESSBOUND_PARAM].getValue()) / 1200.0;
		mRemapKeysPerOct = static_cast<double>(params[REMAPKEYS_PARAM].getValue());
	}

	void updateButtonLights() {
		lights[REMAP_LIGHT].setBrightness(mActiveMode == MODE_REMAP ? 1.f : 0.f);
		lights[GUESS_LIGHT].setBrightness(mActiveMode == MODE_GUESS ? 1.f : 0.f);
		lights[SPACE_LIGHT].setBrightness(params[SPACE_PARAM].getValue() == 0.f ? 1.f : 0.f);
		lights[IMAGE_LIGHT].setBrightness(params[IMAGE_PARAM].getValue() == 0.f ? 1.f : 0.f);
	}

	void updateVoltageSizeList(int64_t limit) {
		const float* lbPtr = &mCurrParams[16];
		const float* ubPtr = &mCurrParams[24];

		int64_t sz = 1;
		for (int i = 0; i < NUM_GENERATORS; i++) {
			mVoltageSizeList[i] = static_cast<int>(ubPtr[i]) - static_cast<int>(lbPtr[i]) + 1;
			if (sz <= limit) {
				sz *= mVoltageSizeList[i];
			}
		}
		mWantedVoltageListSize = sz;
	}

	bool checkIfParamsValid() {
		const float* lbPtr = &mCurrParams[16];
		const float* ubPtr = &mCurrParams[24];

		bool paramsInvalid = false;

		for (int i = 0; i < NUM_GENERATORS; i++) {
			bool boundsInvalid = lbPtr[i] > ubPtr[i];
			lights[BOUNDS0_LIGHT + i].setBrightness(boundsInvalid ? 1.f : 0.f);
			paramsInvalid |= boundsInvalid;
		}

		if (!paramsInvalid) {
			const int64_t limit = getVoltageListLimit();
			updateVoltageSizeList(limit);
			bool sizeInvalid = mWantedVoltageListSize > limit;
			if (sizeInvalid) {
				for (int i = 0; i < NUM_GENERATORS; i++) {
					lights[BOUNDS0_LIGHT + i].setBrightness(1.f);
				}
			}
			lights[MONZO_LIGHT].setBrightness((sizeInvalid || mOutOfMemory) ? 1.f : 0.f);
			paramsInvalid |= sizeInvalid;
		}
		else {
			lights[MONZO_LIGHT].setBrightness(0.f);
		}

		return !paramsInvalid;
	}

	static void filterAngles(const std::vector<Monzo>& original, std::vector<float>& filtered, double lowerbound, double upperbound) {
		auto lower = std::lower_bound(original.begin(), original.end(), lowerbound,
			[](const Monzo& a, double b) { return a.pitch < b; });
		auto upper = std::lower_bound(lower, original.end(), upperbound,
			[](const Monzo& a, double b) { return a.pitch < b; });

		// Deduplicate sub-pixel angles (< ~0.29 cents) so huge scales stay fast to render
		static constexpr float MIN_ANGLE_STEP = 1.f / 4096.f;
		filtered.clear();
		size_t span = static_cast<size_t>(std::distance(lower, upper));
		filtered.reserve(std::min(span, static_cast<size_t>(4096 * 4)));

		float lastPushed = -1e9f;
		for (auto it = lower; it != upper; ++it) {
			float p = static_cast<float>(it->pitch);
			if (filtered.empty() || (p - lastPushed) >= MIN_ANGLE_STEP) {
				filtered.push_back(p);
				lastPushed = p;
			}
		}
	}

	static int findClosestToZeroIndex(const std::vector<Monzo>& vec) {
		if (vec.empty())
			return -1;

		auto it = std::lower_bound(vec.begin(), vec.end(), 0.0,
			[](const Monzo& a, double b) { return a.pitch < b; });

		if (it == vec.begin())
			return 0;
		if (it == vec.end())
			return static_cast<int>(vec.size()) - 1;

		int idx = static_cast<int>(std::distance(vec.begin(), it));
		return (std::abs(vec[idx].pitch) < std::abs(vec[idx - 1].pitch)) ? idx : (idx - 1);
	}

	static void factorizeInto(
		int n,
		int sign,
		int ignoredPrime,
		std::array<int, MAX_UNIQUE_PRIMES>& uniquePrimes,
		std::array<double, MAX_UNIQUE_PRIMES>& uniqueLog2,
		int& numPrimes,
		std::array<int, MAX_UNIQUE_PRIMES>& genExps
	) {
		if (n < 2)
			return;

		auto addFactor = [&](int p, int count) {
			if (p == ignoredPrime)
				return;
			int idx = -1;
			for (int m = 0; m < numPrimes; m++) {
				if (uniquePrimes[m] == p) {
					idx = m;
					break;
				}
			}
			if (idx < 0 && numPrimes < MAX_UNIQUE_PRIMES) {
				idx = numPrimes++;
				uniquePrimes[idx] = p;
				uniqueLog2[idx] = std::log2(static_cast<double>(p));
			}
			if (idx >= 0) {
				genExps[idx] += sign * count;
			}
		};

		int count2 = 0;
		while ((n & 1) == 0) {
			count2++;
			n >>= 1;
		}
		if (count2 > 0) {
			addFactor(2, count2);
		}

		for (int p = 3; p * p <= n; p += 2) {
			int cnt = 0;
			while (n % p == 0) {
				cnt++;
				n /= p;
			}
			if (cnt > 0) {
				addFactor(p, cnt);
			}
		}

		if (n > 1) {
			addFactor(n, 1);
		}
	}

	bool buildVoltageList(int tenneyMetric) {
		const int ignoredPrime = vsworld::ignoredPrimeForTenneyMetric(tenneyMetric);
		const float* hPtr = &mCurrParams[0];
		const float* sPtr = &mCurrParams[8];
		const float* lbPtr = &mCurrParams[16];

		const size_t wantedSize = static_cast<size_t>(mWantedVoltageListSize);
		// Release old buffer before growing or major shrinking to avoid 2x peak RAM spike
		if (wantedSize > mVoltageList.capacity()
			|| (mVoltageList.capacity() > 65536 && wantedSize * 4 < mVoltageList.capacity())) {
			std::vector<Monzo>().swap(mVoltageList);
		}
		try {
			mVoltageList.resize(wantedSize);
		}
		catch (const std::bad_alloc&) {
			std::vector<Monzo>().swap(mVoltageList);
			mBuiltMonzoCount.store(0, std::memory_order_relaxed);
			mVoltageListZeroIdx = 0;
			mScaleVersion.fetch_add(1, std::memory_order_release);
			return false;
		}

		std::array<int, MAX_UNIQUE_PRIMES> uniquePrimes{};
		std::array<double, MAX_UNIQUE_PRIMES> uniqueLog2{};
		int numPrimes = 0;

		double basePitch = 0.0;
		std::array<int, MAX_UNIQUE_PRIMES> baseExp{};
		std::array<int8_t, NUM_GENERATORS> baseGenExp{};

		std::array<ActiveDim, NUM_GENERATORS> activeDims{};
		int numActiveDims = 0;

		for (int k = 0; k < NUM_GENERATORS; k++) {
			mGenPrimeExp[k].fill(0);
		}

		for (int k = 0; k < NUM_GENERATORS; k++) {
			int sz = mVoltageSizeList[k];
			int start = static_cast<int>(lbPtr[k]);
			if (sz == 1 && start == 0) {
				continue;
			}

			int h = static_cast<int>(hPtr[k]);
			int s = static_cast<int>(sPtr[k]);
			double l2 = std::log2(static_cast<double>(h) / static_cast<double>(s));

			std::array<int, MAX_UNIQUE_PRIMES> genExps{};
			factorizeInto(h, +1, ignoredPrime, uniquePrimes, uniqueLog2, numPrimes, genExps);
			factorizeInto(s, -1, ignoredPrime, uniquePrimes, uniqueLog2, numPrimes, genExps);

			for (int m = 0; m < numPrimes; m++) {
				mGenPrimeExp[k][m] = static_cast<int8_t>(genExps[m]);
			}

			if (sz == 1) {
				basePitch += start * l2;
				baseGenExp[k] = static_cast<int8_t>(start);
				for (int m = 0; m < numPrimes; m++) {
					baseExp[m] += start * genExps[m];
				}
			}
			else {
				ActiveDim& dim = activeDims[numActiveDims++];
				dim.genIdx = k;
				dim.start = start;
				dim.size = sz;
				dim.log2Val = l2;
				dim.primeCount = 0;
				for (int m = 0; m < numPrimes; m++) {
					if (genExps[m] != 0 && dim.primeCount < MAX_PRIMES_PER_GEN) {
						dim.primeIdx[dim.primeCount] = m;
						dim.primeExp[dim.primeCount] = genExps[m];
						dim.primeCount++;
					}
				}
			}
		}

		mNumPrimes = numPrimes;
		for (int m = 0; m < numPrimes; m++) {
			mUniquePrimes[m] = uniquePrimes[m];
			mUniqueLog2[m] = static_cast<float>(uniqueLog2[m]);
		}
		// A prime can be mirrored alone if some row of the table is just that prime (not so for 31-EDO's 995/973)
		std::array<int, MAX_UNIQUE_PRIMES> alone{};
		int numAlone = 0;
		for (int m = 0; m < numPrimes; m++) {
			if (uniquePrimes[m] < 3) continue;
			for (int k = 0; k < NUM_GENERATORS; k++) {
				bool only = (mGenPrimeExp[k][m] != 0);
				for (int o = 0; o < numPrimes && only; o++) only = (o == m || mGenPrimeExp[k][o] == 0);
				if (only) {
					alone[numAlone++] = uniquePrimes[m];
					break;
				}
			}
		}
		std::sort(alone.begin(), alone.begin() + numAlone);
		numAlone = std::min(numAlone, MAX_MIRROR_PRIMES);
		for (int i = 0; i < numAlone; i++) mMirrorPrimes[i].store(alone[i], std::memory_order_relaxed);
		mNumMirrorPrimes.store(numAlone, std::memory_order_relaxed);

		if (numActiveDims == 0) {
			double tenney = 0.0;
			for (int m = 0; m < numPrimes; m++) {
				tenney += uniqueLog2[m] * std::abs(baseExp[m]);
			}
			mVoltageList[0].pitch = basePitch;
			mVoltageList[0].tenney = static_cast<float>(tenney);
			mVoltageList[0].exp = baseGenExp;
		}
		else {
			// Put largest active dimension innermost to maximize staticTenney reuse
			int maxDimIdx = 0;
			for (int d = 1; d < numActiveDims; d++) {
				if (activeDims[d].size > activeDims[maxDimIdx].size) {
					maxDimIdx = d;
				}
			}
			if (maxDimIdx != numActiveDims - 1) {
				std::swap(activeDims[maxDimIdx], activeDims[numActiveDims - 1]);
			}

			const ActiveDim& inner = activeDims[numActiveDims - 1];
			std::array<bool, MAX_UNIQUE_PRIMES> isInnerPrime{};
			std::array<double, MAX_PRIMES_PER_GEN> innerPrimeLog2{};
			for (int j = 0; j < inner.primeCount; j++) {
				int pIdx = inner.primeIdx[j];
				isInnerPrime[pIdx] = true;
				innerPrimeLog2[j] = uniqueLog2[pIdx];
			}

			std::array<int, MAX_UNIQUE_PRIMES> outerPrimes{};
			int outerPrimeCount = 0;
			for (int m = 0; m < numPrimes; m++) {
				if (!isInnerPrime[m]) {
					outerPrimes[outerPrimeCount++] = m;
				}
			}

			struct FillContext {
				const ActiveDim* dims;
				int numDims;
				const double* uniqueLog2;
				const int* outerPrimes;
				int outerPrimeCount;
				const double* innerPrimeLog2;
				Monzo* out;
				std::array<int, MAX_UNIQUE_PRIMES> exp;
				std::array<int8_t, NUM_GENERATORS> curGenExp;

				void fill(int depth, double parentPitch) {
					if (depth == numDims - 1) {
						double staticTenney = 0.0;
						for (int j = 0; j < outerPrimeCount; j++) {
							int m = outerPrimes[j];
							staticTenney += uniqueLog2[m] * std::abs(exp[m]);
						}

						const ActiveDim& inner = dims[depth];
						const int innerSize = inner.size;
						const int innerStart = inner.start;
						const double innerLog2 = inner.log2Val;
						const int innerGen = inner.genIdx;

						if (inner.primeCount == 0) {
							const float t = static_cast<float>(staticTenney);
							for (int i = 0; i < innerSize; i++) {
								int x = innerStart + i;
								curGenExp[innerGen] = static_cast<int8_t>(x);
								out->pitch = parentPitch + x * innerLog2;
								out->tenney = t;
								out->exp = curGenExp;
								++out;
							}
						}
						else if (inner.primeCount == 1) {
							const int e0 = inner.primeExp[0];
							const double l0 = innerPrimeLog2[0];
							int curExp = exp[inner.primeIdx[0]] + innerStart * e0;
							for (int i = 0; i < innerSize; i++) {
								int x = innerStart + i;
								curGenExp[innerGen] = static_cast<int8_t>(x);
								out->pitch = parentPitch + x * innerLog2;
								out->tenney = static_cast<float>(staticTenney + l0 * std::abs(curExp));
								out->exp = curGenExp;
								curExp += e0;
								++out;
							}
						}
						else {
							std::array<int, MAX_PRIMES_PER_GEN> curExp{};
							for (int j = 0; j < inner.primeCount; j++) {
								curExp[j] = exp[inner.primeIdx[j]] + innerStart * inner.primeExp[j];
							}
							for (int i = 0; i < innerSize; i++) {
								int x = innerStart + i;
								curGenExp[innerGen] = static_cast<int8_t>(x);
								double t = staticTenney;
								for (int j = 0; j < inner.primeCount; j++) {
									t += innerPrimeLog2[j] * std::abs(curExp[j]);
									curExp[j] += inner.primeExp[j];
								}
								out->pitch = parentPitch + x * innerLog2;
								out->tenney = static_cast<float>(t);
								out->exp = curGenExp;
								++out;
							}
						}
						return;
					}

					const ActiveDim& dim = dims[depth];
					std::array<int, MAX_PRIMES_PER_GEN> saved{};
					for (int j = 0; j < dim.primeCount; j++) {
						int pIdx = dim.primeIdx[j];
						saved[j] = exp[pIdx];
						exp[pIdx] = saved[j] + dim.start * dim.primeExp[j];
					}
					for (int i = 0; i < dim.size; i++) {
						int x = dim.start + i;
						curGenExp[dim.genIdx] = static_cast<int8_t>(x);
						fill(depth + 1, parentPitch + x * dim.log2Val);
						for (int j = 0; j < dim.primeCount; j++) {
							exp[dim.primeIdx[j]] += dim.primeExp[j];
						}
					}
					for (int j = 0; j < dim.primeCount; j++) {
						exp[dim.primeIdx[j]] = saved[j];
					}
				}
			};

			FillContext ctx;
			ctx.dims = activeDims.data();
			ctx.numDims = numActiveDims;
			ctx.uniqueLog2 = uniqueLog2.data();
			ctx.outerPrimes = outerPrimes.data();
			ctx.outerPrimeCount = outerPrimeCount;
			ctx.innerPrimeLog2 = innerPrimeLog2.data();
			ctx.out = mVoltageList.data();
			ctx.exp = baseExp;
			ctx.curGenExp = baseGenExp;
			ctx.fill(0, basePitch);
		}

		std::sort(mVoltageList.begin(), mVoltageList.end(),
			[](const Monzo& a, const Monzo& b) { return a.pitch < b.pitch; });

		std::vector<float> newAngles;
		std::vector<float> newAnglesSpiral;
		const double equaveOct = vsworld::autotunerEquaveOctForMetric(tenneyMetric);
		filterAngles(mVoltageList, newAngles, 0.0, equaveOct);
		filterAngles(mVoltageList, newAnglesSpiral, -1.001, 2.0);
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			mAngles.swap(newAngles);
			mAnglesSpiral.swap(newAnglesSpiral);
			mAnglesEquaveOct = equaveOct;
		}
		mScaleVersion.fetch_add(1, std::memory_order_release);

		mVoltageListZeroIdx = findClosestToZeroIndex(mVoltageList);
		mBuiltMonzoCount.store(mVoltageList.size(), std::memory_order_relaxed);
		return true;
	}

	const Monzo* findClosestMonzoInSorted(double target, double eqOct) const {
		const auto& vec = mVoltageList;
		if (vec.empty())
			return nullptr;

		auto lower = std::lower_bound(vec.begin(), vec.end(), target,
			[](const Monzo& a, double b) { return a.pitch < b; });

		const Monzo* fallback = nullptr;
		if (lower == vec.end()) fallback = &vec.back();
		else if (lower == vec.begin()) fallback = &vec.front();
		else {
			double prev = (lower - 1)->pitch;
			double next = lower->pitch;
			fallback = (std::abs(prev - target) < std::abs(next - target)) ? &(*(lower - 1)) : &(*lower);
		}
		if (mAudioMutedCount <= 0) {
			return fallback;
		}
		// Walk outward in order of distance, so the first allowed monzo is the nearest one. Staying within half
		// an equave reaches every pitch class without letting a note jump into a distant register.
		const int n = static_cast<int>(vec.size());
		const int baseIdx = static_cast<int>(std::distance(vec.begin(), lower));
		const double maxDist = 0.5 * std::max(1.0, eqOct) + 1e-6;
		int lo = baseIdx - 1;
		int hi = baseIdx;
		for (int budget = 131072; budget > 0; budget--) {
			const double dLo = (lo >= 0) ? (target - vec[lo].pitch) : 1e9;
			const double dHi = (hi < n) ? (vec[hi].pitch - target) : 1e9;
			if (!(std::min(dLo, dHi) <= maxDist)) break;
			const Monzo& m = (dLo < dHi) ? vec[lo--] : vec[hi++];
			if (!isPitchMutedAudio(m.pitch, eqOct)) return &m;
		}
		return fallback;
	}

	const Monzo* findClosestMonzoGuess(double target, double bounds, double eqOct) const {
		const auto& vec = mVoltageList;
		if (vec.empty())
			return nullptr;

		auto lower = std::lower_bound(vec.begin(), vec.end(), target - bounds,
			[](const Monzo& a, double b) { return a.pitch < b; });
		auto upper = std::lower_bound(lower, vec.end(), target + bounds,
			[](const Monzo& a, double b) { return a.pitch < b; });

		if (lower == upper) {
			return findClosestMonzoInSorted(target, eqOct);
		}

		const Monzo* bestValid = nullptr;
		for (auto it = lower; it != upper; ++it) {
			if (!isPitchMutedAudio(it->pitch, eqOct)) {
				if (!bestValid || it->tenney < bestValid->tenney) {
					bestValid = &(*it);
				}
			}
		}
		// Everything in the window is muted: take the nearest allowed pitch outside it
		return bestValid ? bestValid : findClosestMonzoInSorted(target, eqOct);
	}

	void fillPrimeExpArray(const Monzo* m, std::array<int16_t, MAX_UNIQUE_PRIMES>& outExp) const {
		outExp.fill(0);
		if (!m) return;
		for (int p = 0; p < mNumPrimes; p++) {
			int sum = 0;
			for (int k = 0; k < NUM_GENERATORS; k++) {
				sum += static_cast<int>(m->exp[k]) * static_cast<int>(mGenPrimeExp[k][p]);
			}
			outExp[p] = static_cast<int16_t>(sum);
		}
	}

	static inline int pairIndex(int i, int j) {
		return (i * (2 * PORT_MAX_CHANNELS - 1 - i)) / 2 + (j - i - 1);
	}

	inline float getPairDist(int i, int j, int ai, int bj) const {
		if (i < j) {
			return mPairDist[(pairIndex(i, j) * CHORD_MAX_CANDS + ai) * CHORD_MAX_CANDS + bj];
		}
		return mPairDist[(pairIndex(j, i) * CHORD_MAX_CANDS + bj) * CHORD_MAX_CANDS + ai];
	}

	void fillCandidatePrimeExp(const Monzo& m, ChordCandidate& cand) const {
		for (int p = 0; p < mNumPrimes; p++) {
			int sum = 0;
			for (int k = 0; k < NUM_GENERATORS; k++) {
				sum += static_cast<int>(m.exp[k]) * static_cast<int>(mGenPrimeExp[k][p]);
			}
			cand.primeExp[p] = static_cast<int16_t>(sum);
		}
	}

	float primeDistance(const std::array<int16_t, MAX_UNIQUE_PRIMES>& a, const std::array<int16_t, MAX_UNIQUE_PRIMES>& b) const {
		float d = 0.f;
		for (int p = 0; p < mNumPrimes; p++) d += mUniqueLog2[p] * static_cast<float>(std::abs(static_cast<int>(a[p]) - static_cast<int>(b[p])));
		return d;
	}

	// Harmonic distance from a note to a chord: the closest relation to one of its notes. A common tone costs nothing.
	float distanceToChord(const std::array<int16_t, MAX_UNIQUE_PRIMES>& exp, const FlowChord& chord) const {
		float best = 1e9f;
		for (int i = 0; i < chord.count; i++) best = std::min(best, primeDistance(exp, chord.notes[i].primeExp));
		return (chord.count > 0) ? best : 0.f;
	}

	// The root moved or the table was rebuilt: find the notes of the chord again
	void rebaseFlowChord(FlowChord& chord, double rootV, double eqOct) const {
		for (int i = 0; i < chord.count; i++) {
			fillPrimeExpArray(findClosestMonzoInSorted(chord.notes[i].pitchV - rootV, eqOct), chord.notes[i].primeExp);
		}
	}

	static int findFlowKey(const FlowChord& chord, double keyV, double eqOct) {
		for (int i = 0; i < chord.count; i++) {
			if (isSameFlowKey(chord.notes[i].keyV, keyV, eqOct)) return i;
		}
		return -1;
	}

	// A reset belongs to the chord that has just begun (then it returns true, the chord has to be tuned again), otherwise
	// to the next one. Notes that are held longer stay where they are.
	bool resetFlow(bool newNote, int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx) {
		mFlowLast.count = 0;
		mUiFlowHd.store(-1.f, std::memory_order_relaxed);
		float began = -1.f; // Seconds since the first note of a chord that has just begun
		for (int i = 0; i < activeCount; i++) {
			const float age = mNoteAge[activeIdx[i]];
			if (age < FLOW_CHORD_SEC) began = std::max(began, age);
		}
		mFlowForget = newNote || began < 0.f;
		if (mFlowForget) return false;
		mFlowNow.count = 0;
		mFlowChordAge = std::min(mFlowChordAge, began);
		return mFlowStep > 0;
	}

	// Decides which chord the notes are compared with. Called before solving.
	void beginFlow(bool newNote, bool onlyReleased, int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx, double rootV, double eqOct, uint64_t tableVer) {
		if (rootV != mFlowRootV || tableVer != mFlowTableVer) {
			rebaseFlowChord(mFlowLast, rootV, eqOct);
			rebaseFlowChord(mFlowNow, rootV, eqOct);
			mFlowRootV = rootV;
			mFlowTableVer = tableVer;
		}
		mFlowNewChord = false;
		if (newNote && mFlowForget) {
			mFlowForget = false;
			mFlowLast.count = 0;
			mFlowNow.count = 0;
			mFlowNewChord = true;
			mFlowChordAge = 0.f;
		}
		else if (newNote && mFlowChordAge >= FLOW_CHORD_SEC) {
			// The same keys again are the same chord and keep their tuning
			std::array<bool, PORT_MAX_CHANNELS> played{};
			int known = 0;
			bool same = true;
			for (int i = 0; i < activeCount && same; i++) {
				const int k = findFlowKey(mFlowNow, static_cast<double>(mVinSnapAnchor[activeIdx[i]]), eqOct);
				same = (k >= 0);
				if (same && !played[k]) {
					played[k] = true;
					known++;
				}
			}
			mFlowNewChord = !same || known != mFlowNow.count;
			if (mFlowNewChord) {
				if (mFlowNow.count > 0) mFlowLast = mFlowNow;
				mFlowChordAge = 0.f;
			}
		}
		// Notes that are still held after a release belong to the chord that is playing
		mFlowRef = onlyReleased ? &mFlowNow : &mFlowLast;
		const float flow = static_cast<float>(mFlowStep) / static_cast<float>(FLOW_STEPS);
		mFlowWeight = (mFlowRef->count > 0) ? FLOW_MAX_WEIGHT * flow * flow : 0.f;
	}

	// Remembers what is playing now. Called after solving.
	void endFlow(bool onlyReleased, int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx, double eqOct) {
		mFlowWeight = 0.f;
		mFlowRef = nullptr;
		if (activeCount <= 0) return;
		FlowChord chord;
		for (int i = 0; i < activeCount; i++) {
			const int c = activeIdx[i];
			FlowNote note;
			note.keyV = static_cast<double>(mVinSnapAnchor[c]);
			note.pitchV = mSolvedTargetV[c];
			note.primeExp = mSolvedPrimeExps[c];
			note.carried = mNoteAge[c] > mFlowChordAge + 1e-3f;
			const int k = findFlowKey(chord, note.keyV, eqOct);
			if (k < 0) chord.notes[chord.count++] = note;
			else chord.notes[k].carried = chord.notes[k].carried && note.carried;
		}
		// Released notes of this chord stay in memory until the next chord, leftovers of the last one do not
		for (int i = 0; i < mFlowNow.count && !mFlowNewChord; i++) {
			const FlowNote& note = mFlowNow.notes[i];
			if (note.carried || chord.count >= PORT_MAX_CHANNELS) continue;
			if (findFlowKey(chord, note.keyV, eqOct) < 0) chord.notes[chord.count++] = note;
		}
		mFlowNow = chord;
		if (onlyReleased) return;
		float sum = 0.f;
		for (int i = 0; i < activeCount; i++) sum += distanceToChord(mSolvedPrimeExps[activeIdx[i]], mFlowLast);
		mUiFlowHd.store((mFlowLast.count > 0) ? sum / static_cast<float>(activeCount) : -1.f, std::memory_order_relaxed);
	}

	static bool isSameFlowKey(double a, double b, double eqOct) {
		const double d = a - b;
		return std::fabs(d - eqOct * std::round(d / eqOct)) <= 1.0 / 1200.0;
	}

	void solveChordGuess(
		int channels,
		const double* targets,
		double bounds,
		bool includeRoot,
		double eqOct,
		double* outHarmonics,
		std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS>& outExps,
		float& outAvgPairHd
	) {
		outAvgPairHd = 0.f;
		const auto& vec = mVoltageList;
		if (vec.empty()) {
			for (int c = 0; c < channels; c++) {
				outHarmonics[c] = targets[c];
				outExps[c].fill(0);
			}
			return;
		}

		// 1. Collect up to CHORD_MAX_CANDS monzos within [target - bounds, target + bounds] per voice
		for (int c = 0; c < channels; c++) {
			const double target = targets[c];
			auto lower = std::lower_bound(vec.begin(), vec.end(), target - bounds,
				[](const Monzo& a, double b) { return a.pitch < b; });
			auto upper = std::lower_bound(lower, vec.end(), target + bounds,
				[](const Monzo& a, double b) { return a.pitch < b; });

			if (lower == upper) {
				const Monzo* chosen = findClosestMonzoInSorted(target, eqOct);
				ChordCandidate& cand = mChordCands[c][0];
				cand.pitch = chosen ? chosen->pitch : target;
				const float err = static_cast<float>(std::abs(cand.pitch - target));
				const float tny = chosen ? chosen->tenney : 0.f;
				cand.rootTenney = includeRoot ? tny : (err * 1e-2f + tny * 1e-4f);
				cand.tiePenalty = includeRoot ? (err * 1e-3f) : 0.f;
				if (chosen) fillCandidatePrimeExp(*chosen, cand);
				else cand.primeExp.fill(0);
				mChordCandCounts[c] = 1;
				continue;
			}

			// In Chord Free mode, reserve 4 slots for closest-pitch candidates so distant keys are never pruned out
			const int tenneySlots = includeRoot ? CHORD_MAX_CANDS : (CHORD_MAX_CANDS - 4);

			std::array<const Monzo*, CHORD_MAX_CANDS> topPtrs{};
			std::array<float, CHORD_MAX_CANDS> topKeys{};
			int count = 0;

			auto insertUnique = [&](const Monzo* mPtr, float key, int maxSlots) {
				int dupIdx = -1;
				for (int k = 0; k < count; k++) {
					if (std::abs(topPtrs[k]->pitch - mPtr->pitch) < 1e-7) {
						dupIdx = k;
						break;
					}
				}
				if (dupIdx >= 0) {
					if (key < topKeys[dupIdx]) {
						topPtrs[dupIdx] = mPtr;
						topKeys[dupIdx] = key;
						while (dupIdx > 0 && topKeys[dupIdx] < topKeys[dupIdx - 1]) {
							std::swap(topKeys[dupIdx], topKeys[dupIdx - 1]);
							std::swap(topPtrs[dupIdx], topPtrs[dupIdx - 1]);
							dupIdx--;
						}
					}
					return;
				}
				if (count < maxSlots) {
					int pos = count++;
					topPtrs[pos] = mPtr;
					topKeys[pos] = key;
					while (pos > 0 && topKeys[pos] < topKeys[pos - 1]) {
						std::swap(topKeys[pos], topKeys[pos - 1]);
						std::swap(topPtrs[pos], topPtrs[pos - 1]);
						pos--;
					}
				}
				else if (key < topKeys[maxSlots - 1]) {
					int pos = maxSlots - 1;
					topPtrs[pos] = mPtr;
					topKeys[pos] = key;
					while (pos > 0 && topKeys[pos] < topKeys[pos - 1]) {
						std::swap(topKeys[pos], topKeys[pos - 1]);
						std::swap(topPtrs[pos], topPtrs[pos - 1]);
						pos--;
					}
				}
			};

			// First pass: purest unmuted monzos
			for (auto it = lower; it != upper; ++it) {
				if (isPitchMutedAudio(it->pitch, eqOct)) continue;
				const float key = it->tenney + static_cast<float>(std::abs(it->pitch - target)) * 1e-3f;
				insertUnique(&(*it), key, tenneySlots);
			}
			// Flow: a common tone must be able to stay where it is
			if (mFlowWeight > 0.f) {
				for (int i = 0; i < mFlowRef->count; i++) {
					const FlowNote& note = mFlowRef->notes[i];
					if (!isSameFlowKey(note.keyV - mFlowRootV, target, eqOct)) continue;
					// By its place on the lattice, the pitch itself may be off after the root has moved
					const double pitch = note.pitchV - mFlowRootV;
					const Monzo* m = findClosestMonzoInSorted(pitch + eqOct * std::round((target - pitch) / eqOct), eqOct);
					if (m && !isPitchMutedAudio(m->pitch, eqOct)) insertUnique(m, -1.f, tenneySlots);
				}
			}
			// Everything in the window is muted: take the nearest allowed pitch outside it
			if (count == 0) {
				insertUnique(findClosestMonzoInSorted(target, eqOct), 0.f, tenneySlots);
			}

			if (!includeRoot && count < CHORD_MAX_CANDS) {
				// Also add closest-pitch candidates (for keys far from Root)
				std::array<const Monzo*, 4> nearPtrs{};
				std::array<float, 4> nearErrs{};
				int nearCount = 0;
				for (auto it = lower; it != upper; ++it) {
					if (isPitchMutedAudio(it->pitch, eqOct)) continue;
					bool already = false;
					for (int k = 0; k < count; k++) {
						if (std::abs(topPtrs[k]->pitch - it->pitch) < 1e-7) {
							already = true;
							break;
						}
					}
					if (already)
						continue;
					float err = static_cast<float>(std::abs(it->pitch - target));
					if (nearCount < 4) {
						int pos = nearCount++;
						nearPtrs[pos] = &(*it);
						nearErrs[pos] = err;
						while (pos > 0 && nearErrs[pos] < nearErrs[pos - 1]) {
							std::swap(nearErrs[pos], nearErrs[pos - 1]);
							std::swap(nearPtrs[pos], nearPtrs[pos - 1]);
							pos--;
						}
					}
					else if (err < nearErrs[3]) {
						int pos = 3;
						nearPtrs[pos] = &(*it);
						nearErrs[pos] = err;
						while (pos > 0 && nearErrs[pos] < nearErrs[pos - 1]) {
							std::swap(nearErrs[pos], nearErrs[pos - 1]);
							std::swap(nearPtrs[pos], nearPtrs[pos - 1]);
							pos--;
						}
					}
				}
				for (int k = 0; k < nearCount && count < CHORD_MAX_CANDS; k++) {
					topPtrs[count++] = nearPtrs[k];
				}
			}

			mChordCandCounts[c] = count;
			for (int k = 0; k < count; k++) {
				ChordCandidate& cand = mChordCands[c][k];
				cand.pitch = topPtrs[k]->pitch;
				const float err = static_cast<float>(std::abs(topPtrs[k]->pitch - target));
				cand.rootTenney = includeRoot ? topPtrs[k]->tenney : (err * 1e-2f + topPtrs[k]->tenney * 1e-4f);
				cand.tiePenalty = includeRoot ? (err * 1e-3f) : 0.f;
				fillCandidatePrimeExp(*topPtrs[k], cand);
				if (mFlowWeight > 0.f) cand.rootTenney += mFlowWeight * distanceToChord(cand.primeExp, *mFlowRef);
			}
		}

		// 2. Precompute pairwise Tenney harmonic distances between candidate sets
		for (int i = 0; i < channels; i++) {
			const int ci = mChordCandCounts[i];
			for (int j = i + 1; j < channels; j++) {
				const int cj = mChordCandCounts[j];
				const int base = pairIndex(i, j) * CHORD_MAX_CANDS * CHORD_MAX_CANDS;
				for (int a = 0; a < ci; a++) {
					const auto& expA = mChordCands[i][a].primeExp;
					for (int b = 0; b < cj; b++) {
						const auto& expB = mChordCands[j][b].primeExp;
						float d = 0.f;
						for (int p = 0; p < mNumPrimes; p++) {
							int diff = static_cast<int>(expA[p]) - static_cast<int>(expB[p]);
							d += mUniqueLog2[p] * std::abs(diff);
						}
						mPairDist[base + a * CHORD_MAX_CANDS + b] = d;
					}
				}
			}
		}

		auto evalTotal = [&](const std::array<int, PORT_MAX_CHANNELS>& ch) -> float {
			float total = 0.f;
			for (int i = 0; i < channels; i++) {
				const ChordCandidate& ci = mChordCands[i][ch[i]];
				total += ci.rootTenney + ci.tiePenalty;
				for (int j = i + 1; j < channels; j++) {
					total += getPairDist(i, j, ch[i], ch[j]);
				}
			}
			return total;
		};

		auto runCoordinateDescent = [&](std::array<int, PORT_MAX_CHANNELS>& ch) -> float {
			for (int pass = 0; pass < 4; pass++) {
				bool improved = false;
				for (int c = 0; c < channels; c++) {
					const int cnt = mChordCandCounts[c];
					if (cnt <= 1)
						continue;
					int bestA = ch[c];
					float bestLocal = 1e30f;
					for (int a = 0; a < cnt; a++) {
						float local = mChordCands[c][a].rootTenney + mChordCands[c][a].tiePenalty;
						for (int j = 0; j < channels; j++) {
							if (j != c) {
								local += getPairDist(c, j, a, ch[j]);
							}
						}
						if (local < bestLocal) {
							bestLocal = local;
							bestA = a;
						}
					}
					if (bestA != ch[c]) {
						ch[c] = bestA;
						improved = true;
					}
				}
				if (!improved)
					break;
			}
			return evalTotal(ch);
		};

		// 3. Stage 1: Coordinate Descent (from root-simplest start & closest-pitch start)
		std::array<int, PORT_MAX_CHANNELS> bestChoice{};
		float bestCost = runCoordinateDescent(bestChoice);

		std::array<int, PORT_MAX_CHANNELS> pitchStart{};
		bool differsFromZero = false;
		for (int c = 0; c < channels; c++) {
			int closestIdx = 0;
			double bestErr = std::abs(mChordCands[c][0].pitch - targets[c]);
			for (int a = 1; a < mChordCandCounts[c]; a++) {
				double err = std::abs(mChordCands[c][a].pitch - targets[c]);
				if (err < bestErr) {
					bestErr = err;
					closestIdx = a;
				}
			}
			pitchStart[c] = closestIdx;
			differsFromZero |= (closestIdx != 0);
		}
		if (differsFromZero) {
			float cost2 = runCoordinateDescent(pitchStart);
			if (cost2 < bestCost) {
				bestCost = cost2;
				bestChoice = pitchStart;
			}
		}

		// 4. Stage 2: Exact Branch-and-Bound for chords up to CHORD_BNB_MAX_VOICES
		int multiVoiceCount = 0;
		for (int c = 0; c < channels; c++) {
			if (mChordCandCounts[c] > 1)
				multiVoiceCount++;
		}

		if (channels <= CHORD_BNB_MAX_VOICES && multiVoiceCount >= 2) {
			std::array<float, PORT_MAX_CHANNELS + 1> suffixMin{};
			std::array<float, PORT_MAX_CHANNELS> minRoot{};
			for (int i = 0; i < channels; i++) {
				float mr = 1e30f;
				for (int a = 0; a < mChordCandCounts[i]; a++) {
					mr = std::min(mr, mChordCands[i][a].rootTenney + mChordCands[i][a].tiePenalty);
				}
				minRoot[i] = mr;
			}
			for (int c = channels - 1; c >= 0; c--) {
				float add = minRoot[c];
				for (int j = c + 1; j < channels; j++) {
					float mp = 1e30f;
					for (int a = 0; a < mChordCandCounts[c]; a++) {
						for (int b = 0; b < mChordCandCounts[j]; b++) {
							mp = std::min(mp, getPairDist(c, j, a, b));
						}
					}
					add += mp;
				}
				suffixMin[c] = suffixMin[c + 1] + add;
			}

			struct BnBSolver {
				const XLimitJIAutotuner* self;
				int channels;
				const float* suffixMin;
				std::array<int, PORT_MAX_CHANNELS> curChoice;
				std::array<int, PORT_MAX_CHANNELS>* bestChoice;
				float bestCost;
				int nodesLeft;

				void dfs(int c, float partialCost) {
					if (nodesLeft <= 0)
						return;
					if (partialCost + suffixMin[c] >= bestCost - 1e-6f)
						return;
					if (c == channels) {
						bestCost = partialCost;
						*bestChoice = curChoice;
						return;
					}
					--nodesLeft;
					const int cnt = self->mChordCandCounts[c];
					for (int a = 0; a < cnt; a++) {
						float stepCost = self->mChordCands[c][a].rootTenney + self->mChordCands[c][a].tiePenalty;
						for (int prev = 0; prev < c; prev++) {
							stepCost += self->getPairDist(prev, c, curChoice[prev], a);
						}
						float nextCost = partialCost + stepCost;
						if (nextCost + suffixMin[c + 1] < bestCost - 1e-6f) {
							curChoice[c] = a;
							dfs(c + 1, nextCost);
							if (nodesLeft <= 0)
								return;
						}
					}
				}
			};

			BnBSolver bnb;
			bnb.self = this;
			bnb.channels = channels;
			bnb.suffixMin = suffixMin.data();
			bnb.curChoice = bestChoice;
			bnb.bestChoice = &bestChoice;
			bnb.bestCost = bestCost;
			bnb.nodesLeft = CHORD_BNB_NODE_LIMIT;
			bnb.dfs(0, 0.f);
		}

		float pairSum = 0.f;
		int pairCnt = 0;
		for (int c = 0; c < channels; c++) {
			outHarmonics[c] = mChordCands[c][bestChoice[c]].pitch;
			outExps[c] = mChordCands[c][bestChoice[c]].primeExp;
			for (int j = c + 1; j < channels; j++) {
				pairSum += getPairDist(c, j, bestChoice[c], bestChoice[j]);
				pairCnt++;
			}
		}
		outAvgPairHd = (pairCnt > 0) ? (pairSum / static_cast<float>(pairCnt)) : 0.f;
	}

	const Monzo* findMonzoAtPitch(double pitch) const {
		constexpr double EPS = 1e-6;
		auto it = std::lower_bound(mVoltageList.begin(), mVoltageList.end(), pitch - EPS,
			[](const Monzo& a, double b) { return a.pitch < b; });
		return (it != mVoltageList.end() && it->pitch <= pitch + EPS) ? &(*it) : nullptr;
	}

	// Solves the chord by pitch class: notes one or more equaves apart count once and get the same tuning. Otherwise a
	// doubled note would weigh twice and could retune the whole chord. The result does not depend on the voice order either.
	void solveChordByClass(
		int channels,
		const double* targets,
		double bounds,
		bool includeRoot,
		double eqOct,
		double* outHarmonics,
		std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS>& outExps,
		float& outAvgPairHd
	) {
		constexpr double SAME_CLASS_OCT = 1.0 / 1200.0;
		std::array<int, PORT_MAX_CHANNELS> classOf{}, order{};
		std::array<double, PORT_MAX_CHANNELS> classTarget{}, sortedTargets{}, classHarmonics{};
		int classes = 0;
		for (int c = 0; c < channels; c++) {
			int k = 0;
			while (k < classes) {
				const double d = targets[c] - classTarget[k];
				if (std::fabs(d - eqOct * std::round(d / eqOct)) <= SAME_CLASS_OCT) break;
				k++;
			}
			if (k == classes) {
				// Always the same register, so an added octave cannot move the class to another part of the lattice
				classTarget[k] = targets[c] - eqOct * std::floor((targets[c] + SAME_CLASS_OCT) / eqOct);
				order[k] = k;
				classes++;
			}
			classOf[c] = k;
		}
		std::sort(order.begin(), order.begin() + classes, [&](int a, int b) { return classTarget[a] < classTarget[b]; });

		std::array<const Monzo*, PORT_MAX_CHANNELS> voiceMonzo{};
		if (classes == 1 && mFlowWeight <= 0.f) {
			// Only one note, doubled: tune it exactly like the single note
			const Monzo* m = findClosestMonzoGuess(classTarget[0], bounds, eqOct);
			classHarmonics[0] = m ? m->pitch : classTarget[0];
		}
		else {
			for (int i = 0; i < classes; i++) sortedTargets[i] = classTarget[order[i]];
			std::array<double, PORT_MAX_CHANNELS> solved{};
			solveChordGuess(classes, sortedTargets.data(), bounds, includeRoot, eqOct, solved.data(), outExps, outAvgPairHd);
			for (int i = 0; i < classes; i++) classHarmonics[order[i]] = solved[i];
		}

		for (int c = 0; c < channels; c++) {
			const int k = classOf[c];
			const double shift = eqOct * std::round((targets[c] - classTarget[k]) / eqOct);
			voiceMonzo[c] = findMonzoAtPitch(classHarmonics[k] + shift);
			if (!voiceMonzo[c]) {
				// This tuning does not repeat at the equave: every voice has to be solved on its own
				solveChordGuess(channels, targets, bounds, includeRoot, eqOct, outHarmonics, outExps, outAvgPairHd);
				return;
			}
		}

		float pairSum = 0.f;
		for (int c = 0; c < channels; c++) {
			outHarmonics[c] = voiceMonzo[c]->pitch;
			fillPrimeExpArray(voiceMonzo[c], outExps[c]);
			for (int j = 0; j < c; j++) {
				for (int p = 0; p < mNumPrimes; p++) {
					pairSum += mUniqueLog2[p] * static_cast<float>(std::abs(static_cast<int>(outExps[c][p]) - static_cast<int>(outExps[j][p])));
				}
			}
		}
		outAvgPairHd = (channels > 1) ? pairSum / (0.5f * static_cast<float>(channels * (channels - 1))) : 0.f;
	}

	// Purest pitch near a key, independent of mutes and Limit: the axis must not move when a note is muted
	const Monzo* findAxisMonzo(double target) const {
		const auto& vec = mVoltageList;
		if (vec.empty()) return nullptr;
		const double window = AXIS_WINDOW_OCT;
		const Monzo* best = nullptr;
		auto it = std::lower_bound(vec.begin(), vec.end(), target - window, [](const Monzo& a, double b) { return a.pitch < b; });
		for (; it != vec.end() && it->pitch <= target + window; ++it) {
			if (!best || it->tenney < best->tenney) best = &(*it);
		}
		if (best) return best;
		it = std::lower_bound(vec.begin(), vec.end(), target, [](const Monzo& a, double b) { return a.pitch < b; });
		if (it == vec.end()) return &vec.back();
		if (it != vec.begin() && target - (it - 1)->pitch < it->pitch - target) --it;
		return &(*it);
	}

	// Called whenever the table was rebuilt
	void updateAxisKeys(double eqOct) {
		struct Step { double pitch; const Monzo* monzo; };
		std::array<Step, MAX_AXIS_STEPS> steps;
		int numSteps = 0;
		const int maxSteps = clamp(static_cast<int>(std::round(eqOct * AXIS_STEPS_PER_OCT)), 1, MAX_AXIS_STEPS);
		auto addStep = [&](double pitch, const Monzo* m, double minDistance) {
			pitch -= eqOct * std::floor(pitch / eqOct + 1e-9);
			pitch = std::max(pitch, 0.0);
			for (int i = 0; i < numSteps; i++) {
				const double d = pitch - steps[i].pitch;
				if (std::fabs(d - eqOct * std::round(d / eqOct)) < minDistance) return;
			}
			if (numSteps < maxSteps) steps[numSteps++] = {pitch, m};
		};

		const int n = clamp(static_cast<int>(std::round(eqOct * 12.0)), 1, MAX_AXIS_KEYS);
		for (int k = 0; k < n; k++) {
			const double key = k / 12.0;
			const Monzo* m = findAxisMonzo(key);
			const double pitch = m ? m->pitch : key;
			addStep(pitch, m, 1e-6);
			// Where the table has no note near this key, the free axis just passes through
			const bool isNear = std::fabs(pitch - key) <= AXIS_WINDOW_OCT + 1e-9;
			mAxisKeyPitch[k].store(isNear ? pitch : key, std::memory_order_relaxed);
		}

		// Big tables have thousands of notes, so first only the simplest one of every few cents
		static constexpr double SLOT_OCT = 3.0 / 1200.0;
		static constexpr int MAX_SLOTS = 1701; // 19:1
		std::array<const Monzo*, MAX_SLOTS> slots{};
		auto it = std::lower_bound(mVoltageList.begin(), mVoltageList.end(), -1e-9, [](const Monzo& a, double b) { return a.pitch < b; });
		for (; it != mVoltageList.end() && it->pitch < eqOct - 1e-9; ++it) {
			const Monzo*& slot = slots[clamp(static_cast<int>(it->pitch / SLOT_OCT), 0, MAX_SLOTS - 1)];
			if (!slot || it->tenney < slot->tenney) slot = &(*it);
		}
		const auto end = std::remove(slots.begin(), slots.end(), nullptr);
		std::sort(slots.begin(), end, [](const Monzo* a, const Monzo* b) { return (a->tenney != b->tenney) ? a->tenney < b->tenney : a->pitch < b->pitch; });
		for (auto s = slots.begin(); s != end && numSteps < maxSteps; ++s) addStep((*s)->pitch, *s, AXIS_STEP_MIN_OCT);

		std::sort(steps.begin(), steps.begin() + numSteps, [](const Step& a, const Step& b) { return a.pitch < b.pitch; });
		const int equavePrime = vsworld::ignoredPrimeForTenneyMetric(getTenneyMetric());
		for (int i = 0; i < numSteps; i++) {
			mAxisStepExp[i].fill(0);
			int num = 0, den = 0;
			if (steps[i].monzo) {
				fillPrimeExpArray(steps[i].monzo, mAxisStepExp[i]);
				const std::string ratio = vsworld::formatMonzoRatioEquave(mUniquePrimes.data(), mAxisStepExp[i].data(), mNumPrimes, equavePrime, steps[i].pitch);
				if (std::sscanf(ratio.c_str(), "%d/%d", &num, &den) != 2) num = den = 0;
			}
			mAxisStepPitch[i].store(steps[i].pitch, std::memory_order_relaxed);
			mAxisStepNum[i].store(num, std::memory_order_relaxed);
			mAxisStepDen[i].store(den, std::memory_order_relaxed);
		}
		mNumAxisKeys.store(n, std::memory_order_relaxed);
		mNumAxisSteps.store(numSteps, std::memory_order_relaxed);
		mAxisEquaveOct.store(eqOct, std::memory_order_relaxed);
		mMirrorAxis = nearestAxisStep(mAxisPitch);
	}

	// The axis turns while notes are held: every voice slides along with its own note, nothing is dealt out again.
	// A voice that got too far away from its key continues an equave lower or higher.
	void glideMirror(int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx, double rootV, double eqOct, double delta, int fromStep) {
		const auto& from = mAxisStepExp[fromStep];
		const auto& to = mAxisStepExp[mMirrorAxis];
		for (int i = 0; i < activeCount; i++) {
			const int c = activeIdx[i];
			if (mMirrorTransposes) {
				mPlacedV[c] = mSolvedTargetV[c] + mShiftPitch;
			}
			else if (mMirrorVoicingKey == vsworld::VOICING_INVERSION) {
				mPlacedV[c] = 2.0 * rootV + mAxisPitch - mSolvedTargetV[c];
			}
			else {
				double v = mPlacedV[c] + delta;
				const double away = v - mSolvedTargetV[c];
				if (std::fabs(away) > 0.5 * eqOct + 0.05) v -= eqOct * std::round(away / eqOct);
				mPlacedV[c] = v;
			}
			if (fromStep != mMirrorAxis) {
				for (int p = 0; p < mNumPrimes; p++) mPlacedExps[c][p] = static_cast<int16_t>(mPlacedExps[c][p] + to[p] - from[p]);
			}
		}
		mTelemetryStale = true;
	}

	// The Mirror button was switched off: notes that are only ringing out go back as well, and with them V-Root
	void unmirrorReleased(int channels, uint16_t activeMask, double eqOct) {
		for (int c = 0; c < channels; c++) {
			if ((activeMask >> c) & 1u) continue;
			mPlacedV[c] = mSolvedTargetV[c];
			mPlacedExps[c] = mSolvedPrimeExps[c];
			mMirrorSource[c] = static_cast<double>(mVinSnapAnchor[c]);
		}
		if (activeMask == 0 && mRootVoiceCount > 0) {
			std::array<float, PORT_MAX_CHANNELS> volts{};
			std::array<const int16_t*, PORT_MAX_CHANNELS> exps{};
			for (int i = 0; i < mRootVoiceCount; i++) {
				volts[i] = static_cast<float>(mSolvedTargetV[mRootVoices[i]]);
				exps[i] = mSolvedPrimeExps[mRootVoices[i]].data();
			}
			mLiveVRootVolts = vsworld::computeVirtualChordRoot(mRootVoiceCount, volts.data(), exps.data(), mUniqueLog2.data(), mNumPrimes, eqOct);
		}
	}

	// A new chord or a new lowest note: everything beats against that one. Afterwards it stays the reference,
	// letting go of it must not move the notes that are still held.
	void findBeatReference(int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx) {
		if (activeCount <= 0) return;
		int ref = activeIdx[0];
		for (int i = 1; i < activeCount; i++) {
			if (mPlacedV[activeIdx[i]] < mPlacedV[ref]) ref = activeIdx[i];
		}
		mBeatRefV = mPlacedV[ref];
		mBeatRefExp = mPlacedExps[ref];
	}

	void updateBeatOffsets(int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx) {
		if (mBeatHz <= 0.f) {
			mBeatOct.fill(0.0);
			return;
		}
		const int equavePrime = vsworld::ignoredPrimeForTenneyMetric(getTenneyMetric());
		for (int i = 0; i < activeCount; i++) { // Release tails keep beating
			const int c = activeIdx[i];
			const double diffV = mPlacedV[c] - mBeatRefV;
			std::array<int, MAX_UNIQUE_PRIMES> diff{};
			for (int p = 0; p < mNumPrimes; p++) diff[p] = static_cast<int>(mPlacedExps[c][p]) - static_cast<int>(mBeatRefExp[p]);
			mBeatOct[c] = (std::fabs(diffV) < 1e-6) ? 0.0 : vsworld::autotunerBeatOffsetOct(static_cast<double>(mBeatHz), mPlacedV[c], diffV,
				mUniquePrimes.data(), diff.data(), mNumPrimes, equavePrime);
		}
	}

	void publishMirrorAngles(int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx, double rootV) {
		for (int i = 0; i < activeCount; i++) {
			const int c = activeIdx[i];
			mAnglesPlayed[i].store(mCachedHarmonic[c], std::memory_order_relaxed);
			mAnglesUsed[i].store(static_cast<float>(mPlacedV[c] - rootV), std::memory_order_relaxed);
		}
		mAnglesUsedCount.store(activeCount, std::memory_order_release);
		mAnglesPlayedCount.store(activeCount, std::memory_order_release);
	}

	int singleMirrorPrime() const { // Index into mUniquePrimes, -1 = all primes
		const int numAlone = mNumMirrorPrimes.load(std::memory_order_relaxed);
		if (mMirrorPrimeIdx <= 0 || numAlone <= 0) return -1;
		const int prime = mMirrorPrimes[std::min(mMirrorPrimeIdx, numAlone) - 1].load(std::memory_order_relaxed);
		int idx = -1;
		for (int p = 0; p < mNumPrimes; p++) {
			if (mUniquePrimes[p] == prime) idx = p;
		}
		return idx;
	}

	// All notes move by the same interval, from the root to the note the axis points at. With a single prime only its share of it.
	void transposeNotes(int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx, double rootV, double eqOct) {
		const auto& axisExp = mAxisStepExp[mMirrorAxis];
		const int onlyPrime = singleMirrorPrime();
		double shift = mShiftPitch;
		if (onlyPrime >= 0) {
			shift = axisExp[onlyPrime] * std::log2(static_cast<double>(mUniquePrimes[onlyPrime]));
			shift -= eqOct * std::floor(shift / eqOct + 1e-9);
		}
		for (int i = 0; i < activeCount; i++) {
			const int c = activeIdx[i];
			mPlacedV[c] = mSolvedTargetV[c] + shift;
			mPlacedExps[c] = mSolvedPrimeExps[c];
			for (int p = 0; p < mNumPrimes; p++) {
				if (onlyPrime < 0 || p == onlyPrime) mPlacedExps[c][p] = static_cast<int16_t>(mPlacedExps[c][p] + axisExp[p]);
			}
			mMirrorSource[c] = static_cast<double>(mVinSnapAnchor[c]);
		}
		mUiAxisSum.store(static_cast<float>(mAxisPitch), std::memory_order_relaxed);
		publishMirrorAngles(activeCount, activeIdx, rootV);
	}

	// Reflects the tuned chord. A reflection turns the monzo around: exponents e become a - e, where a is the sum of the two
	// notes that swap places. The result is exactly as pure as the original, even where it leaves the table.
	void placeNotes(int activeCount, const std::array<int, PORT_MAX_CHANNELS>& activeIdx, double rootV, double eqOct, bool fresh) {
		if (!mMirrorOn) {
			for (int i = 0; i < activeCount; i++) {
				const int c = activeIdx[i];
				mPlacedV[c] = mSolvedTargetV[c];
				mPlacedExps[c] = mSolvedPrimeExps[c];
				mMirrorSource[c] = static_cast<double>(mVinSnapAnchor[c]);
				mAnglesUsed[i].store(mCachedHarmonic[c], std::memory_order_relaxed);
			}
			mAnglesUsedCount.store(activeCount, std::memory_order_release);
			mAnglesPlayedCount.store(0, std::memory_order_release);
			return;
		}
		if (activeCount <= 0) return;
		if (mMirrorTransposes) {
			transposeNotes(activeCount, activeIdx, rootV, eqOct);
			return;
		}

		// 1. Pitch classes of the chord, bass first
		std::array<int, PORT_MAX_CHANNELS> byPitch = activeIdx;
		std::sort(byPitch.begin(), byPitch.begin() + activeCount, [&](int a, int b) { return mVinSnapAnchor[a] < mVinSnapAnchor[b]; });
		std::array<int, PORT_MAX_CHANNELS> classVoice{}, classOf{}, semis{};
		int classes = 0;
		auto findClass = [&](double key) {
			for (int k = 0; k < classes; k++) {
				const double d = key - static_cast<double>(mVinSnapAnchor[classVoice[k]]);
				if (std::fabs(d - eqOct * std::round(d / eqOct)) <= 1.0 / 1200.0) return k;
			}
			return -1;
		};
		for (int i = 0; i < activeCount; i++) {
			const int c = byPitch[i];
			int k = findClass(static_cast<double>(mVinSnapAnchor[c]));
			if (k < 0) {
				k = classes++;
				classVoice[k] = c;
				semis[k] = static_cast<int>(std::round(mVinSnapAnchor[c] * 12.f));
			}
			classOf[c] = k;
		}

		// 2. Axis: sum of the two notes that swap places, relative to the root
		double axisPitch = 0.0;
		std::array<int, MAX_UNIQUE_PRIMES> axisExp{};
		bool triad = false;
		if (mMirrorFollowKey != vsworld::FOLLOW_OFF) {
			int a = 0, b = 0;
			if (vsworld::findTriadAxis(mMirrorFollowKey, classes, semis.data(), a, b)) {
				const int va = classVoice[a], vb = classVoice[b];
				mTriadAxisPitch = mSolvedTargetV[va] + mSolvedTargetV[vb] - 2.0 * rootV;
				for (int p = 0; p < mNumPrimes; p++) mTriadAxisExp[p] = mSolvedPrimeExps[va][p] + mSolvedPrimeExps[vb][p];
				mHasTriadAxis = true;
			}
			// Single notes keep using the axis of the last triad
			if (mHasTriadAxis) {
				triad = true;
				axisPitch = mTriadAxisPitch;
				axisExp = mTriadAxisExp;
			}
		}
		if (!triad) {
			axisPitch = mAxisPitch;
			for (int p = 0; p < mNumPrimes; p++) axisExp[p] = mAxisStepExp[mMirrorAxis][p];
		}

		mUiAxisSum.store(static_cast<float>(axisPitch), std::memory_order_relaxed);

		// 3. Reflect every class
		const int onlyPrime = singleMirrorPrime();
		std::array<double, PORT_MAX_CHANNELS> mirrored{};
		std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS> mirroredExp{};
		for (int k = 0; k < classes; k++) {
			const int c = classVoice[k];
			mirroredExp[k] = mSolvedPrimeExps[c];
			if (onlyPrime >= 0) {
				const int e = mSolvedPrimeExps[c][onlyPrime];
				mirroredExp[k][onlyPrime] = static_cast<int16_t>(axisExp[onlyPrime] - e);
				mirrored[k] = mSolvedTargetV[c] + (axisExp[onlyPrime] - 2 * e) * std::log2(static_cast<double>(mUniquePrimes[onlyPrime]));
			}
			else {
				for (int p = 0; p < mNumPrimes; p++) mirroredExp[k][p] = static_cast<int16_t>(axisExp[p] - mSolvedPrimeExps[c][p]);
				mirrored[k] = 2.0 * rootV + axisPitch - mSolvedTargetV[c];
			}
		}

		// 4. Which reflection does which voice play?
		std::array<int, PORT_MAX_CHANNELS> plays{};
		for (int k = 0; k < classes; k++) plays[k] = k;
		if (mMirrorVoicingKey == vsworld::VOICING_CHORD && classes > 1) {
			// Notes that already sounded for a while keep what they play, the rest is dealt out freely
			std::array<int, PORT_MAX_CHANNELS> fixedTo{}, freeFrom{}, freeTo{}, assigned{};
			std::array<bool, PORT_MAX_CHANNELS> taken{};
			std::array<double, PORT_MAX_CHANNELS> from{}, to{};
			fixedTo.fill(-1);
			if (!fresh) {
				for (int i = 0; i < activeCount; i++) {
					const int c = byPitch[i];
					if (mNoteAge[c] < 0.06f || fixedTo[classOf[c]] >= 0) continue;
					const int k = findClass(mMirrorSource[c]);
					if (k >= 0 && !taken[k]) {
						fixedTo[classOf[c]] = k;
						taken[k] = true;
					}
				}
			}
			int n = 0, nt = 0;
			for (int k = 0; k < classes; k++) {
				if (fixedTo[k] < 0) {
					from[n] = mSolvedTargetV[classVoice[k]];
					from[n] -= eqOct * std::floor(from[n] / eqOct);
					freeFrom[n++] = k;
				}
				if (!taken[k]) {
					to[nt] = mirrored[k] - eqOct * std::floor(mirrored[k] / eqOct);
					freeTo[nt++] = k;
				}
			}
			vsworld::assignMirroredClasses(n, from.data(), to.data(), eqOct, assigned.data());
			for (int i = 0; i < n; i++) fixedTo[freeFrom[i]] = freeTo[assigned[i]];
			plays = fixedTo;
		}

		// 5. Place the notes
		for (int i = 0; i < activeCount; i++) {
			const int c = activeIdx[i];
			const int own = classOf[c];
			const int k = plays[own];
			double v = mirrored[k];
			if (mMirrorVoicingKey == vsworld::VOICING_INVERSION && onlyPrime < 0) {
				v = 2.0 * rootV + axisPitch - mSolvedTargetV[c];
			}
			else {
				v += eqOct * std::round((mSolvedTargetV[c] - v) / eqOct);
				// About half an equave away both octaves are equally near: a held note must not flip when the chord moves by a comma
				if (!fresh && mNoteAge[c] >= 0.06f) {
					const double same = v + eqOct * std::round((mPlacedV[c] - v) / eqOct);
					if (std::fabs(same - mSolvedTargetV[c]) < 0.5 * eqOct + 0.05) v = same;
				}
			}
			v = clampD(v, -10.0, 10.0);
			mPlacedV[c] = v;
			mPlacedExps[c] = mirroredExp[k];
			if (mMirrorVoicingKey == vsworld::VOICING_INVERSION && onlyPrime < 0) {
				// Its own reflection: with full primes the same key can be tuned differently in another octave
				for (int p = 0; p < mNumPrimes; p++) mPlacedExps[c][p] = static_cast<int16_t>(axisExp[p] - mSolvedPrimeExps[c][p]);
			}
			mMirrorSource[c] = static_cast<double>(mVinSnapAnchor[classVoice[k]]);
		}
		publishMirrorAngles(activeCount, activeIdx, rootV);
	}

	void updateHarmonicTelemetry(
		int activeCount,
		const std::array<int, PORT_MAX_CHANNELS>& activeIdx,
		const std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS>& activeExps,
		float avgPairHd,
		double eqOct,
		double rootV
	) {
		const int eqPrime = std::max(2, vsworld::autotunerIgnoredPrimeForMetric(getTenneyMetric()));
		if (activeCount <= 0) {
			mUiLiveHd.store(0.f, std::memory_order_relaxed);
			mPendingRatioLine.clear();
			mHudSnapshotDirty = true;
			return;
		}

		// 1. Virtual Chord Root (acoustic fundamental even across inversions!)
		std::array<float, PORT_MAX_CHANNELS> actVolts{};
		std::array<const int16_t*, PORT_MAX_CHANNELS> expPtrs{};
		for (int i = 0; i < activeCount; i++) {
			const int c = activeIdx[i];
			actVolts[i] = static_cast<float>(mPlacedV[c]);
			expPtrs[i] = activeExps[i].data();
		}
		mRootVoices = activeIdx;
		mRootVoiceCount = activeCount;
		mLiveVRootVolts = vsworld::computeVirtualChordRoot(
			activeCount, actVolts.data(), expPtrs.data(), mUniqueLog2.data(), mNumPrimes, eqOct
		);

		// 2. Live Tenney Harmonic Distance
		float hdVal = avgPairHd;
		if (activeCount == 1) {
			float rootT = 0.f;
			for (int p = 0; p < mNumPrimes; p++) {
				rootT += mUniqueLog2[p] * static_cast<float>(std::abs(activeExps[0][p]));
			}
			hdVal = rootT;
		}
		mUiLiveHd.store(hdVal, std::memory_order_relaxed);

		// 3. Exact Ratio HUD line (up to 4 lowest/active voices)
		mPendingRatioLine.clear();
		const int showN = std::min(activeCount, 4);
		// Between two positions of the lattice the mirrored notes have no ratio to the root (among themselves they stay pure)
		const bool offLattice = mMirrorOn && axisStepDistance(mMirrorAxis, mAxisPitch) > 0.05 / 1200.0
			&& !(mMirrorFollowKey != vsworld::FOLLOW_OFF && mHasTriadAxis);
		for (int i = 0; i < showN; i++) {
			const int c = activeIdx[i];
			if (i > 0) mPendingRatioLine += " ";
			if (offLattice) {
				double rel = mPlacedV[c] - rootV;
				rel -= eqOct * std::floor(rel / eqOct);
				mPendingRatioLine += string::f("%.0fc", rel * 1200.0);
				continue;
			}
			mPendingRatioLine += vsworld::formatMonzoRatioEquave(
				mUniquePrimes.data(), activeExps[i].data(), mNumPrimes, eqPrime, mPlacedV[c] - rootV
			);
		}
		mHudSnapshotDirty = true;
	}

	void process(const ProcessArgs& args) override {
		const float dt = args.sampleTime;

		const bool forced = mForceParamCheck.exchange(false, std::memory_order_acquire);
		const bool ctrlTick = forced || mParamDivider.process() || !mCtrlInit;
		if (ctrlTick) {
			mCtrlInit = true;

			if (mPendingClearMask.exchange(false, std::memory_order_acq_rel)) {
				clearMutedAngles();
			}

			// Copy click-mask into audio-thread cache when changed
			if (mMaskDirty.exchange(false, std::memory_order_acq_rel)) {
				std::unique_lock<std::mutex> lock(mDisplayMutex, std::try_to_lock);
				if (lock.owns_lock()) {
					mAudioMutedCount = std::min(static_cast<int>(mMutedAngles.size()), MAX_MUTED_ANGLES);
					for (int i = 0; i < mAudioMutedCount; i++) {
						mAudioMutedAngles[i] = mMutedAngles[i];
					}
					mAudioMaskVer++;
				}
				else {
					mMaskDirty.store(true, std::memory_order_release);
				}
			}

			mHoldOn = (params[HOLD_PARAM].getValue() >= 0.5f);

			updateCurrentParams();
			updateButtonLights();
			lights[MIRROR_LIGHT].setBrightness(mMirrorOn ? 1.f : 0.f);
			// A single prime is always quantized: dimmed light if the button itself is off
			lights[MIRROR_QUANTIZE_LIGHT].setBrightness(params[MIRROR_QUANTIZE_PARAM].getValue() >= 0.5f ? 1.f : mUiMirrorPrime.load(std::memory_order_relaxed) > 0 ? 0.25f : 0.f);

			const int curMetric = getTenneyMetric();
			const bool metricChanged = (curMetric != mLastBuiltTenneyMetric);
			if (forced || metricChanged || mCurrParams != mHistoricParams) {
				mOutOfMemory = false;
			}
			bool paramsValid = checkIfParamsValid();
			if (paramsValid && !mOutOfMemory && (!mScaleBuilt || metricChanged || mCurrParams != mHistoricParams)) {
				if (buildVoltageList(curMetric)) {
					mHistoricParams = mCurrParams;
					mLastBuiltTenneyMetric = curMetric;
					mScaleBuilt = true;
					updateAxisKeys(vsworld::autotunerEquaveOctForMetric(curMetric));
				}
				else {
					mHistoricParams = mCurrParams;
					mLastBuiltTenneyMetric = curMetric;
					mScaleBuilt = false;
					mOutOfMemory = true;
					lights[MONZO_LIGHT].setBrightness(1.f);
				}
			}

			// Non-blocking HUD snapshot flush
			if (mHudSnapshotDirty) {
				std::unique_lock<std::mutex> lock(mDisplayMutex, std::try_to_lock);
				if (lock.owns_lock()) {
					mUiRatioLine = mPendingRatioLine;
					mHudSnapshotDirty = false;
					mUiHudVersion.fetch_add(1, std::memory_order_release);
				}
			}
		}

		const int channels = std::max(1, inputs[VIN_INPUT].getChannels());
		outputs[VOUT_OUTPUT].setChannels(channels);
		const bool trigConnected = outputs[TRIG_OUTPUT].isConnected();
		if (trigConnected) outputs[TRIG_OUTPUT].setChannels(channels);

		const float rootF = inputs[ROOT_INPUT].getVoltage();
		const double rootV = static_cast<double>(rootF);

		// Mirror: the gate flips the button (or a trigger switches it), both CVs act sample-accurately together with the notes
		const bool mirrorTrigMode = mMirrorTrigMode.load(std::memory_order_relaxed);
		const bool mirrorEdge = mMirrorGate.process(rescale(inputs[MIRROR_GATE_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f));
		if (mirrorTrigMode && mirrorEdge) {
			mMirrorButton = params[MIRROR_PARAM].getValue() < 0.5f; // Not by hand, see below
			params[MIRROR_PARAM].setValue(mMirrorButton ? 1.f : 0.f);
		}
		const bool mirrorButton = params[MIRROR_PARAM].getValue() >= 0.5f;
		const bool mirrorOn = mirrorButton != (!mirrorTrigMode && mMirrorGate.isHigh());
		// Gate and trigger switch in time with the music, there the notes that ring out keep their pitch
		const bool switchedOffByHand = mMirrorOn && !mirrorOn && mirrorButton != mMirrorButton;
		mMirrorButton = mirrorButton;
		const int primeIdx = clamp(static_cast<int>(std::round(params[MIRROR_PRIME_PARAM].getValue()
			+ (inputs[MIRROR_PRIME_INPUT].isConnected() ? inputs[MIRROR_PRIME_INPUT].getVoltage() * params[MIRROR_PRIME_CV_PARAM].getValue() : 0.f))), 0, mNumMirrorPrimes.load(std::memory_order_relaxed));
		const int voicing = clamp(static_cast<int>(std::round(params[MIRROR_VOICING_PARAM].getValue())), 0, vsworld::NUM_MIRROR_VOICINGS - 1);
		const bool transpose = transposes();
		const int follow = mirrorFollow();
		// A single prime can only be reflected on the lattice, so its axis always moves in steps
		const bool quantized = params[MIRROR_QUANTIZE_PARAM].getValue() >= 0.5f || primeIdx > 0;
		const float axisCv = inputs[MIRROR_AXIS_INPUT].isConnected()
			? clamp(inputs[MIRROR_AXIS_INPUT].getVoltage(), -10.f, 10.f) * params[MIRROR_AXIS_CV_PARAM].getValue() * 12.f : 0.f;
		const double axisEq = mAxisEquaveOct.load(std::memory_order_relaxed);
		const double axisSemis = params[MIRROR_AXIS_PARAM].getValue() * axisEq + static_cast<double>(axisCv);
		double axisPitch = axisPitchAt(axisSemis);
		int axisStep = nearestAxisStep(axisPitch);
		if (quantized) {
			// A little hysteresis, or noise on the CV would flip between two positions
			if (mMirrorQuantized && axisStep != mMirrorAxis
				&& axisStepDistance(mMirrorAxis, axisPitch) - axisStepDistance(axisStep, axisPitch) < 0.1 * axisStepDistance(mMirrorAxis, mAxisStepPitch[axisStep].load(std::memory_order_relaxed))) {
				axisStep = mMirrorAxis;
			}
			axisPitch = mAxisStepPitch[axisStep].load(std::memory_order_relaxed);
		}
		// A transposition does not wrap around: CV may shift by more than an equave, or down
		double shiftPitch = axisPitch;
		if (transpose) shiftPitch += axisEq * std::round((axisSemis / 12.0 - axisPitch) / axisEq);
		const bool mirrorMoved = (mirrorOn != mMirrorOn) || (mirrorOn && (follow != mMirrorFollowKey || primeIdx != mMirrorPrimeIdx || voicing != mMirrorVoicingKey || transpose != mMirrorTransposes
			|| (follow == vsworld::FOLLOW_OFF && (quantized != mMirrorQuantized || (quantized && (axisStep != mMirrorAxis || (transpose && std::fabs(shiftPitch - mShiftPitch) > 1e-9)))))));
		double axisDelta = axisPitch - mAxisPitch;
		if (transpose) axisDelta = shiftPitch - mShiftPitch;
		else axisDelta -= axisEq * std::round(axisDelta / axisEq);
		const bool axisGlides = mirrorOn && !mirrorMoved && !quantized && follow == vsworld::FOLLOW_OFF && std::fabs(axisDelta) > 1e-9;
		const int prevAxisStep = mMirrorAxis;
		mMirrorOn = mirrorOn;
		if (mirrorMoved || axisGlides || !mirrorOn || quantized || follow != vsworld::FOLLOW_OFF) {
			mMirrorAxis = axisStep;
			mAxisPitch = axisPitch;
			mShiftPitch = shiftPitch;
		}
		mMirrorTransposes = transpose;
		mMirrorQuantized = quantized;
		mMirrorFollowKey = follow;
		mMirrorPrimeIdx = primeIdx;
		mMirrorVoicingKey = voicing;
		if (ctrlTick) {
			mUiMirrorOn.store(mirrorOn, std::memory_order_relaxed);
			mUiMirrorAxis.store(axisStep, std::memory_order_relaxed);
			double cents = (axisPitch - mAxisStepPitch[axisStep].load(std::memory_order_relaxed)) * 1200.0;
			cents -= axisEq * 1200.0 * std::round(cents / (axisEq * 1200.0));
			mUiMirrorAxisCents.store(static_cast<float>(cents), std::memory_order_relaxed);
			// Also without notes, the axis has to turn on the panel
			if (follow == vsworld::FOLLOW_OFF || !mHasTriadAxis) mUiAxisSum.store(static_cast<float>(axisPitch), std::memory_order_relaxed);
			mUiMirrorAxisCv.store(axisCv, std::memory_order_relaxed);
			mUiMirrorPrime.store(primeIdx, std::memory_order_relaxed);
			mUiRootSemi.store(static_cast<int>(std::round(rootF * 12.f)), std::memory_order_relaxed);
		}
		const double eqOct = vsworld::autotunerEquaveOctForMetric(getTenneyMetric());
		const uint64_t scaleVersion = mScaleVersion.load(std::memory_order_relaxed);
		const uint64_t maskVersion = mAudioMaskVer;
		const ProcessMode mode = mActiveMode;

		// Flow in steps with a little hysteresis, so noise on the CV does not solve the chord all the time
		mFlowChordAge += dt;
		const float flow = clamp(params[FLOW_PARAM].getValue()
			+ (inputs[FLOW_INPUT].isConnected() ? inputs[FLOW_INPUT].getVoltage() * 0.1f * params[FLOW_CV_PARAM].getValue() : 0.f), 0.f, 1.f) * FLOW_STEPS;
		bool flowMoved = std::fabs(flow - static_cast<float>(mFlowStep)) > 0.75f;
		if (flowMoved) {
			mFlowStep = static_cast<int>(std::round(flow));
			mUiFlowOn.store(mFlowStep > 0, std::memory_order_relaxed);
		}

		// With Flow a single voice is solved like a chord too: it follows the note before it
		const ChordMode chordMode = (mode == MODE_GUESS && (channels > 1 || mFlowStep > 0)) ? mChordMode : CHORD_OFF;
		const int modeKey = static_cast<int>(mode) + (static_cast<int>(chordMode) * 16);
		const double modeParam = (mode == MODE_GUESS) ? mGuessBoundsOct
			: (mode == MODE_REMAP) ? mRemapKeysPerOct
			: 0.0;

		const bool globalDirty = mForceResolve
			|| (scaleVersion != mCachedScaleVersion)
			|| (maskVersion != mCachedMaskVer)
			|| (modeKey != mCachedMode)
			|| (modeParam != mCachedModeParam)
			|| (rootF != mCachedRoot);

		const bool gateConnected = inputs[GATE_INPUT].isConnected();
		uint16_t activeMask = 0;
		std::array<int, PORT_MAX_CHANNELS> activeIdx{};
		std::array<bool, PORT_MAX_CHANNELS> gateRose{};
		int activeCount = 0;
		bool anyGateRose = false;
		for (int c = 0; c < channels; c++) {
			const bool gHigh = !gateConnected || (inputs[GATE_INPUT].getPolyVoltage(c) >= 0.5f);
			gateRose[c] = gateConnected && gHigh && !mPrevGateHigh[c];
			if (gateRose[c]) anyGateRose = true;
			mPrevGateHigh[c] = gHigh;
			if (gHigh) {
				activeMask |= static_cast<uint16_t>(1u << c);
				activeIdx[activeCount++] = c;
			}
		}

		const bool maskChanged = (gateConnected != mCachedGateConnected)
			|| (activeMask != mCachedActiveMask)
			|| (channels != mCachedChannels);

		// Tell new notes from pitch-bend. mVinSnapAnchor is the played key of every voice, mBendOct what was bent since.
		// With a gate, continuous movement of a held note is a bend and passes through; without one it is quantized.
		constexpr float JUMP_OCT = 25.f / 1200.f;       // Larger steps within one sample are a new key
		constexpr float MAX_BEND_OCT = 220.f / 1200.f;  // Pitch wheel (2 semitones) and a bit
		constexpr float LANDED_OCT = 75.f / 1200.f;     // A bend that rests this far away has reached another key
		std::array<bool, PORT_MAX_CHANNELS> resnap{};
		bool anyNewNote = false;
		for (int c = 0; c < channels; c++) {
			const float vin = inputs[VIN_INPUT].getPolyVoltage(c);
			const uint16_t bit = static_cast<uint16_t>(1u << c);
			const bool active = (activeMask & bit) != 0;
			const bool jump = std::fabs(vin - mPrevVin[c]) > JUMP_OCT;
			bool snap = !mChannelValid[c] || gateRose[c];
			if (!snap && !mHoldOn) {
				if (active && !(mCachedActiveMask & bit)) snap = true;
				else if (!gateConnected) snap = (vin != mCachedVin[c]);
				else if (active) {
					const float bend = vin - mVinSnapAnchor[c];
					mBendStillSec[c] = (vin == mPrevVin[c]) ? mBendStillSec[c] + dt : 0.f;
					if (jump || std::fabs(bend) > MAX_BEND_OCT || (std::fabs(bend) > LANDED_OCT && mBendStillSec[c] > 0.03f)) snap = true;
					else mBendOct[c] = static_cast<double>(bend);
				}
				else {
					// Release tail: the wheel still bends it, but a new pitch waiting for its gate does not
					if (jump) mBendFrozen[c] = true;
					if (!mBendFrozen[c]) mBendOct[c] = static_cast<double>(vin - mVinSnapAnchor[c]);
				}
			}
			mNoteAge[c] += dt;
			if (snap) {
				mVinSnapAnchor[c] = vin;
				mCachedVin[c] = vin;
				mBendOct[c] = 0.0;
				mBendFrozen[c] = false;
				mBendStillSec[c] = 0.f;
				mNoteAge[c] = 0.f;
				anyNewNote |= active;
			}
			resnap[c] = snap;
			// While held, keep the last live value: a key that changed meanwhile is a jump when Hold is released
			if (!mHoldOn || snap) mPrevVin[c] = vin;
		}
		const std::array<float, PORT_MAX_CHANNELS>& keys = mVinSnapAnchor;

		const bool flowResetIn = mFlowResetIn.process(rescale(inputs[FLOW_RESET_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f));
		const bool flowResetButton = mFlowResetButton.process(params[FLOW_RESET_PARAM].getValue() >= 0.5f);
		if (flowResetIn || flowResetButton) {
			flowMoved |= resetFlow(anyNewNote, activeCount, activeIdx);
			lights[FLOW_RESET_LIGHT].setBrightness(1.f);
		}
		else if (ctrlTick) {
			lights[FLOW_RESET_LIGHT].setBrightnessSmooth(params[FLOW_RESET_PARAM].getValue(), dt * PARAM_CHECK_DIV, 10.f);
		}

		bool solvedNow = false;
		float solvedAvgHd = 0.f;
		std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS> activeExps{};

		if (chordMode != CHORD_OFF) {
			bool anyActiveChanged = globalDirty || (mHoldOn ? (gateConnected && anyGateRose) : maskChanged);
			for (int c = 0; c < channels; c++) {
				const bool active = ((activeMask >> c) & 1u) != 0;
				if (!active && !mChannelValid[c]) {
					const Monzo* m = findClosestMonzoGuess(static_cast<double>(keys[c]) - rootV, mGuessBoundsOct, eqOct);
					const double h = m ? m->pitch : (static_cast<double>(keys[c]) - rootV);
					mCachedHarmonic[c] = static_cast<float>(h);
					mSolvedTargetV[c] = clampD(rootV + h, -10.0, 10.0);
					mPlacedV[c] = mSolvedTargetV[c];
					mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
					mChannelValid[c] = true;
				}
				if (active && resnap[c]) {
					anyActiveChanged = true;
				}
			}

			anyActiveChanged |= flowMoved;

			if (anyActiveChanged) {
				const bool onlyReleased = !anyNewNote && !globalDirty && !flowMoved && maskChanged;
				beginFlow(anyNewNote, onlyReleased, activeCount, activeIdx, rootV, eqOct, scaleVersion);

				if (activeCount >= 2) {
					std::array<double, PORT_MAX_CHANNELS> activeTargets{};
					std::array<double, PORT_MAX_CHANNELS> activeHarmonics{};
					for (int i = 0; i < activeCount; i++) {
						activeTargets[i] = static_cast<double>(keys[activeIdx[i]]) - rootV;
					}
					solveChordByClass(activeCount, activeTargets.data(), mGuessBoundsOct, chordMode == CHORD_WITH_ROOT, eqOct,
						activeHarmonics.data(), activeExps, solvedAvgHd);

					for (int i = 0; i < activeCount; i++) {
						const int c = activeIdx[i];
						const float hF = static_cast<float>(activeHarmonics[i]);
						mCachedHarmonic[c] = hF;
						mSolvedTargetV[c] = clampD(rootV + activeHarmonics[i], -10.0, 10.0);
						mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
						mChannelValid[c] = true;
						mSolvedPrimeExps[c] = activeExps[i];
						mAnglesUsed[i].store(hF, std::memory_order_relaxed);
					}
				}
				else if (activeCount == 1) {
					const int c = activeIdx[0];
					double h = static_cast<double>(keys[c]) - rootV;
					if (mFlowWeight > 0.f) {
						const double target = h;
						solveChordGuess(1, &target, mGuessBoundsOct, true, eqOct, &h, activeExps, solvedAvgHd);
					}
					else {
						const Monzo* m = findClosestMonzoGuess(h, mGuessBoundsOct, eqOct);
						if (m) h = m->pitch;
						fillPrimeExpArray(m, activeExps[0]);
					}
					const float hF = static_cast<float>(h);
					mCachedHarmonic[c] = hF;
					mSolvedTargetV[c] = clampD(rootV + h, -10.0, 10.0);
					mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
					mChannelValid[c] = true;
					mSolvedPrimeExps[c] = activeExps[0];
					mAnglesUsed[0].store(hF, std::memory_order_relaxed);
				}

				endFlow(onlyReleased, activeCount, activeIdx, eqOct);
				mAnglesUsedCount.store(activeCount, std::memory_order_release);
				solvedNow = true;
			}
		}
		else {
			const int maxIdx = static_cast<int>(mVoltageList.size()) - 1;
			bool anySolved = globalDirty || maskChanged;

			for (int c = 0; c < channels; c++) {
				const float vinF = keys[c];
				const bool active = ((activeMask >> c) & 1u) != 0;
				if (!active && mChannelValid[c]) continue;
				if (!globalDirty && c < mCachedChannels && !resnap[c]) continue;

				const double currVoltage = static_cast<double>(vinF);
				const Monzo* chosenM = nullptr;
				double harmonicVoltage = 0.0;
				if (mode == MODE_REMAP) {
					if (maxIdx >= 0) {
						int step = static_cast<int>(std::round(mRemapKeysPerOct * (currVoltage - rootV)));
						int idx = clamp(step + mVoltageListZeroIdx, 0, maxIdx);
						chosenM = &mVoltageList[idx];
						harmonicVoltage = chosenM->pitch;
					}
				}
				else if (mode == MODE_GUESS) {
					chosenM = findClosestMonzoGuess(currVoltage - rootV, mGuessBoundsOct, eqOct);
					harmonicVoltage = chosenM ? chosenM->pitch : (currVoltage - rootV);
				}
				else {
					chosenM = findClosestMonzoInSorted(currVoltage - rootV, eqOct);
					harmonicVoltage = chosenM ? chosenM->pitch : (currVoltage - rootV);
				}

				const float hF = static_cast<float>(harmonicVoltage);
				mCachedHarmonic[c] = hF;
				mSolvedTargetV[c] = clampD(rootV + harmonicVoltage, -10.0, 10.0);
				mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
				if (!active) mPlacedV[c] = mSolvedTargetV[c];
				mChannelValid[c] = true;
				fillPrimeExpArray(chosenM, mSolvedPrimeExps[c]);
				anySolved = true;
			}

			if (anySolved) {
				for (int i = 0; i < activeCount; i++) {
					const int c = activeIdx[i];
					mAnglesUsed[i].store(mCachedHarmonic[c], std::memory_order_relaxed);
					activeExps[i] = mSolvedPrimeExps[c];
				}
				mAnglesUsedCount.store(activeCount, std::memory_order_release);
				// Compute pairwise average HD for telemetry even in solo/remap mode
				float pSum = 0.f;
				int pCnt = 0;
				for (int i = 0; i < activeCount; i++) {
					for (int j = i + 1; j < activeCount; j++) {
						float d = 0.f;
						for (int p = 0; p < mNumPrimes; p++) {
							d += mUniqueLog2[p] * static_cast<float>(std::abs(static_cast<int>(activeExps[i][p]) - static_cast<int>(activeExps[j][p])));
						}
						pSum += d;
						pCnt++;
					}
				}
				solvedAvgHd = (pCnt > 0) ? (pSum / static_cast<float>(pCnt)) : 0.f;
				solvedNow = true;
			}
		}

		// Beat rate from the fader and CV, or from a clock
		bool beatMoved = false;
		const bool beatClock = beatIsClocked();
		if (beatClock) {
			mBeatClockElapsed += dt;
			if (mBeatClockIn.process(rescale(inputs[BEAT_CLOCK_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
				if (mBeatClockElapsed < 16.0) mBeatClockPeriod = mBeatClockElapsed;
				mBeatClockElapsed = 0.0;
			}
		}
		else {
			mBeatClockPeriod = 0.0;
			mBeatClockElapsed = 1e9;
		}
		if (ctrlTick) {
			float hz = 0.f;
			const float cvOct = inputs[BEAT_INPUT].isConnected() ? inputs[BEAT_INPUT].getVoltage() * params[BEAT_CV_PARAM].getValue() : 0.f;
			if (!beatClock) {
				hz = vsworld::autotunerBeatHz(clamp(params[BEAT_PARAM].getValue() + cvOct / vsworld::AUTOTUNER_BEAT_OCTAVES, 0.f, 1.f));
			}
			else {
				const int ratio = vsworld::autotunerBeatRatioIndex(params[BEAT_PARAM].getValue(), cvOct);
				mUiBeatRatio.store(ratio, std::memory_order_relaxed);
				if (mBeatClockPeriod > 1e-3) hz = std::min(30.f, static_cast<float>(vsworld::getAutotunerBeatRatios()[ratio].perClock / mBeatClockPeriod));
			}
			beatMoved = (hz != mBeatHz);
			mBeatHz = hz;
			mUiBeatHz.store(hz, std::memory_order_relaxed);
		}

		if (switchedOffByHand) unmirrorReleased(channels, activeMask, eqOct);
		if (solvedNow || mirrorMoved) {
			if (solvedNow) mLastAvgPairHd = solvedAvgHd;
			// Releasing a note must not move the mirrored notes that are still held
			const bool onlyReleased = solvedNow && !mirrorMoved && !globalDirty && !flowMoved && !anyNewNote && (activeMask & ~mCachedActiveMask) == 0;
			if (mMirrorOn && onlyReleased && !mMirrorTransposes) {
				if (axisGlides) glideMirror(activeCount, activeIdx, rootV, eqOct, axisDelta, prevAxisStep);
				publishMirrorAngles(activeCount, activeIdx, rootV);
			}
			else {
				// A new chord (every note new) or an axis that moved by a step deals the voices out from scratch
				bool allNew = true;
				for (int i = 0; i < activeCount; i++) allNew = allNew && mNoteAge[activeIdx[i]] < 0.06f;
				placeNotes(activeCount, activeIdx, rootV, eqOct, mirrorMoved || globalDirty || allNew);
			}
			if (!onlyReleased) {
				findBeatReference(activeCount, activeIdx);
				beatMoved = true;
			}
			for (int i = 0; i < activeCount; i++) activeExps[i] = mPlacedExps[activeIdx[i]];
			// All intervals survive a reflection, so the average distance does too
			updateHarmonicTelemetry(activeCount, activeIdx, activeExps, mLastAvgPairHd, eqOct, rootV);
			mTelemetryStale = false;
		}
		else if (axisGlides) {
			glideMirror(activeCount, activeIdx, rootV, eqOct, axisDelta, prevAxisStep);
		}
		if (solvedNow || mirrorMoved || axisGlides) {
			for (int i = 0; i < activeCount; i++) {
				const int c = activeIdx[i];
				const double pitch = mPlacedV[c] - rootV;
				// Sliding along with the axis is not a new ratio
				if ((solvedNow || mirrorMoved) && std::fabs(pitch - mTrigPitch[c]) > 2.0 / 1200.0) mTrigPulses[c].trigger(0.010f);
				mTrigPitch[c] = pitch;
			}
		}
		mBeatStale |= axisGlides;
		if (mBeatStale && ctrlTick) {
			// The whole chord slides, its lowest note with it
			mBeatStale = false;
			findBeatReference(activeCount, activeIdx);
			beatMoved = true;
		}
		if (beatMoved) updateBeatOffsets(activeCount, activeIdx);
		if (mTelemetryStale && ctrlTick) {
			mTelemetryStale = false;
			if (activeCount > 0) {
				publishMirrorAngles(activeCount, activeIdx, rootV);
				for (int i = 0; i < activeCount; i++) activeExps[i] = mPlacedExps[activeIdx[i]];
				updateHarmonicTelemetry(activeCount, activeIdx, activeExps, mLastAvgPairHd, eqOct, rootV);
			}
		}
		if (solvedNow) {
			mForceResolve = false;
			mCachedScaleVersion = scaleVersion;
			mCachedMaskVer = maskVersion;
			mCachedMode = modeKey;
			mCachedModeParam = modeParam;
			mCachedRoot = rootF;
			mCachedChannels = channels;
			mCachedActiveMask = activeMask;
			mCachedGateConnected = gateConnected;
		}

		// Output stage (48 kHz, ZERO std::exp / std::pow!):
		// Tuned and mirrored pitch -> beat offset -> pitch-bend on top -> outputs
		for (int c = 0; c < channels; c++) {
			if (resnap[c] && !((activeMask >> c) & 1u)) mBeatOct[c] = 0.0;
			mOutV[c] = clampD(mPlacedV[c] + mBeatOct[c] + mBendOct[c], -10.0, 10.0);

			const float outF = static_cast<float>(mOutV[c]);
			outputs[VOUT_OUTPUT].setVoltage(outF, c);
			if (trigConnected) outputs[TRIG_OUTPUT].setVoltage(mTrigPulses[c].process(dt) ? 10.f : 0.f, c);
		}

		outputs[VROOT_OUTPUT].setVoltage(mLiveVRootVolts);

		publishExpanderMessage(rootF, gateConnected, activeMask, channels);
	}
};

namespace {

inline double tuningFractionalPart(double value) {
	return value - std::floor(value);
}

// Position (0..1 turn) of a pitch on the tuning circle, which spans one equave (2:1, 3:1, ...)
inline float tuningCircleTurn(float pitchOct, float equaveOct, bool freqSpace) {
	const float frac = static_cast<float>(tuningFractionalPart(static_cast<double>(pitchOct) / equaveOct));
	return freqSpace ? ((std::exp2(frac * equaveOct) - 1.f) / (std::exp2(equaveOct) - 1.f)) : frac;
}

inline NVGcolor tuningHsvToRgb(float h, float s, float v) {
	float r = 0.f, g = 0.f, b = 0.f;

	int i = static_cast<int>(h * 6);
	float f = h * 6 - i;
	float p = v * (1 - s);
	float q = v * (1 - f * s);
	float t = v * (1 - (1 - f) * s);

	switch (i % 6) {
		case 0: r = v, g = t, b = p; break;
		case 1: r = q, g = v, b = p; break;
		case 2: r = p, g = v, b = t; break;
		case 3: r = p, g = q, b = v; break;
		case 4: r = t, g = p, b = v; break;
		case 5: r = v, g = p, b = q; break;
	}

	return nvgRGBAf(r, g, b, 1.0f);
}

} // namespace

struct LightFramebufferWidget : FramebufferWidget {
	void draw(const DrawArgs& args) override {
		// Rendered on self-lit layer 1 instead of layer 0
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			FramebufferWidget::draw(args);
		}
	}
};

struct TuningCircleBezel : Widget {
	bool mIsDark = true;

	void draw(const DrawArgs& args) override {
		const float w = box.size.x;
		const float h = box.size.y;
		const float outerR = mm2px(2.6f);
		const float inset = mm2px(1.0f);
		const float innerR = mm2px(1.9f);

		// Outer recessed bezel body
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0.5f, 0.5f, w - 1.f, h - 1.f, outerR);
		NVGpaint bezelGrad = mIsDark
			? nvgLinearGradient(args.vg, 0.f, 0.f, 0.f, h, nvgRGB(32, 16, 46), nvgRGB(14, 6, 22))
			: nvgLinearGradient(args.vg, 0.f, 0.f, 0.f, h, nvgRGB(42, 44, 52), nvgRGB(18, 20, 26));
		nvgFillPaint(args.vg, bezelGrad);
		nvgFill(args.vg);

		// Outer rim accent
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0.5f, 0.5f, w - 1.f, h - 1.f, outerR);
		nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(170, 0, 255, 165) : nvgRGBA(0, 0, 0, 220));
		nvgStrokeWidth(args.vg, 1.0f);
		nvgStroke(args.vg);

		// Recessed OLED glass background
		const float gx = inset;
		const float gy = inset;
		const float gw = w - 2.f * inset;
		const float gh = h - 2.f * inset;

		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, gx, gy, gw, gh, innerR);
		NVGpaint screenGrad = mIsDark
			? nvgRadialGradient(args.vg, w * 0.5f, h * 0.48f, mm2px(2.f), w * 0.65f,
				nvgRGB(22, 9, 36), nvgRGB(6, 0, 11))
			: nvgRadialGradient(args.vg, w * 0.5f, h * 0.48f, mm2px(2.f), w * 0.65f,
				nvgRGB(26, 29, 38), nvgRGB(10, 11, 16));
		nvgFillPaint(args.vg, screenGrad);
		nvgFill(args.vg);

		// Subtle inner recessed shadow around screen edges
		nvgSave(args.vg);
		nvgIntersectScissor(args.vg, gx, gy, gw, gh);

		NVGpaint innerShadow = nvgBoxGradient(args.vg, gx, gy, gw, gh, innerR, mm2px(2.4f),
			nvgRGBA(0, 0, 0, 0), nvgRGBA(0, 0, 0, 175));
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, gx, gy, gw, gh, innerR);
		nvgFillPaint(args.vg, innerShadow);
		nvgFill(args.vg);

		// Subtle top glass sheen reflection
		NVGpaint sheen = nvgLinearGradient(args.vg, gx, gy, gx, gy + gh * 0.38f,
			nvgRGBA(255, 255, 255, 16), nvgRGBA(255, 255, 255, 0));
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, gx, gy, gw, gh * 0.42f, innerR);
		nvgFillPaint(args.vg, sheen);
		nvgFill(args.vg);

		nvgRestore(args.vg);

		// Subtle inner screen hairline border
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, gx + 0.5f, gy + 0.5f, gw - 1.f, gh - 1.f, innerR);
		nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(185, 110, 255, 45) : nvgRGBA(255, 255, 255, 28));
		nvgStrokeWidth(args.vg, 0.75f);
		nvgStroke(args.vg);
	}
};

struct TuningCircleBg : Widget {

	static constexpr float RADIUS_OUTER_MM = 29.5f;
	static constexpr float RADIUS_MIDDLE_MM = 17.5f;
	static constexpr float RADIUS_INNER_MM = 5.4f;
	static constexpr float BUTTON_RADIUS_MM = 2.9f; // Circle / spiral switch in the center

	// Radius of the 3-octave spiral: starts at the edge of the button. The spokes of the top octave
	// reach one turn further than the curve (angle 3) and end on the outer radius of the circle.
	static float spiralRadius(float angle) {
		return mm2px(BUTTON_RADIUS_MM + (RADIUS_OUTER_MM - BUTTON_RADIUS_MM) * (angle + 1.f) * 0.25f);
	}

	std::vector<float> mAngles{
		0.0000f, 0.0768f, 0.0931f, 0.1520f, 0.1699f, 0.2630f,
		0.3219f, 0.4150f, 0.4330f, 0.4919f, 0.5081f, 0.5850f,
		0.6781f, 0.7370f, 0.7549f, 0.8301f, 0.8480f, 0.9069f
	};
	std::vector<float> mAnglesSpiral;
	std::vector<float> mMutedAngles;

	bool mIsDark = true;
	bool mCircleMode = true;
	bool mFreqSpace = false;
	bool mHasModule = false;
	float mEquaveOct = 1.f;

	TuningCircleBg() = default;

	bool isAngleMuted(float a) const {
		constexpr float TOL = 3.5f / 1200.f;
		for (float m : mMutedAngles) {
			float d = std::fabs(a - m);
			if (d <= TOL || std::fabs(d - mEquaveOct) <= TOL) return true;
		}
		return false;
	}

	void draw(const DrawArgs& args) override {
		if (mCircleMode) {
			drawCircle(args);
		} else {
			drawSpiral(args);
		}
		drawHud(args);
	}

	void drawHud(const DrawArgs& args) {
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (!font) {
			return;
		}

		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 9.6f);
		nvgTextLetterSpacing(args.vg, 0.4f);

		NVGcolor hudColor = mIsDark
			? nvgRGBA(205, 170, 255, 180)
			: nvgRGBA(190, 210, 235, 190);
		nvgFillColor(args.vg, hudColor);

		const float padX = mm2px(2.6f);
		const float padTop = mm2px(4.8f);
		const float padBot = box.size.y - mm2px(2.4f);

		// Top-left: Pitch / Freq space indicator
		nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
		nvgText(args.vg, padX, padTop, mFreqSpace ? "FREQ" : "PITCH", nullptr);

		// Bottom-left: 1 OCT / 3 OCT mode indicator
		char spanBuf[16];
		std::snprintf(spanBuf, sizeof(spanBuf), "%s", mCircleMode ? "1 OCT" : "3 OCT");
		if (mCircleMode && mEquaveOct != 1.f) {
			std::snprintf(spanBuf, sizeof(spanBuf), "1x %d:1", static_cast<int>(std::round(std::exp2(mEquaveOct))));
		}
		nvgText(args.vg, padX, padBot, spanBuf, nullptr);

		// Bottom-right: visible (and unmuted) scale steps count
		size_t noteCount = mCircleMode ? mAngles.size() : mAnglesSpiral.size();
		char countBuf[24];
		if (mCircleMode && !mMutedAngles.empty()) {
			size_t activeCnt = 0;
			for (float a : mAngles) {
				if (!isAngleMuted(a)) activeCnt++;
			}
			std::snprintf(countBuf, sizeof(countBuf), "%u/%u", static_cast<unsigned>(activeCnt), static_cast<unsigned>(noteCount));
		}
		else {
			std::snprintf(countBuf, sizeof(countBuf), "%u", static_cast<unsigned>(noteCount));
		}
		nvgTextAlign(args.vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE);
		nvgText(args.vg, box.size.x - padX, padBot, countBuf, nullptr);
	}

	void drawCircle(const DrawArgs& args) {
		const float centerX = box.size.x * 0.5f;
		const float centerY = box.size.y * 0.5f;

		const float rOuter = mm2px(RADIUS_OUTER_MM);
		const float rMiddle = mm2px(RADIUS_MIDDLE_MM);
		const float rInner = mm2px(RADIUS_INNER_MM);

		const NVGcolor gridColor = mIsDark
			? nvgRGBA(190, 145, 255, 52)
			: nvgRGBA(175, 200, 230, 52);

		// Subtle 12-TET reference ticks around outer perimeter
		for (int k = 0; k < 12.f * mEquaveOct - 0.01f; k++) {
			float t = static_cast<float>(k) / 12.f;
			float angleRad = (tuningCircleTurn(t, mEquaveOct, mFreqSpace) - 0.25f) * 2.0f * M_PI;
			float ca = std::cos(angleRad);
			float sa = std::sin(angleRad);
			float tickInner = rOuter + mm2px(0.35f);
			float tickOuter = rOuter + mm2px(k % 3 == 0 ? 1.35f : 0.95f);

			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, centerX + tickInner * ca, centerY + tickInner * sa);
			nvgLineTo(args.vg, centerX + tickOuter * ca, centerY + tickOuter * sa);
			nvgStrokeColor(args.vg, gridColor);
			nvgStrokeWidth(args.vg, 1.0f);
			nvgStroke(args.vg);
		}

		// Faint concentric polar rings
		nvgBeginPath(args.vg);
		nvgCircle(args.vg, centerX, centerY, rOuter);
		nvgStrokeColor(args.vg, gridColor);
		nvgStrokeWidth(args.vg, 0.9f);
		nvgStroke(args.vg);

		// Scale spokes in outer ring (rMiddle -> rOuter); click-masked notes dim softly with coral indicator
		const float spokeR0 = rMiddle + mm2px(0.55f);
		const float spokeR1 = rOuter - mm2px(0.25f);
		const bool drawGlow = mAngles.size() <= 160;

		for (float normalizedAngle : mAngles) {
			const bool muted = isAngleMuted(normalizedAngle);
			float angleRad = (tuningCircleTurn(normalizedAngle, mEquaveOct, mFreqSpace) - 0.25f) * 2.0f * M_PI;

			float ca = std::cos(angleRad);
			float sa = std::sin(angleRad);
			float x1 = centerX + spokeR0 * ca;
			float y1 = centerY + spokeR0 * sa;
			float x2 = centerX + spokeR1 * ca;
			float y2 = centerY + spokeR1 * sa;

			NVGcolor c = tuningHsvToRgb(tuningCircleTurn(normalizedAngle, mEquaveOct, false), 1.f, 1.f);
			if (muted) {
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, x1, y1);
				nvgLineTo(args.vg, x2, y2);
				nvgStrokeColor(args.vg, nvgRGBA(160, 120, 180, 42));
				nvgStrokeWidth(args.vg, 1.05f);
				nvgStroke(args.vg);

				// Small coral ring on outer tip indicating muted scale degree
				nvgBeginPath(args.vg);
				nvgCircle(args.vg, x2, y2, mm2px(0.70f));
				nvgStrokeColor(args.vg, nvgRGBA(255, 95, 130, 195));
				nvgStrokeWidth(args.vg, 0.9f);
				nvgStroke(args.vg);
				continue;
			}

			if (drawGlow) {
				NVGcolor glow = c;
				glow.a = 0.24f;
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, x1, y1);
				nvgLineTo(args.vg, x2, y2);
				nvgStrokeColor(args.vg, glow);
				nvgStrokeWidth(args.vg, 4.0f);
				nvgStroke(args.vg);
			}

			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, x1, y1);
			nvgLineTo(args.vg, x2, y2);
			nvgStrokeColor(args.vg, c);
			nvgStrokeWidth(args.vg, 1.75f);
			nvgStroke(args.vg);
		}

		// Middle separator ring & inner collar around center switch
		nvgBeginPath(args.vg);
		nvgCircle(args.vg, centerX, centerY, rMiddle);
		nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(190, 130, 255, 95) : nvgRGBA(180, 205, 235, 95));
		nvgStrokeWidth(args.vg, 1.25f);
		nvgStroke(args.vg);

		nvgBeginPath(args.vg);
		nvgCircle(args.vg, centerX, centerY, rInner);
		nvgStrokeColor(args.vg, gridColor);
		nvgStrokeWidth(args.vg, 0.9f);
		nvgStroke(args.vg);
	}

	void drawSpiral(const DrawArgs& args) {
		const int numSegments = 120;
		const float x = box.size.x * 0.5f;
		const float y = box.size.y * 0.5f;
		const float angleStep = (2.0f * M_PI * 3.f) / numSegments;

		if (mHasModule) {
			const bool drawGlow = mAnglesSpiral.size() <= 240;
			for (float angle : mAnglesSpiral) {
				if (angle < -1.f || angle > 2.f) {
					continue;
				}
				float angleFrac = tuningFractionalPart(angle);
				if (mFreqSpace) {
					angle = (std::floor(angle) + (std::exp2(angleFrac) - 1.f));
				}
				float radian = angle * 2.0f * M_PI - M_PI * 0.5f;
				float ca = std::cos(radian);
				float sa = std::sin(radian);

				float r1 = spiralRadius(angle);
				float r2 = spiralRadius(angle + 1.f);
				float px = x + r1 * ca;
				float py = y + r1 * sa;
				float lx = x + r2 * ca;
				float ly = y + r2 * sa;

				NVGcolor c = tuningHsvToRgb(angleFrac, 0.9999f, 0.9999f);
				if (drawGlow) {
					NVGcolor glow = c;
					glow.a = 0.22f;
					nvgBeginPath(args.vg);
					nvgMoveTo(args.vg, px, py);
					nvgLineTo(args.vg, lx, ly);
					nvgStrokeColor(args.vg, glow);
					nvgStrokeWidth(args.vg, 3.8f);
					nvgStroke(args.vg);
				}

				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, px, py);
				nvgLineTo(args.vg, lx, ly);
				nvgStrokeColor(args.vg, c);
				nvgStrokeWidth(args.vg, 1.75f);
				nvgStroke(args.vg);
			}
		}

		// Spiral guide curve
		nvgBeginPath(args.vg);
		float prevX = x;
		float prevY = y - spiralRadius(-1.f);

		for (int i = 1; i <= numSegments; ++i) {
			float angle = i * angleStep - 0.5f * M_PI;
			float radius = spiralRadius(3.f * i / static_cast<float>(numSegments) - 1.f);
			float px = x + radius * std::cos(angle);
			float py = y + radius * std::sin(angle);

			float cx = (prevX + px) * 0.5f;
			float cy = (prevY + py) * 0.5f;

			if (i == 1) {
				nvgMoveTo(args.vg, prevX, prevY);
			}

			nvgQuadTo(args.vg, cx, cy, px, py);
			prevX = px;
			prevY = py;
		}
		nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(190, 130, 255, 105) : nvgRGBA(180, 205, 235, 105));
		nvgStrokeWidth(args.vg, 1.4f);
		nvgStroke(args.vg);
	}
};

struct TuningCircleUsed : Widget {

	// Preview default: exact 5-Limit Major-7th chord (1/1, 5/4, 3/2, 15/8)
	std::array<float, PORT_MAX_CHANNELS> mAnglesUsed{{ 0.0000f, 0.3219f, 0.5850f, 0.9069f }};
	int mAnglesUsedCount = 4;
	// While the mirror is on: the played notes, drawn faintly
	std::array<float, PORT_MAX_CHANNELS> mAnglesPlayed{};
	int mAnglesPlayedCount = 0;
	bool mIsDark = true;
	bool mCircleMode = true;
	bool mFreqSpace = false;
	bool mHasModule = false;
	float mEquaveOct = 1.f;

	TuningCircleUsed() = default;

	void draw(const DrawArgs& args) override {
		if (mCircleMode) {
			drawCircle(args);
		} else {
			drawSpiral(args);
		}
	}

	static void drawPlayed(const DrawArgs& args, float cx, float cy, float angleRad, float r0, float r1) {
		const float ca = std::cos(angleRad);
		const float sa = std::sin(angleRad);
		nvgBeginPath(args.vg);
		nvgMoveTo(args.vg, cx + r0 * ca, cy + r0 * sa);
		nvgLineTo(args.vg, cx + r1 * ca, cy + r1 * sa);
		nvgStrokeColor(args.vg, nvgRGBA(255, 255, 255, 80));
		nvgStrokeWidth(args.vg, 1.1f);
		nvgStroke(args.vg);
		nvgBeginPath(args.vg);
		nvgCircle(args.vg, cx + r1 * ca, cy + r1 * sa, mm2px(0.62f));
		nvgStrokeColor(args.vg, nvgRGBA(255, 255, 255, 120));
		nvgStrokeWidth(args.vg, 0.8f);
		nvgStroke(args.vg);
	}

	void drawCircle(const DrawArgs& args) {
		const float centerX = box.size.x * 0.5f;
		const float centerY = box.size.y * 0.5f;

		const float r0 = mm2px(TuningCircleBg::RADIUS_INNER_MM + 0.5f);
		const float r1 = mm2px(TuningCircleBg::RADIUS_MIDDLE_MM - 0.65f);

		for (int i = 0; i < mAnglesPlayedCount; i++) {
			const float angleRad = (tuningCircleTurn(mAnglesPlayed[i], mEquaveOct, mFreqSpace) - 0.25f) * 2.0f * M_PI;
			drawPlayed(args, centerX, centerY, angleRad, r0, r1);
		}

		for (int i = 0; i < mAnglesUsedCount; i++) {
			float angleRad = (tuningCircleTurn(mAnglesUsed[i], mEquaveOct, mFreqSpace) - 0.25f) * 2.0f * M_PI;

			float ca = std::cos(angleRad);
			float sa = std::sin(angleRad);
			float x1 = centerX + r0 * ca;
			float y1 = centerY + r0 * sa;
			float x2 = centerX + r1 * ca;
			float y2 = centerY + r1 * sa;

			NVGcolor c = tuningHsvToRgb(tuningCircleTurn(mAnglesUsed[i], mEquaveOct, false), 0.9999f, 0.9999f);
			NVGcolor glow = c;
			glow.a = 0.32f;

			// Soft OLED glow
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, x1, y1);
			nvgLineTo(args.vg, x2, y2);
			nvgStrokeColor(args.vg, glow);
			nvgStrokeWidth(args.vg, 5.0f);
			nvgStroke(args.vg);

			// Vivid main beam
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, x1, y1);
			nvgLineTo(args.vg, x2, y2);
			nvgStrokeColor(args.vg, c);
			nvgStrokeWidth(args.vg, 2.0f);
			nvgStroke(args.vg);

			// Crisp inner highlight filament
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, x1, y1);
			nvgLineTo(args.vg, x2, y2);
			nvgStrokeColor(args.vg, nvgRGBA(255, 255, 255, 130));
			nvgStrokeWidth(args.vg, 0.75f);
			nvgStroke(args.vg);

			// Glowing endpoint beacon dot
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, x2, y2, mm2px(0.85f));
			nvgFillColor(args.vg, c);
			nvgFill(args.vg);

			nvgBeginPath(args.vg);
			nvgCircle(args.vg, x2, y2, mm2px(0.38f));
			nvgFillColor(args.vg, nvgRGBA(255, 255, 255, 220));
			nvgFill(args.vg);
		}
	}

	void drawSpiral(const DrawArgs& args) {
		if (!mHasModule || mAnglesUsedCount <= 0) {
			return;
		}

		const float x = box.size.x * 0.5f;
		const float y = box.size.y * 0.5f;

		// Positions on the 3-octave spiral
		auto place = [&](float angle, float& radian, float& r1, float& r2) {
			if (angle < -1.f || angle > 2.f) return false;
			if (mFreqSpace) angle = std::floor(angle) + (std::exp2(static_cast<float>(tuningFractionalPart(angle))) - 1.f);
			radian = angle * 2.0f * M_PI - M_PI * 0.5f;
			r1 = TuningCircleBg::spiralRadius(angle);
			r2 = TuningCircleBg::spiralRadius(angle + 1.f);
			return true;
		};
		for (int i = 0; i < mAnglesPlayedCount; i++) {
			float radian = 0.f, r1 = 0.f, r2 = 0.f;
			if (place(mAnglesPlayed[i], radian, r1, r2)) drawPlayed(args, x, y, radian, r1, r2);
		}

		for (int i = 0; i < mAnglesUsedCount; i++) {
			float angle = mAnglesUsed[i];
			if (angle < -1.f || angle > 2.f) {
				continue;
			}
			float angleFrac = tuningFractionalPart(angle);
			if (mFreqSpace) {
				angle = (std::floor(angle) + (std::exp2(angleFrac) - 1.f));
			}
			float radian = angle * 2.0f * M_PI - M_PI * 0.5f;
			float ca = std::cos(radian);
			float sa = std::sin(radian);

			float r1 = TuningCircleBg::spiralRadius(angle);
			float r2 = TuningCircleBg::spiralRadius(angle + 1.f);
			float px = x + r1 * ca;
			float py = y + r1 * sa;
			float lx = x + r2 * ca;
			float ly = y + r2 * sa;

			// Glow
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, px, py);
			nvgLineTo(args.vg, lx, ly);
			nvgStrokeColor(args.vg, nvgRGBA(255, 255, 255, 95));
			nvgStrokeWidth(args.vg, 4.8f);
			nvgStroke(args.vg);

			// Core white beam
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, px, py);
			nvgLineTo(args.vg, lx, ly);
			nvgStrokeColor(args.vg, nvgRGBA(255, 255, 255, 245));
			nvgStrokeWidth(args.vg, 2.0f);
			nvgStroke(args.vg);

			// Endpoint dot
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, lx, ly, mm2px(0.75f));
			nvgFillColor(args.vg, nvgRGBA(255, 255, 255, 245));
			nvgFill(args.vg);
		}
	}
};

// Lightweight live HUD overlay for Tuning Circle: exact Ratio strip, Live Tenney HD
// Drawn on layer 1 so fast HD updates NEVER dirty the TuningCircle background framebuffer!
struct TuningCircleHudOverlay : Widget {
	bool mIsDark = true;
	float mLiveHd = 3.9f;
	std::string mRatioLine = "1/1 5/4 3/2 15/8";

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1) {
			Widget::drawLayer(args, layer);
			return;
		}
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (!font) return;

		nvgFontFaceId(args.vg, font->handle);
		const float padX = mm2px(2.6f);
		const float padTop = mm2px(4.8f);
		const float padBot = box.size.y - mm2px(2.4f);

		// Top-center/left-next: Live Tenney HD readout (stays well clear of top-right space button!)
		char topBuf[40];
		std::snprintf(topBuf, sizeof(topBuf), "HD:%.1f", mLiveHd);
		nvgFillColor(args.vg, mIsDark ? nvgRGBA(135, 232, 255, 215) : nvgRGBA(160, 225, 255, 225));
		nvgFontSize(args.vg, 8.6f);
		nvgTextLetterSpacing(args.vg, 0.2f);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE);
		nvgText(args.vg, box.size.x * 0.5f, padTop, topBuf, nullptr);

		// Bottom-center: exact live ratios of active chord voices (stays clear of 1 OCT & note count!)
		if (!mRatioLine.empty()) {
			nvgFontSize(args.vg, mRatioLine.size() > 16 ? 7.6f : 8.4f);
			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE);
			nvgFillColor(args.vg, mIsDark ? nvgRGBA(235, 218, 255, 225) : nvgRGBA(220, 238, 255, 230));
			nvgText(args.vg, box.size.x * 0.5f, padBot, mRatioLine.c_str(), nullptr);
		}
		(void)padX;
	}
};

// Mirror axis: two spokes with handles on the rim. Drawn on layer 1, dragging is handled by TuningCircle
struct TuningCircleAxis : Widget {
	static constexpr float HANDLE_RADIUS_MM = 30.6f;
	bool mVisible = false;
	bool mHot = false;
	float mAxisSum = 0.584963f; // Root to its reflection, in octaves
	float mEquaveOct = 1.f;
	bool mFreqSpace = false;
	bool mTransposes = false;

	// The axis lies halfway between two notes that swap places, and again half an equave further.
	// A transposition is a single hand, it points at the note the root is moved to.
	int numEnds() const {
		return mTransposes ? 1 : 2;
	}
	float turn(float sum, int end) const {
		if (mTransposes) return tuningCircleTurn(sum, mEquaveOct, mFreqSpace);
		return tuningCircleTurn(0.5f * sum + (end ? 0.5f * mEquaveOct : 0.f), mEquaveOct, mFreqSpace);
	}
	Vec point(float turnPos, float radiusMm) const {
		const float a = (turnPos - 0.25f) * 2.f * static_cast<float>(M_PI);
		return box.size.mult(0.5f).plus(Vec(std::cos(a), std::sin(a)).mult(mm2px(radiusMm)));
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1 || !mVisible) return;
		for (int end = 0; end < numEnds(); end++) {
			const float t = turn(mAxisSum, end);
			const Vec p0 = point(t, TuningCircleBg::RADIUS_INNER_MM);
			const Vec p1 = point(t, HANDLE_RADIUS_MM);
			for (int pass = 0; pass < 2; pass++) {
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, p0.x, p0.y);
				nvgLineTo(args.vg, p1.x, p1.y);
				nvgStrokeColor(args.vg, pass ? nvgRGBA(255, 214, 110, 235) : nvgRGBA(255, 190, 60, 70));
				nvgStrokeWidth(args.vg, pass ? 1.2f : 4.5f);
				nvgStroke(args.vg);
			}
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, p1.x, p1.y, mm2px(mHot ? 1.55f : 1.25f));
			nvgFillColor(args.vg, nvgRGB(255, 206, 95));
			nvgFill(args.vg);
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, p1.x, p1.y, mm2px(0.5f));
			nvgFillColor(args.vg, nvgRGB(40, 20, 0));
			nvgFill(args.vg);
		}
	}
};

struct TuningCircle : Widget {

	XLimitJIAutotuner* mModule = nullptr;

	FramebufferWidget* mBezelFb = nullptr;
	TuningCircleBezel* mBezelWidget = nullptr;

	LightFramebufferWidget* mBgFb = nullptr;
	TuningCircleBg* mBgWidget = nullptr;

	LightFramebufferWidget* mUsedFb = nullptr;
	TuningCircleUsed* mUsedWidget = nullptr;

	TuningCircleAxis* mAxis = nullptr;
	bool mDraggingAxis = false;
	float mDragStartValue = 0.f;

	TuningCircleHudOverlay* mHudOverlay = nullptr;
	ui::Tooltip* mHoverTip = nullptr;

	bool mInitialized = false;
	bool mLastDark = true;
	bool mLastCircleMode = true;
	bool mLastFreqSpace = false;
	uint64_t mLastScaleVersion = 0;
	uint64_t mLastMaskVersion = 0;
	uint64_t mLastHudVersion = 0;
	std::array<float, PORT_MAX_CHANNELS> mLastUsedAngles{};
	int mLastUsedCount = -1;
	std::array<float, PORT_MAX_CHANNELS> mLastPlayedAngles{};
	int mLastPlayedCount = 0;

	TuningCircle() {
		mBezelFb = new FramebufferWidget;
		mBezelWidget = new TuningCircleBezel;
		mBezelFb->addChild(mBezelWidget);
		addChild(mBezelFb);

		mBgFb = new LightFramebufferWidget;
		mBgWidget = new TuningCircleBg;
		mBgFb->addChild(mBgWidget);
		addChild(mBgFb);

		mUsedFb = new LightFramebufferWidget;
		mUsedWidget = new TuningCircleUsed;
		mUsedFb->addChild(mUsedWidget);
		addChild(mUsedFb);

		mAxis = new TuningCircleAxis;
		addChild(mAxis);

		mHudOverlay = new TuningCircleHudOverlay;
		addChild(mHudOverlay);
	}

	~TuningCircle() override {
		clearTooltip();
	}

	void clearTooltip() {
		if (mHoverTip && APP && APP->scene) {
			APP->scene->removeChild(mHoverTip);
			delete mHoverTip;
		}
		mHoverTip = nullptr;
	}

	void setTooltipText(const std::string& t) {
		if (!settings::tooltips || t.empty() || !APP || !APP->scene) {
			clearTooltip();
			return;
		}
		if (!mHoverTip) {
			mHoverTip = new ui::Tooltip;
			APP->scene->addChild(mHoverTip);
		}
		mHoverTip->text = t;
	}

	bool findNearestSpokeAt(Vec pos, float& outAngle) const {
		if (!mBgWidget || !mBgWidget->mCircleMode || mBgWidget->mAngles.empty()) return false;
		const float cx = box.size.x * 0.5f;
		const float cy = box.size.y * 0.5f;
		const float dx = pos.x - cx;
		const float dy = pos.y - cy;
		const float distMm = std::sqrt(dx * dx + dy * dy) / mm2px(1.f);
		if (distMm < 15.0f || distMm > 31.8f) return false;

		float clickNorm = (std::atan2(dy, dx) / (2.f * static_cast<float>(M_PI))) + 0.25f;
		clickNorm -= std::floor(clickNorm);
		const float eqOct = mBgWidget->mEquaveOct;
		if (mBgWidget->mFreqSpace) {
			clickNorm = std::log2(1.f + clickNorm * (std::exp2(eqOct) - 1.f));
		}
		else {
			clickNorm *= eqOct;
		}

		float bestA = -1.f;
		float bestD = 0.035f * eqOct; // ~42 cents hit tolerance on an octave circle
		for (float a : mBgWidget->mAngles) {
			float d = std::fabs(a - clickNorm);
			d = std::min(d, eqOct - d);
			if (d < bestD) {
				bestD = d;
				bestA = a;
			}
		}
		if (bestA >= 0.f) {
			outAngle = bestA;
			return true;
		}
		return false;
	}

	float mDragTurnOffset = 0.f; // Where the handle was grabbed

	bool isOnAxisHandle(Vec pos) const {
		if (!mModule || !mAxis->mVisible) return false;
		for (int end = 0; end < mAxis->numEnds(); end++) {
			if (pos.minus(mAxis->point(mAxis->turn(mAxis->mAxisSum, end), TuningCircleAxis::HANDLE_RADIUS_MM)).norm() < mm2px(2.6f)) return true;
		}
		return false;
	}

	float mouseTurn(Vec pos) const {
		const Vec d = pos.minus(box.size.mult(0.5f));
		return std::atan2(d.y, d.x) / (2.f * static_cast<float>(M_PI)) + 0.25f;
	}

	// Turns the axis to the mouse. Two notes that swap places lie on both sides of it, so their sum is twice its pitch.
	void dragAxisTo(Vec pos) {
		if (pos.minus(box.size.mult(0.5f)).norm() < mm2px(3.f)) return;
		const double t = tuningFractionalPart(mouseTurn(pos) + mDragTurnOffset);
		const double eq = mAxis->mEquaveOct;
		const double pitch = mAxis->mFreqSpace ? std::log2(1.0 + t * (std::exp2(eq) - 1.0)) : t * eq;
		double semis = mModule->axisSemisAt((mAxis->mTransposes ? 1.0 : 2.0) * pitch);
		if (mModule->axisIsQuantized()) {
			semis = mModule->axisSemisAt(mModule->mAxisStepPitch[mModule->nearestAxisStep(mModule->axisPitchAt(semis))].load(std::memory_order_relaxed));
		}
		mModule->mMirrorFollow.store(vsworld::FOLLOW_OFF, std::memory_order_relaxed);
		mModule->paramQuantities[XLimitJIAutotuner::MIRROR_AXIS_PARAM]->setValue(mModule->axisFaderValue(semis));
	}

	void onDragMove(const event::DragMove& e) override {
		if (mDraggingAxis && mModule) {
			dragAxisTo(APP->scene->rack->getMousePos().minus(getRelativeOffset(Vec(), APP->scene->rack)));
		}
		Widget::onDragMove(e);
	}

	void onDragEnd(const event::DragEnd& e) override {
		if (mDraggingAxis && mModule) {
			mDraggingAxis = false;
			const float now = mModule->paramQuantities[XLimitJIAutotuner::MIRROR_AXIS_PARAM]->getValue();
			if (now != mDragStartValue) {
				auto* h = new history::ParamChange;
				h->name = "move mirror axis";
				h->moduleId = mModule->id;
				h->paramId = XLimitJIAutotuner::MIRROR_AXIS_PARAM;
				h->oldValue = mDragStartValue;
				h->newValue = now;
				APP->history->push(h);
			}
		}
		Widget::onDragEnd(e);
	}

	void onHover(const event::Hover& e) override {
		float spokeA = 0.f;
		mAxis->mHot = mDraggingAxis || isOnAxisHandle(e.pos);
		if (mAxis->mHot) {
			const int axis = mModule->mUiMirrorAxis.load(std::memory_order_relaxed);
			const float cents = mModule->mUiMirrorAxisCents.load(std::memory_order_relaxed);
			const int follow = mModule->mirrorFollow();
			setTooltipText("Mirror axis: " + mModule->mirrorAxisTooltip(axis, cents, follow) + "\nDrag to turn it");
		}
		else if (mModule && findNearestSpokeAt(e.pos, spokeA)) {
			const bool muted = mBgWidget->isAngleMuted(spokeA);
			setTooltipText(string::f("Scale Step: +%.1f cents (%s)\nLeft-click: %s | Right-click: clear all mutes",
				spokeA * 1200.f, muted ? "MUTED" : "Active", muted ? "enable note" : "mute note"));
		}
		else {
			clearTooltip();
		}
		Widget::onHover(e);
		// Rack only sends onLeave to the widget that consumed the hover
		if (mHoverTip && !e.isConsumed()) {
			e.consume(this);
		}
	}

	void onLeave(const event::Leave& e) override {
		clearTooltip();
		mAxis->mHot = false;
		Widget::onLeave(e);
	}

	void onButton(const event::Button& e) override {
		if (mModule && e.action == GLFW_PRESS) {
			if (e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
				if (isOnAxisHandle(e.pos)) {
					mDraggingAxis = true;
					mDragTurnOffset = 1.f;
					for (int end = 0; end < mAxis->numEnds(); end++) {
						float off = mAxis->turn(mAxis->mAxisSum, end) - mouseTurn(e.pos);
						off -= std::round(off);
						if (std::fabs(off) < std::fabs(mDragTurnOffset)) mDragTurnOffset = off;
					}
					mDragStartValue = mModule->paramQuantities[XLimitJIAutotuner::MIRROR_AXIS_PARAM]->getValue();
					e.consume(this);
					return;
				}
				float spokeA = 0.f;
				if (findNearestSpokeAt(e.pos, spokeA)) {
					mModule->toggleMutedAngle(spokeA);
					e.consume(this);
					return;
				}
			}
			else if (e.button == GLFW_MOUSE_BUTTON_RIGHT) {
				const float cx = box.size.x * 0.5f;
				const float cy = box.size.y * 0.5f;
				const float distMm = std::sqrt((e.pos.x - cx) * (e.pos.x - cx) + (e.pos.y - cy) * (e.pos.y - cy)) / mm2px(1.f);
				if (distMm >= 14.5f && distMm <= 31.8f && !mBgWidget->mMutedAngles.empty()) {
					mModule->clearMutedAngles();
					e.consume(this);
					return;
				}
			}
		}
		Widget::onButton(e);
	}

	void onResize(const ResizeEvent& e) override {
		Widget::onResize(e);
		mBezelFb->box.size = box.size;
		mBezelWidget->box.size = box.size;
		mBgFb->box.size = box.size;
		mBgWidget->box.size = box.size;
		mUsedFb->box.size = box.size;
		mUsedWidget->box.size = box.size;
		mHudOverlay->box.size = box.size;
		mAxis->box.size = box.size;
		mBezelFb->setDirty();
		mBgFb->setDirty();
		mUsedFb->setDirty();
	}

	void setModule(XLimitJIAutotuner* module) {
		mModule = module;
		bool hasModule = (module != nullptr);
		mBgWidget->mHasModule = hasModule;
		mUsedWidget->mHasModule = hasModule;
		mInitialized = false;
		mBezelFb->setDirty();
		mBgFb->setDirty();
		mUsedFb->setDirty();
	}

	void step() override {
		bool isDark = XLimitJIAutotuner::resolveDarkTheme(mModule);
		bool circleMode = mModule ? (mModule->getCircleMode() == 0.f) : true;
		bool freqSpace = mModule ? (mModule->getTuningSpace() == 1.f) : false;
		uint64_t scaleVersion = mModule ? mModule->getScaleVersion() : 0;
		uint64_t maskVersion = mModule ? mModule->mMaskVersion.load(std::memory_order_acquire) : 0;

		bool themeChanged = !mInitialized || (isDark != mLastDark);
		if (themeChanged) {
			mBezelWidget->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool modeChanged = themeChanged
			|| circleMode != mLastCircleMode
			|| freqSpace != mLastFreqSpace;

		bool bgDirty = modeChanged || (scaleVersion != mLastScaleVersion) || (maskVersion != mLastMaskVersion);
		if (bgDirty) {
			if (mModule) {
				mBgWidget->mEquaveOct = static_cast<float>(mModule->copyScaleAngles(mBgWidget->mAngles, mBgWidget->mAnglesSpiral));
				mModule->copyMutedAngles(mBgWidget->mMutedAngles);
			}
			mBgWidget->mIsDark = isDark;
			mBgWidget->mCircleMode = circleMode;
			mBgWidget->mFreqSpace = freqSpace;
			mBgFb->setDirty();
			mLastScaleVersion = scaleVersion;
			mLastMaskVersion = maskVersion;
		}

		mHudOverlay->mIsDark = isDark;
		if (mModule) {
			mHudOverlay->mLiveHd = mModule->mUiLiveHd.load(std::memory_order_relaxed);
			const uint64_t hudVer = mModule->mUiHudVersion.load(std::memory_order_acquire);
			if (!mInitialized || hudVer != mLastHudVersion) {
				std::lock_guard<std::mutex> lock(mModule->mDisplayMutex);
				mHudOverlay->mRatioLine = mModule->mUiRatioLine;
				mLastHudVersion = hudVer;
			}

			std::array<float, PORT_MAX_CHANNELS> currentUsed{};
			int usedCount = mModule->copyUsedAngles(currentUsed);
			std::array<float, PORT_MAX_CHANNELS> currentPlayed{};
			const int playedCount = mModule->copyPlayedAngles(currentPlayed);
			mAxis->mVisible = mModule->mUiMirrorOn.load(std::memory_order_relaxed);
			mAxis->mAxisSum = mModule->mUiAxisSum.load(std::memory_order_relaxed);
			mAxis->mEquaveOct = circleMode ? mBgWidget->mEquaveOct : 1.f;
			mAxis->mFreqSpace = freqSpace;
			mAxis->mTransposes = mModule->transposes();
			const bool equaveChanged = (mUsedWidget->mEquaveOct != mBgWidget->mEquaveOct);
			mUsedWidget->mEquaveOct = mBgWidget->mEquaveOct;
			bool usedDirty = modeChanged || equaveChanged || (usedCount != mLastUsedCount)
				|| (playedCount != mLastPlayedCount) || (currentPlayed != mLastPlayedAngles);
			if (!usedDirty) {
				for (int i = 0; i < usedCount; i++) {
					if (currentUsed[i] != mLastUsedAngles[i]) {
						usedDirty = true;
						break;
					}
				}
			}
			if (usedDirty) {
				mUsedWidget->mAnglesUsed = currentUsed;
				mUsedWidget->mAnglesUsedCount = usedCount;
				mUsedWidget->mAnglesPlayed = currentPlayed;
				mUsedWidget->mAnglesPlayedCount = playedCount;
				mLastPlayedAngles = currentPlayed;
				mLastPlayedCount = playedCount;
				mUsedWidget->mIsDark = isDark;
				mUsedWidget->mCircleMode = circleMode;
				mUsedWidget->mFreqSpace = freqSpace;
				mUsedFb->setDirty();
				mLastUsedAngles = currentUsed;
				mLastUsedCount = usedCount;
			}
		} else if (modeChanged) {
			mUsedWidget->mIsDark = isDark;
			mUsedWidget->mCircleMode = circleMode;
			mUsedWidget->mFreqSpace = freqSpace;
			mUsedFb->setDirty();
		}

		mLastDark = isDark;
		mLastCircleMode = circleMode;
		mLastFreqSpace = freqSpace;
		mInitialized = true;

		Widget::step();
	}
};

struct AutotunerPanel : SvgPanel {
	XLimitJIAutotuner* mModule = nullptr;
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;
	uint32_t mTwinkleSeed = 1u;

	AutotunerPanel(XLimitJIAutotuner* module)
		: mModule(module), mTwinkleSeed(vsworld::nextTwinkleInstanceSeed()) {
		mLightSvg = Svg::load(asset::plugin(pluginInstance, "res/XLimitJIAutotuner.svg"));
		mDarkSvg = Svg::load(asset::plugin(pluginInstance, "res/XLimitJIAutotuner-dark.svg"));
		SvgPanel::setBackground(XLimitJIAutotuner::resolveDarkTheme(mModule) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		SvgPanel::setBackground(XLimitJIAutotuner::resolveDarkTheme(mModule) ? mDarkSvg : mLightSvg);
		SvgPanel::step();
	}

	void draw(const DrawArgs& args) override {
		if (XLimitJIAutotuner::resolveDarkTheme(mModule)) {
			vsworld::drawCosmicBackdrop(args.vg, box.size.x, box.size.y, 0);
		}
		SvgPanel::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1 && XLimitJIAutotuner::resolveDarkTheme(mModule)) {
			vsworld::drawCosmicStarGlow(args.vg, box.size.x, box.size.y, 0);
			vsworld::drawCosmicTwinkles(args.vg, box.size.x, box.size.y, 0, mTwinkleSeed);
			vsworld::drawLogoEyes(args.vg, Vec(box.size.x - mm2px(vsworld::LOGO_FROM_RIGHT_MM), mm2px(111.5f)));
		}
		SvgPanel::drawLayer(args, layer);
	}
};

struct AutotunerScrew : SvgScrew {
	XLimitJIAutotuner* mModule = nullptr;
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;

	AutotunerScrew() {
		mLightSvg = Svg::load(asset::system("res/ComponentLibrary/ScrewSilver.svg"));
		mDarkSvg = Svg::load(asset::system("res/ComponentLibrary/ScrewBlack.svg"));
		SvgScrew::setSvg(XLimitJIAutotuner::resolveDarkTheme(nullptr) ? mDarkSvg : mLightSvg);
	}

	void setModule(XLimitJIAutotuner* module) {
		mModule = module;
		SvgScrew::setSvg(XLimitJIAutotuner::resolveDarkTheme(mModule) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		SvgScrew::setSvg(XLimitJIAutotuner::resolveDarkTheme(mModule) ? mDarkSvg : mLightSvg);
		SvgScrew::step();
	}
};

struct AutotunerPort : SvgPort {
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;

	AutotunerPort() {
		mLightSvg = Svg::load(asset::system("res/ComponentLibrary/PJ301M.svg"));
		mDarkSvg = Svg::load(asset::system("res/ComponentLibrary/PJ301M-dark.svg"));
		SvgPort::setSvg(XLimitJIAutotuner::resolveDarkTheme(nullptr) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		auto* autotuner = dynamic_cast<XLimitJIAutotuner*>(module);
		SvgPort::setSvg(XLimitJIAutotuner::resolveDarkTheme(autotuner) ? mDarkSvg : mLightSvg);
		SvgPort::step();
	}
};


struct OledPillHelper {
	static void drawSlot(NVGcontext* vg, float x, float y, float w, float h, bool isDark) {
		const float r = mm2px(0.85f);

		nvgBeginPath(vg);
		nvgRoundedRect(vg, x, y, w, h, r);
		nvgFillColor(vg, isDark ? nvgRGB(10, 3, 19) : nvgRGB(16, 18, 25));
		nvgFill(vg);

		nvgBeginPath(vg);
		nvgRoundedRect(vg, x + 0.4f, y + 0.4f, w - 0.8f, h - 0.8f, r);
		nvgStrokeColor(vg, isDark ? nvgRGBA(170, 0, 255, 110) : nvgRGBA(0, 0, 0, 175));
		nvgStrokeWidth(vg, 0.75f);
		nvgStroke(vg);
	}

	static void drawCenteredText(NVGcontext* vg, int fontHandle, float cx, float cy, const char* text, float fontSize, NVGcolor color) {
		nvgFontFaceId(vg, fontHandle);
		nvgFontSize(vg, fontSize);
		nvgTextLetterSpacing(vg, 0.15f);
		nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgFillColor(vg, color);
		nvgText(vg, cx, cy + 0.5f, text, nullptr);
	}
};

struct RowReadoutsBezel : Widget {
	bool mIsDark = true;

	void draw(const DrawArgs& args) override {
		const float pillH = mm2px(6.2f);
		const float ratioX = mm2px(32.0f - 31.5f);
		const float ratioW = mm2px(14.8f);
		const float rangeX = mm2px(67.8f - 31.5f);
		const float rangeW = mm2px(16.5f);

		for (int i = 0; i < XLimitJIAutotuner::NUM_GENERATORS; i++) {
			float cy = mm2px((26.0f + i * 9.0f) - 21.5f);
			float y = cy - pillH * 0.5f;
			OledPillHelper::drawSlot(args.vg, ratioX, y, ratioW, pillH, mIsDark);
			OledPillHelper::drawSlot(args.vg, rangeX, y, rangeW, pillH, mIsDark);
		}
	}
};

struct RowReadoutsText : Widget {
	bool mIsDark = true;
	bool mHasModule = false;
	std::array<int, XLimitJIAutotuner::NUM_GENERATORS> mH{{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	std::array<int, XLimitJIAutotuner::NUM_GENERATORS> mS{{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	std::array<int, XLimitJIAutotuner::NUM_GENERATORS> mLB{{ -30, -2, -1, 0, 0, 0, 0, 0 }};
	std::array<int, XLimitJIAutotuner::NUM_GENERATORS> mUB{{  30,  3,  1, 0, 0, 0, 0, 0 }};

	void draw(const DrawArgs& args) override {
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (!font) {
			return;
		}

		const float ratioCx = mm2px((32.0f + 14.8f * 0.5f) - 31.5f);
		const float rangeCx = mm2px((67.8f + 16.5f * 0.5f) - 31.5f);

		const NVGcolor activeRatioCol = mIsDark ? nvgRGBA(242, 230, 255, 242) : nvgRGBA(232, 242, 255, 242);
		const NVGcolor activeRangeCol = mIsDark ? nvgRGBA(212, 184, 255, 238) : nvgRGBA(190, 222, 255, 238);
		const NVGcolor dimCol = mIsDark ? nvgRGBA(195, 165, 235, mHasModule ? 76 : 130)
			: nvgRGBA(180, 198, 225, mHasModule ? 76 : 130);
		const NVGcolor errCol = nvgRGBA(255, 92, 112, 245);

		char buf[24];
		for (int i = 0; i < XLimitJIAutotuner::NUM_GENERATORS; i++) {
			float cy = mm2px((26.0f + i * 9.0f) - 21.5f);
			bool invalid = mLB[i] > mUB[i];
			bool active = !invalid && (mLB[i] != 0 || mUB[i] != 0);

			int ratioLen = std::snprintf(buf, sizeof(buf), "%d/%d", mH[i], mS[i]);
			float ratioSize = (ratioLen <= 5) ? 11.2f : (ratioLen <= 7 ? 9.6f : 8.0f);
			NVGcolor ratioCol = active ? activeRatioCol : (invalid ? errCol : dimCol);
			OledPillHelper::drawCenteredText(args.vg, font->handle, ratioCx, cy, buf, ratioSize, ratioCol);

			int rangeLen = std::snprintf(buf, sizeof(buf), "%d..%d", mLB[i], mUB[i]);
			float rangeSize = (rangeLen <= 5) ? 11.2f : (rangeLen == 6 ? 10.2f : 9.2f);
			NVGcolor rangeCol = invalid ? errCol : (active ? activeRangeCol : dimCol);
			OledPillHelper::drawCenteredText(args.vg, font->handle, rangeCx, cy, buf, rangeSize, rangeCol);
		}
	}
};

struct RowReadoutsDisplay : Widget {
	XLimitJIAutotuner* mModule = nullptr;
	FramebufferWidget* mBezelFb = nullptr;
	RowReadoutsBezel* mBezelWidget = nullptr;
	LightFramebufferWidget* mTextFb = nullptr;
	RowReadoutsText* mTextWidget = nullptr;

	bool mInitialized = false;
	bool mLastDark = true;
	std::array<int, XLimitJIAutotuner::NUM_GENERATORS * 4> mLastVals{};

	RowReadoutsDisplay() {
		box.size = mm2px(Vec(54.0f, 72.0f));

		mBezelFb = new FramebufferWidget;
		mBezelWidget = new RowReadoutsBezel;
		mBezelFb->box.size = box.size;
		mBezelWidget->box.size = box.size;
		mBezelFb->addChild(mBezelWidget);
		addChild(mBezelFb);

		mTextFb = new LightFramebufferWidget;
		mTextWidget = new RowReadoutsText;
		mTextFb->box.size = box.size;
		mTextWidget->box.size = box.size;
		mTextFb->addChild(mTextWidget);
		addChild(mTextFb);
	}

	void setModule(XLimitJIAutotuner* module) {
		mModule = module;
		mTextWidget->mHasModule = (module != nullptr);
		mInitialized = false;
		mBezelFb->setDirty();
		mTextFb->setDirty();
	}

	void step() override {
		bool isDark = XLimitJIAutotuner::resolveDarkTheme(mModule);
		bool themeChanged = !mInitialized || (isDark != mLastDark);
		if (themeChanged) {
			mBezelWidget->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool textDirty = themeChanged;
		if (mModule) {
			for (int i = 0; i < XLimitJIAutotuner::NUM_GENERATORS; i++) {
				int h = static_cast<int>(std::round(mModule->params[XLimitJIAutotuner::H0_PARAM + i].getValue()));
				int s = static_cast<int>(std::round(mModule->params[XLimitJIAutotuner::S0_PARAM + i].getValue()));
				int lb = static_cast<int>(std::round(mModule->params[XLimitJIAutotuner::LB0_PARAM + i].getValue()));
				int ub = static_cast<int>(std::round(mModule->params[XLimitJIAutotuner::UB0_PARAM + i].getValue()));
				if (h != mLastVals[i] || s != mLastVals[8 + i] || lb != mLastVals[16 + i] || ub != mLastVals[24 + i]) {
					mLastVals[i] = h;
					mLastVals[8 + i] = s;
					mLastVals[16 + i] = lb;
					mLastVals[24 + i] = ub;
					mTextWidget->mH[i] = h;
					mTextWidget->mS[i] = s;
					mTextWidget->mLB[i] = lb;
					mTextWidget->mUB[i] = ub;
					textDirty = true;
				}
			}
		}

		if (textDirty) {
			mTextWidget->mIsDark = isDark;
			mTextFb->setDirty();
		}

		mLastDark = isDark;
		mInitialized = true;
		Widget::step();
	}
};

struct ModeReadoutsBezel : Widget {
	bool mIsDark = true;

	void draw(const DrawArgs& args) override {
		const float pillW = mm2px(12.0f);
		const float pillH = mm2px(6.2f);
		const float x = mm2px(0.2f);
		OledPillHelper::drawSlot(args.vg, x, mm2px(104.5f - 100.5f) - pillH * 0.5f, pillW, pillH, mIsDark);
		OledPillHelper::drawSlot(args.vg, x, mm2px(117.2f - 100.5f) - pillH * 0.5f, pillW, pillH, mIsDark);
	}
};

struct ModeReadoutsText : Widget {
	bool mIsDark = true;
	bool mGuessOn = true;
	bool mRemapOn = false;
	int mGuessCents = 50;
	int mRemapKeys = 12;

	void draw(const DrawArgs& args) override {
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (!font) {
			return;
		}

		const float cx = mm2px(0.2f + 12.0f * 0.5f);
		const float guessCy = mm2px(104.5f - 100.5f);
		const float remapCy = mm2px(117.2f - 100.5f);

		const NVGcolor onCol = mIsDark ? nvgRGBA(242, 230, 255, 242) : nvgRGBA(232, 242, 255, 242);
		const NVGcolor offCol = mIsDark ? nvgRGBA(195, 165, 235, 80) : nvgRGBA(180, 198, 225, 80);

		char buf[24];
		std::snprintf(buf, sizeof(buf), "\xC2\xB1%dc", mGuessCents);
		OledPillHelper::drawCenteredText(args.vg, font->handle, cx, guessCy, buf, 10.0f, mGuessOn ? onCol : offCol);

		std::snprintf(buf, sizeof(buf), "%d/o", mRemapKeys);
		OledPillHelper::drawCenteredText(args.vg, font->handle, cx, remapCy, buf, 10.0f, mRemapOn ? onCol : offCol);
	}
};

struct ModeReadoutsDisplay : Widget {
	XLimitJIAutotuner* mModule = nullptr;
	FramebufferWidget* mBezelFb = nullptr;
	ModeReadoutsBezel* mBezelWidget = nullptr;
	LightFramebufferWidget* mTextFb = nullptr;
	ModeReadoutsText* mTextWidget = nullptr;

	bool mInitialized = false;
	bool mLastDark = true;
	bool mLastGuessOn = true;
	bool mLastRemapOn = false;
	int mLastGuessCents = -1;
	int mLastRemapKeys = -1;

	ModeReadoutsDisplay() {
		box.size = mm2px(Vec(12.4f, 21.0f));

		mBezelFb = new FramebufferWidget;
		mBezelWidget = new ModeReadoutsBezel;
		mBezelFb->box.size = box.size;
		mBezelWidget->box.size = box.size;
		mBezelFb->addChild(mBezelWidget);
		addChild(mBezelFb);

		mTextFb = new LightFramebufferWidget;
		mTextWidget = new ModeReadoutsText;
		mTextFb->box.size = box.size;
		mTextWidget->box.size = box.size;
		mTextFb->addChild(mTextWidget);
		addChild(mTextFb);
	}

	void setModule(XLimitJIAutotuner* module) {
		mModule = module;
		mInitialized = false;
		mBezelFb->setDirty();
		mTextFb->setDirty();
	}

	void step() override {
		bool isDark = XLimitJIAutotuner::resolveDarkTheme(mModule);
		bool themeChanged = !mInitialized || (isDark != mLastDark);
		if (themeChanged) {
			mBezelWidget->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool guessOn = mModule ? (mModule->params[XLimitJIAutotuner::GUESS_PARAM].getValue() == 1.f) : true;
		bool remapOn = mModule ? (mModule->params[XLimitJIAutotuner::REMAP_PARAM].getValue() == 1.f) : false;
		int guessCents = mModule ? static_cast<int>(std::round(mModule->params[XLimitJIAutotuner::GUESSBOUND_PARAM].getValue())) : 50;
		int remapKeys = mModule ? static_cast<int>(std::round(mModule->params[XLimitJIAutotuner::REMAPKEYS_PARAM].getValue())) : 12;

		if (themeChanged || guessOn != mLastGuessOn || remapOn != mLastRemapOn
			|| guessCents != mLastGuessCents || remapKeys != mLastRemapKeys) {
			mTextWidget->mIsDark = isDark;
			mTextWidget->mGuessOn = guessOn;
			mTextWidget->mRemapOn = remapOn;
			mTextWidget->mGuessCents = guessCents;
			mTextWidget->mRemapKeys = remapKeys;
			mTextFb->setDirty();
			mLastGuessOn = guessOn;
			mLastRemapOn = remapOn;
			mLastGuessCents = guessCents;
			mLastRemapKeys = remapKeys;
		}

		mLastDark = isDark;
		mInitialized = true;
		Widget::step();
	}
};


struct ChordModeDropdown : ParamWidget {
	ChordModeDropdown() {
		box.size = mm2px(Vec(26.0f, 6.2f));
	}

	void draw(const DrawArgs& args) override {
		auto* mod = static_cast<XLimitJIAutotuner*>(module);
		bool isDark = XLimitJIAutotuner::resolveDarkTheme(mod);
		OledPillHelper::drawSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, isDark);
		ParamWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
			if (font) {
				auto* mod = static_cast<XLimitJIAutotuner*>(module);
				bool isDark = XLimitJIAutotuner::resolveDarkTheme(mod);
				bool guessOn = mod ? (mod->params[XLimitJIAutotuner::GUESS_PARAM].getValue() == 1.f) : true;
				int val = 1;
				if (mod) {
					val = clamp(static_cast<int>(std::round(mod->params[XLimitJIAutotuner::EUCLID_PARAM].getValue())), 0, 2);
				}

				const char* label = (val == 1) ? "CHORD + ROOT" : (val == 2 ? "CHORD FREE" : "ROOT ONLY");
				NVGcolor col;
				if (!guessOn) {
					col = isDark ? nvgRGBA(195, 165, 235, 76) : nvgRGBA(180, 198, 225, 76);
				}
				else if (val == 2) {
					col = nvgRGBA(255, 190, 75, 245);
				}
				else if (val == 1) {
					col = isDark ? nvgRGBA(242, 230, 255, 245) : nvgRGBA(232, 242, 255, 245);
				}
				else {
					col = isDark ? nvgRGBA(195, 165, 235, 195) : nvgRGBA(180, 198, 225, 195);
				}

				const float caretMargin = mm2px(3.2f);
				const float textCx = (box.size.x - caretMargin) * 0.5f + mm2px(0.4f);
				const float cy = box.size.y * 0.5f;
				float fontSize = (val == 1) ? 8.8f : 9.4f;
				OledPillHelper::drawCenteredText(args.vg, font->handle, textCx, cy, label, fontSize, col);

				// Dropdown caret triangle
				const float ax = box.size.x - mm2px(2.0f);
				const float ay = cy;
				const float aw = mm2px(0.95f);
				const float ah = mm2px(0.62f);
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, ax - aw, ay - ah * 0.6f);
				nvgLineTo(args.vg, ax + aw, ay - ah * 0.6f);
				nvgLineTo(args.vg, ax, ay + ah);
				nvgClosePath(args.vg);
				nvgFillColor(args.vg, col);
				nvgFill(args.vg);
			}
		}
		ParamWidget::drawLayer(args, layer);
	}

	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
			engine::ParamQuantity* pq = getParamQuantity();
			if (pq) {
				ui::Menu* menu = createMenu();
				menu->addChild(createMenuLabel("Chord harmony"));
				static const char* labels[3] = {
					"Root only",
					"Chord + Root (default)",
					"Chord Free (No Root)"
				};
				int cur = clamp(static_cast<int>(std::round(pq->getValue())), 0, 2);
				for (int i = 0; i < 3; i++) {
					menu->addChild(createCheckMenuItem(labels[i], "",
						[=]() { return cur == i; },
						[=]() { pq->setValue(static_cast<float>(i)); }
					));
				}
			}
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
};


struct TenneyMetricDropdown : ParamWidget {
	TenneyMetricDropdown() {
		box.size = mm2px(Vec(26.0f, 6.2f));
	}

	void draw(const DrawArgs& args) override {
		auto* mod = static_cast<XLimitJIAutotuner*>(module);
		bool isDark = XLimitJIAutotuner::resolveDarkTheme(mod);
		OledPillHelper::drawSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, isDark);
		ParamWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
			if (font) {
				auto* mod = static_cast<XLimitJIAutotuner*>(module);
				bool isDark = XLimitJIAutotuner::resolveDarkTheme(mod);
				int val = XLimitJIAutotuner::TENNEY_OCTAVE_EQUIV;
				if (mod) {
					val = mod->getTenneyMetric();
				}

				const char* label = "OCTAVE 2:1";
				switch (val) {
					case XLimitJIAutotuner::TENNEY_OCTAVE_EQUIV:  label = "OCTAVE 2:1"; break;
					case XLimitJIAutotuner::TENNEY_TRITAVE_EQUIV: label = "TRITAVE 3:1"; break;
					case XLimitJIAutotuner::TENNEY_PRIME5_EQUIV:  label = "EQUIV 5:1"; break;
					case XLimitJIAutotuner::TENNEY_PRIME7_EQUIV:  label = "EQUIV 7:1"; break;
					case XLimitJIAutotuner::TENNEY_PRIME11_EQUIV: label = "EQUIV 11:1"; break;
					case XLimitJIAutotuner::TENNEY_PRIME13_EQUIV: label = "EQUIV 13:1"; break;
					case XLimitJIAutotuner::TENNEY_PRIME17_EQUIV: label = "EQUIV 17:1"; break;
					case XLimitJIAutotuner::TENNEY_PRIME19_EQUIV: label = "EQUIV 19:1"; break;
					case XLimitJIAutotuner::TENNEY_FULL:          label = "FULL PRIMES"; break;
					default: break;
				}

				NVGcolor col;
				if (val == XLimitJIAutotuner::TENNEY_FULL) {
					col = nvgRGBA(255, 190, 75, 245);
				}
				else if (val != XLimitJIAutotuner::TENNEY_OCTAVE_EQUIV) {
					col = nvgRGBA(125, 225, 255, 245);
				}
				else {
					col = isDark ? nvgRGBA(242, 230, 255, 245) : nvgRGBA(232, 242, 255, 245);
				}

				const float caretMargin = mm2px(3.2f);
				const float textCx = (box.size.x - caretMargin) * 0.5f + mm2px(0.4f);
				const float cy = box.size.y * 0.5f;
				float fontSize = (val == XLimitJIAutotuner::TENNEY_TRITAVE_EQUIV || val == XLimitJIAutotuner::TENNEY_FULL) ? 8.9f : 9.2f;
				OledPillHelper::drawCenteredText(args.vg, font->handle, textCx, cy, label, fontSize, col);

				const float ax = box.size.x - mm2px(2.0f);
				const float ay = cy;
				const float aw = mm2px(0.95f);
				const float ah = mm2px(0.62f);
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, ax - aw, ay - ah * 0.6f);
				nvgLineTo(args.vg, ax + aw, ay - ah * 0.6f);
				nvgLineTo(args.vg, ax, ay + ah);
				nvgClosePath(args.vg);
				nvgFillColor(args.vg, col);
				nvgFill(args.vg);
			}
		}
		ParamWidget::drawLayer(args, layer);
	}

	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
			engine::ParamQuantity* pq = getParamQuantity();
			if (pq) {
				ui::Menu* menu = createMenu();
				menu->addChild(createMenuLabel("Tenney metric"));
				struct MetricOpt {
					int value;
					const char* label;
				};
				static const MetricOpt opts[XLimitJIAutotuner::NUM_TENNEY_METRICS] = {
					{XLimitJIAutotuner::TENNEY_OCTAVE_EQUIV,  "Octave-equivalent (2:1, default)"},
					{XLimitJIAutotuner::TENNEY_TRITAVE_EQUIV, "Tritave-equivalent (3:1, Bohlen-Pierce)"},
					{XLimitJIAutotuner::TENNEY_PRIME5_EQUIV,  "5:1-equivalent (ignore prime 5)"},
					{XLimitJIAutotuner::TENNEY_PRIME7_EQUIV,  "7:1-equivalent (ignore prime 7)"},
					{XLimitJIAutotuner::TENNEY_PRIME11_EQUIV, "11:1-equivalent (ignore prime 11)"},
					{XLimitJIAutotuner::TENNEY_PRIME13_EQUIV, "13:1-equivalent (ignore prime 13)"},
					{XLimitJIAutotuner::TENNEY_PRIME17_EQUIV, "17:1-equivalent (ignore prime 17)"},
					{XLimitJIAutotuner::TENNEY_PRIME19_EQUIV, "19:1-equivalent (ignore prime 19)"},
					{XLimitJIAutotuner::TENNEY_FULL,          "Full Tenney (all primes)"}
				};
				int cur = clamp(static_cast<int>(std::round(pq->getValue())), 0, XLimitJIAutotuner::NUM_TENNEY_METRICS - 1);
				for (const auto& opt : opts) {
					menu->addChild(createCheckMenuItem(opt.label, "",
						[=]() { return cur == opt.value; },
						[=]() { pq->setValue(static_cast<float>(opt.value)); }
					));
				}
			}
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
};


struct OledCircleToggleButton : ParamWidget {
	float radiusMm = 2.15f;

	void configure(float rMm) {
		radiusMm = rMm;
		const float d = mm2px((rMm + 0.8f) * 2.f);
		box.size = Vec(d, d);
	}

	void draw(const DrawArgs& args) override {
		const bool isDark = vsworld::resolveDark(getGlobalPanelTheme());
		const float cx = box.size.x * 0.5f;
		const float cy = box.size.y * 0.5f;
		const float r = mm2px(radiusMm);

		nvgBeginPath(args.vg);
		nvgCircle(args.vg, cx, cy, r);
		nvgFillColor(args.vg, isDark ? nvgRGBA(22, 8, 38, 232) : nvgRGBA(18, 24, 38, 232));
		nvgFill(args.vg);

		nvgStrokeColor(args.vg, isDark ? nvgRGBA(190, 125, 255, 175) : nvgRGBA(150, 200, 250, 175));
		nvgStrokeWidth(args.vg, 0.9f);
		nvgStroke(args.vg);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			engine::ParamQuantity* pq = getParamQuantity();
			const bool active = pq ? (pq->getValue() >= 0.5f) : false;
			const float cx = box.size.x * 0.5f;
			const float cy = box.size.y * 0.5f;
			const float dotR = mm2px(radiusMm * 0.41f);
			const NVGcolor coreCol = active ? nvgRGBA(255, 205, 95, 248) : nvgRGBA(135, 255, 205, 248);
			const NVGcolor haloCol = active ? nvgRGBA(255, 195, 70, 72) : nvgRGBA(110, 245, 190, 68);

			nvgBeginPath(args.vg);
			nvgCircle(args.vg, cx, cy, dotR * 1.95f);
			nvgFillColor(args.vg, haloCol);
			nvgFill(args.vg);

			nvgBeginPath(args.vg);
			nvgCircle(args.vg, cx, cy, dotR);
			nvgFillColor(args.vg, coreCol);
			nvgFill(args.vg);
		}
		ParamWidget::drawLayer(args, layer);
	}

	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
			engine::ParamQuantity* pq = getParamQuantity();
			if (pq) {
				pq->setValue(pq->getValue() >= 0.5f ? 0.f : 1.f);
			}
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
};


// Axis mode and voicing. The menu texts are the ones of the switch, the panel shows the short ones.
struct MirrorDropdown : ParamWidget {
	std::vector<std::string> mShort;
	bool mIsVoicing = false;

	MirrorDropdown() {
		box.size = mm2px(Vec(21.0f, 6.2f));
	}

	void draw(const DrawArgs& args) override {
		OledPillHelper::drawSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, XLimitJIAutotuner::resolveDarkTheme(static_cast<XLimitJIAutotuner*>(module)));
		ParamWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		std::shared_ptr<Font> font = (layer == 1) ? APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf")) : nullptr;
		if (font) {
			auto* mod = static_cast<XLimitJIAutotuner*>(module);
			const int value = clamp(mod ? static_cast<int>(std::round(mod->params[paramId].getValue())) : 0, 0, static_cast<int>(mShort.size()) - 1);
			NVGcolor col = (value > 0) ? nvgRGBA(255, 190, 75, 245)
				: XLimitJIAutotuner::resolveDarkTheme(mod) ? nvgRGBA(242, 230, 255, 245) : nvgRGBA(232, 242, 255, 245);
			// A transposition keeps the voicing that is played
			if (mIsVoicing && mod && mod->transposes()) col.a *= 0.4f;
			const float cy = box.size.y * 0.5f;
			OledPillHelper::drawCenteredText(args.vg, font->handle, (box.size.x - mm2px(3.2f)) * 0.5f + mm2px(0.4f), cy, mShort[value].c_str(), 9.0f, col);
			const float ax = box.size.x - mm2px(2.0f);
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, ax - mm2px(0.95f), cy - mm2px(0.37f));
			nvgLineTo(args.vg, ax + mm2px(0.95f), cy - mm2px(0.37f));
			nvgLineTo(args.vg, ax, cy + mm2px(0.62f));
			nvgClosePath(args.vg);
			nvgFillColor(args.vg, col);
			nvgFill(args.vg);
		}
		ParamWidget::drawLayer(args, layer);
	}

	void onButton(const ButtonEvent& e) override {
		engine::ParamQuantity* pq = getParamQuantity();
		if (pq && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
			ui::Menu* menu = createMenu();
			auto* sq = static_cast<engine::SwitchQuantity*>(pq);
			menu->addChild(createMenuLabel(pq->name));
			for (int i = 0; i < static_cast<int>(sq->labels.size()); i++) {
				menu->addChild(createCheckMenuItem(sq->labels[i], "",
					[=]() { return static_cast<int>(std::round(pq->getValue())) == i; },
					[=]() {
						const float old = pq->getValue();
						if (old == static_cast<float>(i)) return;
						pq->setValue(static_cast<float>(i));
						auto* h = new history::ParamChange;
						h->name = mIsVoicing ? "change mirror voicing" : "change axis mode";
						h->moduleId = module->id;
						h->paramId = paramId;
						h->oldValue = old;
						h->newValue = static_cast<float>(i);
						APP->history->push(h);
					}
				));
			}
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
};

// Shows what the Axis and Prime faders select
struct MirrorReadout : Widget {
	XLimitJIAutotuner* mModule = nullptr;
	bool mIsPrime = false;
	bool mIsFlow = false;
	bool mIsBeat = false;

	void draw(const DrawArgs& args) override {
		OledPillHelper::drawSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, XLimitJIAutotuner::resolveDarkTheme(mModule));
		Widget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (layer != 1 || !font) return;
		const bool isDark = XLimitJIAutotuner::resolveDarkTheme(mModule);
		const bool on = !mModule || (mIsFlow ? mModule->mUiFlowOn.load(std::memory_order_relaxed) : mIsBeat ? mModule->mUiBeatHz.load(std::memory_order_relaxed) > 0.f : mModule->mUiMirrorOn.load(std::memory_order_relaxed));
		std::string value = mIsPrime ? "all" : "1 <> 3/2", hint = mIsPrime ? "primes" : "negative harmony";
		if (mModule && mIsPrime) {
			const int idx = mModule->mUiMirrorPrime.load(std::memory_order_relaxed);
			value = mModule->mirrorPrimeText(idx);
			if (idx > 0 && value != "all") value = value.substr(5); // "only 5" -> "5"
			hint = (idx > 0) ? "prime" : "primes";
		}
		else if (mIsFlow) {
			const float hd = mModule ? mModule->mUiFlowHd.load(std::memory_order_relaxed) : 1.6f;
			value = (hd < 0.f) ? "-" : string::f("%+.1f HD", hd);
			hint = (hd < 0.f) ? "no last chord" : "to last chord";
		}
		else if (mIsBeat) {
			const float hz = mModule ? mModule->mUiBeatHz.load(std::memory_order_relaxed) : 0.f;
			const bool clocked = mModule && mModule->beatIsClocked();
			value = (hz <= 0.f) ? "off" : string::f((hz < 1.f) ? "%.2f" : "%.1f", hz);
			hint = "Hz";
			if (clocked) {
				const auto& ratio = vsworld::getAutotunerBeatRatios()[mModule->mUiBeatRatio.load(std::memory_order_relaxed)];
				value = ratio.shortLabel;
				hint = ratio.hint;
			}
		}
		else if (mModule) {
			const int axis = mModule->mUiMirrorAxis.load(std::memory_order_relaxed);
			const float cents = mModule->mUiMirrorAxisCents.load(std::memory_order_relaxed);
			const int follow = mModule->mirrorFollow();
			value = mModule->mirrorAxisText(axis, follow);
			hint = mModule->mirrorAxisHint(axis, cents, follow);
		}
		NVGcolor main = isDark ? nvgRGB(242, 230, 255) : nvgRGB(232, 242, 255);
		NVGcolor sub = nvgRGB(255, 206, 95);
		main.a = on ? 0.95f : 0.45f;
		sub.a = on ? 0.9f : 0.4f;
		OledPillHelper::drawCenteredText(args.vg, font->handle, box.size.x * 0.5f, box.size.y * 0.33f, value.c_str(), (value.size() > 12) ? 9.f : (value.size() > 9) ? 10.5f : 12.f, main);
		OledPillHelper::drawCenteredText(args.vg, font->handle, box.size.x * 0.5f, box.size.y * 0.75f, hint.c_str(), 8.2f, sub);
	}
};

// Name of the Mirror jack, "Trig" while it takes triggers
struct MirrorJackLabel : Widget {
	XLimitJIAutotuner* mModule = nullptr;
	std::shared_ptr<Svg> mSvgs[2][2]; // [dark][trigger]

	MirrorJackLabel() {
		box.size = mm2px(Vec(12.f, 4.f));
		// Same outlines (Arial Bold) as the labels in the panel SVG
		static const char* paths[2] = {
			"M4.5178 2.6473V2.3940H5.1720V2.9929Q5.0766 3.0852 4.8957 3.1554Q4.7147 3.2256 4.5291 3.2256Q4.2932 3.2256 4.1179 3.1267Q3.9426 3.0277 3.8544 2.8437Q3.7662 2.6596 3.7662 2.4433Q3.7662 2.2084 3.8646 2.0259Q3.9631 1.8434 4.1528 1.7460Q4.2973 1.6711 4.5127 1.6711Q4.7926 1.6711 4.9500 1.7885Q5.1074 1.9060 5.1525 2.1131L4.8510 2.1695Q4.8193 2.0587 4.7316 1.9947Q4.6439 1.9306 4.5127 1.9306Q4.3137 1.9306 4.1963 2.0567Q4.0789 2.1828 4.0789 2.4310Q4.0789 2.6986 4.1979 2.8324Q4.3168 2.9662 4.5096 2.9662Q4.6050 2.9662 4.7008 2.9288Q4.7967 2.8914 4.8654 2.8380V2.6473ZM5.6652 2.4433 5.4037 2.3961Q5.4478 2.2382 5.5555 2.1623Q5.6632 2.0864 5.8754 2.0864Q6.0682 2.0864 6.1625 2.1321Q6.2569 2.1777 6.2953 2.2479Q6.3338 2.3182 6.3338 2.5058L6.3307 2.8421Q6.3307 2.9857 6.3445 3.0539Q6.3584 3.1221 6.3963 3.2000H6.1113Q6.1000 3.1713 6.0836 3.1149Q6.0764 3.0893 6.0733 3.0811Q5.9995 3.1528 5.9154 3.1887Q5.8313 3.2246 5.7360 3.2246Q5.5678 3.2246 5.4709 3.1333Q5.3740 3.0421 5.3740 2.9026Q5.3740 2.8104 5.4181 2.7381Q5.4622 2.6658 5.5417 2.6273Q5.6211 2.5889 5.7708 2.5602Q5.9728 2.5222 6.0508 2.4894V2.4607Q6.0508 2.3776 6.0097 2.3423Q5.9687 2.3069 5.8549 2.3069Q5.7780 2.3069 5.7349 2.3371Q5.6919 2.3674 5.6652 2.4433ZM6.0508 2.6771Q5.9954 2.6955 5.8754 2.7211Q5.7554 2.7468 5.7185 2.7714Q5.6621 2.8114 5.6621 2.8729Q5.6621 2.9334 5.7073 2.9775Q5.7524 3.0216 5.8221 3.0216Q5.9000 3.0216 5.9708 2.9703Q6.0231 2.9313 6.0395 2.8750Q6.0508 2.8380 6.0508 2.7345ZM7.1172 2.1110V2.3407H6.9203V2.7796Q6.9203 2.9129 6.9259 2.9349Q6.9316 2.9570 6.9516 2.9713Q6.9716 2.9857 7.0003 2.9857Q7.0403 2.9857 7.1161 2.9580L7.1407 3.1815Q7.0403 3.2246 6.9131 3.2246Q6.8352 3.2246 6.7726 3.1985Q6.7101 3.1723 6.6809 3.1308Q6.6516 3.0893 6.6404 3.0185Q6.6311 2.9683 6.6311 2.8155V2.3407H6.4989V2.1110H6.6311V1.8947L6.9203 1.7265V2.1110ZM7.9477 2.8534 8.2348 2.9016Q8.1795 3.0595 8.0600 3.1421Q7.9406 3.2246 7.7611 3.2246Q7.4771 3.2246 7.3407 3.0390Q7.2330 2.8903 7.2330 2.6637Q7.2330 2.3930 7.3745 2.2397Q7.5160 2.0864 7.7324 2.0864Q7.9754 2.0864 8.1159 2.2469Q8.2564 2.4074 8.2502 2.7386H7.5283Q7.5314 2.8667 7.5981 2.9380Q7.6647 3.0093 7.7642 3.0093Q7.8319 3.0093 7.8780 2.9724Q7.9241 2.9354 7.9477 2.8534ZM7.9641 2.5622Q7.9611 2.4371 7.8995 2.3720Q7.8380 2.3069 7.7498 2.3069Q7.6555 2.3069 7.5940 2.3756Q7.5324 2.4443 7.5335 2.5622Z",
			"M4.5081 3.2000V1.9511H4.0620V1.6968H5.2566V1.9511H4.8116V3.2000ZM5.7262 3.2000H5.4381V2.1110H5.7057V2.2659Q5.7744 2.1562 5.8293 2.1213Q5.8841 2.0864 5.9539 2.0864Q6.0523 2.0864 6.1436 2.1408L6.0543 2.3920Q5.9815 2.3448 5.9190 2.3448Q5.8585 2.3448 5.8165 2.3781Q5.7744 2.4115 5.7503 2.4986Q5.7262 2.5858 5.7262 2.8637ZM6.2676 1.9634V1.6968H6.5558V1.9634ZM6.2676 3.2000V2.1110H6.5558V3.2000ZM6.8244 3.2718 7.1536 3.3118Q7.1618 3.3692 7.1915 3.3907Q7.2325 3.4215 7.3207 3.4215Q7.4335 3.4215 7.4899 3.3876Q7.5278 3.3651 7.5473 3.3148Q7.5606 3.2790 7.5606 3.1826V3.0236Q7.4314 3.2000 7.2346 3.2000Q7.0151 3.2000 6.8870 3.0144Q6.7865 2.8678 6.7865 2.6494Q6.7865 2.3756 6.9182 2.2310Q7.0500 2.0864 7.2458 2.0864Q7.4479 2.0864 7.5791 2.2638V2.1110H7.8488V3.0882Q7.8488 3.2810 7.8170 3.3764Q7.7852 3.4717 7.7278 3.5261Q7.6704 3.5804 7.5745 3.6112Q7.4786 3.6419 7.3320 3.6419Q7.0551 3.6419 6.9393 3.5471Q6.8234 3.4522 6.8234 3.3066Q6.8234 3.2923 6.8244 3.2718ZM7.0818 2.6330Q7.0818 2.8063 7.1490 2.8867Q7.2161 2.9672 7.3146 2.9672Q7.4202 2.9672 7.4930 2.8847Q7.5658 2.8021 7.5658 2.6401Q7.5658 2.4709 7.4960 2.3889Q7.4263 2.3069 7.3197 2.3069Q7.2161 2.3069 7.1490 2.3874Q7.0818 2.4679 7.0818 2.6330Z"
		};
		for (int dark = 0; dark < 2; dark++) {
			for (int trig = 0; trig < 2; trig++) {
				mSvgs[dark][trig] = std::make_shared<Svg>();
				mSvgs[dark][trig]->loadString(std::string("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"12mm\" height=\"4mm\" viewBox=\"0 0 12 4\"><path d=\"")
					+ paths[trig] + "\" fill=\"" + (dark ? "#ffffff" : "#000000") + "\" /></svg>");
			}
		}
	}

	void draw(const DrawArgs& args) override {
		const bool trig = mModule && mModule->mMirrorTrigMode.load(std::memory_order_relaxed);
		const auto& svg = mSvgs[XLimitJIAutotuner::resolveDarkTheme(mModule)][trig];
		if (svg->handle) window::svgDraw(args.vg, svg->handle);
	}
};

// While the axis is quantized, the fader settles on the position it has chosen
struct AxisSlider : vsworld::VsSlider<XLimitJIAutotuner> {
	void onDragEnd(const DragEndEvent& e) override {
		auto* m = static_cast<XLimitJIAutotuner*>(module);
		if (m && e.button == GLFW_MOUSE_BUTTON_LEFT && m->axisIsQuantized()) {
			auto* pq = getParamQuantity();
			const double semis = pq->getValue() * m->mAxisEquaveOct.load(std::memory_order_relaxed) + m->mUiMirrorAxisCv.load(std::memory_order_relaxed);
			const int step = m->nearestAxisStep(m->axisPitchAt(semis));
			// Top and bottom of the fader are the same position, stay at the near one
			const float value = m->axisFaderValue(m->axisSemisAt(m->mAxisStepPitch[step].load(std::memory_order_relaxed)));
			pq->setValue(value + 12.f * std::round((pq->getValue() - value) / 12.f));
		}
		VsSlider::onDragEnd(e);
	}
};

struct XLimitJIAutotunerWidget : ModuleWidget {
	using Slider = vsworld::VsSlider<XLimitJIAutotuner>;

	XLimitJIAutotunerWidget(XLimitJIAutotuner* module) {
		setModule(module);
		setPanel(new AutotunerPanel(module));

		auto addThemedScrew = [&](Vec pos) {
			AutotunerScrew* screw = createWidget<AutotunerScrew>(pos);
			screw->setModule(module);
			addChild(screw);
		};
		addThemedScrew(Vec(RACK_GRID_WIDTH, 0));
		addThemedScrew(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0));
		addThemedScrew(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));
		addThemedScrew(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));

		// === Columns 1 & 2 (x = 4.6..168.2 mm): Original 34 HP Monzo Table + Interactive Tuning Circle ===
		RowReadoutsDisplay* rowReadouts = createWidget<RowReadoutsDisplay>(mm2px(Vec(31.5f, 21.5f)));
		rowReadouts->setModule(module);
		addChild(rowReadouts);

		ModeReadoutsDisplay* modeReadouts = createWidget<ModeReadoutsDisplay>(mm2px(Vec(69.0f, 100.5f)));
		modeReadouts->setModule(module);
		addChild(modeReadouts);

		for (int i = 0; i < XLimitJIAutotuner::NUM_GENERATORS; i++) {
			float y = 26.0f + i * 9.0f;
			addParam(createParamCentered<Trimpot>(mm2px(Vec(17.5f, y)), module, XLimitJIAutotuner::H0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(27.5f, y)), module, XLimitJIAutotuner::S0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(53.0f, y)), module, XLimitJIAutotuner::LB0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(63.0f, y)), module, XLimitJIAutotuner::UB0_PARAM + i));
			addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(89.2f, y)), module, XLimitJIAutotuner::BOUNDS0_LIGHT + i));
		}

		addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(89.2f, 14.35f)), module, XLimitJIAutotuner::MONZO_LIGHT));

		TuningCircle* myWidget = createWidget<TuningCircle>(mm2px(Vec(96.2f, 21.5f)));
		myWidget->setSize(mm2px(Vec(72.0f, 72.0f)));
		myWidget->setModule(module);
		addChild(myWidget);

		auto* spaceBtn = createParamCentered<OledCircleToggleButton>(mm2px(Vec(163.8f, 25.9f)), module, XLimitJIAutotuner::SPACE_PARAM);
		spaceBtn->configure(2.15f);
		spaceBtn->box.pos = mm2px(Vec(163.8f, 25.9f)).minus(spaceBtn->box.size.div(2));
		addParam(spaceBtn);

		auto* imageBtn = createParamCentered<OledCircleToggleButton>(mm2px(Vec(132.2f, 57.5f)), module, XLimitJIAutotuner::IMAGE_PARAM);
		imageBtn->configure(TuningCircleBg::BUTTON_RADIUS_MM);
		imageBtn->box.pos = mm2px(Vec(132.2f, 57.5f)).minus(imageBtn->box.size.div(2));
		addParam(imageBtn);

		// === Column 3 (x = 171.5..208.9 mm): Mirror ===
		using M = XLimitJIAutotuner;
		auto addReadout = [&](float x, float w, bool isPrime, bool isFlow = false, bool isBeat = false) {
			auto* readout = createWidget<MirrorReadout>(mm2px(Vec(x, 21.6f)));
			readout->box.size = mm2px(Vec(w, 8.6f));
			readout->mModule = module;
			readout->mIsPrime = isPrime;
			readout->mIsFlow = isFlow;
			readout->mIsBeat = isBeat;
			addChild(readout);
		};
		addReadout(171.5f, 24.9f, false);
		addReadout(197.0f, 11.9f, true);
		addReadout(212.2f, 23.1f, false, true);
		addReadout(236.4f, 23.1f, false, false, true);

		addParam(createLightParamCentered<VCVLightBezelLatch<YellowLight>>(mm2px(Vec(177.5f, 50.0f)), module, M::MIRROR_PARAM, M::MIRROR_LIGHT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(177.5f, 85.8f)), module, M::MIRROR_GATE_INPUT));
		auto addFader = [&](float x, int param, int attParam, int input, NVGcolor dark, NVGcolor light, float preview, int ticks, float faderShift = 0.f) {
			const Vec pos = mm2px(Vec(x + faderShift, 50.0f));
			Slider* fader = (param == M::MIRROR_AXIS_PARAM) ? createParamCentered<AxisSlider>(pos, module, param) : createParamCentered<Slider>(pos, module, param);
			fader->configure(Vec(7.6f, 22.2f), dark, light, preview, ticks);
			addParam(fader);
			// Bipolar CV attenuverter above its CV jack
			addParam(createParamCentered<Trimpot>(mm2px(Vec(x, 74.2f)), module, attParam));
			addInput(createInputCentered<AutotunerPort>(mm2px(Vec(x, 85.8f)), module, input));
		};
		addFader(190.2f, M::MIRROR_AXIS_PARAM, M::MIRROR_AXIS_CV_PARAM, M::MIRROR_AXIS_INPUT, nvgRGB(255, 204, 78), nvgRGB(235, 165, 30), 7.f / 12.f, 13);
		addFader(202.9f, M::MIRROR_PRIME_PARAM, M::MIRROR_PRIME_CV_PARAM, M::MIRROR_PRIME_INPUT, nvgRGB(190, 115, 255), nvgRGB(145, 70, 235), 0.f, 9);

		// === Column 4 (x = 212.0..259.7 mm, same grid as Mirror): how a chord follows the last one, and how it beats ===
		// Each fader stands between its two jacks
		addFader(216.8f, M::FLOW_PARAM, M::FLOW_CV_PARAM, M::FLOW_INPUT, nvgRGB(110, 240, 190), nvgRGB(20, 175, 125), 0.f, 5, 6.35f);
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<GreenLight>>>(mm2px(Vec(229.5f, 74.2f)), module, M::FLOW_RESET_PARAM, M::FLOW_RESET_LIGHT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(229.5f, 85.8f)), module, M::FLOW_RESET_INPUT));
		addFader(242.2f, M::BEAT_PARAM, M::BEAT_CV_PARAM, M::BEAT_INPUT, nvgRGB(255, 130, 175), nvgRGB(225, 60, 120), 0.f, 9, 6.35f);
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(254.9f, 85.8f)), module, M::BEAT_CLOCK_INPUT));

		auto* mirrorLabel = createWidget<MirrorJackLabel>(mm2px(Vec(177.5f - 6.0f, 90.0f)));
		mirrorLabel->mModule = module;
		addChild(mirrorLabel);

		// === Bottom Row (y = 100.0..122.5 mm) ===
		// Under Col 1 (4.6..84.0): In Box (V/Oct, Gate, Root) + Guess/Remap controls
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(11.8f, 111.5f)), module, XLimitJIAutotuner::VIN_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(26.0f, 111.5f)), module, XLimitJIAutotuner::GATE_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(40.2f, 111.5f)), module, XLimitJIAutotuner::ROOT_INPUT));

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(54.2f, 104.5f)), module, XLimitJIAutotuner::GUESS_PARAM, XLimitJIAutotuner::GUESS_LIGHT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(63.7f, 104.5f)), module, XLimitJIAutotuner::GUESSBOUND_PARAM));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(54.2f, 117.2f)), module, XLimitJIAutotuner::REMAP_PARAM, XLimitJIAutotuner::REMAP_LIGHT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(63.7f, 117.2f)), module, XLimitJIAutotuner::REMAPKEYS_PARAM));

		// Under Col 2 (85.5..168.2): Chord/Tenney Dropdowns + Out box
		addParam(createParamCentered<ChordModeDropdown>(mm2px(Vec(86.2f + 26.0f * 0.5f, 104.5f)), module, XLimitJIAutotuner::EUCLID_PARAM));
		addParam(createParamCentered<TenneyMetricDropdown>(mm2px(Vec(86.2f + 26.0f * 0.5f, 117.2f)), module, XLimitJIAutotuner::TENNEY_METRIC_PARAM));

		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(123.3f, 111.5f)), module, M::TRIG_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(137.5f, 111.5f)), module, M::VOUT_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(151.7f, 111.5f)), module, M::VROOT_OUTPUT));

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<YellowLight>>>(mm2px(Vec(171.0f, 111.5f)), module, M::MIRROR_QUANTIZE_PARAM, M::MIRROR_QUANTIZE_LIGHT));
		auto* axisMode = createParamCentered<MirrorDropdown>(mm2px(Vec(190.1f, 111.5f)), module, M::MIRROR_MODE_PARAM);
		axisMode->mShort = {"INVERSION", "TRANSPOSE"};
		addParam(axisMode);
		auto* voicing = createParamCentered<MirrorDropdown>(mm2px(Vec(214.6f, 111.5f)), module, M::MIRROR_VOICING_PARAM);
		voicing->mShort = {"CHORD", "NOTE", "REAL INV"};
		voicing->mIsVoicing = true;
		addParam(voicing);
	}

	void step() override {
		if (auto* m = getModule<XLimitJIAutotuner>()) {
			m->inputInfos[XLimitJIAutotuner::MIRROR_GATE_INPUT]->name = m->mMirrorTrigMode.load(std::memory_order_relaxed)
				? "Mirror trigger (each one switches the Mirror button)" : "Mirror gate (flips the Mirror button while high)";
		}
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		XLimitJIAutotuner* module = getModule<XLimitJIAutotuner>();
		if (!module)
			return;

		menu->addChild(new MenuSeparator);
		menu->addChild(createBoolMenuItem("Hold (latch on gate)", "",
			[=]() { return module->params[XLimitJIAutotuner::HOLD_PARAM].getValue() >= 0.5f; },
			[=](bool v) { module->params[XLimitJIAutotuner::HOLD_PARAM].setValue(v ? 1.f : 0.f); }
		));
		menu->addChild(createMenuItem("Unmute all notes in the Tuning Circle", "", [=]() {
			module->mPendingClearMask.store(true, std::memory_order_release);
		}));

		static const char* followLabels[vsworld::NUM_MIRROR_FOLLOWS] = {
			"Off (fader)", "P: C > Cm, keeps the fifth", "R: C > Am, keeps the major third", "L: C > Em, keeps the minor third"
		};
		static const char* followShort[vsworld::NUM_MIRROR_FOLLOWS] = {"Off", "P", "R", "L"};
		menu->addChild(createSubmenuItem("Mirror axis follows the chord", followShort[clamp(module->mMirrorFollow.load(std::memory_order_relaxed), 0, vsworld::NUM_MIRROR_FOLLOWS - 1)],
			[=](Menu* subMenu) {
				for (int i = 0; i < vsworld::NUM_MIRROR_FOLLOWS; i++) {
					subMenu->addChild(createCheckMenuItem(followLabels[i], "",
						[=]() { return module->mMirrorFollow.load(std::memory_order_relaxed) == i; },
						[=]() { module->mMirrorFollow.store(i, std::memory_order_relaxed); }
					));
				}
			}
		));

		menu->addChild(createSubmenuItem("Mirror input", module->mMirrorTrigMode.load(std::memory_order_relaxed) ? "Trigger" : "Gate",
			[=](Menu* subMenu) {
				static const char* labels[2] = {"Gate (flips the button while high)", "Trigger (each one switches the button)"};
				for (int i = 0; i < 2; i++) {
					subMenu->addChild(createCheckMenuItem(labels[i], "",
						[=]() { return module->mMirrorTrigMode.load(std::memory_order_relaxed) == (i == 1); },
						[=]() { module->mMirrorTrigMode.store(i == 1, std::memory_order_relaxed); }
					));
				}
			}
		));

		menu->addChild(createMenuItem("Export Tuning as Scala (.scl)...", "", [=]() {
			osdialog_filters* filters = osdialog_filters_parse("Scala Tuning (*.scl):scl");
			char* pathC = osdialog_file(OSDIALOG_SAVE, nullptr, "VsWorld_XLimit.scl", filters);
			if (filters) osdialog_filters_free(filters);
			if (pathC) {
				std::string path(pathC);
				std::free(pathC);
				if (path.size() < 4 || path.substr(path.size() - 4) != ".scl") {
					path += ".scl";
				}
				std::vector<float> angs, sp;
				const double eqOct = module->copyScaleAngles(angs, sp);
				std::vector<float> muted;
				module->copyMutedAngles(muted);
				std::vector<float> filtered;
				for (float a : angs) {
					bool m = false;
					for (float ma : muted) {
						const float d = std::fabs(a - ma);
						if (d <= 3.5f / 1200.f || std::fabs(d - static_cast<float>(eqOct)) <= 3.5f / 1200.f) { m = true; break; }
					}
					if (!m) filtered.push_back(a);
				}
				const int eqP = static_cast<int>(std::round(std::exp2(eqOct)));
				vsworld::exportTuningToScalaFile(path, "V's World X-Limit JI Autotuner", filtered, eqP);
			}
		}));

		menu->addChild(new MenuSeparator);
		vsworld::appendGlobalPanelThemeMenu(menu);

		static const char* limitRightLabels[XLimitJIAutotuner::NUM_MONZO_LIMITS] = {
			"1e6 (~24 MB)",
			"1e7 (~240 MB)",
			"1e8 (~2.4 GB)"
		};
		menu->addChild(createSubmenuItem("Monzo table limit",
			limitRightLabels[module->getMonzoLimitIndex()],
			[=](Menu* subMenu) {
				size_t curCount = module->getBuiltMonzoCount();
				std::string countStr = std::to_string(curCount);
				for (int p = static_cast<int>(countStr.size()) - 3; p > 0; p -= 3) {
					countStr.insert(static_cast<size_t>(p), ",");
				}
				double curMB = static_cast<double>(curCount * sizeof(XLimitJIAutotuner::Monzo)) / (1000.0 * 1000.0);
				char curBuf[80];
				if (curMB >= 1000.0) {
					std::snprintf(curBuf, sizeof(curBuf), "Current: %s (%.2f GB RAM)", countStr.c_str(), curMB / 1000.0);
				}
				else if (curMB >= 1.0) {
					std::snprintf(curBuf, sizeof(curBuf), "Current: %s (%.1f MB RAM)", countStr.c_str(), curMB);
				}
				else {
					std::snprintf(curBuf, sizeof(curBuf), "Current: %s (%.1f KB RAM)", countStr.c_str(), curMB * 1000.0);
				}
				subMenu->addChild(createMenuLabel(curBuf));
				subMenu->addChild(new MenuSeparator);

				static const char* labels[XLimitJIAutotuner::NUM_MONZO_LIMITS] = {
					"1,000,000 (1e6 — max ~24 MB RAM, default)",
					"10,000,000 (1e7 — max ~240 MB RAM)",
					"100,000,000 (1e8 — max ~2.4 GB RAM)"
				};
				int curIdx = module->getMonzoLimitIndex();
				for (int i = 0; i < XLimitJIAutotuner::NUM_MONZO_LIMITS; i++) {
					subMenu->addChild(createCheckMenuItem(labels[i], "",
						[=]() { return curIdx == i; },
						[=]() { module->setMonzoLimitIndex(i); }
					));
				}
			}
		));
	}
};


Model* modelXLimitJIAutotuner = createModel<XLimitJIAutotuner, XLimitJIAutotunerWidget>("XLimitJIAutotuner2");