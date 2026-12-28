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

		// 60 HP Flagship Adaptive Intonation & Performance params (strictly appended!)
		PRESET_PARAM,
		TRANSPOSE_PARAM,
		HOLD_PARAM,
		RESET_DRIFT_PARAM,
		CLEAR_MASK_PARAM,
		PULL_PARAM,
		MEMORY_PARAM,
		GRAVITY_PARAM,
		RETUNE_PARAM,
		VIBRATO_PARAM,
		LIMIT_PARAM,
		PULL_CV_PARAM,
		MEMORY_CV_PARAM,
		GRAVITY_CV_PARAM,
		RETUNE_CV_PARAM,
		VIBRATO_CV_PARAM,
		LIMIT_CV_PARAM,
		TUNING_A_PARAM,
		TUNING_B_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		VIN_INPUT,
		ROOT_INPUT,
		GATE_INPUT,

		// 60 HP Flagship CV & Trigger inputs (strictly appended!)
		PULL_CV_INPUT,
		MEMORY_CV_INPUT,
		GRAVITY_CV_INPUT,
		RETUNE_CV_INPUT,
		VIBRATO_CV_INPUT,
		LIMIT_CV_INPUT,
		AB_TRIG_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		VOUT_OUTPUT,

		// 60 HP Flagship Harmonic Intelligence outputs (strictly appended!)
		TRIG_OUTPUT,
		VROOT_OUTPUT,
		HD_OUTPUT,
		ERROR_OUTPUT,
		DRIFT_OUTPUT,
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

		// 60 HP Flagship LEDs (appended)
		HOLD_LIGHT,
		TUNING_A_LIGHT,
		TUNING_B_LIGHT,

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
	std::atomic<float> mUiLiveDriftCents{0.f};
	std::atomic<uint64_t> mUiHudVersion{0};
	std::string mUiRatioLine;
	std::string mPendingRatioLine;
	bool mHudSnapshotDirty = false;

	// Tuning A/B Snapshots
	struct TuningSnapshot {
		int h[NUM_GENERATORS]{ 2, 3, 5, 7, 11, 13, 17, 19 };
		int s[NUM_GENERATORS]{ 1, 1, 1, 1, 1, 1, 1, 1 };
		int lb[NUM_GENERATORS]{ -30, -2, -1, 0, 0, 0, 0, 0 };
		int ub[NUM_GENERATORS]{ 30, 3, 1, 0, 0, 0, 0, 0 };
		int tenneyMetric = TENNEY_OCTAVE_EQUIV;
		int chordMode = CHORD_WITH_ROOT;
		float guessBounds = 50.f;
		std::vector<float> mutedAngles;
	};
	TuningSnapshot mTuningSlots[2]{};
	mutable std::mutex mSlotMutex; // Guards mTuningSlots (autosave reads them while the audio thread runs)
	std::atomic<int> mActiveTuningSlot{0};
	std::atomic<int> mPendingTuningCmd{0}; // 1=select A, 2=select B, 3=store A, 4=store B
	std::atomic<int> mPendingPresetLoad{-1};
	std::atomic<bool> mPendingResetDrift{false};
	std::atomic<bool> mPendingClearMask{false};

	// Flagship Adaptive JI, Vibrato, Retune Glide, Hold & 6-Out state (float64 V/Oct precision!)
	vsworld::AdaptiveJiState mAdaptive{};
	std::array<double, PORT_MAX_CHANNELS> mSolvedTargetV{}; // Root + lattice pitch, WITHOUT drift and transpose
	std::array<double, PORT_MAX_CHANNELS> mVoiceDriftOct{};  // Follows the live drift while held, frozen on release
	std::array<double, PORT_MAX_CHANNELS> mVoiceTransposeOct{};
	double mVRootDriftOct = 0.0;
	double mGravityElapsed = 0.0;
	bool mForceResolve = false;
	std::array<float, PORT_MAX_CHANNELS> mPrevSnappedHarmonic{};
	std::array<float, PORT_MAX_CHANNELS> mVinSnapAnchor{};
	std::array<double, PORT_MAX_CHANNELS> mSlewOut{};
	std::array<bool, PORT_MAX_CHANNELS> mSlewInit{};
	std::array<dsp::PulseGenerator, PORT_MAX_CHANNELS> mTrigPulses{};
	std::array<bool, PORT_MAX_CHANNELS> mPrevGateHigh{};
	float mLiveVRootVolts = 0.f;
	float mLiveHdTargetVolts = 0.f;
	float mLiveHdSmoothVolts = 0.f;
	float mSlewDriftOct = 0.f;

	// Cached control-rate flagship params (updated ONLY on ctrlTick -> zero 48 kHz exp/round overhead!)
	bool mCtrlInit = false;
	float mEffPull = 1.f;
	float mEffMemory = 0.f;
	float mEffGravity = 0.5f;
	float mEffRetuneSec = 0.f;
	float mEffVibrato = 0.f;
	float mEffLimit = 1.f;
	float mMaxAllowedTenney = 1e6f;
	double mTransposeOct = 0.0;
	bool mHoldOn = false;
	float mRetuneAlpha = 1.f;
	float mLastRetuneSec = -1.f;
	float mLastSampleTime = -1.f;
	float mCachedLimitKey = 1.f;
	double mCachedTransposeKey = 0.0;
	uint64_t mCachedMaskVer = 0;

	dsp::SchmittTrigger mAbTrigIn{};
	dsp::BooleanTrigger mResetDriftBtnTrig{};
	dsp::BooleanTrigger mClearMaskBtnTrig{};
	dsp::BooleanTrigger mTuningABtnTrig{};
	dsp::BooleanTrigger mTuningBBtnTrig{};
	int mLastPresetParam = 0;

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

			configParam(LB0_PARAM + i, -30.f, 30.f, defaultLb[i], "Lower Bound");
			paramQuantities[LB0_PARAM + i]->snapEnabled = true;

			configParam(UB0_PARAM + i, -30.f, 30.f, defaultUb[i], "Upper Bound");
			paramQuantities[UB0_PARAM + i]->snapEnabled = true;

			configLight(BOUNDS0_LIGHT + i, "Bounds invalid");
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

		// 60 HP Flagship Adaptive Intonation & Performance controls
		configSwitch(PRESET_PARAM, 0.f, static_cast<float>(vsworld::NUM_AUTOTUNER_PRESETS), 0.f,
			"Quick X-Limit Tuning Preset", {
				"5-Limit Chromatic", "7-Limit Lattice", "11-Limit Lattice", "13-Limit Lattice",
				"19-Limit Lattice", "Pythagorean Major", "Bohlen-Pierce (3:1)", "Septimal Blues",
				"31-EDO Approx", "Harmonic Series 1-16", "Custom"
			});
		configSwitch(TRANSPOSE_PARAM, 0.f, static_cast<float>(vsworld::NUM_AUTOTUNER_TRANSPOSE - 1), 0.f,
			"Microtonal Harmonic & Comma Transpose", {
				"0 (Off)", "+1 Oct (+2/1)", "-1 Oct (-2/1)", "+5th (+3/2)", "-5th (-3/2)",
				"+4th (+4/3)", "-4th (-4/3)", "+Maj3 (+5/4)", "-Maj3 (-5/4)",
				"+Syntonic Comma (+81/80)", "-Syntonic Comma (-81/80)",
				"+Septimal Comma (+64/63)", "-Septimal Comma (-64/63)"
			});
		configSwitch(HOLD_PARAM, 0.f, 1.f, 0.f, "Hold / Sample-and-Hold Latch on Gate", {"Off (Track Live)", "Hold (Latch)"});
		configButton(RESET_DRIFT_PARAM, "Reset Adaptive Comma Drift to 0.0c");
		configButton(CLEAR_MASK_PARAM, "Clear Tuning Circle Muted Notes");

		configParam(PULL_PARAM, 0.f, 1.f, 1.f, "JI Pull Strength (0% Raw Input -> 100% Pure JI)", "%", 0.f, 100.f);
		configParam(MEMORY_PARAM, 0.f, 1.f, 0.f, "Adaptive JI Common-Tone Comma Memory", "%", 0.f, 100.f);
		configParam(GRAVITY_PARAM, 0.f, 1.f, 0.5f, "Adaptive Root Gravity (prevents runaway comma drift)", "%", 0.f, 100.f);
		configParam(RETUNE_PARAM, 0.f, 0.5f, 0.f, "Retune Glide Speed (choral/string JI lock-in)", " ms", 0.f, 1000.f);
		configParam(VIBRATO_PARAM, 0.f, 1.f, 0.f, "Vibrato / Pitch-Bend Pass-Through around JI Target", "%", 0.f, 100.f);
		configParam(LIMIT_PARAM, 0.f, 1.f, 1.f, "Dynamic Tenney Complexity Ceiling (0% Pure Core -> 100% Full X-Limit)", "%", 0.f, 100.f);

		configParam(PULL_CV_PARAM, -1.f, 1.f, 0.f, "Pull CV Attenuverter", "%", 0.f, 100.f);
		configParam(MEMORY_CV_PARAM, -1.f, 1.f, 0.f, "Memory CV Attenuverter", "%", 0.f, 100.f);
		configParam(GRAVITY_CV_PARAM, -1.f, 1.f, 0.f, "Gravity CV Attenuverter", "%", 0.f, 100.f);
		configParam(RETUNE_CV_PARAM, -1.f, 1.f, 0.f, "Retune Glide CV Attenuverter", "%", 0.f, 100.f);
		configParam(VIBRATO_CV_PARAM, -1.f, 1.f, 0.f, "Vibrato CV Attenuverter", "%", 0.f, 100.f);
		configParam(LIMIT_CV_PARAM, -1.f, 1.f, 0.f, "Tenney Limit CV Attenuverter", "%", 0.f, 100.f);

		configButton(TUNING_A_PARAM, "Tuning Snapshot A (Click: recall, Shift+Click: store)");
		configButton(TUNING_B_PARAM, "Tuning Snapshot B (Click: recall, Shift+Click: store)");

		configLight(HOLD_LIGHT, "Hold Active");
		configLight(TUNING_A_LIGHT, "Tuning Snapshot A Active");
		configLight(TUNING_B_LIGHT, "Tuning Snapshot B Active");
		lights[HOLD_LIGHT].setBrightness(0.f);
		lights[TUNING_A_LIGHT].setBrightness(1.f);
		lights[TUNING_B_LIGHT].setBrightness(0.f);

		configInput(VIN_INPUT, "V/Oct");
		configInput(ROOT_INPUT, "Root V/Oct");
		configInput(GATE_INPUT, "Polyphonic Gate (optional — restricts chord solving & display to held voices)");
		configInput(PULL_CV_INPUT, "JI Pull Strength CV (±5 V)");
		configInput(MEMORY_CV_INPUT, "Adaptive Memory CV (±5 V)");
		configInput(GRAVITY_CV_INPUT, "Adaptive Gravity CV (±5 V)");
		configInput(RETUNE_CV_INPUT, "Retune Glide CV (±5 V)");
		configInput(VIBRATO_CV_INPUT, "Vibrato Pass-Through CV (±5 V)");
		configInput(LIMIT_CV_INPUT, "Dynamic Tenney Limit CV (±5 V)");
		configInput(AB_TRIG_INPUT, "Tuning A <-> B Toggle Trigger");

		configOutput(VOUT_OUTPUT, "V/Oct (Tuned X-Limit JI)");
		configOutput(TRIG_OUTPUT, "Polyphonic Ratio-Change Trigger (10 V, 10 ms)");
		configOutput(VROOT_OUTPUT, "Automatic Virtual Chord Fundamental (Mono V/Oct)");
		configOutput(HD_OUTPUT, "Live Tenney Harmonic Distance / Tension CV (0..10 V)");
		configOutput(ERROR_OUTPUT, "Polyphonic Cent Correction Δ¢ (±5 V = ±50c)");
		configOutput(DRIFT_OUTPUT, "Adaptive JI Accumulated Comma Drift (±5 V = ±50c)");

		configBypass(VIN_INPUT, VOUT_OUTPUT);

		// Preload Tuning Snapshot A = 5-Limit Chromatic, B = 7-Limit Lattice
		initDefaultTuningSlots();

		leftExpander.producerMessage = &mLeftExpanderMsg[0];
		leftExpander.consumerMessage = &mLeftExpanderMsg[1];
		rightExpander.producerMessage = &mRightExpanderMsg[0];
		rightExpander.consumerMessage = &mRightExpanderMsg[1];

		mParamDivider.setDivision(PARAM_CHECK_DIV);
	}

	void initDefaultTuningSlots() {
		const auto& presets = vsworld::getAutotunerPresets();
		auto fillFromPreset = [](TuningSnapshot& dst, const vsworld::AutotunerTuningPreset& p) {
			for (int i = 0; i < NUM_GENERATORS; i++) {
				dst.h[i] = p.h[i];
				dst.s[i] = p.s[i];
				dst.lb[i] = p.lb[i];
				dst.ub[i] = p.ub[i];
			}
			dst.tenneyMetric = p.tenneyMetric;
			dst.chordMode = CHORD_WITH_ROOT;
			dst.guessBounds = p.guessBounds;
			dst.mutedAngles.clear();
		};
		std::lock_guard<std::mutex> slotLock(mSlotMutex);
		fillFromPreset(mTuningSlots[0], presets[0]); // A = 5-Limit Chromatic
		fillFromPreset(mTuningSlots[1], presets[1]); // B = 7-Limit Lattice
		mActiveTuningSlot.store(0, std::memory_order_relaxed);
	}

	void capturePanelIntoSlot(TuningSnapshot& dst) {
		for (int i = 0; i < NUM_GENERATORS; i++) {
			dst.h[i] = clamp(static_cast<int>(std::round(params[H0_PARAM + i].getValue())), 1, 1024);
			dst.s[i] = clamp(static_cast<int>(std::round(params[S0_PARAM + i].getValue())), 1, 1024);
			dst.lb[i] = clamp(static_cast<int>(std::round(params[LB0_PARAM + i].getValue())), -30, 30);
			dst.ub[i] = clamp(static_cast<int>(std::round(params[UB0_PARAM + i].getValue())), -30, 30);
		}
		dst.tenneyMetric = getTenneyMetric();
		dst.chordMode = clamp(static_cast<int>(std::round(params[EUCLID_PARAM].getValue())), 0, 2);
		dst.guessBounds = clamp(params[GUESSBOUND_PARAM].getValue(), 1.f, 150.f);
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			dst.mutedAngles = mMutedAngles;
		}
	}

	void applySlotToPanel(const TuningSnapshot& src) {
		for (int i = 0; i < NUM_GENERATORS; i++) {
			params[H0_PARAM + i].setValue(static_cast<float>(src.h[i]));
			params[S0_PARAM + i].setValue(static_cast<float>(src.s[i]));
			params[LB0_PARAM + i].setValue(static_cast<float>(src.lb[i]));
			params[UB0_PARAM + i].setValue(static_cast<float>(src.ub[i]));
		}
		setTenneyMetric(src.tenneyMetric);
		params[EUCLID_PARAM].setValue(static_cast<float>(clamp(src.chordMode, 0, 2)));
		params[GUESSBOUND_PARAM].setValue(clamp(src.guessBounds, 1.f, 150.f));
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			mMutedAngles = src.mutedAngles;
		}
		mMaskDirty.store(true, std::memory_order_release);
		mMaskVersion.fetch_add(1, std::memory_order_release);
		mForceParamCheck.store(true, std::memory_order_release);
		syncPresetDropdownToCurrent();
	}

	void applyTuningPreset(int presetIdx) {
		if (presetIdx < 0 || presetIdx >= vsworld::NUM_AUTOTUNER_PRESETS) return;
		const auto& p = vsworld::getAutotunerPresets()[presetIdx];
		for (int i = 0; i < NUM_GENERATORS; i++) {
			params[H0_PARAM + i].setValue(static_cast<float>(p.h[i]));
			params[S0_PARAM + i].setValue(static_cast<float>(p.s[i]));
			params[LB0_PARAM + i].setValue(static_cast<float>(p.lb[i]));
			params[UB0_PARAM + i].setValue(static_cast<float>(p.ub[i]));
		}
		setTenneyMetric(p.tenneyMetric);
		// Narrow the Guess window for EDO presets, and undo exactly that when leaving them again
		static constexpr float EDO_BOUNDS = 19.f;
		const float curBounds = params[GUESSBOUND_PARAM].getValue();
		if (p.guessBounds < curBounds && p.guessBounds <= EDO_BOUNDS) {
			params[GUESSBOUND_PARAM].setValue(p.guessBounds);
		}
		else if (p.guessBounds > EDO_BOUNDS && curBounds == EDO_BOUNDS) {
			params[GUESSBOUND_PARAM].setValue(p.guessBounds);
		}
		params[PRESET_PARAM].setValue(static_cast<float>(presetIdx));
		mLastPresetParam = presetIdx;
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			mMutedAngles.clear();
		}
		mMaskDirty.store(true, std::memory_order_release);
		mMaskVersion.fetch_add(1, std::memory_order_release);
		mForceParamCheck.store(true, std::memory_order_release);
	}

	int detectMatchingPreset() const {
		const auto& presets = vsworld::getAutotunerPresets();
		const int curMetric = getTenneyMetric();
		for (int pi = 0; pi < vsworld::NUM_AUTOTUNER_PRESETS; pi++) {
			const auto& p = presets[pi];
			if (p.tenneyMetric != curMetric) continue;
			bool match = true;
			for (int i = 0; i < NUM_GENERATORS; i++) {
				const int lb = static_cast<int>(std::round(params[LB0_PARAM + i].value));
				const int ub = static_cast<int>(std::round(params[UB0_PARAM + i].value));
				if (lb != p.lb[i] || ub != p.ub[i]) { match = false; break; }
				if (lb != 0 || ub != 0) {
					const int h = static_cast<int>(std::round(params[H0_PARAM + i].value));
					const int s = static_cast<int>(std::round(params[S0_PARAM + i].value));
					if (h != p.h[i] || s != p.s[i]) { match = false; break; }
				}
			}
			if (match) return pi;
		}
		return vsworld::NUM_AUTOTUNER_PRESETS; // Custom
	}

	void syncPresetDropdownToCurrent() {
		const int detected = detectMatchingPreset();
		params[PRESET_PARAM].setValue(static_cast<float>(detected));
		mLastPresetParam = detected;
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
				if (mSlewOut[c] != mLastPublishedExpanderVout[c]) {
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
				msg->voutD[c] = mSlewOut[c];
				msg->vout[c] = static_cast<float>(mSlewOut[c]);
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
			mLastPublishedExpanderVout[c] = mSlewOut[c];
		}
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		initDefaultTuningSlots();
		clearMutedAngles();
		mAdaptive.reset();
		mSlewInit.fill(false);
		mForceParamCheck.store(true, std::memory_order_release);
		mOutOfMemory = false;
		mCachedMode = -1;
		mCachedActiveMask = 0;
		mCachedGateConnected = false;
		mChannelValid.fill(false);
	}

	static json_t* tuningSlotToJson(const TuningSnapshot& slot) {
		json_t* j = json_object();
		json_t* hJ = json_array();
		json_t* sJ = json_array();
		json_t* lbJ = json_array();
		json_t* ubJ = json_array();
		for (int i = 0; i < NUM_GENERATORS; i++) {
			json_array_append_new(hJ, json_integer(slot.h[i]));
			json_array_append_new(sJ, json_integer(slot.s[i]));
			json_array_append_new(lbJ, json_integer(slot.lb[i]));
			json_array_append_new(ubJ, json_integer(slot.ub[i]));
		}
		json_object_set_new(j, "h", hJ);
		json_object_set_new(j, "s", sJ);
		json_object_set_new(j, "lb", lbJ);
		json_object_set_new(j, "ub", ubJ);
		json_object_set_new(j, "tenneyMetric", json_integer(slot.tenneyMetric));
		json_object_set_new(j, "chordMode", json_integer(slot.chordMode));
		json_object_set_new(j, "guessBounds", json_real(slot.guessBounds));
		json_t* mJ = json_array();
		for (float a : slot.mutedAngles) json_array_append_new(mJ, json_real(a));
		json_object_set_new(j, "muted", mJ);
		return j;
	}

	static void tuningSlotFromJson(json_t* j, TuningSnapshot& slot) {
		if (!j || !json_is_object(j)) return;
		auto readArr = [&](const char* key, int* dst, int lo, int hi) {
			json_t* a = json_object_get(j, key);
			if (a && json_is_array(a)) {
				size_t n = std::min(json_array_size(a), static_cast<size_t>(NUM_GENERATORS));
				for (size_t i = 0; i < n; i++) {
					dst[i] = clamp(static_cast<int>(json_integer_value(json_array_get(a, i))), lo, hi);
				}
			}
		};
		readArr("h", slot.h, 1, 1024);
		readArr("s", slot.s, 1, 1024);
		readArr("lb", slot.lb, -30, 30);
		readArr("ub", slot.ub, -30, 30);
		if (json_t* x = json_object_get(j, "tenneyMetric")) slot.tenneyMetric = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_TENNEY_METRICS - 1);
		if (json_t* x = json_object_get(j, "chordMode")) slot.chordMode = clamp(static_cast<int>(json_integer_value(x)), 0, 2);
		if (json_t* x = json_object_get(j, "guessBounds")) slot.guessBounds = clamp(static_cast<float>(json_number_value(x)), 1.f, 150.f);
		slot.mutedAngles.clear();
		if (json_t* mJ = json_object_get(j, "muted")) {
			if (json_is_array(mJ)) {
				size_t n = std::min(json_array_size(mJ), static_cast<size_t>(MAX_MUTED_ANGLES));
				for (size_t i = 0; i < n; i++) {
					slot.mutedAngles.push_back(static_cast<float>(json_number_value(json_array_get(mJ, i))));
				}
			}
		}
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "monzoLimit", json_integer(getMonzoLimitIndex()));
		json_object_set_new(rootJ, "tenneyMetric", json_integer(getTenneyMetric()));
		{
			std::lock_guard<std::mutex> slotLock(mSlotMutex);
			json_object_set_new(rootJ, "activeSlot", json_integer(mActiveTuningSlot.load(std::memory_order_relaxed)));
			json_object_set_new(rootJ, "slotA", tuningSlotToJson(mTuningSlots[0]));
			json_object_set_new(rootJ, "slotB", tuningSlotToJson(mTuningSlots[1]));
		}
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
		if (json_t* sJ = json_object_get(rootJ, "activeSlot")) {
			mActiveTuningSlot.store(clamp(static_cast<int>(json_integer_value(sJ)), 0, 1), std::memory_order_relaxed);
		}
		{
			std::lock_guard<std::mutex> slotLock(mSlotMutex);
			if (json_t* jA = json_object_get(rootJ, "slotA")) tuningSlotFromJson(jA, mTuningSlots[0]);
			if (json_t* jB = json_object_get(rootJ, "slotB")) tuningSlotFromJson(jB, mTuningSlots[1]);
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
		syncPresetDropdownToCurrent();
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
		if (mAudioMutedCount <= 0 && mEffLimit >= 0.99f) {
			return fallback;
		}
		// Walk outward in order of distance, so the first allowed monzo is the nearest one. Staying within half
		// an equave reaches every pitch class without letting a note jump into a distant register.
		const int n = static_cast<int>(vec.size());
		const int baseIdx = static_cast<int>(std::distance(vec.begin(), lower));
		const double maxDist = 0.5 * std::max(1.0, eqOct) + 1e-6;
		auto searchAllowed = [&](float maxTenney) -> const Monzo* {
			int lo = baseIdx - 1;
			int hi = baseIdx;
			for (int budget = 131072; budget > 0; budget--) {
				const double dLo = (lo >= 0) ? (target - vec[lo].pitch) : 1e9;
				const double dHi = (hi < n) ? (vec[hi].pitch - target) : 1e9;
				if (!(std::min(dLo, dHi) <= maxDist)) break;
				const Monzo& m = (dLo < dHi) ? vec[lo--] : vec[hi++];
				if (m.tenney <= maxTenney && !isPitchMutedAudio(m.pitch, eqOct)) return &m;
			}
			return nullptr;
		};
		if (const Monzo* m = searchAllowed(mMaxAllowedTenney)) return m;
		// Nothing below the Limit ceiling nearby: still respect the mutes
		if (mAudioMutedCount > 0) {
			if (const Monzo* m = searchAllowed(1e9f)) return m;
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
			if (it->tenney <= mMaxAllowedTenney && !isPitchMutedAudio(it->pitch, eqOct)) {
				if (!bestValid || it->tenney < bestValid->tenney) {
					bestValid = &(*it);
				}
			}
		}
		// Everything in the window is muted or above the Limit ceiling: take the nearest allowed pitch outside it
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

			// First pass: prefer unmuted monzos within dynamic Tenney Limit ceiling
			for (auto it = lower; it != upper; ++it) {
				if (it->tenney > mMaxAllowedTenney || isPitchMutedAudio(it->pitch, eqOct)) continue;
				const float key = it->tenney + static_cast<float>(std::abs(it->pitch - target)) * 1e-3f;
				insertUnique(&(*it), key, tenneySlots);
			}
			// Everything in the window is muted or above the Limit ceiling: take the nearest allowed pitch outside it
			if (count == 0) {
				insertUnique(findClosestMonzoInSorted(target, eqOct), 0.f, tenneySlots);
			}

			if (!includeRoot && count < CHORD_MAX_CANDS) {
				// Also add closest-pitch candidates (for keys far from Root)
				std::array<const Monzo*, 4> nearPtrs{};
				std::array<float, 4> nearErrs{};
				int nearCount = 0;
				for (auto it = lower; it != upper; ++it) {
					if (it->tenney > mMaxAllowedTenney || isPitchMutedAudio(it->pitch, eqOct)) continue;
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

	void updateHarmonicTelemetry(
		int activeCount,
		const std::array<int, PORT_MAX_CHANNELS>& activeIdx,
		const std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS>& activeExps,
		float avgPairHd,
		double eqOct
	) {
		const int eqPrime = std::max(2, vsworld::autotunerIgnoredPrimeForMetric(getTenneyMetric()));
		if (activeCount <= 0) {
			mLiveHdTargetVolts = 0.f;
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
			actVolts[i] = static_cast<float>(mSolvedTargetV[c] + mVoiceTransposeOct[c]);
			expPtrs[i] = activeExps[i].data();
		}
		mLiveVRootVolts = vsworld::computeVirtualChordRoot(
			activeCount, actVolts.data(), expPtrs.data(), mUniqueLog2.data(), mNumPrimes, eqOct
		);

		// 2. Live Tenney Harmonic Distance / Tension CV (0..10 V)
		float hdVal = avgPairHd;
		if (activeCount == 1) {
			float rootT = 0.f;
			for (int p = 0; p < mNumPrimes; p++) {
				rootT += mUniqueLog2[p] * static_cast<float>(std::abs(activeExps[0][p]));
			}
			hdVal = rootT;
		}
		mUiLiveHd.store(hdVal, std::memory_order_relaxed);
		mLiveHdTargetVolts = clamp(hdVal * 1.15f, 0.f, 10.f);

		// 3. Exact Ratio HUD line (up to 4 lowest/active voices)
		mPendingRatioLine.clear();
		const int showN = std::min(activeCount, 4);
		for (int i = 0; i < showN; i++) {
			const int c = activeIdx[i];
			if (i > 0) mPendingRatioLine += " ";
			mPendingRatioLine += vsworld::formatMonzoRatioEquave(
				mUniquePrimes.data(), activeExps[i].data(), mNumPrimes, eqPrime, static_cast<double>(mCachedHarmonic[c])
			);
		}
		mHudSnapshotDirty = true;
	}

	void process(const ProcessArgs& args) override {
		const float dt = args.sampleTime;
		mGravityElapsed += dt;

		// Sample-accurate Tuning A <-> B toggle trigger input
		if (inputs[AB_TRIG_INPUT].isConnected() && mAbTrigIn.process(rescale(inputs[AB_TRIG_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			const int curSlot = clamp(mActiveTuningSlot.load(std::memory_order_relaxed), 0, 1);
			mPendingTuningCmd.store((1 - curSlot) + 1, std::memory_order_release);
		}

		const bool forced = mForceParamCheck.exchange(false, std::memory_order_acquire);
		const bool ctrlTick = forced || mParamDivider.process() || !mCtrlInit;
		if (ctrlTick) {
			mCtrlInit = true;

			// Handle queued Preset load, Tuning A/B recall/store, Reset Drift & Clear Mask commands
			const int reqPreset = mPendingPresetLoad.exchange(-1, std::memory_order_acq_rel);
			if (reqPreset >= 0 && reqPreset < vsworld::NUM_AUTOTUNER_PRESETS) {
				applyTuningPreset(reqPreset);
			}
			else {
				const int pParam = clamp(static_cast<int>(std::round(params[PRESET_PARAM].getValue())), 0, vsworld::NUM_AUTOTUNER_PRESETS);
				if (pParam != mLastPresetParam) {
					mLastPresetParam = pParam;
					if (pParam < vsworld::NUM_AUTOTUNER_PRESETS) {
						applyTuningPreset(pParam);
					}
				}
			}

			if (mResetDriftBtnTrig.process(params[RESET_DRIFT_PARAM].getValue() >= 0.5f)
				|| mPendingResetDrift.exchange(false, std::memory_order_acq_rel)) {
				mAdaptive.reset();
				mForceResolve = true;
				mSlewDriftOct = 0.f;
				mUiLiveDriftCents.store(0.f, std::memory_order_relaxed);
			}
			if (mClearMaskBtnTrig.process(params[CLEAR_MASK_PARAM].getValue() >= 0.5f)
				|| mPendingClearMask.exchange(false, std::memory_order_acq_rel)) {
				clearMutedAngles();
			}
			if (mTuningABtnTrig.process(params[TUNING_A_PARAM].getValue() >= 0.5f)) {
				mPendingTuningCmd.store(1, std::memory_order_release);
			}
			if (mTuningBBtnTrig.process(params[TUNING_B_PARAM].getValue() >= 0.5f)) {
				mPendingTuningCmd.store(2, std::memory_order_release);
			}

			const int tCmd = mPendingTuningCmd.exchange(0, std::memory_order_acq_rel);
			if (tCmd != 0) {
				std::unique_lock<std::mutex> slotLock(mSlotMutex, std::try_to_lock);
				if (!slotLock.owns_lock()) {
					// Slots are being saved right now: retry on the next tick unless a newer command arrived
					int expected = 0;
					mPendingTuningCmd.compare_exchange_strong(expected, tCmd, std::memory_order_acq_rel);
				}
				else if (tCmd == 1 || tCmd == 2) {
					const int tgt = tCmd - 1;
					const int cur = clamp(mActiveTuningSlot.load(std::memory_order_relaxed), 0, 1);
					if (tgt != cur) {
						capturePanelIntoSlot(mTuningSlots[cur]);
						mActiveTuningSlot.store(tgt, std::memory_order_relaxed);
						applySlotToPanel(mTuningSlots[tgt]);
					}
				}
				else if (tCmd == 3 || tCmd == 4) {
					const int tgt = tCmd - 3;
					capturePanelIntoSlot(mTuningSlots[tgt]);
					mActiveTuningSlot.store(tgt, std::memory_order_relaxed);
				}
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

			// Read 6 Flagship Cosmic Faders + 6 Bipolar CV Attenuverters (ONLY at 1.5 kHz ctrlTick!)
			const float pullCv = inputs[PULL_CV_INPUT].isConnected()
				? (inputs[PULL_CV_INPUT].getVoltage() * 0.2f * params[PULL_CV_PARAM].getValue()) : 0.f;
			const float memCv = inputs[MEMORY_CV_INPUT].isConnected()
				? (inputs[MEMORY_CV_INPUT].getVoltage() * 0.2f * params[MEMORY_CV_PARAM].getValue()) : 0.f;
			const float gravCv = inputs[GRAVITY_CV_INPUT].isConnected()
				? (inputs[GRAVITY_CV_INPUT].getVoltage() * 0.2f * params[GRAVITY_CV_PARAM].getValue()) : 0.f;
			const float retCv = inputs[RETUNE_CV_INPUT].isConnected()
				? (inputs[RETUNE_CV_INPUT].getVoltage() * 0.1f * params[RETUNE_CV_PARAM].getValue()) : 0.f;
			const float vibCv = inputs[VIBRATO_CV_INPUT].isConnected()
				? (inputs[VIBRATO_CV_INPUT].getVoltage() * 0.2f * params[VIBRATO_CV_PARAM].getValue()) : 0.f;
			const float limCv = inputs[LIMIT_CV_INPUT].isConnected()
				? (inputs[LIMIT_CV_INPUT].getVoltage() * 0.2f * params[LIMIT_CV_PARAM].getValue()) : 0.f;

			mEffPull = clamp(params[PULL_PARAM].getValue() + pullCv, 0.f, 1.f);
			mEffMemory = clamp(params[MEMORY_PARAM].getValue() + memCv, 0.f, 1.f);
			mEffGravity = clamp(params[GRAVITY_PARAM].getValue() + gravCv, 0.f, 1.f);
			mEffRetuneSec = clamp(params[RETUNE_PARAM].getValue() + retCv, 0.f, 0.5f);
			mEffVibrato = clamp(params[VIBRATO_PARAM].getValue() + vibCv, 0.f, 1.f);
			mEffLimit = clamp(params[LIMIT_PARAM].getValue() + limCv, 0.f, 1.f);
			mMaxAllowedTenney = (mEffLimit >= 0.99f) ? 1e6f : (1.6f + mEffLimit * 14.4f);

			const int trIdx = clamp(static_cast<int>(std::round(params[TRANSPOSE_PARAM].getValue())), 0, vsworld::NUM_AUTOTUNER_TRANSPOSE - 1);
			mTransposeOct = vsworld::getAutotunerTransposeOpts()[trIdx].octShift;
			mHoldOn = (params[HOLD_PARAM].getValue() >= 0.5f);

			if (std::fabs(mEffRetuneSec - mLastRetuneSec) > 1e-4f || dt != mLastSampleTime) {
				mRetuneAlpha = (mEffRetuneSec > 0.001f) ? (1.f - std::exp(-dt / (mEffRetuneSec * 0.32f))) : 1.f;
				mLastRetuneSec = mEffRetuneSec;
				mLastSampleTime = dt;
			}

			if (mEffMemory <= 0.005f && std::fabs(mAdaptive.driftOct) > 1e-6) {
				mAdaptive.driftOct = 0.0;
				mForceResolve = true;
				mUiLiveDriftCents.store(0.f, std::memory_order_relaxed);
			}
			if (mAdaptive.driftOct != 0.0) {
				mAdaptive.applyGravity(mGravityElapsed, mEffGravity);
				mUiLiveDriftCents.store(static_cast<float>(mAdaptive.driftOct * 1200.0), std::memory_order_relaxed);
			}
			mGravityElapsed = 0.0;

			updateCurrentParams();
			updateButtonLights();
			const int activeSlot = mActiveTuningSlot.load(std::memory_order_relaxed);
			lights[HOLD_LIGHT].setBrightness(mHoldOn ? 1.f : 0.f);
			lights[TUNING_A_LIGHT].setBrightness(activeSlot == 0 ? 1.f : 0.f);
			lights[TUNING_B_LIGHT].setBrightness(activeSlot == 1 ? 1.f : 0.f);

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
					syncPresetDropdownToCurrent();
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
		const bool trigConn = outputs[TRIG_OUTPUT].isConnected();
		const bool errConn = outputs[ERROR_OUTPUT].isConnected();
		if (trigConn) outputs[TRIG_OUTPUT].setChannels(channels);
		if (errConn) outputs[ERROR_OUTPUT].setChannels(channels);

		const float rootF = inputs[ROOT_INPUT].getVoltage();
		// Transpose is added after quantizing (see output stage); as a root offset it would be snapped away again
		const double baseNoDrift = static_cast<double>(rootF);
		const double eqOct = vsworld::autotunerEquaveOctForMetric(getTenneyMetric());
		const uint64_t scaleVersion = mScaleVersion.load(std::memory_order_relaxed);
		const uint64_t maskVersion = mAudioMaskVer;
		const ProcessMode mode = mActiveMode;
		const ChordMode chordMode = (mode == MODE_GUESS && channels > 1) ? mChordMode : CHORD_OFF;
		const int modeKey = static_cast<int>(mode) + (static_cast<int>(chordMode) * 16);
		const double modeParam = (mode == MODE_GUESS) ? mGuessBoundsOct
			: (mode == MODE_REMAP) ? mRemapKeysPerOct
			: 0.0;

		const bool globalDirty = mForceResolve
			|| (scaleVersion != mCachedScaleVersion)
			|| (maskVersion != mCachedMaskVer)
			|| (modeKey != mCachedMode)
			|| (modeParam != mCachedModeParam)
			|| (rootF != mCachedRoot)
			|| (std::fabs(mEffLimit - mCachedLimitKey) > 1e-2f)
			|| (std::fabs(mTransposeOct - mCachedTransposeKey) > 1e-6);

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

		std::array<float, PORT_MAX_CHANNELS> vins{};
		for (int c = 0; c < channels; c++) {
			// Hold: everything downstream sees the latched input until this voice's own gate rises
			const bool latched = mHoldOn && mChannelValid[c] && !gateRose[c];
			vins[c] = latched ? mCachedVin[c] : inputs[VIN_INPUT].getPolyVoltage(c);
		}

		// Vibrato / pitch-bend deadband: suppresses re-snapping while player bends smoothly around a locked ratio
		const float vibDeadbandOct = (mEffVibrato > 0.005f) ? (0.015f + 0.095f * mEffVibrato) : 0.f;

		auto needsResnapForVoice = [&](int c) -> bool {
			if (!mChannelValid[c]) return true;
			// A new gate is always a new note, even at the same voltage (root or scale may have changed meanwhile)
			if (gateRose[c]) return true;
			if (mHoldOn) return false;
			const uint16_t bit = static_cast<uint16_t>(1u << c);
			if ((activeMask & bit) && !(mCachedActiveMask & bit)) return true;
			const float dv = std::fabs(vins[c] - mVinSnapAnchor[c]);
			if (vibDeadbandOct > 0.f) {
				return dv > vibDeadbandOct;
			}
			return vins[c] != mCachedVin[c];
		};

		bool solvedNow = false;
		float solvedAvgHd = 0.f;
		std::array<std::array<int16_t, MAX_UNIQUE_PRIMES>, PORT_MAX_CHANNELS> activeExps{};

		if (chordMode != CHORD_OFF) {
			bool anyActiveChanged = globalDirty || (mHoldOn ? (gateConnected && anyGateRose) : maskChanged);
			for (int c = 0; c < channels; c++) {
				const bool active = ((activeMask >> c) & 1u) != 0;
				if (!active && !mChannelValid[c]) {
					const Monzo* m = findClosestMonzoGuess(static_cast<double>(vins[c]) - baseNoDrift, mGuessBoundsOct, eqOct);
					const double h = m ? m->pitch : (static_cast<double>(vins[c]) - baseNoDrift);
					mCachedVin[c] = vins[c];
					mVinSnapAnchor[c] = vins[c];
					mCachedHarmonic[c] = static_cast<float>(h);
					mPrevSnappedHarmonic[c] = static_cast<float>(h);
					mSolvedTargetV[c] = clampD(baseNoDrift + h, -10.0, 10.0);
					mVoiceDriftOct[c] = 0.0;
					mVoiceTransposeOct[c] = mTransposeOct;
					mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
					mChannelValid[c] = true;
				}
				if (active && needsResnapForVoice(c)) {
					anyActiveChanged = true;
				}
			}

			if (anyActiveChanged) {
				const double solveBase = baseNoDrift + ((mEffMemory > 0.005f) ? mAdaptive.driftOct : 0.0);
				std::array<double, PORT_MAX_CHANNELS> rawSolved{};

				if (activeCount >= 2) {
					std::array<double, PORT_MAX_CHANNELS> activeTargets{};
					std::array<double, PORT_MAX_CHANNELS> activeHarmonics{};
					for (int i = 0; i < activeCount; i++) {
						activeTargets[i] = static_cast<double>(vins[activeIdx[i]]) - solveBase;
					}
					solveChordGuess(activeCount, activeTargets.data(), mGuessBoundsOct, chordMode == CHORD_WITH_ROOT, eqOct,
						activeHarmonics.data(), activeExps, solvedAvgHd);

					for (int i = 0; i < activeCount; i++) {
						rawSolved[i] = baseNoDrift + activeHarmonics[i];
					}
					mAdaptive.onChordSolved(activeCount, rawSolved.data(), mEffMemory);

					for (int i = 0; i < activeCount; i++) {
						const int c = activeIdx[i];
						const float hF = static_cast<float>(activeHarmonics[i]);
						if (mChannelValid[c] && std::fabs(hF - mPrevSnappedHarmonic[c]) > (2.f / 1200.f)) {
							mTrigPulses[c].trigger(0.010f);
						}
						mPrevSnappedHarmonic[c] = hF;
						mCachedVin[c] = vins[c];
						mVinSnapAnchor[c] = vins[c];
						mCachedHarmonic[c] = hF;
						mSolvedTargetV[c] = clampD(baseNoDrift + activeHarmonics[i], -10.0, 10.0);
						mVoiceTransposeOct[c] = mTransposeOct;
						mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
						mChannelValid[c] = true;
						mAnglesUsed[i].store(hF, std::memory_order_relaxed);
					}
				}
				else if (activeCount == 1) {
					const int c = activeIdx[0];
					const Monzo* m = findClosestMonzoGuess(static_cast<double>(vins[c]) - solveBase, mGuessBoundsOct, eqOct);
					const double h = m ? m->pitch : (static_cast<double>(vins[c]) - solveBase);
					fillPrimeExpArray(m, activeExps[0]);
					rawSolved[0] = baseNoDrift + h;
					mAdaptive.onChordSolved(1, rawSolved.data(), mEffMemory);
					const float hF = static_cast<float>(h);
					if (mChannelValid[c] && std::fabs(hF - mPrevSnappedHarmonic[c]) > (2.f / 1200.f)) {
						mTrigPulses[c].trigger(0.010f);
					}
					mPrevSnappedHarmonic[c] = hF;
					mCachedVin[c] = vins[c];
					mVinSnapAnchor[c] = vins[c];
					mCachedHarmonic[c] = hF;
					mSolvedTargetV[c] = clampD(baseNoDrift + h, -10.0, 10.0);
					mVoiceTransposeOct[c] = mTransposeOct;
					mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
					mChannelValid[c] = true;
					mAnglesUsed[0].store(hF, std::memory_order_relaxed);
				}

				mAnglesUsedCount.store(activeCount, std::memory_order_release);
				mUiLiveDriftCents.store(static_cast<float>(mAdaptive.driftOct * 1200.0), std::memory_order_relaxed);
				solvedNow = true;
			}
		}
		else {
			const int maxIdx = static_cast<int>(mVoltageList.size()) - 1;
			bool anySolved = globalDirty || maskChanged;
			std::array<double, PORT_MAX_CHANNELS> rawSolved{};

			for (int c = 0; c < channels; c++) {
				const float vinF = vins[c];
				const bool active = ((activeMask >> c) & 1u) != 0;
				if (!active && mChannelValid[c]) continue;
				if (!globalDirty && c < mCachedChannels && !needsResnapForVoice(c)) continue;

				const double currVoltage = static_cast<double>(vinF);
				const Monzo* chosenM = nullptr;
				double harmonicVoltage = 0.0;
				if (mode == MODE_REMAP) {
					if (maxIdx >= 0) {
						int step = static_cast<int>(std::round(mRemapKeysPerOct * (currVoltage - baseNoDrift)));
						int idx = clamp(step + mVoltageListZeroIdx, 0, maxIdx);
						chosenM = &mVoltageList[idx];
						harmonicVoltage = chosenM->pitch;
					}
				}
				else if (mode == MODE_GUESS) {
					chosenM = findClosestMonzoGuess(currVoltage - baseNoDrift, mGuessBoundsOct, eqOct);
					harmonicVoltage = chosenM ? chosenM->pitch : (currVoltage - baseNoDrift);
				}
				else {
					chosenM = findClosestMonzoInSorted(currVoltage - baseNoDrift, eqOct);
					harmonicVoltage = chosenM ? chosenM->pitch : (currVoltage - baseNoDrift);
				}

				const float hF = static_cast<float>(harmonicVoltage);
				if (mChannelValid[c] && std::fabs(hF - mPrevSnappedHarmonic[c]) > (2.f / 1200.f)) {
					mTrigPulses[c].trigger(0.010f);
				}
				mPrevSnappedHarmonic[c] = hF;
				mCachedVin[c] = vinF;
				mVinSnapAnchor[c] = vinF;
				mCachedHarmonic[c] = hF;
				mSolvedTargetV[c] = clampD(baseNoDrift + harmonicVoltage, -10.0, 10.0);
				mVoiceDriftOct[c] = 0.0;
				mVoiceTransposeOct[c] = mTransposeOct;
				mCachedVout[c] = static_cast<float>(mSolvedTargetV[c]);
				mChannelValid[c] = true;
				fillPrimeExpArray(chosenM, mSolvedPrimeExps[c]);
				anySolved = true;
			}

			if (anySolved) {
				for (int i = 0; i < activeCount; i++) {
					const int c = activeIdx[i];
					mAnglesUsed[i].store(mCachedHarmonic[c], std::memory_order_relaxed);
					activeExps[i] = mSolvedPrimeExps[c];
					rawSolved[i] = static_cast<double>(mSolvedTargetV[c]);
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

		if (solvedNow) {
			mForceResolve = false;
			updateHarmonicTelemetry(activeCount, activeIdx, activeExps, solvedAvgHd, eqOct);
			mCachedScaleVersion = scaleVersion;
			mCachedMaskVer = maskVersion;
			mCachedMode = modeKey;
			mCachedModeParam = modeParam;
			mCachedRoot = rootF;
			mCachedLimitKey = mEffLimit;
			mCachedTransposeKey = mTransposeOct;
			mCachedChannels = channels;
			mCachedActiveMask = activeMask;
			mCachedGateConnected = gateConnected;
		}

		// Continuous Articulation Stage (48 kHz, ZERO std::exp / std::pow!):
		// Vibrato pass-through -> Pull (Dry <-> Pure JI) -> Retune Glide -> 6 Harmonic Outputs!
		const float hdAlpha = std::min(1.f, dt * 45.f);
		mLiveHdSmoothVolts += (mLiveHdTargetVolts - mLiveHdSmoothVolts) * hdAlpha;
		mSlewDriftOct += (static_cast<float>(mAdaptive.driftOct) - mSlewDriftOct) * hdAlpha;

		if (chordMode == CHORD_OFF) mVRootDriftOct = 0.0;
		else if (activeCount > 0) mVRootDriftOct = mAdaptive.driftOct;

		for (int c = 0; c < channels; c++) {
			if (chordMode != CHORD_OFF && ((activeMask >> c) & 1u) != 0u) {
				mVoiceDriftOct[c] = mAdaptive.driftOct;
			}
			double jiV = mSolvedTargetV[c] + mVoiceDriftOct[c] + mVoiceTransposeOct[c];
			// Expressive Vibrato / Pitch-Bend pass-through around the pure JI target
			if (mEffVibrato > 0.005f && ((activeMask >> c) & 1u) != 0u) {
				const double bend = clampD(static_cast<double>(vins[c] - mVinSnapAnchor[c]), -static_cast<double>(vibDeadbandOct), static_cast<double>(vibDeadbandOct));
				jiV += bend * static_cast<double>(mEffVibrato);
			}
			// Pull Strength: 0% raw input -> 100% pure X-Limit JI (computed in exact float64!)
			// The dry side is transposed too, so Pull only morphs the intonation and not the interval
			const double vinD = static_cast<double>(vins[c]) + mVoiceTransposeOct[c];
			const double targetOut = clampD(vinD + (jiV - vinD) * static_cast<double>(mEffPull), -10.0, 10.0);
			if (!mSlewInit[c] || mEffRetuneSec <= 0.001f) {
				mSlewOut[c] = targetOut;
				mSlewInit[c] = true;
			}
			else {
				const double diff = targetOut - mSlewOut[c];
				if (std::fabs(diff) > 1e-7) {
					mSlewOut[c] += diff * static_cast<double>(mRetuneAlpha);
				}
				else {
					mSlewOut[c] = targetOut;
				}
			}

			const float outF = static_cast<float>(mSlewOut[c]);
			outputs[VOUT_OUTPUT].setVoltage(outF, c);
			if (trigConn) {
				outputs[TRIG_OUTPUT].setVoltage(mTrigPulses[c].process(dt) ? 10.f : 0.f, c);
			}
			if (errConn) {
				// ±5 V = ±50 cents (1 V per 10 cents), relative to the transposed input
				outputs[ERROR_OUTPUT].setVoltage(clamp(static_cast<float>(mSlewOut[c] - vinD) * 120.f, -5.f, 5.f), c);
			}
		}

		outputs[VROOT_OUTPUT].setVoltage(mLiveVRootVolts + static_cast<float>(mVRootDriftOct));
		outputs[HD_OUTPUT].setVoltage(mLiveHdSmoothVolts);
		outputs[DRIFT_OUTPUT].setVoltage(clamp(mSlewDriftOct * 120.f, -5.f, 5.f));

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
		const float startRadius = mm2px(RADIUS_INNER_MM);
		const float endRadius = mm2px(RADIUS_OUTER_MM - 0.8f);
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

				float r1 = startRadius + (endRadius - startRadius) * ((angle + 1.0f) / 3.0f);
				float r2 = startRadius + (endRadius - startRadius) * ((angle + 2.0f) / 3.0f);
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
		float prevX = x + startRadius * std::cos(-0.5f * M_PI);
		float prevY = y + startRadius * std::sin(-0.5f * M_PI);

		for (int i = 1; i <= numSegments; ++i) {
			float angle = i * angleStep - 0.5f * M_PI;
			float radius = startRadius + (endRadius - startRadius) * (i / static_cast<float>(numSegments));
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

	void drawCircle(const DrawArgs& args) {
		const float centerX = box.size.x * 0.5f;
		const float centerY = box.size.y * 0.5f;

		const float r0 = mm2px(TuningCircleBg::RADIUS_INNER_MM + 0.5f);
		const float r1 = mm2px(TuningCircleBg::RADIUS_MIDDLE_MM - 0.65f);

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

		const float startRadius = mm2px(TuningCircleBg::RADIUS_INNER_MM);
		const float endRadius = mm2px(TuningCircleBg::RADIUS_OUTER_MM - 0.8f);
		const float x = box.size.x * 0.5f;
		const float y = box.size.y * 0.5f;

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

			float r1 = startRadius + (endRadius - startRadius) * ((angle + 1.0f) / 3.0f);
			float r2 = startRadius + (endRadius - startRadius) * ((angle + 2.0f) / 3.0f);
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

// Lightweight live HUD overlay for Tuning Circle: exact Ratio strip, Live Tenney HD & Comma Drift
// Drawn on layer 1 so fast HD/Drift updates NEVER dirty the TuningCircle background framebuffer!
struct TuningCircleHudOverlay : Widget {
	bool mIsDark = true;
	float mLiveHd = 3.9f;
	float mLiveDriftCents = 0.f;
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

		// Top-center/left-next: Live Tenney HD + Adaptive Comma Drift readout (stays well clear of top-right space button!)
		char topBuf[40];
		if (std::fabs(mLiveDriftCents) >= 0.25f) {
			std::snprintf(topBuf, sizeof(topBuf), "HD:%.1f  %+.1fc", mLiveHd, mLiveDriftCents);
			nvgFillColor(args.vg, nvgRGBA(255, 206, 95, 228));
		}
		else {
			std::snprintf(topBuf, sizeof(topBuf), "HD:%.1f", mLiveHd);
			nvgFillColor(args.vg, mIsDark ? nvgRGBA(135, 232, 255, 215) : nvgRGBA(160, 225, 255, 225));
		}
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

struct TuningCircle : Widget {

	XLimitJIAutotuner* mModule = nullptr;

	FramebufferWidget* mBezelFb = nullptr;
	TuningCircleBezel* mBezelWidget = nullptr;

	LightFramebufferWidget* mBgFb = nullptr;
	TuningCircleBg* mBgWidget = nullptr;

	LightFramebufferWidget* mUsedFb = nullptr;
	TuningCircleUsed* mUsedWidget = nullptr;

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

	void onHover(const event::Hover& e) override {
		float spokeA = 0.f;
		if (mModule && findNearestSpokeAt(e.pos, spokeA)) {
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
		Widget::onLeave(e);
	}

	void onButton(const event::Button& e) override {
		if (mModule && e.action == GLFW_PRESS) {
			if (e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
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
			mHudOverlay->mLiveDriftCents = mModule->mUiLiveDriftCents.load(std::memory_order_relaxed);
			const uint64_t hudVer = mModule->mUiHudVersion.load(std::memory_order_acquire);
			if (!mInitialized || hudVer != mLastHudVersion) {
				std::lock_guard<std::mutex> lock(mModule->mDisplayMutex);
				mHudOverlay->mRatioLine = mModule->mUiRatioLine;
				mLastHudVersion = hudVer;
			}

			std::array<float, PORT_MAX_CHANNELS> currentUsed{};
			int usedCount = mModule->copyUsedAngles(currentUsed);
			const bool equaveChanged = (mUsedWidget->mEquaveOct != mBgWidget->mEquaveOct);
			mUsedWidget->mEquaveOct = mBgWidget->mEquaveOct;
			bool usedDirty = modeChanged || equaveChanged || (usedCount != mLastUsedCount);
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


struct AutotunerPresetDropdown : ParamWidget {
	AutotunerPresetDropdown() {
		box.size = mm2px(Vec(54.0f, 6.0f));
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
				int val = 0;
				if (mod) {
					val = clamp(static_cast<int>(std::round(mod->params[XLimitJIAutotuner::PRESET_PARAM].getValue())),
						0, vsworld::NUM_AUTOTUNER_PRESETS);
				}
				const char* lbl = (val < vsworld::NUM_AUTOTUNER_PRESETS)
					? vsworld::getAutotunerPresets()[val].shortName
					: "CUSTOM";
				const NVGcolor col = (val == vsworld::NUM_AUTOTUNER_PRESETS)
					? nvgRGBA(255, 206, 95, 245)
					: (isDark ? nvgRGBA(242, 230, 255, 248) : nvgRGBA(232, 242, 255, 248));
				const float caretMargin = mm2px(3.2f);
				const float textCx = (box.size.x - caretMargin) * 0.5f + mm2px(0.4f);
				const float cy = box.size.y * 0.5f;
				OledPillHelper::drawCenteredText(args.vg, font->handle, textCx, cy, lbl, 9.2f, col);

				const float ax = box.size.x - mm2px(2.0f);
				const float aw = mm2px(0.95f);
				const float ah = mm2px(0.62f);
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, ax - aw, cy - ah * 0.6f);
				nvgLineTo(args.vg, ax + aw, cy - ah * 0.6f);
				nvgLineTo(args.vg, ax, cy + ah);
				nvgClosePath(args.vg);
				nvgFillColor(args.vg, col);
				nvgFill(args.vg);
			}
		}
		ParamWidget::drawLayer(args, layer);
	}

	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0) {
			auto* mod = static_cast<XLimitJIAutotuner*>(module);
			if (mod) {
				ui::Menu* menu = createMenu();
				menu->addChild(createMenuLabel("Quick X-Limit Tuning Preset"));
				const auto& presets = vsworld::getAutotunerPresets();
				int cur = clamp(static_cast<int>(std::round(mod->params[XLimitJIAutotuner::PRESET_PARAM].getValue())),
					0, vsworld::NUM_AUTOTUNER_PRESETS);
				for (int i = 0; i < vsworld::NUM_AUTOTUNER_PRESETS; i++) {
					menu->addChild(createCheckMenuItem(presets[i].fullName, "",
						[=]() { return cur == i; },
						[=]() { mod->mPendingPresetLoad.store(i, std::memory_order_release); }
					));
				}
			}
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
};

struct AutotunerTransposeDropdown : ParamWidget {
	AutotunerTransposeDropdown() {
		box.size = mm2px(Vec(34.0f, 6.0f));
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
				int val = 0;
				if (mod) {
					val = clamp(static_cast<int>(std::round(mod->params[XLimitJIAutotuner::TRANSPOSE_PARAM].getValue())),
						0, vsworld::NUM_AUTOTUNER_TRANSPOSE - 1);
				}
				const char* lbl = vsworld::getAutotunerTransposeOpts()[val].shortName;
				const NVGcolor col = (val != 0)
					? nvgRGBA(125, 228, 255, 248)
					: (isDark ? nvgRGBA(242, 230, 255, 245) : nvgRGBA(232, 242, 255, 245));
				const float caretMargin = mm2px(3.0f);
				const float textCx = (box.size.x - caretMargin) * 0.5f + mm2px(0.3f);
				const float cy = box.size.y * 0.5f;
				OledPillHelper::drawCenteredText(args.vg, font->handle, textCx, cy, lbl, 8.8f, col);

				const float ax = box.size.x - mm2px(1.8f);
				const float aw = mm2px(0.90f);
				const float ah = mm2px(0.58f);
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, ax - aw, cy - ah * 0.6f);
				nvgLineTo(args.vg, ax + aw, cy - ah * 0.6f);
				nvgLineTo(args.vg, ax, cy + ah);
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
				menu->addChild(createMenuLabel("Microtonal Harmonic & Comma Transpose"));
				const auto& opts = vsworld::getAutotunerTransposeOpts();
				int cur = clamp(static_cast<int>(std::round(pq->getValue())), 0, vsworld::NUM_AUTOTUNER_TRANSPOSE - 1);
				for (int i = 0; i < vsworld::NUM_AUTOTUNER_TRANSPOSE; i++) {
					menu->addChild(createCheckMenuItem(opts[i].menuName, "",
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

template <typename TLight>
struct TuningSlotButton : VCVLightButton<TLight> {
	int slotIndex = 0;

	void onButton(const event::Button& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & GLFW_MOD_SHIFT) != 0) {
			auto* mod = dynamic_cast<XLimitJIAutotuner*>(this->module);
			if (mod) {
				// Shift+Click explicitly overwrites/stores current tuning into this slot
				mod->mPendingTuningCmd.store(slotIndex + 3, std::memory_order_release);
				e.consume(this);
				return;
			}
		}
		VCVLightButton<TLight>::onButton(e);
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
		imageBtn->configure(2.90f);
		imageBtn->box.pos = mm2px(Vec(132.2f, 57.5f)).minus(imageBtn->box.size.div(2));
		addParam(imageBtn);

		// === Column 3 (x = 171.5..300.2 mm): 60 HP Flagship Adaptive Intonation & Performance Deck ===
		// Row 1 (cy = 25.5 mm): Preset Dropdown, Transpose Dropdown, Hold Latch, Rst Drift, Clr Mask
		addParam(createParamCentered<AutotunerPresetDropdown>(mm2px(Vec(199.5f, 25.5f)), module, XLimitJIAutotuner::PRESET_PARAM));
		addParam(createParamCentered<AutotunerTransposeDropdown>(mm2px(Vec(247.5f, 25.5f)), module, XLimitJIAutotuner::TRANSPOSE_PARAM));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<BlueLight>>>(
			mm2px(Vec(273.8f, 25.5f)), module, XLimitJIAutotuner::HOLD_PARAM, XLimitJIAutotuner::HOLD_LIGHT));
		addParam(createParamCentered<TL1105>(mm2px(Vec(285.0f, 25.5f)), module, XLimitJIAutotuner::RESET_DRIFT_PARAM));
		addParam(createParamCentered<TL1105>(mm2px(Vec(295.4f, 25.5f)), module, XLimitJIAutotuner::CLEAR_MASK_PARAM));

		// Row 2 (cy = 50.0 mm): 6 Color-Coded Vertical Cosmic Faders in 2 Symmetric 3+3 Banks
		// Bank 1 (ADAPTIVE JI): Pull, Memory, Gravity
		auto* sPul = createParamCentered<Slider>(mm2px(Vec(184.0f, 50.0f)), module, XLimitJIAutotuner::PULL_PARAM);
		sPul->configure(Vec(7.6f, 22.2f), nvgRGB(105, 220, 255), nvgRGB(30, 155, 225), 1.0f, 5);
		addParam(sPul);

		auto* sMem = createParamCentered<Slider>(mm2px(Vec(203.6f, 50.0f)), module, XLimitJIAutotuner::MEMORY_PARAM);
		sMem->configure(Vec(7.6f, 22.2f), nvgRGB(190, 115, 255), nvgRGB(145, 70, 235), 0.0f, 5);
		addParam(sMem);

		auto* sGrv = createParamCentered<Slider>(mm2px(Vec(223.2f, 50.0f)), module, XLimitJIAutotuner::GRAVITY_PARAM);
		sGrv->configure(Vec(7.6f, 22.2f), nvgRGB(255, 204, 78), nvgRGB(235, 165, 30), 0.5f, 5);
		addParam(sGrv);

		// Bank 2 (EXPRESSION): Retune, Vibrato, Limit
		auto* sRtn = createParamCentered<Slider>(mm2px(Vec(248.5f, 50.0f)), module, XLimitJIAutotuner::RETUNE_PARAM);
		sRtn->configure(Vec(7.6f, 22.2f), nvgRGB(105, 250, 185), nvgRGB(40, 190, 135), 0.0f, 5);
		addParam(sRtn);

		auto* sVib = createParamCentered<Slider>(mm2px(Vec(268.1f, 50.0f)), module, XLimitJIAutotuner::VIBRATO_PARAM);
		sVib->configure(Vec(7.6f, 22.2f), nvgRGB(90, 225, 220), nvgRGB(32, 175, 165), 0.0f, 5);
		addParam(sVib);

		auto* sLim = createParamCentered<Slider>(mm2px(Vec(287.7f, 50.0f)), module, XLimitJIAutotuner::LIMIT_PARAM);
		sLim->configure(Vec(7.6f, 22.2f), nvgRGB(255, 140, 88), nvgRGB(230, 95, 45), 1.0f, 5);
		addParam(sLim);

		// Rows 3-4 (cy = 74.2 & 85.8 mm): 6 Bipolar CV Attenuverters paired vertically above 6 CV Jacks
		addParam(createParamCentered<Trimpot>(mm2px(Vec(184.0f, 74.2f)), module, XLimitJIAutotuner::PULL_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(203.6f, 74.2f)), module, XLimitJIAutotuner::MEMORY_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(223.2f, 74.2f)), module, XLimitJIAutotuner::GRAVITY_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(248.5f, 74.2f)), module, XLimitJIAutotuner::RETUNE_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(268.1f, 74.2f)), module, XLimitJIAutotuner::VIBRATO_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(287.7f, 74.2f)), module, XLimitJIAutotuner::LIMIT_CV_PARAM));

		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(184.0f, 85.8f)), module, XLimitJIAutotuner::PULL_CV_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(203.6f, 85.8f)), module, XLimitJIAutotuner::MEMORY_CV_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(223.2f, 85.8f)), module, XLimitJIAutotuner::GRAVITY_CV_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(248.5f, 85.8f)), module, XLimitJIAutotuner::RETUNE_CV_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(268.1f, 85.8f)), module, XLimitJIAutotuner::VIBRATO_CV_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(287.7f, 85.8f)), module, XLimitJIAutotuner::LIMIT_CV_INPUT));

		// === Bottom Row (y = 100.0..122.5 mm) ===
		// Under Col 1 (4.6..84.0): In Box (V/Oct, Gate, Root) + Guess/Remap controls
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(11.8f, 111.5f)), module, XLimitJIAutotuner::VIN_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(26.0f, 111.5f)), module, XLimitJIAutotuner::GATE_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(40.2f, 111.5f)), module, XLimitJIAutotuner::ROOT_INPUT));

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(54.2f, 104.5f)), module, XLimitJIAutotuner::GUESS_PARAM, XLimitJIAutotuner::GUESS_LIGHT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(63.7f, 104.5f)), module, XLimitJIAutotuner::GUESSBOUND_PARAM));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(54.2f, 117.2f)), module, XLimitJIAutotuner::REMAP_PARAM, XLimitJIAutotuner::REMAP_LIGHT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(63.7f, 117.2f)), module, XLimitJIAutotuner::REMAPKEYS_PARAM));

		// Under Col 2 (85.5..168.2): Chord/Tenney Dropdowns + Tuning A/B Snapshot Bank + A/B Trig
		addParam(createParamCentered<ChordModeDropdown>(mm2px(Vec(86.2f + 26.0f * 0.5f, 104.5f)), module, XLimitJIAutotuner::EUCLID_PARAM));
		addParam(createParamCentered<TenneyMetricDropdown>(mm2px(Vec(86.2f + 26.0f * 0.5f, 117.2f)), module, XLimitJIAutotuner::TENNEY_METRIC_PARAM));

		auto* btnA = createLightParamCentered<TuningSlotButton<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(128.0f, 111.5f)), module, XLimitJIAutotuner::TUNING_A_PARAM, XLimitJIAutotuner::TUNING_A_LIGHT);
		btnA->slotIndex = 0;
		addParam(btnA);

		auto* btnB = createLightParamCentered<TuningSlotButton<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(141.5f, 111.5f)), module, XLimitJIAutotuner::TUNING_B_PARAM, XLimitJIAutotuner::TUNING_B_LIGHT);
		btnB->slotIndex = 1;
		addParam(btnB);

		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(157.5f, 111.5f)), module, XLimitJIAutotuner::AB_TRIG_INPUT));

		// Under Col 3 (171.5..300.2): 6-Jack Harmonic Out Box (V/Oct, Trig, V-Root, HD, Δ¢, Drift) + V's World Logo
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(180.0f, 111.5f)), module, XLimitJIAutotuner::VOUT_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(194.6f, 111.5f)), module, XLimitJIAutotuner::TRIG_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(209.2f, 111.5f)), module, XLimitJIAutotuner::VROOT_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(223.8f, 111.5f)), module, XLimitJIAutotuner::HD_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(238.4f, 111.5f)), module, XLimitJIAutotuner::ERROR_OUTPUT));
		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(253.0f, 111.5f)), module, XLimitJIAutotuner::DRIFT_OUTPUT));
	}

	void appendContextMenu(Menu* menu) override {
		XLimitJIAutotuner* module = getModule<XLimitJIAutotuner>();
		if (!module)
			return;

		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("Tuning A / B & Actions",
			module->mActiveTuningSlot.load(std::memory_order_relaxed) == 0 ? "Slot A Active" : "Slot B Active",
			[=](Menu* subMenu) {
				subMenu->addChild(createMenuItem("Store Current Tuning into Slot A", "", [=]() {
					module->mPendingTuningCmd.store(3, std::memory_order_release);
				}));
				subMenu->addChild(createMenuItem("Store Current Tuning into Slot B", "", [=]() {
					module->mPendingTuningCmd.store(4, std::memory_order_release);
				}));
				subMenu->addChild(new MenuSeparator);
				subMenu->addChild(createMenuItem("Reset Adaptive Comma Drift (0.0c)", "", [=]() {
					module->mPendingResetDrift.store(true, std::memory_order_release);
				}));
				subMenu->addChild(createMenuItem("Clear Tuning Circle Muted Notes", "", [=]() {
					module->mPendingClearMask.store(true, std::memory_order_release);
				}));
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