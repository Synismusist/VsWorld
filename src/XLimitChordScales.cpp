#include "plugin.hpp"
#include "ChordScaleDsp.hpp"
#include "VsWorldExpander.hpp"
#include "VsWorldUi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace {

using namespace rack;
using namespace vsworld;

struct XLimitChordScales : Module {
	enum ParamId {
		STEP_PARAM = 0,
		LENGTH_PARAM,
		ROOT_PARAM,
		CHORD_PARAM,
		REC_PARAM,
		LOOP_PARAM,
		TUNING_PARAM,
		TENNEY_METRIC_PARAM,
		QUANT_PARAM,
		COLOR_PARAM,
		VOICE_LEAD_PARAM,
		// Generative Control Center (appended for 100% preset compatibility)
		BEATS_PARAM,
		PROB_PARAM,
		WANDER_PARAM,
		MOTION_PARAM,
		SEED_PARAM,
		FREEZE_PARAM,
		DIR_PARAM,
		STAGE_MODE_PARAM,
		// Counterpoint, Polymeter & Organic Sleep (appended for 100% preset compatibility)
		CP_MODE_PARAM,
		POLY_LEN_PARAM,
		SLEEP_PARAM,
		MEL_CLK_PARAM,
		// Bipolar CV Attenuverters (appended for 100% preset compatibility)
		TRSP_CV_ATTEN_PARAM,
		PROB_CV_ATTEN_PARAM,
		WANDER_CV_ATTEN_PARAM,
		SEED_CV_ATTEN_PARAM,
		// Articulation & Dynamics + 60 HP Flagship Hardware Controls (appended for 100% preset compatibility)
		SLIDE_PARAM,
		RATCHET_PARAM,
		HARMONIC_LOCK_PARAM,
		CHORD_GLIDE_PARAM,
		LEGATO_TIES_PARAM,
		RATCHET_CLIMB_PARAM,
		CHORD_GATE_LEN_PARAM,
		MEL_GATE_LEN_PARAM,
		AUTO_REC_BTN_PARAM,
		AUTO_PLAY_BTN_PARAM,
		QUANT_SCENE_PARAM,
		ROT_LEFT_BTN_PARAM,
		ROT_RIGHT_BTN_PARAM,
		MUTATE_BTN_PARAM,
		SCENE_A_BTN_PARAM,
		SCENE_B_BTN_PARAM,
		COPY_SCENE_BTN_PARAM,
		REV_PROG_BTN_PARAM,
		CLR_AUTO_BTN_PARAM,
		UNPIN_BTN_PARAM,
		SLEEP_CV_ATTEN_PARAM,
		SLIDE_CV_ATTEN_PARAM,
		RATCHET_CV_ATTEN_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		CLK_INPUT = 0,
		RST_INPUT,
		MELODY_INPUT,
		TRSP_CV_INPUT,
		PROB_CV_INPUT,
		WANDER_CV_INPUT,
		SEED_CV_INPUT,
		SCENE_TRIG_INPUT,
		ROT_TRIG_INPUT,
		SLEEP_CV_INPUT,
		SLIDE_CV_INPUT,
		RATCHET_CV_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		CHORD_OUTPUT = 0,
		MELODY_OUTPUT,
		CHORD_TRIG_OUTPUT,
		MELODY_TRIG_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		FREEZE_LIGHT = 0,
		LOCK_LIGHT,
		CHORD_GLIDE_LIGHT,
		LEGATO_TIES_LIGHT,
		RATCHET_CLIMB_LIGHT,
		AUTO_REC_LIGHT,
		AUTO_PLAY_LIGHT,
		QUANT_SCENE_LIGHT,
		SCENE_A_LIGHT,
		SCENE_B_LIGHT,
		LIGHTS_LEN
	};

	// Editable progression state
	std::array<ProgressionStep, CS_MAX_STEPS> mProg{};
	SolvedProgression mSolved{};

	// Scale family, harmonic lock, articulation & gate lengths (persisted in JSON)
	std::atomic<bool> mAllowMelMin{true};
	std::atomic<bool> mAllowHarmMin{true};
	std::atomic<bool> mAllowSym{false};
	std::atomic<bool> mHarmonicLock{true};
	std::atomic<bool> mChordGlide{false};
	std::atomic<bool> mRatchetClimb{true};
	std::atomic<bool> mLegatoTies{true};
	std::atomic<float> mMelGateFrac{0.70f};
	std::atomic<float> mChordGateFrac{0.85f};

	// Playback & edit state
	std::atomic<int> mPlayStep{0};
	std::atomic<int> mPlayBeat{0};
	std::atomic<int> mPlayScaleIdx{0};
	std::atomic<bool> mPlayWandered{false};
	std::atomic<int> mEditStep{0};
	std::atomic<bool> mForceResolve{true};
	std::atomic<bool> mSyncKnobsFromStep{false};

	int mLastEditStep = -1;
	int mLastRootKnob = -1;
	int mLastChordKnob = -1;
	int mLastBeatsKnob = -1;
	float mLastProbKnob = -999.f;
	int mLastStageKnob = -1;
	int mLastLength = -1;
	int mLastTuning = -1;
	int mLastTenneyMetric = -1;
	int mLastTrspSteps = 0;
	float mLastColor = -999.f;
	bool mLastLoop = true;
	bool mLastVoiceLead = true;
	bool mLastAllowMelMin = true;
	bool mLastAllowHarmMin = true;
	bool mLastAllowSym = false;

	struct RetrigGate {
		float remaining = 0.f;
		float gap = 0.f;
		void trigger(float durSec) {
			if (remaining > 0.f) {
				gap = 0.002f; // crisp 2 ms retrigger dip for ADSR envelopes
			}
			remaining = std::max(0.015f, durSec);
		}
		void extend(float durSec) {
			// Legato tie: keep gate seamlessly HIGH without a retrigger dip
			gap = 0.f;
			remaining = std::max(remaining, std::max(0.015f, durSec));
		}
		void off() {
			remaining = 0.f;
			gap = 0.f;
		}
		bool process(float dt) {
			if (gap > 0.f) {
				gap -= dt;
				return false;
			}
			if (remaining > 0.f) {
				remaining -= dt;
				return true;
			}
			return false;
		}
	};

	// Live transport & generative sequencer state
	dsp::SchmittTrigger mClkTrigger;
	dsp::SchmittTrigger mRstTrigger;
	dsp::SchmittTrigger mSceneTrigIn;
	dsp::SchmittTrigger mRotTrigIn;
	dsp::BooleanTrigger mAutoRecBtnTrig;
	dsp::BooleanTrigger mAutoPlayBtnTrig;
	dsp::BooleanTrigger mRotLeftBtnTrig;
	dsp::BooleanTrigger mRotRightBtnTrig;
	dsp::BooleanTrigger mMutateBtnTrig;
	dsp::BooleanTrigger mSceneABtnTrig;
	dsp::BooleanTrigger mSceneBBtnTrig;
	dsp::BooleanTrigger mCopySceneBtnTrig;
	dsp::BooleanTrigger mRevProgBtnTrig;
	dsp::BooleanTrigger mClrAutoBtnTrig;
	dsp::BooleanTrigger mUnpinBtnTrig;
	RetrigGate mChordGate;
	RetrigGate mMelGate;
	RetrigGate mCpGate;
	std::array<RetrigGate, PORT_MAX_CHANNELS> mExtMelGates{};
	std::array<float, PORT_MAX_CHANNELS> mLastExtMelOut{};
	dsp::ClockDivider mCtrlDivider;
	bool mCtrlInit = false;

	// Cached control-rate parameters (updated at 1.5 kHz ctrlTick instead of 48 kHz!)
	int mCachedLen = 4;
	int mCachedTuning = TUNING_5LIM;
	int mCachedTenneyMetric = 0;
	int mCtrlQuantMode = 0;
	float mCachedColorBias = 0.15f;
	bool mCachedLoopMode = true;
	bool mCachedVoiceLead = true;
	float mCachedProbCv = 0.f;
	float mCachedEffWander = 0.f;
	float mCachedMotion = 0.35f;
	bool mCachedFrozen = false;
	int mCachedPlayDir = DIR_FWD;
	int mCachedCpMode = CP_OFF;
	int mCachedPolyLen = 0;
	float mCachedSleepAmt = 0.f;
	int mCachedMelClkMode = MCLK_AUTO;
	float mCachedSlideSec = 0.f;
	float mCachedRatchetProb = 0.f;
	bool mCachedHarmonicLock = true;
	bool mCachedChordGlide = false;
	bool mCachedRatchetClimb = false;
	bool mCachedLegatoTies = false;
	int mCachedEffSeed = 42;
	int mCachedTrspSteps = 0;
	float mCachedSlewAlpha = 1.f;
	float mLastSlewSlideSec = -1.f;
	float mLastSlewSampleTime = -1.f;
	float mCachedChordGateFrac = 0.72f;
	float mCachedMelGateFrac = 0.58f;
	std::array<int, EXPANDER_NUM_GENERATORS> mCachedExpH{};
	std::array<int, EXPANDER_NUM_GENERATORS> mCachedExpS{};
	std::array<int, EXPANDER_NUM_GENERATORS> mCachedExpLB{};
	std::array<int, EXPANDER_NUM_GENERATORS> mCachedExpUB{};

	int mBeatInStep = 0;
	int mPendDir = 1;
	int mTidePeak = 1;
	int mTideDir = 1;
	uint32_t mCycleCounter = 0;
	uint32_t mFrozenCycle = 0;
	uint32_t mMelCycleCounter = 0;
	uint32_t mFrozenMelCycle = 0;
	int mMelStepIdx = 0;
	int mMelClkDivCount = 0;
	bool mWasFrozen = false;
	int mActiveScaleIdx = 0;
	bool mActiveScaleWandered = false;
	std::array<float, CS_MAX_CHORD_NOTES> mActiveChordVolts{};
	bool mActiveChordVoltsInit = false;

	// Tempo tracker & seeded 2-voice melody / counterpoint subdivision generator
	float mSinceLastClkSec = 0.f;
	float mClockPeriodSec = 0.5f;
	float mSubdivTimerSec = 0.f;
	int mSubdivDoneInBeat = 0;
	int mGenMelLastScaleIdx = 0;
	float mGenMelVolt = 0.f;
	float mPrevGenMelVolt = 0.f;
	int mGenMelScaleIdx = -1;
	bool mGenMelInit = false;
	bool mV1Active = true;
	int mCpLastScaleIdx = 0;
	float mCpMelVolt = -0.5f;
	int mCpScaleIdx = -1;
	bool mCpInit = false;
	bool mCpSleeping = false;

	// Articulation & Dynamics state: Microtonal Slide slew & Ratchet burst scheduler
	std::array<float, PORT_MAX_CHANNELS> mSlewMel{};
	std::array<bool, PORT_MAX_CHANNELS> mSlewMelInit{};
	std::array<float, CS_MAX_CHORD_NOTES> mSlewChord{};
	bool mSlewChordInit = false;
	int mRatchetRem = 0;
	float mRatchetTimer = 0.f;
	float mRatchetPeriod = 0.08f;
	float mRatchetGateDur = 0.05f;
	int mRatchetStepCount = 0;
	int mChordRatchetRem = 0;
	float mChordRatchetTimer = 0.f;
	float mChordRatchetPeriod = 0.1f;

	// Performance & Scenes: A/B Snapshots, Step-Rotate & Live Fader Automation (Wander + Motion)
	struct SceneSnapshot {
		bool valid = false;
		std::array<ProgressionStep, CS_MAX_STEPS> prog{};
		int length = 4;
		int tuning = TUNING_5LIM;
		int tenneyMetric = 0;
		int playDir = DIR_FWD;
		float wander = 0.f;
		float motion = 0.35f;
		float colorBias = 0.15f;
		int seed = 42;
		int cpMode = CP_OFF;
		int polyPreset = 0;
		float sleepAmt = 0.f;
		float slideSec = 0.f;
		float ratchetProb = 0.f;
		int melClkMode = MCLK_AUTO;
	};
	std::array<SceneSnapshot, 2> mScenes{};
	std::atomic<int> mActiveScene{0};         // 0 = A, 1 = B
	std::atomic<int> mQueuedScene{-1};        // -1 = none, 0/1 = switch at loop wrap
	std::atomic<bool> mQuantizedScene{false}; // Ableton-style switch on loop wrap
	std::atomic<int> mPendingSceneCmd{0};     // 0=none, 1=toA, 2=toB, 3=copyToA, 4=copyToB
	std::atomic<int> mPendingRotate{0};       // 0=none, -1=left, +1=right, 99=reverse, 88=mutate

	static constexpr int AUTO_SLOTS = 64;
	enum AutoMode { AUTO_OFF = 0, AUTO_REC = 1, AUTO_PLAY = 2 };
	std::atomic<int> mAutoMode{AUTO_OFF};
	bool mAutoHasData = false;
	int mAutoLastRecSlot = -1;
	std::array<float, AUTO_SLOTS> mAutoWander{};
	std::array<float, AUTO_SLOTS> mAutoMotion{};

	void captureLiveIntoScene(SceneSnapshot& dst) {
		dst.valid = true;
		dst.prog = mProg;
		dst.length = clamp(static_cast<int>(std::round(params[LENGTH_PARAM].getValue())), 1, CS_MAX_STEPS);
		dst.tuning = clamp(static_cast<int>(std::round(params[TUNING_PARAM].getValue())), 0, NUM_TUNING_SYSTEMS - 1);
		dst.tenneyMetric = clamp(static_cast<int>(std::round(params[TENNEY_METRIC_PARAM].getValue())), 0, 8);
		dst.playDir = clamp(static_cast<int>(std::round(params[DIR_PARAM].getValue())), 0, NUM_PLAY_DIRS - 1);
		dst.wander = params[WANDER_PARAM].getValue();
		dst.motion = params[MOTION_PARAM].getValue();
		dst.colorBias = params[COLOR_PARAM].getValue();
		dst.seed = clamp(static_cast<int>(std::round(params[SEED_PARAM].getValue())), 0, 999);
		dst.cpMode = clamp(static_cast<int>(std::round(params[CP_MODE_PARAM].getValue())), 0, NUM_CP_MODES - 1);
		dst.polyPreset = clamp(static_cast<int>(std::round(params[POLY_LEN_PARAM].getValue())), 0, NUM_POLY_PRESETS - 1);
		dst.sleepAmt = params[SLEEP_PARAM].getValue();
		dst.slideSec = params[SLIDE_PARAM].getValue();
		dst.ratchetProb = params[RATCHET_PARAM].getValue();
		dst.melClkMode = clamp(static_cast<int>(std::round(params[MEL_CLK_PARAM].getValue())), 0, NUM_MCLK_MODES - 1);
	}

	void applySceneToLive(const SceneSnapshot& src) {
		if (!src.valid) return;
		mProg = src.prog;
		params[LENGTH_PARAM].setValue(static_cast<float>(clamp(src.length, 1, CS_MAX_STEPS)));
		params[TUNING_PARAM].setValue(static_cast<float>(clamp(src.tuning, 0, NUM_TUNING_SYSTEMS - 1)));
		params[TENNEY_METRIC_PARAM].setValue(static_cast<float>(clamp(src.tenneyMetric, 0, 8)));
		params[DIR_PARAM].setValue(static_cast<float>(clamp(src.playDir, 0, NUM_PLAY_DIRS - 1)));
		params[WANDER_PARAM].setValue(clamp(src.wander, 0.f, 1.f));
		params[MOTION_PARAM].setValue(clamp(src.motion, 0.f, 1.f));
		params[COLOR_PARAM].setValue(clamp(src.colorBias, 0.f, 1.f));
		params[SEED_PARAM].setValue(static_cast<float>(clamp(src.seed, 0, 999)));
		params[CP_MODE_PARAM].setValue(static_cast<float>(clamp(src.cpMode, 0, NUM_CP_MODES - 1)));
		params[POLY_LEN_PARAM].setValue(static_cast<float>(clamp(src.polyPreset, 0, NUM_POLY_PRESETS - 1)));
		params[SLEEP_PARAM].setValue(clamp(src.sleepAmt, 0.f, 1.f));
		params[SLIDE_PARAM].setValue(clamp(src.slideSec, 0.f, 0.25f));
		params[RATCHET_PARAM].setValue(clamp(src.ratchetProb, 0.f, 1.f));
		params[MEL_CLK_PARAM].setValue(static_cast<float>(clamp(src.melClkMode, 0, NUM_MCLK_MODES - 1)));
		mSyncKnobsFromStep.store(true, std::memory_order_release);
		mForceResolve.store(true, std::memory_order_release);
	}

	void executeSceneSwitch(int target) {
		target = clamp(target, 0, 1);
		const int cur = clamp(mActiveScene.load(std::memory_order_relaxed), 0, 1);
		captureLiveIntoScene(mScenes[cur]);
		if (target != cur) {
			if (!mScenes[target].valid) {
				// First visit to Scene B clones Scene A so user can immediately sculpt a variation
				mScenes[target] = mScenes[cur];
			}
			else {
				applySceneToLive(mScenes[target]);
			}
			mActiveScene.store(target, std::memory_order_relaxed);
		}
		mQueuedScene.store(-1, std::memory_order_relaxed);
	}

	// Expander double-buffers for Monzo VCO (left & right)
	AutotunerExpanderMessage mLeftExpMsg[2]{};
	AutotunerExpanderMessage mRightExpMsg[2]{};
	uint64_t mExpScaleVersion = 1;
	int mLastExpTuning = -1;
	int mLastExpMetric = -1;
	int mLastPubMelCh = -1;
	std::array<float, PORT_MAX_CHANNELS> mLastPubMelOut{};

	// Per-channel melody quantizer cache (avoids recomputing 48kHz on steady pitches)
	uint64_t mSolveSerial = 1;
	uint64_t mCachedQuantSolve = 0;
	int mCachedQuantPlayStep = -1;
	int mCachedQuantScaleIdx = -1;
	int mCachedQuantMode = -1;
	std::array<bool, PORT_MAX_CHANNELS> mCachedMelValid{};
	std::array<float, PORT_MAX_CHANNELS> mCachedMelIn{};
	std::array<float, PORT_MAX_CHANNELS> mCachedMelOut{};
	std::array<int, PORT_MAX_CHANNELS> mCachedMelIdx{};

	// UI telemetry snapshot & thread-safe scale-pill pin queue
	mutable std::mutex mUiMutex;
	std::atomic<uint64_t> mUiVersion{0};
	SolvedProgression mUiSolved{};
	bool mUiSnapshotDirty = false;
	std::atomic<bool> mHasPendingPin{false};
	std::atomic<bool> mPendingClearPins{false};
	std::atomic<bool> mPendingResetStages{false};
	int mPendingPinStep = -1;
	char mPendingPinName[32]{};
	std::atomic<int> mUiActiveMelScaleIdx{-1};
	std::atomic<int> mUiActiveCpScaleIdx{-1};
	std::atomic<bool> mUiCpSleeping{false};
	std::atomic<int> mUiPolyStep{0};
	std::atomic<float> mUiActiveMelOct{-1.f};
	std::atomic<int> mUiEffectiveSeed{42};
	std::atomic<int> mUiEffSleepPct{0};
	std::atomic<int> mUiEffSlideMs{0};
	std::atomic<int> mUiEffRatchetPct{0};

	void requestScalePinToggle(int stepIdx, const char* scaleName) {
		if (stepIdx < 0 || stepIdx >= CS_MAX_STEPS) return;
		std::lock_guard<std::mutex> lock(mUiMutex);
		mPendingPinStep = stepIdx;
		if (scaleName && scaleName[0] != '\0') {
			std::snprintf(mPendingPinName, sizeof(mPendingPinName), "%s", scaleName);
		}
		else {
			mPendingPinName[0] = '\0';
		}
		mHasPendingPin.store(true, std::memory_order_release);
	}

	XLimitChordScales() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		configParam(STEP_PARAM, 1.f, static_cast<float>(CS_MAX_STEPS), 1.f, "Edit Step");
		paramQuantities[STEP_PARAM]->snapEnabled = true;

		configParam(LENGTH_PARAM, 1.f, static_cast<float>(CS_MAX_STEPS), 4.f, "Progression Length", " steps");
		paramQuantities[LENGTH_PARAM]->snapEnabled = true;

		configParam(ROOT_PARAM, 0.f, 12.f, 2.f, "Step Chord Root");
		paramQuantities[ROOT_PARAM]->snapEnabled = true;

		configSwitch(CHORD_PARAM, 0.f, static_cast<float>(NUM_CHORD_QUALITIES - 1), static_cast<float>(CHORD_MIN7),
			"Step Chord Quality",
			std::vector<std::string>(CHORD_QUALITY_LONG, CHORD_QUALITY_LONG + NUM_CHORD_QUALITIES));

		configSwitch(REC_PARAM, 0.f, 1.f, 0.f, "Live Chord Step Capture", {"Off", "Armed"});
		configSwitch(LOOP_PARAM, 0.f, 1.f, 1.f, "Circular Loop Viterbi Pathfinding", {"Open", "Loop"});

		configSwitch(TUNING_PARAM, 0.f, static_cast<float>(NUM_TUNING_SYSTEMS - 1), static_cast<float>(TUNING_5LIM),
			"Tuning System",
			{"12-TET (Classic)", "5-Limit JI", "7-Limit JI", "11-Limit JI", "13-Limit JI", "Bohlen-Pierce (3:1)", "Free X-Limit (Tenney)"});

		configSwitch(TENNEY_METRIC_PARAM, 0.f, 8.f, 0.f, "Tenney Harmonic Metric",
			{"Octave 2:1", "Full Tenney", "Tritave 3:1", "5:1-Equiv", "7:1-Equiv", "11:1-Equiv", "13:1-Equiv", "17:1-Equiv", "19:1-Equiv"});

		configSwitch(QUANT_PARAM, 0.f, static_cast<float>(NUM_QUANT_MODES - 1), static_cast<float>(QUANT_NEAREST),
			"Melody Quantizer Mode",
			{"Nearest Scale Pitch", "Scale-Degree Mapping", "Chord Tones Only", "No Avoid Notes"});

		configParam(COLOR_PARAM, 0.f, 1.f, 0.15f, "Harmonic Bias (0% Diatonic -> 100% Colorful / Modal)", "%", 0.f, 100.f);
		configSwitch(VOICE_LEAD_PARAM, 0.f, 1.f, 1.f, "Smooth Chord Voice Leading", {"Root Position", "Voice-Led"});

		// Generative Control Center parameters
		configParam(BEATS_PARAM, 1.f, 8.f, 1.f, "Step Duration (per step)", " beats");
		paramQuantities[BEATS_PARAM]->snapEnabled = true;

		configParam(PROB_PARAM, 0.f, 1.f, 1.f, "Step Play Probability (per step)", "%", 0.f, 100.f);
		configParam(WANDER_PARAM, 0.f, 1.f, 0.f, "Harmonic Wander (global scale & voicing drift)", "%", 0.f, 100.f);
		configParam(MOTION_PARAM, 0.f, 1.f, 0.35f, "Generative Melody Motion (global, when Mel In unplugged)", "%", 0.f, 100.f);

		configParam(SEED_PARAM, 0.f, 999.f, 42.f, "Deterministic Generative Seed");
		paramQuantities[SEED_PARAM]->snapEnabled = true;

		configSwitch(FREEZE_PARAM, 0.f, 1.f, 0.f, "Freeze Generative Loop", {"Evolve", "Frozen"});

		configSwitch(DIR_PARAM, 0.f, static_cast<float>(NUM_PLAY_DIRS - 1), static_cast<float>(DIR_FWD),
			"Play Direction",
			{"Forward", "Reverse", "Pendulum", "Random", "Drunk Walk", "Tide (Wave)", "Gravity (Tonic Pull)"});

		configSwitch(STAGE_MODE_PARAM, 0.f, static_cast<float>(NUM_STAGE_MODES - 1), static_cast<float>(STAGE_PLAY),
			"Step Stage Mode",
			{"Play (trigger once)", "Repeat (retrigger every beat)", "Hold (legato tie)", "Skip (mute step)"});

		configSwitch(CP_MODE_PARAM, 0.f, static_cast<float>(NUM_CP_MODES - 1), static_cast<float>(CP_OFF),
			"Counterpoint Voice (Channel 2 on Mel Out)",
			{"Off (Solo)", "Contrary Motion", "Consonant Harmony", "Counterpoint Bass"});

		configSwitch(POLY_LEN_PARAM, 0.f, static_cast<float>(NUM_POLY_PRESETS - 1), 0.f,
			"Polymetric Melody Loop Length",
			{"Sync (Follow Chords)", "3 steps", "5 steps", "7 steps", "8 steps", "9 steps", "11 steps", "13 steps", "16 steps"});

		configParam(SLEEP_PARAM, 0.f, 1.f, 0.f, "Organic Sleep / Breathing", "%", 0.f, 100.f);

		configSwitch(MEL_CLK_PARAM, 0.f, static_cast<float>(NUM_MCLK_MODES - 1), static_cast<float>(MCLK_AUTO),
			"Melody Clock Rate",
			{"Auto (from Motion)", "/4 (Quarter speed)", "/3 (Triplet slow)", "/2 (Half speed)", "1x (Beat)", "x2 (Eighths)", "x3 (Triplets)", "x4 (Sixteenths)"});

		configParam(TRSP_CV_ATTEN_PARAM, -1.f, 1.f, 1.f, "Transpose CV Attenuverter", "%", 0.f, 100.f);
		configParam(PROB_CV_ATTEN_PARAM, -1.f, 1.f, 0.f, "Probability CV Attenuverter", "%", 0.f, 100.f);
		configParam(WANDER_CV_ATTEN_PARAM, -1.f, 1.f, 0.f, "Wander CV Attenuverter", "%", 0.f, 100.f);
		configParam(SEED_CV_ATTEN_PARAM, -1.f, 1.f, 0.f, "Seed CV Attenuverter", "%", 0.f, 100.f);

		configParam(SLIDE_PARAM, 0.f, 0.25f, 0.f, "Microtonal Slide / Portamento", " ms", 0.f, 1000.f);
		configParam(RATCHET_PARAM, 0.f, 1.f, 0.f, "Generative Ratchet Probability", "%", 0.f, 100.f);

		configSwitch(HARMONIC_LOCK_PARAM, 0.f, 1.f, 1.f, "Harmonic Lock (Tenney Consonance)", {"Off", "Locked"});
		configSwitch(CHORD_GLIDE_PARAM, 0.f, 1.f, 0.f, "Chord Glide (apply Slide to Chord Out)", {"Off", "On"});
		configSwitch(LEGATO_TIES_PARAM, 0.f, 1.f, 1.f, "Legato Melody Ties (bind slurred notes)", {"Off", "On"});
		configSwitch(RATCHET_CLIMB_PARAM, 0.f, 1.f, 1.f, "Ratchet Scale Climb (arpeggiate bursts)", {"Repeat", "Climb"});
		configParam(CHORD_GATE_LEN_PARAM, 0.10f, 0.98f, 0.85f, "Chord Gate Length (C-Gate)", "%", 0.f, 100.f);
		configParam(MEL_GATE_LEN_PARAM, 0.10f, 0.98f, 0.70f, "Melody Gate Length (M-Gate)", "%", 0.f, 100.f);

		configButton(AUTO_REC_BTN_PARAM, "Record Wander & Motion Fader Automation (1 loop)");
		configButton(AUTO_PLAY_BTN_PARAM, "Play / Pause Recorded Fader Automation");
		configSwitch(QUANT_SCENE_PARAM, 0.f, 1.f, 0.f, "Quantized Scene Switch (wait for loop end)", {"Instant", "Loop End"});
		configButton(ROT_LEFT_BTN_PARAM, "Rotate Progression Left (<<)");
		configButton(ROT_RIGHT_BTN_PARAM, "Rotate Progression Right (>>)");
		configButton(MUTATE_BTN_PARAM, "Mutate 1 Chord (Circle of 5ths)");
		configButton(SCENE_A_BTN_PARAM, "Switch to Scene A");
		configButton(SCENE_B_BTN_PARAM, "Switch to Scene B");
		configButton(COPY_SCENE_BTN_PARAM, "Copy Current Scene to Other Slot (A <-> B)");
		configButton(REV_PROG_BTN_PARAM, "Reverse Chord Progression");
		configButton(CLR_AUTO_BTN_PARAM, "Clear Recorded Fader Automation");
		configButton(UNPIN_BTN_PARAM, "Clear All Manual Scale Pins");
		configParam(SLEEP_CV_ATTEN_PARAM, -1.f, 1.f, 0.f, "Sleep CV Attenuverter", "%", 0.f, 100.f);
		configParam(SLIDE_CV_ATTEN_PARAM, -1.f, 1.f, 0.f, "Slide CV Attenuverter", "%", 0.f, 100.f);
		configParam(RATCHET_CV_ATTEN_PARAM, -1.f, 1.f, 0.f, "Ratchet CV Attenuverter", "%", 0.f, 100.f);

		configInput(CLK_INPUT, "Clock (advances stage beats & generative melody)");
		configInput(RST_INPUT, "Reset (returns to step 1)");
		configInput(MELODY_INPUT, "Melody V/Oct (polyphonic, quantized; unplug for generative melody)");
		configInput(TRSP_CV_INPUT, "Transpose CV (1V/Oct shifts progression)");
		configInput(PROB_CV_INPUT, "Stage Probability CV (±10 V)");
		configInput(WANDER_CV_INPUT, "Harmonic Wander CV (±10 V)");
		configInput(SEED_CV_INPUT, "Seed Offset CV (0..10 V shifts deterministic seed)");
		configInput(SCENE_TRIG_INPUT, "Scene Toggle Trigger (switches Scene A <-> B)");
		configInput(ROT_TRIG_INPUT, "Rotate Trigger (shifts progression right by 1 step)");
		configInput(SLEEP_CV_INPUT, "Organic Sleep CV (±10 V)");
		configInput(SLIDE_CV_INPUT, "Microtonal Slide CV (±10 V)");
		configInput(RATCHET_CV_INPUT, "Ratchet Probability CV (±10 V)");

		configOutput(CHORD_OUTPUT, "Voice-Led Chord V/Oct (polyphonic)");
		configOutput(MELODY_OUTPUT, "Quantized / Generative Melody V/Oct (polyphonic)");
		configOutput(CHORD_TRIG_OUTPUT, "Chord Gate (10 V stage gate with legato hold & repeat)");
		configOutput(MELODY_TRIG_OUTPUT, "Melody Gate (10 V polyphonic gate for melody & counterpoint)");
		mLastExtMelOut.fill(-999.f);

		configLight(FREEZE_LIGHT, "Generative Loop Frozen");
		configLight(LOCK_LIGHT, "Harmonic Lock Active");
		configLight(CHORD_GLIDE_LIGHT, "Chord Glide Active");
		configLight(LEGATO_TIES_LIGHT, "Legato Ties Active");
		configLight(RATCHET_CLIMB_LIGHT, "Ratchet Scale Climb Active");
		configLight(AUTO_REC_LIGHT, "Fader Automation Recording");
		configLight(AUTO_PLAY_LIGHT, "Fader Automation Playing");
		configLight(QUANT_SCENE_LIGHT, "Quantized Scene Switch Active");
		configLight(SCENE_A_LIGHT, "Scene A Active");
		configLight(SCENE_B_LIGHT, "Scene B Active");
		for (int i = 0; i < LIGHTS_LEN; i++) lights[i].setBrightness(0.f);

		leftExpander.producerMessage = &mLeftExpMsg[0];
		leftExpander.consumerMessage = &mLeftExpMsg[1];
		rightExpander.producerMessage = &mRightExpMsg[0];
		rightExpander.consumerMessage = &mRightExpMsg[1];

		mCtrlDivider.setDivision(32);

		// Load default progression: Felix Roos's "Hello 2-5-1" (Dm7 G7 Cmaj7 A7b9)
		loadFactoryPreset(0, true);
	}

	void loadFactoryPreset(int presetIdx, bool setParams = true) {
		const auto& presets = getFactoryProgressions();
		presetIdx = clamp(presetIdx, 0, static_cast<int>(presets.size()) - 1);
		const auto& pr = presets[presetIdx];

		for (int i = 0; i < CS_MAX_STEPS; i++) {
			mProg[i] = ProgressionStep{};
			int src = i % pr.length;
			mProg[i].rootIdx = pr.roots[src];
			mProg[i].quality = pr.quals[src];
			mProg[i].beats = 1;
			mProg[i].prob = 1.f;
			mProg[i].stageMode = STAGE_PLAY;
			mProg[i].customRecorded = false;
		}
		if (setParams) {
			params[LENGTH_PARAM].setValue(static_cast<float>(pr.length));
			params[TUNING_PARAM].setValue(static_cast<float>(pr.tuning));
			params[TENNEY_METRIC_PARAM].setValue(pr.tuning == TUNING_BP ? 2.f : 0.f);
			params[STEP_PARAM].setValue(1.f);
			params[ROOT_PARAM].setValue(static_cast<float>(mProg[0].rootIdx));
			params[CHORD_PARAM].setValue(static_cast<float>(mProg[0].quality));
			params[BEATS_PARAM].setValue(static_cast<float>(mProg[0].beats));
			params[PROB_PARAM].setValue(mProg[0].prob);
			params[STAGE_MODE_PARAM].setValue(static_cast<float>(mProg[0].stageMode));
		}
		mPlayStep.store(0, std::memory_order_relaxed);
		mPlayBeat.store(0, std::memory_order_relaxed);
		mEditStep.store(0, std::memory_order_relaxed);
		mBeatInStep = 0;
		mCycleCounter = 0;
		mPendDir = 1;
		mTidePeak = 1;
		mTideDir = 1;
		mRatchetRem = 0;
		mChordRatchetRem = 0;
		mSlewMelInit.fill(false);
		mSlewChordInit = false;
		mLastEditStep = 0;
		mLastRootKnob = mProg[0].rootIdx;
		mLastChordKnob = mProg[0].quality;
		mLastBeatsKnob = mProg[0].beats;
		mLastProbKnob = mProg[0].prob;
		mLastStageKnob = mProg[0].stageMode;
		mActiveChordVoltsInit = false;
		mGenMelInit = false;
		mCpInit = false;
		mMelStepIdx = 0;
		mMelCycleCounter = 0;
		mMelClkDivCount = 0;
		mForceResolve.store(true, std::memory_order_release);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		mAllowMelMin.store(true, std::memory_order_relaxed);
		mAllowHarmMin.store(true, std::memory_order_relaxed);
		mAllowSym.store(false, std::memory_order_relaxed);
		mHarmonicLock.store(true, std::memory_order_relaxed);
		mChordGlide.store(false, std::memory_order_relaxed);
		mRatchetClimb.store(true, std::memory_order_relaxed);
		mLegatoTies.store(true, std::memory_order_relaxed);
		mMelGateFrac.store(0.70f, std::memory_order_relaxed);
		mChordGateFrac.store(0.85f, std::memory_order_relaxed);
		mScenes[0].valid = false;
		mScenes[1].valid = false;
		mActiveScene.store(0, std::memory_order_relaxed);
		mQueuedScene.store(-1, std::memory_order_relaxed);
		mQuantizedScene.store(false, std::memory_order_relaxed);
		mAutoMode.store(AUTO_OFF, std::memory_order_relaxed);
		mAutoHasData = false;
		mAutoLastRecSlot = -1;
		loadFactoryPreset(0, true);
	}

	static json_t* sceneToJson(const SceneSnapshot& sc) {
		json_t* j = json_object();
		json_object_set_new(j, "valid", json_boolean(sc.valid));
		if (!sc.valid) return j;
		json_object_set_new(j, "length", json_integer(sc.length));
		json_object_set_new(j, "tuning", json_integer(sc.tuning));
		json_object_set_new(j, "tenneyMetric", json_integer(sc.tenneyMetric));
		json_object_set_new(j, "playDir", json_integer(sc.playDir));
		json_object_set_new(j, "wander", json_real(sc.wander));
		json_object_set_new(j, "motion", json_real(sc.motion));
		json_object_set_new(j, "colorBias", json_real(sc.colorBias));
		json_object_set_new(j, "seed", json_integer(sc.seed));
		json_object_set_new(j, "cpMode", json_integer(sc.cpMode));
		json_object_set_new(j, "polyPreset", json_integer(sc.polyPreset));
		json_object_set_new(j, "sleepAmt", json_real(sc.sleepAmt));
		json_object_set_new(j, "slideSec", json_real(sc.slideSec));
		json_object_set_new(j, "ratchetProb", json_real(sc.ratchetProb));
		json_object_set_new(j, "melClkMode", json_integer(sc.melClkMode));
		json_t* arr = json_array();
		for (int i = 0; i < CS_MAX_STEPS; i++) {
			json_t* sJ = json_object();
			json_object_set_new(sJ, "root", json_integer(sc.prog[i].rootIdx));
			json_object_set_new(sJ, "qual", json_integer(sc.prog[i].quality));
			json_object_set_new(sJ, "beats", json_integer(sc.prog[i].beats));
			json_object_set_new(sJ, "prob", json_real(sc.prog[i].prob));
			json_object_set_new(sJ, "stageMode", json_integer(sc.prog[i].stageMode));
			if (sc.prog[i].pinnedScale[0] != '\0') {
				json_object_set_new(sJ, "pinnedScale", json_string(sc.prog[i].pinnedScale));
			}
			json_array_append_new(arr, sJ);
		}
		json_object_set_new(j, "steps", arr);
		return j;
	}

	static void sceneFromJson(json_t* j, SceneSnapshot& sc) {
		sc = SceneSnapshot{};
		if (!j || !json_is_object(j)) return;
		json_t* vJ = json_object_get(j, "valid");
		if (!vJ || !json_boolean_value(vJ)) return;
		sc.valid = true;
		if (json_t* x = json_object_get(j, "length")) sc.length = clamp(static_cast<int>(json_integer_value(x)), 1, CS_MAX_STEPS);
		if (json_t* x = json_object_get(j, "tuning")) sc.tuning = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_TUNING_SYSTEMS - 1);
		if (json_t* x = json_object_get(j, "tenneyMetric")) sc.tenneyMetric = clamp(static_cast<int>(json_integer_value(x)), 0, 8);
		if (json_t* x = json_object_get(j, "playDir")) sc.playDir = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_PLAY_DIRS - 1);
		if (json_t* x = json_object_get(j, "wander")) sc.wander = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "motion")) sc.motion = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "colorBias")) sc.colorBias = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "seed")) sc.seed = clamp(static_cast<int>(json_integer_value(x)), 0, 999);
		if (json_t* x = json_object_get(j, "cpMode")) sc.cpMode = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_CP_MODES - 1);
		if (json_t* x = json_object_get(j, "polyPreset")) sc.polyPreset = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_POLY_PRESETS - 1);
		if (json_t* x = json_object_get(j, "sleepAmt")) sc.sleepAmt = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "slideSec")) sc.slideSec = clamp(static_cast<float>(json_number_value(x)), 0.f, 0.25f);
		if (json_t* x = json_object_get(j, "ratchetProb")) sc.ratchetProb = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "melClkMode")) sc.melClkMode = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_MCLK_MODES - 1);
		json_t* arr = json_object_get(j, "steps");
		if (arr && json_is_array(arr)) {
			const size_t n = std::min(json_array_size(arr), static_cast<size_t>(CS_MAX_STEPS));
			for (size_t i = 0; i < n; i++) {
				json_t* sJ = json_array_get(arr, i);
				if (!sJ) continue;
				if (json_t* x = json_object_get(sJ, "root")) sc.prog[i].rootIdx = clamp(static_cast<int>(json_integer_value(x)), 0, 12);
				if (json_t* x = json_object_get(sJ, "qual")) sc.prog[i].quality = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_CHORD_QUALITIES - 1);
				if (json_t* x = json_object_get(sJ, "beats")) sc.prog[i].beats = clamp(static_cast<int>(json_integer_value(x)), 1, 8);
				if (json_t* x = json_object_get(sJ, "prob")) sc.prog[i].prob = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
				if (json_t* x = json_object_get(sJ, "stageMode")) sc.prog[i].stageMode = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_STAGE_MODES - 1);
				if (json_t* x = json_object_get(sJ, "pinnedScale")) {
					if (const char* ps = json_string_value(x)) {
						std::snprintf(sc.prog[i].pinnedScale, sizeof(sc.prog[i].pinnedScale), "%s", ps);
					}
				}
			}
		}
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "allowMelMin", json_boolean(mAllowMelMin.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "allowHarmMin", json_boolean(mAllowHarmMin.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "allowSym", json_boolean(mAllowSym.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "harmonicLock", json_boolean(mHarmonicLock.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "chordGlide", json_boolean(mChordGlide.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "ratchetClimb", json_boolean(mRatchetClimb.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "legatoTies", json_boolean(mLegatoTies.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "melGateFrac", json_real(mMelGateFrac.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "chordGateFrac", json_real(mChordGateFrac.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "playStep", json_integer(mPlayStep.load(std::memory_order_relaxed)));

		json_t* stepsJ = json_array();
		for (int i = 0; i < CS_MAX_STEPS; i++) {
			json_t* sJ = json_object();
			json_object_set_new(sJ, "root", json_integer(mProg[i].rootIdx));
			json_object_set_new(sJ, "qual", json_integer(mProg[i].quality));
			json_object_set_new(sJ, "beats", json_integer(mProg[i].beats));
			json_object_set_new(sJ, "prob", json_real(mProg[i].prob));
			json_object_set_new(sJ, "stageMode", json_integer(mProg[i].stageMode));
			json_object_set_new(sJ, "custom", json_boolean(mProg[i].customRecorded));
			if (mProg[i].pinnedScale[0] != '\0') {
				json_object_set_new(sJ, "pinnedScale", json_string(mProg[i].pinnedScale));
			}
			if (mProg[i].customRecorded && mProg[i].customCount > 0) {
				json_t* notesJ = json_array();
				for (int n = 0; n < mProg[i].customCount; n++) {
					json_t* nJ = json_object();
					json_object_set_new(nJ, "num", json_integer(mProg[i].customNotes[n].num));
					json_object_set_new(nJ, "den", json_integer(mProg[i].customNotes[n].den));
					json_object_set_new(nJ, "oct", json_real(mProg[i].customNotes[n].oct));
					json_object_set_new(nJ, "pc", json_integer(mProg[i].customNotes[n].pc12));
					json_array_append_new(notesJ, nJ);
				}
				json_object_set_new(sJ, "notes", notesJ);
			}
			json_array_append_new(stepsJ, sJ);
		}
		json_object_set_new(rootJ, "steps", stepsJ);
		json_object_set_new(rootJ, "activeScene", json_integer(mActiveScene.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "quantizedScene", json_boolean(mQuantizedScene.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "sceneA", sceneToJson(mScenes[0]));
		json_object_set_new(rootJ, "sceneB", sceneToJson(mScenes[1]));
		json_object_set_new(rootJ, "autoMode", json_integer(mAutoMode.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "autoHasData", json_boolean(mAutoHasData));
		if (mAutoHasData) {
			json_t* aw = json_array();
			json_t* am = json_array();
			for (int i = 0; i < AUTO_SLOTS; i++) {
				json_array_append_new(aw, json_real(mAutoWander[i]));
				json_array_append_new(am, json_real(mAutoMotion[i]));
			}
			json_object_set_new(rootJ, "autoWander", aw);
			json_object_set_new(rootJ, "autoMotion", am);
		}
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (!rootJ) return;
		if (json_t* j = json_object_get(rootJ, "allowMelMin")) mAllowMelMin.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "allowHarmMin")) mAllowHarmMin.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "allowSym")) mAllowSym.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "harmonicLock")) mHarmonicLock.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "chordGlide")) mChordGlide.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "ratchetClimb")) mRatchetClimb.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "legatoTies")) mLegatoTies.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "melGateFrac")) mMelGateFrac.store(clamp(static_cast<float>(json_number_value(j)), 0.1f, 0.98f), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "chordGateFrac")) mChordGateFrac.store(clamp(static_cast<float>(json_number_value(j)), 0.1f, 0.98f), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "playStep")) {
			mPlayStep.store(clamp(static_cast<int>(json_integer_value(j)), 0, CS_MAX_STEPS - 1), std::memory_order_relaxed);
		}
		json_t* stepsJ = json_object_get(rootJ, "steps");
		if (stepsJ && json_is_array(stepsJ)) {
			const size_t nSteps = std::min(json_array_size(stepsJ), static_cast<size_t>(CS_MAX_STEPS));
			for (size_t i = 0; i < nSteps; i++) {
				json_t* sJ = json_array_get(stepsJ, i);
				if (!sJ) continue;
				if (json_t* rJ = json_object_get(sJ, "root")) mProg[i].rootIdx = clamp(static_cast<int>(json_integer_value(rJ)), 0, 12);
				if (json_t* qJ = json_object_get(sJ, "qual")) mProg[i].quality = clamp(static_cast<int>(json_integer_value(qJ)), 0, NUM_CHORD_QUALITIES - 1);
				if (json_t* bJ = json_object_get(sJ, "beats")) mProg[i].beats = clamp(static_cast<int>(json_integer_value(bJ)), 1, 8);
				else mProg[i].beats = 1;
				if (json_t* pJ = json_object_get(sJ, "prob")) mProg[i].prob = clamp(static_cast<float>(json_number_value(pJ)), 0.f, 1.f);
				else mProg[i].prob = 1.f;
				if (json_t* mJ = json_object_get(sJ, "stageMode")) mProg[i].stageMode = clamp(static_cast<int>(json_integer_value(mJ)), 0, NUM_STAGE_MODES - 1);
				else mProg[i].stageMode = STAGE_PLAY;
				if (json_t* cJ = json_object_get(sJ, "custom")) mProg[i].customRecorded = json_boolean_value(cJ);
				mProg[i].pinnedScale[0] = '\0';
				if (json_t* pinJ = json_object_get(sJ, "pinnedScale")) {
					if (const char* ps = json_string_value(pinJ)) {
						std::snprintf(mProg[i].pinnedScale, sizeof(mProg[i].pinnedScale), "%s", ps);
					}
				}
				mProg[i].customCount = 0;
				json_t* notesJ = json_object_get(sJ, "notes");
				if (notesJ && json_is_array(notesJ)) {
					const size_t nCnt = std::min(json_array_size(notesJ), static_cast<size_t>(CS_MAX_CHORD_NOTES));
					for (size_t k = 0; k < nCnt; k++) {
						json_t* nJ = json_array_get(notesJ, k);
						if (!nJ) continue;
						JiPitch p;
						if (json_t* v = json_object_get(nJ, "num")) p.num = std::max(1, static_cast<int>(json_integer_value(v)));
						if (json_t* v = json_object_get(nJ, "den")) p.den = std::max(1, static_cast<int>(json_integer_value(v)));
						if (json_t* v = json_object_get(nJ, "oct")) p.oct = static_cast<float>(json_number_value(v));
						if (json_t* v = json_object_get(nJ, "pc")) p.pc12 = clamp(static_cast<int>(json_integer_value(v)), 0, 12);
						mProg[i].customNotes[mProg[i].customCount++] = p;
					}
				}
			}
		}
		if (json_t* j = json_object_get(rootJ, "activeScene")) mActiveScene.store(clamp(static_cast<int>(json_integer_value(j)), 0, 1), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "quantizedScene")) mQuantizedScene.store(json_boolean_value(j), std::memory_order_relaxed);
		sceneFromJson(json_object_get(rootJ, "sceneA"), mScenes[0]);
		sceneFromJson(json_object_get(rootJ, "sceneB"), mScenes[1]);
		mAutoHasData = false;
		if (json_t* j = json_object_get(rootJ, "autoHasData")) mAutoHasData = json_boolean_value(j);
		if (mAutoHasData) {
			json_t* aw = json_object_get(rootJ, "autoWander");
			json_t* am = json_object_get(rootJ, "autoMotion");
			if (aw && json_is_array(aw) && am && json_is_array(am)) {
				const size_t n = std::min({json_array_size(aw), json_array_size(am), static_cast<size_t>(AUTO_SLOTS)});
				for (size_t i = 0; i < n; i++) {
					mAutoWander[i] = clamp(static_cast<float>(json_number_value(json_array_get(aw, i))), 0.f, 1.f);
					mAutoMotion[i] = clamp(static_cast<float>(json_number_value(json_array_get(am, i))), 0.f, 1.f);
				}
			}
		}
		if (json_t* j = json_object_get(rootJ, "autoMode")) {
			int am = clamp(static_cast<int>(json_integer_value(j)), 0, 2);
			mAutoMode.store((am == AUTO_PLAY && mAutoHasData) ? AUTO_PLAY : AUTO_OFF, std::memory_order_relaxed);
		}
		mBeatInStep = 0;
		mCycleCounter = 0;
		mActiveChordVoltsInit = false;
		mGenMelInit = false;
		mCpInit = false;
		mMelStepIdx = 0;
		mMelCycleCounter = 0;
		mMelClkDivCount = 0;
		mSyncKnobsFromStep.store(true, std::memory_order_release);
		mForceResolve.store(true, std::memory_order_release);
	}

	void publishExpanders(
		int tuning,
		int tenneyMetric,
		const SolvedStep& ss,
		const std::array<float, CS_MAX_CHORD_NOTES>& chordVolts,
		int melChannels,
		const std::array<float, PORT_MAX_CHANNELS>& melOut,
		bool melGateConn,
		uint16_t melActiveMask
	) {
		if (!leftExpander.module && !rightExpander.module) {
			return;
		}
		if (tuning != mLastExpTuning || tenneyMetric != mLastExpMetric) {
			mExpScaleVersion++;
			mLastExpTuning = tuning;
			mLastExpMetric = tenneyMetric;
			fillExpanderLatticeForTuning(tuning, tenneyMetric, mCachedExpH, mCachedExpS, mCachedExpLB, mCachedExpUB);
		}

		auto fillMsg = [&](AutotunerExpanderMessage* msg) {
			msg->valid = true;
			msg->sourceType = 1; // X-Limit Chord Scales
			msg->scaleVersion = mExpScaleVersion;
			msg->tenneyMetric = (tuning == TUNING_BP) ? 2 : tenneyMetric;
			msg->rootVoltage = ss.rootOct;
			msg->gateConnected = false;
			msg->activeMask = static_cast<uint16_t>((1u << std::max(1, ss.chordCount)) - 1u);
			msg->voutChannels = clamp(ss.chordCount, 1, PORT_MAX_CHANNELS);
			msg->hasVoutD = true;
			for (int i = 0; i < msg->voutChannels; i++) {
				msg->vout[i] = chordVolts[i];
				msg->voutD[i] = static_cast<double>(chordVolts[i]);
			}
			msg->hasMelody = true;
			msg->melodyChannels = clamp(melChannels, 1, PORT_MAX_CHANNELS);
			for (int i = 0; i < msg->melodyChannels; i++) {
				msg->melodyVout[i] = melOut[i];
				msg->melodyVoutD[i] = static_cast<double>(melOut[i]);
			}
			msg->melodyGateConnected = melGateConn;
			msg->melodyActiveMask = melActiveMask;
			msg->h = mCachedExpH;
			msg->s = mCachedExpS;
			msg->lb = mCachedExpLB;
			msg->ub = mCachedExpUB;
		};

		if (leftExpander.module) {
			fillMsg(static_cast<AutotunerExpanderMessage*>(leftExpander.producerMessage));
			leftExpander.messageFlipRequested = true;
		}
		if (rightExpander.module) {
			fillMsg(static_cast<AutotunerExpanderMessage*>(rightExpander.producerMessage));
			rightExpander.messageFlipRequested = true;
		}
	}

	int advancePlayStep(int curStep, int len, int dir, uint32_t seed, uint32_t cycle, float probCv, bool& wrapped) {
		wrapped = false;
		if (len <= 1) return 0;

		auto rawNext = [&](int s, int attempt) -> int {
			switch (dir) {
				case DIR_REV:
					if (s == 0) wrapped = true;
					return (s - 1 + len) % len;
				case DIR_PENDULUM: {
					int n = s + mPendDir;
					if (n >= len) {
						mPendDir = -1;
						n = std::max(0, len - 2);
						wrapped = true;
					}
					else if (n < 0) {
						mPendDir = 1;
						n = std::min(len - 1, 1);
						wrapped = true;
					}
					return n;
				}
				case DIR_RANDOM: {
					uint32_t h = csMixHash(seed, cycle, static_cast<uint32_t>(s * 17 + attempt), 0x6F1Du);
					int n = static_cast<int>(h % static_cast<uint32_t>(len));
					if (n == s && len > 1) n = (n + 1) % len;
					if (n < s) wrapped = true;
					return n;
				}
				case DIR_DRUNK: {
					float u = csHash01(seed, cycle, static_cast<uint32_t>(s * 19 + attempt), 0x883Eu);
					int delta = (u < 0.35f) ? -1 : 1;
					int n = (s + delta + len) % len;
					if (s == len - 1 && delta > 0) wrapped = true;
					return n;
				}
				case DIR_TIDE: {
					// Expanding ocean wave: surges 0..mTidePeak, recedes to 0, then expands mTidePeak up to len-1!
					const int maxPeak = std::max(1, len - 1);
					mTidePeak = clamp(mTidePeak, 1, maxPeak);
					int n = s + mTideDir;
					if (n > mTidePeak) {
						mTideDir = -1;
						n = std::max(0, mTidePeak - 1);
					}
					else if (n < 0) {
						mTideDir = 1;
						mTidePeak++;
						if (mTidePeak > maxPeak) {
							mTidePeak = 1;
							wrapped = true;
						}
						n = std::min(len - 1, 1);
					}
					return clamp(n, 0, len - 1);
				}
				case DIR_GRAVITY: {
					// Harmonic gravity: drifts forward into the progression, pulled increasingly back toward Step 1 (tonic)
					const float distFrac = (len > 1) ? (static_cast<float>(s) / static_cast<float>(len - 1)) : 0.f;
					const float pullProb = 0.15f + 0.72f * distFrac;
					const float u = csHash01(seed, cycle, static_cast<uint32_t>(s * 23 + attempt), 0x9A71u);
					if (s > 0 && u < pullProb) {
						int n = (u < pullProb * 0.35f) ? 0 : (s - 1);
						if (n == 0) wrapped = true;
						return n;
					}
					int n = std::min(len - 1, s + 1);
					if (n == s) {
						wrapped = true;
						return 0;
					}
					return n;
				}
				case DIR_FWD:
				default:
					if (s + 1 >= len) wrapped = true;
					return (s + 1) % len;
			}
		};

		int cand = curStep;
		for (int attempt = 0; attempt < len; attempt++) {
			cand = rawNext(cand, attempt);
			const auto& st = mSolved.steps[clamp(cand, 0, std::max(0, mSolved.length - 1))];
			if (st.stageMode == STAGE_SKIP) continue;
			const float effProb = clamp(st.prob + probCv, 0.f, 1.f);
			if (effProb >= 0.995f) return cand;
			if (effProb <= 0.005f) continue;
			const float roll = csHash01(seed, cycle, static_cast<uint32_t>(cand * 13 + attempt), 0x3D91u);
			if (roll <= effProb) return cand;
		}
		// Fallback if every step was skipped: return first non-SKIP step or 0
		for (int i = 0; i < len; i++) {
			int idx = (curStep + 1 + i) % len;
			if (mSolved.steps[idx].stageMode != STAGE_SKIP) return idx;
		}
		return (curStep + 1) % len;
	}

	void process(const ProcessArgs& args) override {
		const bool ctrlTick = mCtrlDivider.process() || !mCtrlInit;

		// Sample-accurate Hardware Trigger Inputs: Scene Toggle & Rotate Right
		if (inputs[SCENE_TRIG_INPUT].isConnected() && mSceneTrigIn.process(rescale(inputs[SCENE_TRIG_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			const int curSc = clamp(mActiveScene.load(std::memory_order_relaxed), 0, 1);
			const int nxt = 1 - curSc;
			mPendingSceneCmd.store(nxt + 1, std::memory_order_release);
		}
		if (inputs[ROT_TRIG_INPUT].isConnected() && mRotTrigIn.process(rescale(inputs[ROT_TRIG_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			mPendingRotate.store(1, std::memory_order_release);
		}

		bool editAuditionTrig = false;

		if (ctrlTick) {
			mCtrlInit = true;
			mCachedLen = clamp(static_cast<int>(std::round(params[LENGTH_PARAM].getValue())), 1, CS_MAX_STEPS);
			mCachedTuning = clamp(static_cast<int>(std::round(params[TUNING_PARAM].getValue())), 0, NUM_TUNING_SYSTEMS - 1);
			if (mLastTuning >= 0 && mCachedTuning != mLastTuning) {
				params[TENNEY_METRIC_PARAM].setValue((mCachedTuning == TUNING_BP) ? 2.f : 0.f);
			}
			mCachedTenneyMetric = (mCachedTuning == TUNING_BP)
				? 2
				: clamp(static_cast<int>(std::round(params[TENNEY_METRIC_PARAM].getValue())), 0, 8);
			mCtrlQuantMode = clamp(static_cast<int>(std::round(params[QUANT_PARAM].getValue())), 0, NUM_QUANT_MODES - 1);
			mCachedColorBias = params[COLOR_PARAM].getValue();
			mCachedLoopMode = (params[LOOP_PARAM].getValue() >= 0.5f);
			mCachedVoiceLead = (params[VOICE_LEAD_PARAM].getValue() >= 0.5f);

			// Generative Control Center values + bipolar attenuverted CV modulation (evaluated at 1.5 kHz ctrlTick!)
			mCachedProbCv = inputs[PROB_CV_INPUT].isConnected()
				? (inputs[PROB_CV_INPUT].getVoltage() * 0.1f * params[PROB_CV_ATTEN_PARAM].getValue())
				: 0.f;
			const float wanderCv = inputs[WANDER_CV_INPUT].isConnected()
				? (inputs[WANDER_CV_INPUT].getVoltage() * 0.1f * params[WANDER_CV_ATTEN_PARAM].getValue())
				: 0.f;
			mCachedEffWander = clamp(params[WANDER_PARAM].getValue() + wanderCv, 0.f, 1.f);
			mCachedMotion = clamp(params[MOTION_PARAM].getValue(), 0.f, 1.f);
			mCachedFrozen = (params[FREEZE_PARAM].getValue() >= 0.5f);
			mCachedPlayDir = clamp(static_cast<int>(std::round(params[DIR_PARAM].getValue())), 0, NUM_PLAY_DIRS - 1);
			mCachedCpMode = clamp(static_cast<int>(std::round(params[CP_MODE_PARAM].getValue())), 0, NUM_CP_MODES - 1);
			const int polyPreset = clamp(static_cast<int>(std::round(params[POLY_LEN_PARAM].getValue())), 0, NUM_POLY_PRESETS - 1);
			mCachedPolyLen = POLY_LEN_PRESETS[polyPreset];
			const float sleepCv = inputs[SLEEP_CV_INPUT].isConnected()
				? (inputs[SLEEP_CV_INPUT].getVoltage() * 0.1f * params[SLEEP_CV_ATTEN_PARAM].getValue())
				: 0.f;
			mCachedSleepAmt = clamp(params[SLEEP_PARAM].getValue() + sleepCv, 0.f, 1.f);
			mCachedMelClkMode = clamp(static_cast<int>(std::round(params[MEL_CLK_PARAM].getValue())), 0, NUM_MCLK_MODES - 1);
			const float slideCv = inputs[SLIDE_CV_INPUT].isConnected()
				? (inputs[SLIDE_CV_INPUT].getVoltage() * 0.025f * params[SLIDE_CV_ATTEN_PARAM].getValue())
				: 0.f;
			mCachedSlideSec = clamp(params[SLIDE_PARAM].getValue() + slideCv, 0.f, 0.25f);
			if (std::fabs(mCachedSlideSec - mLastSlewSlideSec) > 1e-4f || args.sampleTime != mLastSlewSampleTime) {
				mCachedSlewAlpha = (mCachedSlideSec > 0.001f) ? (1.f - std::exp(-args.sampleTime / (mCachedSlideSec * 0.35f))) : 1.f;
				mLastSlewSlideSec = mCachedSlideSec;
				mLastSlewSampleTime = args.sampleTime;
			}
			const float ratchetCv = inputs[RATCHET_CV_INPUT].isConnected()
				? (inputs[RATCHET_CV_INPUT].getVoltage() * 0.1f * params[RATCHET_CV_ATTEN_PARAM].getValue())
				: 0.f;
			mCachedRatchetProb = clamp(params[RATCHET_PARAM].getValue() + ratchetCv, 0.f, 1.f);
			mCachedHarmonicLock = (params[HARMONIC_LOCK_PARAM].getValue() >= 0.5f);
			mCachedChordGlide = (params[CHORD_GLIDE_PARAM].getValue() >= 0.5f);
			mCachedRatchetClimb = (params[RATCHET_CLIMB_PARAM].getValue() >= 0.5f);
			mCachedLegatoTies = (params[LEGATO_TIES_PARAM].getValue() >= 0.5f);
			mCachedChordGateFrac = clamp(params[CHORD_GATE_LEN_PARAM].getValue(), 0.10f, 0.98f);
			mCachedMelGateFrac = clamp(params[MEL_GATE_LEN_PARAM].getValue(), 0.10f, 0.98f);
			mHarmonicLock.store(mCachedHarmonicLock, std::memory_order_relaxed);
			mChordGlide.store(mCachedChordGlide, std::memory_order_relaxed);
			mRatchetClimb.store(mCachedRatchetClimb, std::memory_order_relaxed);
			mLegatoTies.store(mCachedLegatoTies, std::memory_order_relaxed);
			mQuantizedScene.store(false, std::memory_order_relaxed);
			mChordGateFrac.store(mCachedChordGateFrac, std::memory_order_relaxed);
			mMelGateFrac.store(mCachedMelGateFrac, std::memory_order_relaxed);

			const int baseSeed = clamp(static_cast<int>(std::round(params[SEED_PARAM].getValue())), 0, 999);
			const int seedOffset = inputs[SEED_CV_INPUT].isConnected()
				? static_cast<int>(std::round(inputs[SEED_CV_INPUT].getVoltage() * 100.f * params[SEED_CV_ATTEN_PARAM].getValue()))
				: 0;
			mCachedEffSeed = ((baseSeed + seedOffset) % 1000 + 1000) % 1000;

			if (mCachedFrozen && !mWasFrozen) {
				mFrozenCycle = mCycleCounter;
				mFrozenMelCycle = mMelCycleCounter;
			}
			mWasFrozen = mCachedFrozen;

			// Transpose CV quantized to semitones (or 13-step BP tritave steps), scaled by bipolar attenuverter
			mCachedTrspSteps = 0;
			if (inputs[TRSP_CV_INPUT].isConnected()) {
				constexpr float BP_STEPS_PER_OCT = 8.2020865f; // 13.0 / log2(3.0)
				const float tv = inputs[TRSP_CV_INPUT].getVoltage() * params[TRSP_CV_ATTEN_PARAM].getValue();
				mCachedTrspSteps = (mCachedTuning == TUNING_BP)
					? static_cast<int>(std::round(tv * BP_STEPS_PER_OCT))
					: static_cast<int>(std::round(tv * 12.f));
			}
		}

		const int len = mCachedLen;
		const int tuning = mCachedTuning;
		const int tenneyMetric = mCachedTenneyMetric;
		const int quantMode = mCtrlQuantMode;
		const float colorBias = mCachedColorBias;
		const bool loopMode = mCachedLoopMode;
		const bool voiceLead = mCachedVoiceLead;
		const float probCv = mCachedProbCv;
		const float effWander = mCachedEffWander;
		const float motion = mCachedMotion;
		const bool frozen = mCachedFrozen;
		const int playDir = mCachedPlayDir;
		const int cpMode = mCachedCpMode;
		const int polyLen = mCachedPolyLen;
		const float sleepAmt = mCachedSleepAmt;
		const int melClkMode = mCachedMelClkMode;
		const float slideSec = mCachedSlideSec;
		const float slewAlpha = mCachedSlewAlpha;
		const float ratchetProb = mCachedRatchetProb;
		const bool harmonicLock = mCachedHarmonicLock;
		const bool chordGlide = mCachedChordGlide;
		const bool ratchetClimb = mCachedRatchetClimb;
		const bool legatoTies = mCachedLegatoTies;
		const int effSeed = mCachedEffSeed;
		const int trspSteps = mCachedTrspSteps;
		const uint32_t activeCycle = frozen ? mFrozenCycle : mCycleCounter;

		if (ctrlTick) {
			// Process Front-Panel Performance Hardware Buttons
			if (mAutoRecBtnTrig.process(params[AUTO_REC_BTN_PARAM].getValue() >= 0.5f)) {
				const int cur = mAutoMode.load(std::memory_order_relaxed);
				if (cur == AUTO_REC) {
					mAutoMode.store(mAutoHasData ? AUTO_PLAY : AUTO_OFF, std::memory_order_relaxed);
				}
				else {
					mAutoLastRecSlot = -1;
					mAutoMode.store(AUTO_REC, std::memory_order_relaxed);
				}
			}
			if (mAutoPlayBtnTrig.process(params[AUTO_PLAY_BTN_PARAM].getValue() >= 0.5f)) {
				const int cur = mAutoMode.load(std::memory_order_relaxed);
				if (cur == AUTO_PLAY) mAutoMode.store(AUTO_OFF, std::memory_order_relaxed);
				else if (mAutoHasData) mAutoMode.store(AUTO_PLAY, std::memory_order_relaxed);
			}
			if (mRotLeftBtnTrig.process(params[ROT_LEFT_BTN_PARAM].getValue() >= 0.5f)) mPendingRotate.store(-1, std::memory_order_release);
			if (mRotRightBtnTrig.process(params[ROT_RIGHT_BTN_PARAM].getValue() >= 0.5f)) mPendingRotate.store(1, std::memory_order_release);
			if (mMutateBtnTrig.process(params[MUTATE_BTN_PARAM].getValue() >= 0.5f)) mPendingRotate.store(88, std::memory_order_release);
			if (mSceneABtnTrig.process(params[SCENE_A_BTN_PARAM].getValue() >= 0.5f)) mPendingSceneCmd.store(1, std::memory_order_release);
			if (mSceneBBtnTrig.process(params[SCENE_B_BTN_PARAM].getValue() >= 0.5f)) mPendingSceneCmd.store(2, std::memory_order_release);
			if (mCopySceneBtnTrig.process(params[COPY_SCENE_BTN_PARAM].getValue() >= 0.5f)) {
				const int curSc = clamp(mActiveScene.load(std::memory_order_relaxed), 0, 1);
				mPendingSceneCmd.store((1 - curSc) + 3, std::memory_order_release);
			}
			if (mRevProgBtnTrig.process(params[REV_PROG_BTN_PARAM].getValue() >= 0.5f)) mPendingRotate.store(99, std::memory_order_release);
			if (mClrAutoBtnTrig.process(params[CLR_AUTO_BTN_PARAM].getValue() >= 0.5f)) {
				mAutoMode.store(AUTO_OFF, std::memory_order_relaxed);
				mAutoHasData = false;
				mAutoLastRecSlot = -1;
			}
			if (mUnpinBtnTrig.process(params[UNPIN_BTN_PARAM].getValue() >= 0.5f)) {
				mPendingClearPins.store(true, std::memory_order_release);
			}

			// Update all Panel LEDs cleanly
			const int scNow = mActiveScene.load(std::memory_order_relaxed);
			lights[FREEZE_LIGHT].setBrightness(frozen ? 1.f : 0.f);
			lights[LOCK_LIGHT].setBrightness(harmonicLock ? 1.f : 0.f);
			lights[CHORD_GLIDE_LIGHT].setBrightness(chordGlide ? 1.f : 0.f);
			lights[LEGATO_TIES_LIGHT].setBrightness(legatoTies ? 1.f : 0.f);
			lights[RATCHET_CLIMB_LIGHT].setBrightness(ratchetClimb ? 1.f : 0.f);
			lights[AUTO_REC_LIGHT].setBrightness(0.f);
			lights[AUTO_PLAY_LIGHT].setBrightness(0.f);
			lights[QUANT_SCENE_LIGHT].setBrightness(0.f);
			lights[SCENE_A_LIGHT].setBrightness(scNow == 0 ? 1.f : 0.f);
			lights[SCENE_B_LIGHT].setBrightness(scNow == 1 ? 1.f : 0.f);
			mUiEffectiveSeed.store(effSeed, std::memory_order_relaxed);
			mUiEffSleepPct.store(clamp(static_cast<int>(std::round(sleepAmt * 100.f)), 0, 100), std::memory_order_relaxed);
			mUiEffSlideMs.store(clamp(static_cast<int>(std::round(slideSec * 1000.f)), 0, 250), std::memory_order_relaxed);
			mUiEffRatchetPct.store(clamp(static_cast<int>(std::round(ratchetProb * 100.f)), 0, 100), std::memory_order_relaxed);

			if (mPendingClearPins.exchange(false, std::memory_order_acq_rel)) {
				for (int i = 0; i < CS_MAX_STEPS; i++) mProg[i].pinnedScale[0] = '\0';
				mForceResolve.store(true, std::memory_order_release);
			}
			if (mPendingResetStages.exchange(false, std::memory_order_acq_rel)) {
				for (int i = 0; i < CS_MAX_STEPS; i++) {
					mProg[i].beats = 1;
					mProg[i].prob = 1.f;
					mProg[i].stageMode = STAGE_PLAY;
				}
				mSyncKnobsFromStep.store(true, std::memory_order_release);
				mForceResolve.store(true, std::memory_order_release);
			}

			// Handle queued Performance & Scenes commands (A/B switch, copy, rotate, reverse, mutate)
			const int scCmd = mPendingSceneCmd.exchange(0, std::memory_order_acq_rel);
			if (scCmd == 1 || scCmd == 2) {
				const int tgt = scCmd - 1;
				if (mQuantizedScene.load(std::memory_order_relaxed) && inputs[CLK_INPUT].isConnected() && tgt != mActiveScene.load(std::memory_order_relaxed)) {
					mQueuedScene.store(tgt, std::memory_order_relaxed);
				}
				else {
					executeSceneSwitch(tgt);
				}
			}
			else if (scCmd == 3 || scCmd == 4) {
				const int tgt = scCmd - 3;
				captureLiveIntoScene(mScenes[tgt]);
			}

			const int rotCmd = mPendingRotate.exchange(0, std::memory_order_acq_rel);
			if (rotCmd != 0 && len > 1) {
				if (rotCmd == -1) {
					ProgressionStep first = mProg[0];
					for (int i = 0; i < len - 1; i++) mProg[i] = mProg[i + 1];
					mProg[len - 1] = first;
				}
				else if (rotCmd == 1) {
					ProgressionStep last = mProg[len - 1];
					for (int i = len - 1; i > 0; i--) mProg[i] = mProg[i - 1];
					mProg[0] = last;
				}
				else if (rotCmd == 99) {
					for (int i = 0; i < len / 2; i++) {
						std::swap(mProg[i], mProg[len - 1 - i]);
					}
				}
				else if (rotCmd == 88) {
					// Mutate 1 chord deterministically/musically within the current tuning system
					const int idx = static_cast<int>(random::u32() % static_cast<uint32_t>(len));
					const int maxR = (tuning == TUNING_BP) ? 13 : 12;
					const int delta = (random::u32() & 1u) ? 5 : 7; // circle-of-fifths / fourths shift!
					mProg[idx].rootIdx = (mProg[idx].rootIdx + delta) % maxR;
					mProg[idx].pinnedScale[0] = '\0';
				}
				mSyncKnobsFromStep.store(true, std::memory_order_release);
				mForceResolve.store(true, std::memory_order_release);
			}

			// Live Fader Automation (Wander + Motion) synchronized across the progression loop
			const int curAuto = mAutoMode.load(std::memory_order_relaxed);
			if (curAuto != AUTO_OFF && len >= 1) {
				const int psNow = clamp(mPlayStep.load(std::memory_order_relaxed), 0, len - 1);
				const int curB = std::max(1, mSolved.steps[psNow].beats);
				const float bFrac = clamp((static_cast<float>(mBeatInStep) + clamp(mSinceLastClkSec / std::max(0.05f, mClockPeriodSec), 0.f, 0.99f)) / static_cast<float>(curB), 0.f, 0.999f);
				const float loopPhase = clamp((static_cast<float>(psNow) + bFrac) / static_cast<float>(len), 0.f, 0.999f);
				const float fSlot = loopPhase * static_cast<float>(AUTO_SLOTS);
				const int s0 = clamp(static_cast<int>(fSlot), 0, AUTO_SLOTS - 1);

				if (curAuto == AUTO_REC) {
					const float wVal = params[WANDER_PARAM].getValue();
					const float mVal = params[MOTION_PARAM].getValue();
					if (!mAutoHasData) {
						mAutoWander.fill(wVal);
						mAutoMotion.fill(mVal);
						mAutoHasData = true;
					}
					if (mAutoLastRecSlot >= 0 && mAutoLastRecSlot != s0) {
						int dist = (s0 - mAutoLastRecSlot + AUTO_SLOTS) % AUTO_SLOTS;
						if (dist > 0 && dist <= 12) {
							for (int k = 1; k <= dist; k++) {
								int idx = (mAutoLastRecSlot + k) % AUTO_SLOTS;
								float t = static_cast<float>(k) / static_cast<float>(dist);
								mAutoWander[idx] = mAutoWander[mAutoLastRecSlot] + (wVal - mAutoWander[mAutoLastRecSlot]) * t;
								mAutoMotion[idx] = mAutoMotion[mAutoLastRecSlot] + (mVal - mAutoMotion[mAutoLastRecSlot]) * t;
							}
						}
					}
					mAutoWander[s0] = wVal;
					mAutoMotion[s0] = mVal;
					mAutoLastRecSlot = s0;
				}
				else if (curAuto == AUTO_PLAY && mAutoHasData) {
					const int s1 = (s0 + 1) % AUTO_SLOTS;
					const float frac = fSlot - std::floor(fSlot);
					const float wPlay = mAutoWander[s0] + (mAutoWander[s1] - mAutoWander[s0]) * frac;
					const float mPlay = mAutoMotion[s0] + (mAutoMotion[s1] - mAutoMotion[s0]) * frac;
					params[WANDER_PARAM].setValue(clamp(wPlay, 0.f, 1.f));
					params[MOTION_PARAM].setValue(clamp(mPlay, 0.f, 1.f));
				}
			}

			// Apply any pending UI scale-pill pin toggle without blocking audio thread
			if (mHasPendingPin.load(std::memory_order_acquire)) {
				std::unique_lock<std::mutex> lock(mUiMutex, std::try_to_lock);
				if (lock.owns_lock()) {
					if (mPendingPinStep >= 0 && mPendingPinStep < CS_MAX_STEPS) {
						auto& dst = mProg[mPendingPinStep].pinnedScale;
						if (mPendingPinName[0] != '\0' && std::strcmp(dst, mPendingPinName) == 0) {
							dst[0] = '\0';
						}
						else {
							std::snprintf(dst, sizeof(dst), "%s", mPendingPinName);
						}
						mForceResolve.store(true, std::memory_order_release);
					}
					mHasPendingPin.store(false, std::memory_order_release);
				}
			}

			// Sync Step / Root / Chord / Beats / Prob / Stage editing controls
			int editStep = clamp(static_cast<int>(std::round(params[STEP_PARAM].getValue())) - 1, 0, len - 1);
			mEditStep.store(editStep, std::memory_order_relaxed);

			const int maxRoot = (tuning == TUNING_BP) ? 12 : 11;
			const int rootKnob = clamp(static_cast<int>(std::round(params[ROOT_PARAM].getValue())), 0, maxRoot);
			const int chordKnob = clamp(static_cast<int>(std::round(params[CHORD_PARAM].getValue())), 0, NUM_CHORD_QUALITIES - 1);
			const int beatsKnob = clamp(static_cast<int>(std::round(params[BEATS_PARAM].getValue())), 1, 8);
			const float probKnob = clamp(params[PROB_PARAM].getValue(), 0.f, 1.f);
			const int stageKnob = clamp(static_cast<int>(std::round(params[STAGE_MODE_PARAM].getValue())), 0, NUM_STAGE_MODES - 1);

			if (editStep != mLastEditStep || mSyncKnobsFromStep.exchange(false, std::memory_order_acq_rel)) {
				const int r = clamp(mProg[editStep].rootIdx, 0, maxRoot);
				const int q = clamp(mProg[editStep].quality, 0, NUM_CHORD_QUALITIES - 1);
				const int b = clamp(mProg[editStep].beats, 1, 8);
				const float p = clamp(mProg[editStep].prob, 0.f, 1.f);
				const int sm = clamp(mProg[editStep].stageMode, 0, NUM_STAGE_MODES - 1);
				params[ROOT_PARAM].setValue(static_cast<float>(r));
				params[CHORD_PARAM].setValue(static_cast<float>(q));
				params[BEATS_PARAM].setValue(static_cast<float>(b));
				params[PROB_PARAM].setValue(p);
				params[STAGE_MODE_PARAM].setValue(static_cast<float>(sm));
				mLastEditStep = editStep;
				mLastRootKnob = r;
				mLastChordKnob = q;
				mLastBeatsKnob = b;
				mLastProbKnob = p;
				mLastStageKnob = sm;
				// Instant audition when no Clock is patched
				if (!inputs[CLK_INPUT].isConnected()) {
					mPlayStep.store(editStep, std::memory_order_relaxed);
					mPlayBeat.store(0, std::memory_order_relaxed);
					mBeatInStep = 0;
					mActiveChordVoltsInit = false;
					editAuditionTrig = true;
				}
			}
			else {
				bool stepEdited = false;
				if (rootKnob != mLastRootKnob || chordKnob != mLastChordKnob) {
					mProg[editStep].rootIdx = rootKnob;
					mProg[editStep].quality = chordKnob;
					mProg[editStep].customRecorded = false;
					mProg[editStep].pinnedScale[0] = '\0';
					mLastRootKnob = rootKnob;
					mLastChordKnob = chordKnob;
					stepEdited = true;
					if (!inputs[CLK_INPUT].isConnected()) editAuditionTrig = true;
				}
				if (beatsKnob != mLastBeatsKnob || std::fabs(probKnob - mLastProbKnob) > 1e-3f || stageKnob != mLastStageKnob) {
					mProg[editStep].beats = beatsKnob;
					mProg[editStep].prob = probKnob;
					mProg[editStep].stageMode = stageKnob;
					mLastBeatsKnob = beatsKnob;
					mLastProbKnob = probKnob;
					mLastStageKnob = stageKnob;
					stepEdited = true;
				}
				if (stepEdited) {
					mForceResolve.store(true, std::memory_order_release);
				}
			}

			// Re-solve Viterbi shortest-path graph whenever progression / tuning / transpose / solver changed
			const bool allowMel = mAllowMelMin.load(std::memory_order_relaxed);
			const bool allowHarm = mAllowHarmMin.load(std::memory_order_relaxed);
			const bool allowSym = mAllowSym.load(std::memory_order_relaxed);

			const bool needResolve = mForceResolve.exchange(false, std::memory_order_acq_rel)
				|| (len != mLastLength)
				|| (tuning != mLastTuning)
				|| (tenneyMetric != mLastTenneyMetric)
				|| (trspSteps != mLastTrspSteps)
				|| (std::fabs(colorBias - mLastColor) > 4e-3f)
				|| (loopMode != mLastLoop)
				|| (voiceLead != mLastVoiceLead)
				|| (allowMel != mLastAllowMelMin)
				|| (allowHarm != mLastAllowHarmMin)
				|| (allowSym != mLastAllowSym);

			if (needResolve) {
				std::array<ProgressionStep, CS_MAX_STEPS> solveProg = mProg;
				if (trspSteps != 0) {
					const int modN = (tuning == TUNING_BP) ? 13 : 12;
					for (int i = 0; i < len; i++) {
						solveProg[i].rootIdx = ((solveProg[i].rootIdx + trspSteps) % modN + modN) % modN;
					}
				}
				solveChordScaleProgression(
					solveProg, len, tuning, tenneyMetric, colorBias, loopMode, voiceLead,
					allowMel, allowHarm, allowSym, mSolved
				);
				const bool tuningChanged = (tuning != mLastTuning);
				mLastLength = len;
				mLastTuning = tuning;
				mLastTenneyMetric = tenneyMetric;
				mLastTrspSteps = trspSteps;
				mLastColor = colorBias;
				mLastLoop = loopMode;
				mLastVoiceLead = voiceLead;
				mLastAllowMelMin = allowMel;
				mLastAllowHarmMin = allowHarm;
				mLastAllowSym = allowSym;
				mSolveSerial++;
				mActiveChordVoltsInit = false;
				if (tuningChanged) {
					// Cleanly re-anchor melody & counterpoint into the new tuning's equave/register
					mGenMelInit = false;
					mCpInit = false;
				}
				mUiSnapshotDirty = true;
			}

			// Non-blocking try_lock snapshot publish
			if (mUiSnapshotDirty) {
				std::unique_lock<std::mutex> lock(mUiMutex, std::try_to_lock);
				if (lock.owns_lock()) {
					mUiSolved = mSolved;
					mUiSnapshotDirty = false;
					mUiVersion.fetch_add(1, std::memory_order_release);
				}
			}
		}

		// Tempo & subdivision timers
		const bool clkConnected = inputs[CLK_INPUT].isConnected();
		if (clkConnected) {
			mSinceLastClkSec = std::min(mSinceLastClkSec + args.sampleTime, 4.f);
			mSubdivTimerSec += args.sampleTime;
		}

		// Step transport (Reset or Clock with stage durations, Dir, Prob & Harmonic Wander)
		int playStep = clamp(mPlayStep.load(std::memory_order_relaxed), 0, len - 1);
		const int prevPlayStep = playStep;
		bool stepChanged = false;
		bool beatTicked = false;
		bool chordShouldTrig = editAuditionTrig;
		bool genMelShouldEval = false;
		int genMelSubdiv = 0;

		// Melody clock rate (Auto from Motion fader, or explicit polymetric divider/multiplier)
		int melDiv = 1;
		int subdivsPerBeat = 1;
		switch (melClkMode) {
			case MCLK_DIV4: melDiv = 4; subdivsPerBeat = 1; break;
			case MCLK_DIV3: melDiv = 3; subdivsPerBeat = 1; break;
			case MCLK_DIV2: melDiv = 2; subdivsPerBeat = 1; break;
			case MCLK_1X:   melDiv = 1; subdivsPerBeat = 1; break;
			case MCLK_X2:   melDiv = 1; subdivsPerBeat = 2; break;
			case MCLK_X3:   melDiv = 1; subdivsPerBeat = 3; break;
			case MCLK_X4:   melDiv = 1; subdivsPerBeat = 4; break;
			case MCLK_AUTO:
			default:
				melDiv = 1;
				subdivsPerBeat = (motion < 0.35f) ? 1 : ((motion < 0.72f) ? 2 : 4);
				break;
		}

		auto advancePolyMelStep = [&]() {
			if (polyLen > 0) {
				mMelStepIdx++;
				if (mMelStepIdx >= polyLen) {
					mMelStepIdx = 0;
					if (!frozen) {
						mMelCycleCounter++;
					}
				}
			}
		};

		if (inputs[RST_INPUT].isConnected() && mRstTrigger.process(rescale(inputs[RST_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			playStep = (playDir == DIR_REV) ? (len - 1) : 0;
			mBeatInStep = 0;
			mPendDir = 1;
			mTidePeak = 1;
			mTideDir = 1;
			mCycleCounter = 0;
			mMelCycleCounter = 0;
			mMelStepIdx = 0;
			mMelClkDivCount = 0;
			mRatchetRem = 0;
			mChordRatchetRem = 0;
			mSubdivTimerSec = 0.f;
			mSubdivDoneInBeat = 0;
			stepChanged = true;
			beatTicked = true;
			chordShouldTrig = (mSolved.steps[playStep].stageMode != STAGE_HOLD);
			genMelShouldEval = true;
			genMelSubdiv = 0;
		}
		else if (clkConnected && mClkTrigger.process(rescale(inputs[CLK_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			if (mSinceLastClkSec >= 0.03f && mSinceLastClkSec <= 3.5f) {
				mClockPeriodSec = 0.7f * mClockPeriodSec + 0.3f * mSinceLastClkSec;
			}
			mSinceLastClkSec = 0.f;
			mSubdivTimerSec = 0.f;
			mSubdivDoneInBeat = 0;
			beatTicked = true;

			const auto& curSs = mSolved.steps[clamp(playStep, 0, std::max(0, mSolved.length - 1))];
			const int curBeats = std::max(1, curSs.beats);
			mBeatInStep++;

			if (mBeatInStep >= curBeats) {
				bool wrapped = false;
				playStep = advancePlayStep(playStep, len, playDir, static_cast<uint32_t>(effSeed), activeCycle, probCv, wrapped);
				if (wrapped && !frozen) {
					mCycleCounter++;
				}
				if (wrapped) {
					// Punch-out Automation REC -> PLAY cleanly on loop boundary
					if (mAutoMode.load(std::memory_order_relaxed) == AUTO_REC && mAutoHasData) {
						mAutoMode.store(AUTO_PLAY, std::memory_order_relaxed);
						mAutoLastRecSlot = -1;
					}
					// Execute Quantized A/B Scene switch cleanly on loop boundary!
					const int qSc = mQueuedScene.load(std::memory_order_relaxed);
					if (qSc == 0 || qSc == 1) {
						executeSceneSwitch(qSc);
						playStep = 0;
					}
				}
				mBeatInStep = 0;
				stepChanged = true;
				const auto& newSs = mSolved.steps[clamp(playStep, 0, std::max(0, mSolved.length - 1))];
				chordShouldTrig = (newSs.stageMode != STAGE_HOLD);
			}
			else {
				// Still holding current stage
				if (curSs.stageMode == STAGE_REPEAT) {
					chordShouldTrig = true;
				}
			}

			// Independent melody clock divider (e.g., /2, /3, /4 slow melody over moving chords)
			if (mMelClkDivCount == 0) {
				if (mGenMelInit) {
					advancePolyMelStep();
				}
				genMelShouldEval = true;
				genMelSubdiv = mBeatInStep * subdivsPerBeat;
			}
			mMelClkDivCount = (mMelClkDivCount + 1) % melDiv;
		}
		else if (clkConnected && !inputs[MELODY_INPUT].isConnected() && subdivsPerBeat > 1 && mSubdivDoneInBeat + 1 < subdivsPerBeat) {
			// Intra-beat generative melody subdivision clock
			const float subPeriod = mClockPeriodSec / static_cast<float>(subdivsPerBeat);
			if (mSubdivTimerSec >= subPeriod) {
				mSubdivTimerSec -= subPeriod;
				mSubdivDoneInBeat++;
				advancePolyMelStep();
				genMelShouldEval = true;
				genMelSubdiv = mBeatInStep * subdivsPerBeat + mSubdivDoneInBeat;
			}
		}

		mPlayStep.store(playStep, std::memory_order_relaxed);
		if (beatTicked || stepChanged) {
			mPlayBeat.store(mBeatInStep, std::memory_order_relaxed);
		}

		const auto& ss = mSolved.steps[clamp(playStep, 0, std::max(0, mSolved.length - 1))];
		const uint32_t evalCycle = frozen ? mFrozenCycle : mCycleCounter;

		// Resolve active scale & chord voicing (applying bidirectional Scale & Drop-2 Voicing Wander on step entry)
		if (stepChanged || !mActiveChordVoltsInit) {
			const int lenSafe = std::max(1, mSolved.length);
			const auto& prevSs = mSolved.steps[clamp(prevPlayStep, 0, lenSafe - 1)];
			const auto& prevScale = prevSs.cands[clamp(mActiveScaleIdx, 0, std::max(0, prevSs.candCount - 1))];
			const ScaleCandidate* nextScalePtr = nullptr;
			if (lenSafe > 1) {
				const int nextStepIdx = (playStep + 1) % lenSafe;
				const auto& nextSs = mSolved.steps[nextStepIdx];
				if (nextSs.candCount > 0) {
					nextScalePtr = &nextSs.cands[clamp(nextSs.chosenIdx, 0, nextSs.candCount - 1)];
				}
			}
			mActiveScaleIdx = pickWanderedScaleIdx(
				ss, prevScale, effWander, mSolved.tenneyMetric, mSolved.equaveOct,
				static_cast<uint32_t>(effSeed), evalCycle, playStep, nextScalePtr
			);
			mActiveScaleWandered = (mActiveScaleIdx != ss.chosenIdx);
			applyVoicingWander(ss, effWander, mSolved.equaveOct, static_cast<uint32_t>(effSeed), evalCycle, playStep, mActiveChordVolts);
			mActiveChordVoltsInit = true;
			mPlayScaleIdx.store(mActiveScaleIdx, std::memory_order_relaxed);
			mPlayWandered.store(mActiveScaleWandered, std::memory_order_relaxed);
		}

		const int safeScaleIdx = clamp(mActiveScaleIdx, 0, std::max(0, ss.candCount - 1));
		const auto& activeScale = ss.cands[safeScaleIdx];

		// 1. Chord Out + C-Gate Out (stage-aware gate + optional Chord Glide & REPEAT Ratchets!)
		const float chordGateFrac = mCachedChordGateFrac;
		const int stageBeats = std::max(1, ss.beats);
		const float chordStageDur = clkConnected
			? ((ss.stageMode == STAGE_REPEAT)
				? clamp(mClockPeriodSec * chordGateFrac, 0.02f, 4.0f)
				: clamp(mClockPeriodSec * static_cast<float>(stageBeats) * chordGateFrac, 0.02f, 16.0f))
			: 0.45f;

		if (stepChanged && ss.stageMode == STAGE_HOLD) {
			mChordGate.extend(chordStageDur);
			mChordRatchetRem = 0;
		}
		else if (chordShouldTrig) {
			mChordRatchetRem = 0;
			if (clkConnected && ss.stageMode == STAGE_REPEAT && ratchetProb > 0.01f && mBeatInStep == stageBeats - 1) {
				const int cr = computeRatchetCount(static_cast<uint32_t>(effSeed ^ 0x777u), evalCycle, playStep, mBeatInStep, ratchetProb * 0.7f, motion);
				if (cr >= 2) {
					mChordRatchetPeriod = clamp(mClockPeriodSec / 2.f, 0.03f, 0.6f);
					mChordRatchetTimer = mChordRatchetPeriod;
					mChordRatchetRem = 1;
					mChordGate.trigger(mChordRatchetPeriod * 0.65f);
				}
				else {
					mChordGate.trigger(chordStageDur);
				}
			}
			else {
				mChordGate.trigger(chordStageDur);
			}
		}
		else if (mChordRatchetRem > 0) {
			mChordRatchetTimer -= args.sampleTime;
			if (mChordRatchetTimer <= 0.f) {
				mChordGate.trigger(mChordRatchetPeriod * 0.65f);
				mChordRatchetRem--;
				mChordRatchetTimer = mChordRatchetPeriod;
			}
		}

		// Optional microtonal Chord Glide (smooth exponential portamento per voice, cached slewAlpha!)
		const int chordCh = clamp(ss.chordCount, 1, CS_MAX_CHORD_NOTES);
		std::array<float, CS_MAX_CHORD_NOTES> outChordVolts = mActiveChordVolts;
		bool chordSlewing = false;
		if (chordGlide && slideSec > 0.001f) {
			if (!mSlewChordInit) {
				mSlewChord = mActiveChordVolts;
				mSlewChordInit = true;
			}
			for (int i = 0; i < chordCh; i++) {
				const float diff = mActiveChordVolts[i] - mSlewChord[i];
				if (std::fabs(diff) > 1e-4f) {
					mSlewChord[i] += diff * slewAlpha;
					chordSlewing = true;
				}
				else {
					mSlewChord[i] = mActiveChordVolts[i];
				}
				outChordVolts[i] = mSlewChord[i];
			}
		}
		else {
			mSlewChord = mActiveChordVolts;
			mSlewChordInit = true;
		}

		outputs[CHORD_OUTPUT].setChannels(chordCh);
		for (int i = 0; i < chordCh; i++) {
			outputs[CHORD_OUTPUT].setVoltage(outChordVolts[i], i);
		}
		outputs[CHORD_TRIG_OUTPUT].setVoltage(mChordGate.process(args.sampleTime) ? 10.f : 0.f);

		// 2. Melody Out + M-Gate Out (External Quantizer when Mel In connected; Seeded 1- or 2-Voice Counterpoint Generator when unplugged!)
		const bool melConnected = inputs[MELODY_INPUT].isConnected();
		const float melGateFrac = mCachedMelGateFrac;
		const float melStepSec = clkConnected
			? (mClockPeriodSec * static_cast<float>(melDiv) / static_cast<float>(subdivsPerBeat))
			: 0.28f;
		const float melGateDur = clamp(melStepSec * melGateFrac, 0.015f, 3.0f);
		const float bassGateDur = clamp((clkConnected ? (mClockPeriodSec * static_cast<float>(melDiv)) : 0.35f) * melGateFrac, 0.025f, 3.5f);

		std::array<float, PORT_MAX_CHANNELS> melOut{};
		int melCh = 1;
		int firstMelScaleIdx = -1;
		int cpMelScaleIdx = -1;
		float firstMelOct = -1.f;
		bool melChanged = false;
		bool melGateConn = false;
		uint16_t melActiveMask = 0xFFFFu;

		if (melConnected) {
			melCh = std::max(1, inputs[MELODY_INPUT].getChannels());
			outputs[MELODY_OUTPUT].setChannels(melCh);
			outputs[MELODY_TRIG_OUTPUT].setChannels(melCh);

			if (playStep != mCachedQuantPlayStep || safeScaleIdx != mCachedQuantScaleIdx
				|| quantMode != mCachedQuantMode || mSolveSerial != mCachedQuantSolve) {
				mCachedMelValid.fill(false);
				mCachedQuantPlayStep = playStep;
				mCachedQuantScaleIdx = safeScaleIdx;
				mCachedQuantMode = quantMode;
				mCachedQuantSolve = mSolveSerial;
			}

			melChanged = (melCh != mLastPubMelCh);
			for (int c = 0; c < melCh; c++) {
				const float vin = inputs[MELODY_INPUT].getVoltage(c);
				float qv;
				int sIdx;
				if (mCachedMelValid[c] && vin == mCachedMelIn[c]) {
					qv = mCachedMelOut[c];
					sIdx = mCachedMelIdx[c];
				}
				else {
					sIdx = -1;
					qv = quantizeToChordScale(vin, activeScale, quantMode, mSolved.equaveOct, sIdx);
					mCachedMelIn[c] = vin;
					mCachedMelOut[c] = qv;
					mCachedMelIdx[c] = sIdx;
					mCachedMelValid[c] = true;
				}
				melOut[c] = qv;
				if (slideSec > 0.001f) {
					if (!mSlewMelInit[c]) {
						mSlewMel[c] = qv;
						mSlewMelInit[c] = true;
					}
					const float diff = qv - mSlewMel[c];
					if (std::fabs(diff) > 1e-4f) {
						mSlewMel[c] += diff * slewAlpha;
					}
					else {
						mSlewMel[c] = qv;
					}
					melOut[c] = mSlewMel[c];
				}
				else {
					mSlewMel[c] = qv;
					mSlewMelInit[c] = true;
				}
				outputs[MELODY_OUTPUT].setVoltage(melOut[c], c);
				if (!melChanged && std::fabs(melOut[c] - mLastPubMelOut[c]) > 1e-5f) {
					melChanged = true;
				}
				if (std::fabs(qv - mLastExtMelOut[c]) > 1e-4f) {
					mExtMelGates[c].trigger(std::min(0.18f, melGateDur));
					mLastExtMelOut[c] = qv;
				}
				outputs[MELODY_TRIG_OUTPUT].setVoltage(mExtMelGates[c].process(args.sampleTime) ? 10.f : 0.f, c);
				if (c == 0) {
					firstMelScaleIdx = sIdx;
					firstMelOct = wrapOct(qv, mSolved.equaveOct);
				}
			}
		}
		else {
			// Built-in Seeded Generative Melody & Counterpoint Engine (with Microtonal Slide, Ratchets & Legato Ties!)
			const bool hasCp = (cpMode != CP_OFF);
			melCh = hasCp ? 2 : 1;
			outputs[MELODY_OUTPUT].setChannels(melCh);

			const int melEvalStep = (polyLen > 0) ? (mMelStepIdx % polyLen) : playStep;
			const uint32_t melEvalCycle = (polyLen > 0) ? (frozen ? mFrozenMelCycle : mMelCycleCounter) : evalCycle;
			const int melEvalSubdiv = (polyLen > 0) ? 0 : genMelSubdiv;

			if (!mGenMelInit || genMelShouldEval || editAuditionTrig) {
				bool shouldTrig = false;
				int sIdx = -1;
				mPrevGenMelVolt = mGenMelVolt;
				mRatchetRem = 0;
				if (motion <= 0.02f) {
					mGenMelVolt = ss.rootOct;
					mGenMelScaleIdx = 0;
					mV1Active = false;
					mMelGate.off();
				}
				else {
					float melAnchor = mGenMelInit ? mGenMelVolt : ss.rootOct;
					float mv = generateSeededMelodyNote(
						activeScale, effWander, motion, mSolved.equaveOct,
						static_cast<uint32_t>(effSeed), melEvalCycle, melEvalStep, melEvalSubdiv,
						mGenMelLastScaleIdx, sIdx, shouldTrig, sleepAmt, mSolved.tenneyMetric, &melAnchor
					);
					if (shouldTrig || !mGenMelInit) {
						mGenMelVolt = mv;
						mGenMelScaleIdx = sIdx;
					}
					mV1Active = shouldTrig;
					if (shouldTrig) {
						const int rCnt = clkConnected
							? computeRatchetCount(static_cast<uint32_t>(effSeed), melEvalCycle, melEvalStep, melEvalSubdiv, ratchetProb, motion)
							: 1;
						if (rCnt > 1) {
							mRatchetPeriod = clamp(melStepSec / static_cast<float>(rCnt), 0.022f, 0.45f);
							mRatchetGateDur = clamp(mRatchetPeriod * 0.62f, 0.012f, 0.35f);
							mRatchetTimer = mRatchetPeriod;
							mRatchetRem = rCnt - 1;
							mRatchetStepCount = 0;
							mMelGate.trigger(mRatchetGateDur);
						}
						else {
							const float leap = std::fabs(mGenMelVolt - mPrevGenMelVolt);
							const bool doTie = mGenMelInit && (mMelGate.remaining > 0.f)
								&& shouldLegatoTie(static_cast<uint32_t>(effSeed), melEvalCycle, melEvalStep, melEvalSubdiv,
									legatoTies, slideSec, leap, mSolved.equaveOct);
							if (doTie) {
								mMelGate.extend(melGateDur);
							}
							else {
								mMelGate.trigger(melGateDur);
							}
						}
					}
				}
				mGenMelInit = true;

				// Voice 2: Tenney-Harmonic-Lock Counterpoint (Contrary / Harmony / Bass) with independent Sleep!
				if (hasCp) {
					bool cpTrig = false;
					bool cpSleep = false;
					int cIdx = -1;
					const float prevCpV = mCpMelVolt;
					float cv = generateCounterpointNote(
						activeScale, cpMode, harmonicLock, mSolved.tenneyMetric,
						effWander, motion, sleepAmt, mSolved.equaveOct,
						static_cast<uint32_t>(effSeed), melEvalCycle, melEvalStep, melEvalSubdiv,
						std::max(0, mGenMelScaleIdx), mGenMelVolt, mPrevGenMelVolt,
						mCpLastScaleIdx, mCpMelVolt, cIdx, cpTrig, cpSleep
					);
					if (cpTrig || !mCpInit) {
						mCpMelVolt = cv;
						mCpScaleIdx = cIdx;
					}
					mCpSleeping = cpSleep;
					if (cpSleep) {
						mCpGate.off();
					}
					else if (cpTrig) {
						const float cpDur = (cpMode == CP_BASS) ? bassGateDur : melGateDur;
						const bool cpTie = mCpInit && (cpMode != CP_BASS) && (mCpGate.remaining > 0.f)
							&& shouldLegatoTie(static_cast<uint32_t>(effSeed ^ 0x55Au), melEvalCycle, melEvalStep, melEvalSubdiv,
								legatoTies, slideSec, std::fabs(mCpMelVolt - prevCpV), mSolved.equaveOct);
						if (cpTie) {
							mCpGate.extend(cpDur);
						}
						else {
							mCpGate.trigger(cpDur);
						}
					}
					mCpInit = true;
				}
			}
			else if (mRatchetRem > 0) {
				// Crisp intra-step Ratchet burst scheduler (optional melodic scale climb on Wander >= 20%!)
				mRatchetTimer -= args.sampleTime;
				if (mRatchetTimer <= 0.f) {
					mRatchetRem--;
					mRatchetStepCount++;
					mRatchetTimer += mRatchetPeriod;
					if (ratchetClimb && activeScale.noteCount > 1) {
						int nextIdx = (std::max(0, mGenMelScaleIdx) + 1) % activeScale.noteCount;
						// Prefer non-avoid tone on scale climb
						if (((activeScale.avoidMask >> nextIdx) & 1u) != 0u) {
							nextIdx = (nextIdx + 1) % activeScale.noteCount;
						}
						float baseOct = std::floor(mGenMelVolt / mSolved.equaveOct) * mSolved.equaveOct;
						float cand = baseOct + activeScale.notes[nextIdx].oct;
						if (cand <= mGenMelVolt + 1e-4f) cand += mSolved.equaveOct;
						if (cand <= 1.45f * mSolved.equaveOct) {
							mGenMelVolt = cand;
							mGenMelScaleIdx = nextIdx;
							mGenMelLastScaleIdx = nextIdx;
						}
					}
					mMelGate.trigger(mRatchetGateDur);
				}
			}
			else if (hasCp && !mCpInit) {
				// Immediate clean initialization when user flips Counterpoint on while unclocked
				bool cpTrig = false;
				bool cpSleep = false;
				int cIdx = -1;
				mCpMelVolt = generateCounterpointNote(
					activeScale, cpMode, harmonicLock, mSolved.tenneyMetric,
					effWander, std::max(0.4f, motion), 0.f, mSolved.equaveOct,
					static_cast<uint32_t>(effSeed), melEvalCycle, melEvalStep, 0,
					std::max(0, mGenMelScaleIdx), mGenMelVolt, mPrevGenMelVolt,
					mCpLastScaleIdx, mCpMelVolt, cIdx, cpTrig, cpSleep
				);
				mCpScaleIdx = cIdx;
				mCpSleeping = false;
				mCpGate.trigger(melGateDur);
				mCpInit = true;
			}

			const bool g1 = mMelGate.process(args.sampleTime);
			const bool g2 = hasCp ? mCpGate.process(args.sampleTime) : false;

			// Apply silky microtonal Slide / Portamento on Voice 1 & Voice 2
			auto applyMelSlew = [&](int ch, float target) -> float {
				if (slideSec <= 0.001f || !mSlewMelInit[ch]) {
					mSlewMel[ch] = target;
					mSlewMelInit[ch] = true;
					return target;
				}
				const float diff = target - mSlewMel[ch];
				if (std::fabs(diff) > 1e-4f) {
					mSlewMel[ch] += diff * slewAlpha;
				}
				else {
					mSlewMel[ch] = target;
				}
				return mSlewMel[ch];
			};

			melOut[0] = applyMelSlew(0, mGenMelVolt);
			outputs[MELODY_OUTPUT].setVoltage(melOut[0], 0);
			outputs[MELODY_TRIG_OUTPUT].setChannels(melCh);
			outputs[MELODY_TRIG_OUTPUT].setVoltage(g1 ? 10.f : 0.f, 0);
			if (hasCp) {
				melOut[1] = applyMelSlew(1, mCpMelVolt);
				outputs[MELODY_OUTPUT].setVoltage(melOut[1], 1);
				outputs[MELODY_TRIG_OUTPUT].setVoltage(g2 ? 10.f : 0.f, 1);
				cpMelScaleIdx = mCpSleeping ? -1 : mCpScaleIdx;
				melGateConn = clkConnected;
				melActiveMask = static_cast<uint16_t>((g1 ? 1u : 0u) | (g2 ? 2u : 0u));
			}

			firstMelScaleIdx = mGenMelScaleIdx;
			firstMelOct = wrapOct(mGenMelVolt, mSolved.equaveOct);
			melChanged = (mLastPubMelCh != melCh)
				|| (std::fabs(melOut[0] - mLastPubMelOut[0]) > 1e-5f)
				|| (hasCp && std::fabs(melOut[1] - mLastPubMelOut[1]) > 1e-5f);
		}

		if (ctrlTick) {
			mUiActiveMelScaleIdx.store(firstMelScaleIdx, std::memory_order_relaxed);
			mUiActiveCpScaleIdx.store(cpMelScaleIdx, std::memory_order_relaxed);
			mUiCpSleeping.store(mCpSleeping, std::memory_order_relaxed);
			mUiPolyStep.store((polyLen > 0) ? (mMelStepIdx % polyLen) : 0, std::memory_order_relaxed);
			mUiActiveMelOct.store(firstMelOct, std::memory_order_relaxed);
		}

		// 3. Publish Expander messages on both sides for X-Limit Monzo VCO (0-sample latency + smooth glide!)
		if (ctrlTick || stepChanged || melChanged || chordSlewing) {
			publishExpanders(tuning, tenneyMetric, ss, outChordVolts, melCh, melOut, melGateConn, melActiveMask);
			mLastPubMelCh = melCh;
			for (int c = 0; c < melCh; c++) {
				mLastPubMelOut[c] = melOut[c];
			}
		}
	}
};

// ---------------------------------------------------------------------------
// Panoramic Full-Width OLED: Interactive Viterbi Chord-Scale Graph (163.52 x 72.0 mm)
// ---------------------------------------------------------------------------
struct ChordGraphBezel : Widget {
	bool mIsDark = true;
	void draw(const DrawArgs& args) override {
		drawOledBezel(args.vg, box.size.x, box.size.y, mIsDark);
	}
};

static void compactScaleName(const char* fullName, bool compact, char* out, size_t outSz) {
	if (!compact) {
		std::snprintf(out, outSz, "%s", fullName);
		return;
	}
	std::string s(fullName);
	size_t sp = s.find(' ');
	if (sp == std::string::npos) {
		std::snprintf(out, outSz, "%s", fullName);
		return;
	}
	std::string root = s.substr(0, sp);
	std::string mode = s.substr(sp + 1);
	if (mode == "IONIAN") mode = "ION";
	else if (mode == "DORIAN") mode = "DOR";
	else if (mode == "PHRYGIAN") mode = "PHR";
	else if (mode == "LYDIAN") mode = "LYD";
	else if (mode == "MIXOLYDIAN") mode = "MIX";
	else if (mode == "AEOLIAN") mode = "AEO";
	else if (mode == "LOCRIAN") mode = "LOC";
	else if (mode == "PHRYG DOM") mode = "PHD";
	else if (mode == "MEL MIN") mode = "MM";
	else if (mode == "HARM MIN") mode = "HM";
	else if (mode == "ALTERED") mode = "ALT";
	else if (mode == "SUPERLOC") mode = "SLOC";
	else if (mode == "LYD DOM") mode = "LYDD";
	else if (mode == "LYD AUG") mode = "LYDA";
	else if (mode == "MIXO b6") mode = "MXb6";
	else if (mode == "DORIAN b2") mode = "DRb2";
	else if (mode == "DORIAN #4") mode = "DR#4";
	else if (mode == "LYDIAN #2") mode = "LY#2";
	else if (mode == "LOCRIAN #2") mode = "LOC#2";
	else if (mode == "WHOLE TONE") mode = "WT";
	else if (mode == "7-OTONAL") mode = "7-OT";
	else if (mode == "7-UTONAL") mode = "7-UT";
	else if (mode == "7-BLUES") mode = "7-BL";
	else if (mode == "11-NEUT") mode = "11-NT";
	else if (mode == "11-ACOUST") mode = "11-AC";
	else if (mode == "13-OTONAL") mode = "13-OT";
	else if (mode == "13-MINOR") mode = "13-m";
	else if (mode == "BP LAMBDA") mode = "BP LM";
	else if (mode == "BP ALPHA") mode = "BP AL";
	else if (mode == "BP GAMMA") mode = "BP GM";
	else if (mode == "BP DELTA") mode = "BP DL";
	std::snprintf(out, outSz, "%s %s", root.c_str(), mode.c_str());
}

struct ChordGraphContent : Widget {
	bool mIsDark = true;
	SolvedProgression mSolved{};
	int mPlayStep = 0;
	int mPlayBeat = 0;
	int mPlayScaleIdx = 0;
	bool mPlayWandered = false;
	int mEditStep = 0;
	int mActiveMelIdx = -1;
	int mActiveCpIdx = -1;
	int mCpMode = CP_OFF;
	int mPolyPreset = 0;
	int mPolyStep = 0;
	int mSleepPct = 0;
	int mSlidePreset = 0;
	int mRatchetPreset = 0;
	int mHoverPill = -1;

	void draw(const DrawArgs& args) override {
		const float w = box.size.x;
		const float h = box.size.y;
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));

		const int L = std::max(1, std::min(mSolved.length, CS_MAX_STEPS));
		const bool showLoop = mSolved.loopMode && (L >= 2);
		const float padX = mm2px(showLoop ? 5.2f : 3.6f);
		const float topY = mm2px(10.6f);
		const float hudLineY = h - mm2px(7.0f);
		const float botY = showLoop ? (h - mm2px(12.0f)) : (h - mm2px(8.0f));
		const float plotW = w - 2.f * padX;
		const float plotH = botY - topY;
		const float colW = plotW / static_cast<float>(L);

		const bool drawPills = (L <= 10);
		const bool compactLbl = (L > 5);
		const float pillW = drawPills ? std::min(mm2px(26.0f), colW * 0.74f) : mm2px(3.2f);
		const float pillH = mm2px(L <= 6 ? 5.4f : 4.7f);

		// Subtle active & edit column highlights
		for (int t = 0; t < L; t++) {
			const float cx = padX + (static_cast<float>(t) + 0.5f) * colW;
			const float colBoxW = std::min(colW * 0.90f, pillW + mm2px(4.5f));
			const bool isSkip = (mSolved.steps[t].stageMode == STAGE_SKIP);
			if (t == mPlayStep) {
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, cx - colBoxW * 0.5f, mm2px(1.6f), colBoxW, botY - mm2px(1.8f), mm2px(1.2f));
				nvgFillColor(args.vg, mIsDark ? nvgRGBA(255, 175, 45, 24) : nvgRGBA(90, 190, 255, 30));
				nvgFill(args.vg);
			}
			else if (isSkip) {
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, cx - colBoxW * 0.5f, mm2px(1.6f), colBoxW, botY - mm2px(1.8f), mm2px(1.2f));
				nvgFillColor(args.vg, nvgRGBA(0, 0, 0, 75));
				nvgFill(args.vg);
			}
			if (t == mEditStep) {
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, cx - colBoxW * 0.5f, mm2px(1.6f), colBoxW, botY - mm2px(1.8f), mm2px(1.2f));
				nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(190, 95, 255, 145) : nvgRGBA(130, 200, 255, 165));
				nvgStrokeWidth(args.vg, 0.95f);
				nvgStroke(args.vg);
			}
		}

		// Build visible candidate index table per column (always including the winning candidate!)
		static constexpr int MAX_VIS = 6;
		std::array<std::array<int, MAX_VIS>, CS_MAX_STEPS> visCandIdx{};
		std::array<std::array<Vec, MAX_VIS>, CS_MAX_STEPS> nodePos{};
		std::array<int, CS_MAX_STEPS> visCount{};
		std::array<int, CS_MAX_STEPS> winVisIdx{};

		for (int t = 0; t < L; t++) {
			const auto& ss = mSolved.steps[t];
			const int kCnt = std::min(ss.candCount, MAX_VIS);
			visCount[t] = kCnt;
			for (int k = 0; k < kCnt; k++) visCandIdx[t][k] = k;
			if (ss.chosenIdx >= kCnt && kCnt > 0) {
				visCandIdx[t][kCnt - 1] = ss.chosenIdx;
				winVisIdx[t] = kCnt - 1;
			}
			else {
				winVisIdx[t] = clamp(ss.chosenIdx, 0, std::max(0, kCnt - 1));
			}

			const float cx = padX + (static_cast<float>(t) + 0.5f) * colW;
			for (int k = 0; k < kCnt; k++) {
				const float frac = (kCnt == 1) ? 0.5f : (static_cast<float>(k) / static_cast<float>(kCnt - 1));
				nodePos[t][k] = Vec(cx, topY + mm2px(3.2f) + frac * (plotH - mm2px(6.4f)));
			}
		}

		// 1. Subtle Bezier edges for alternative graph transitions
		const float halfAnchor = drawPills ? (pillW * 0.5f) : mm2px(1.2f);
		for (int t = 0; t + 1 < L; t++) {
			for (int i = 0; i < visCount[t]; i++) {
				for (int j = 0; j < visCount[t + 1]; j++) {
					if (i == winVisIdx[t] && j == winVisIdx[t + 1]) continue;
					const float x0 = nodePos[t][i].x + halfAnchor;
					const float y0 = nodePos[t][i].y;
					const float x1 = nodePos[t + 1][j].x - halfAnchor;
					const float y1 = nodePos[t + 1][j].y;
					const float mx = (x0 + x1) * 0.5f;
					nvgBeginPath(args.vg);
					nvgMoveTo(args.vg, x0, y0);
					nvgBezierTo(args.vg, mx, y0, mx, y1, x1, y1);
					nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(170, 95, 240, 34) : nvgRGBA(120, 175, 240, 34));
					nvgStrokeWidth(args.vg, 0.7f);
					nvgStroke(args.vg);
				}
			}
		}

		// 2. Glowing Bezier Viterbi Shortest Path + Δ badges
		for (int t = 0; t + 1 < L; t++) {
			const Vec a = nodePos[t][winVisIdx[t]];
			const Vec b = nodePos[t + 1][winVisIdx[t + 1]];
			const float x0 = a.x + halfAnchor;
			const float y0 = a.y;
			const float x1 = b.x - halfAnchor;
			const float y1 = b.y;
			const float mx = (x0 + x1) * 0.5f;
			const float my = (y0 + y1) * 0.5f;

			const int dChg = mSolved.steps[t + 1].changedFromPrev;
			const NVGcolor edgeCol = (dChg == 0)
				? nvgRGBA(105, 250, 185, 240)
				: (dChg == 1 ? nvgRGBA(255, 198, 72, 245) : nvgRGBA(255, 105, 168, 245));

			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, x0, y0);
			nvgBezierTo(args.vg, mx, y0, mx, y1, x1, y1);
			nvgStrokeColor(args.vg, nvgRGBA(edgeCol.r * 255, edgeCol.g * 255, edgeCol.b * 255, 58));
			nvgStrokeWidth(args.vg, 4.2f);
			nvgStroke(args.vg);

			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, x0, y0);
			nvgBezierTo(args.vg, mx, y0, mx, y1, x1, y1);
			nvgStrokeColor(args.vg, edgeCol);
			nvgStrokeWidth(args.vg, 1.75f);
			nvgStroke(args.vg);

			if (font && L <= 12) {
				nvgBeginPath(args.vg);
				nvgCircle(args.vg, mx, my, mm2px(1.75f));
				nvgFillColor(args.vg, mIsDark ? nvgRGBA(14, 5, 26, 235) : nvgRGBA(16, 22, 34, 235));
				nvgFill(args.vg);
				nvgStrokeColor(args.vg, edgeCol);
				nvgStrokeWidth(args.vg, 0.85f);
				nvgStroke(args.vg);

				char dbuf[8];
				std::snprintf(dbuf, sizeof(dbuf), "%d", dChg);
				nvgFontFaceId(args.vg, font->handle);
				nvgFontSize(args.vg, 7.6f);
				nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
				nvgFillColor(args.vg, edgeCol);
				nvgText(args.vg, mx, my + 0.4f, dbuf, nullptr);
			}
		}

		// 2b. Circular Loop Wrap-Around Edge (Last Step -> Step 1) with glowing Δ badge & return chevron!
		if (showLoop) {
			const Vec lastPt = nodePos[L - 1][winVisIdx[L - 1]];
			const Vec firstPt = nodePos[0][winVisIdx[0]];
			const float xEnd = lastPt.x + halfAnchor;
			const float yEnd = lastPt.y;
			const float xStart = firstPt.x - halfAnchor;
			const float yStart = firstPt.y;

			const float rightRailX = w - mm2px(2.4f);
			const float leftRailX = mm2px(2.4f);
			const float loopY = (botY + hudLineY) * 0.5f + mm2px(0.2f);
			const float rCorner = mm2px(2.0f);

			const int wrapChg = mSolved.steps[0].changedFromPrev;
			const NVGcolor wrapCol = (wrapChg == 0)
				? nvgRGBA(105, 250, 185, 228)
				: (wrapChg == 1 ? nvgRGBA(255, 198, 72, 232) : nvgRGBA(255, 105, 168, 232));

			auto traceWrapPath = [&]() {
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, xEnd, yEnd);
				nvgArcTo(args.vg, rightRailX, yEnd, rightRailX, loopY, rCorner);
				nvgArcTo(args.vg, rightRailX, loopY, leftRailX, loopY, rCorner);
				nvgArcTo(args.vg, leftRailX, loopY, leftRailX, yStart, rCorner);
				nvgArcTo(args.vg, leftRailX, yStart, xStart, yStart, rCorner);
				nvgLineTo(args.vg, xStart - mm2px(0.6f), yStart);
			};

			traceWrapPath();
			nvgStrokeColor(args.vg, nvgRGBA(wrapCol.r * 255, wrapCol.g * 255, wrapCol.b * 255, 48));
			nvgStrokeWidth(args.vg, 3.8f);
			nvgStroke(args.vg);

			traceWrapPath();
			nvgStrokeColor(args.vg, wrapCol);
			nvgStrokeWidth(args.vg, 1.45f);
			nvgStroke(args.vg);

			const float ahW = mm2px(1.55f);
			const float ahH = mm2px(1.05f);
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, xStart - mm2px(0.25f), yStart);
			nvgLineTo(args.vg, xStart - mm2px(0.25f) - ahW, yStart - ahH);
			nvgLineTo(args.vg, xStart - mm2px(0.25f) - ahW, yStart + ahH);
			nvgClosePath(args.vg);
			nvgFillColor(args.vg, wrapCol);
			nvgFill(args.vg);

			if (font) {
				const float bx = w * 0.5f;
				const float by = loopY;
				const float chevOff = mm2px(3.2f);
				const float ch = mm2px(0.85f);
				for (float side : { -1.f, 1.f }) {
					const float cx = bx + side * chevOff;
					nvgBeginPath(args.vg);
					nvgMoveTo(args.vg, cx + ch * 0.6f, by - ch);
					nvgLineTo(args.vg, cx - ch * 0.6f, by);
					nvgLineTo(args.vg, cx + ch * 0.6f, by + ch);
					nvgStrokeColor(args.vg, nvgRGBA(wrapCol.r * 255, wrapCol.g * 255, wrapCol.b * 255, 195));
					nvgStrokeWidth(args.vg, 1.0f);
					nvgStroke(args.vg);
				}

				nvgBeginPath(args.vg);
				nvgCircle(args.vg, bx, by, mm2px(1.75f));
				nvgFillColor(args.vg, mIsDark ? nvgRGBA(14, 5, 26, 240) : nvgRGBA(16, 22, 34, 240));
				nvgFill(args.vg);
				nvgStrokeColor(args.vg, wrapCol);
				nvgStrokeWidth(args.vg, 0.9f);
				nvgStroke(args.vg);

				char dbuf[8];
				std::snprintf(dbuf, sizeof(dbuf), "%d", wrapChg);
				nvgFontFaceId(args.vg, font->handle);
				nvgFontSize(args.vg, 7.6f);
				nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
				nvgFillColor(args.vg, wrapCol);
				nvgText(args.vg, bx, by + 0.4f, dbuf, nullptr);
			}
		}

		// 3. Scale Name Pills (with live Wander highlight + Pin diamond!)
		for (int t = 0; t < L; t++) {
			const auto& ss = mSolved.steps[t];
			const bool isSkip = (ss.stageMode == STAGE_SKIP);
			for (int k = 0; k < visCount[t]; k++) {
				const int cIdx = visCandIdx[t][k];
				const bool isWin = (k == winVisIdx[t]);
				const bool isLivePlay = (t == mPlayStep) && (cIdx == clamp(mPlayScaleIdx, 0, std::max(0, ss.candCount - 1)));
				const bool isWanderLive = isLivePlay && mPlayWandered;
				const Vec pt = nodePos[t][k];
				const auto& cand = ss.cands[cIdx];

				if (drawPills) {
					const float rx = mm2px(1.15f);
					const float x0 = pt.x - pillW * 0.5f;
					const float y0 = pt.y - pillH * 0.5f;

					if (isWin || isLivePlay) {
						nvgBeginPath(args.vg);
						nvgRoundedRect(args.vg, x0 - 1.5f, y0 - 1.5f, pillW + 3.f, pillH + 3.f, rx + 1.f);
						nvgFillColor(args.vg, isWanderLive
							? nvgRGBA(255, 105, 195, 58)
							: (isLivePlay ? nvgRGBA(255, 195, 60, 48) : nvgRGBA(105, 250, 185, 36)));
						nvgFill(args.vg);
					}

					nvgBeginPath(args.vg);
					nvgRoundedRect(args.vg, x0, y0, pillW, pillH, rx);
					if (isWanderLive) {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(68, 18, 52, 242) : nvgRGBA(50, 26, 56, 242));
					}
					else if (isLivePlay) {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(58, 36, 12, 240) : nvgRGBA(30, 48, 66, 240));
					}
					else if (isWin) {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(16, 46, 42, isSkip ? 120 : 238) : nvgRGBA(18, 44, 52, isSkip ? 120 : 238));
					}
					else {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(20, 8, 36, isSkip ? 120 : 215) : nvgRGBA(18, 24, 36, isSkip ? 120 : 215));
					}
					nvgFill(args.vg);

					const bool isPinnedWin = isWin && (ss.pinnedIdx >= 0) && (cIdx == ss.pinnedIdx);
					nvgStrokeColor(args.vg, isWanderLive
						? nvgRGBA(255, 125, 205, 255)
						: (isPinnedWin
							? nvgRGBA(120, 225, 255, 255)
							: (isLivePlay
								? nvgRGBA(255, 208, 82, 248)
								: (isWin ? nvgRGBA(115, 250, 195, isSkip ? 115 : 235)
									: (mIsDark ? nvgRGBA(175, 110, 240, isSkip ? 60 : 110) : nvgRGBA(145, 185, 235, isSkip ? 60 : 110))))));
					nvgStrokeWidth(args.vg, (isPinnedWin || isWanderLive) ? 1.55f : ((isWin || isLivePlay) ? 1.25f : 0.75f));
					nvgStroke(args.vg);

					if (isPinnedWin) {
						const float dx = x0 + mm2px(1.65f);
						const float dy = pt.y;
						const float dr = mm2px(0.82f);
						nvgBeginPath(args.vg);
						nvgMoveTo(args.vg, dx, dy - dr);
						nvgLineTo(args.vg, dx + dr, dy);
						nvgLineTo(args.vg, dx, dy + dr);
						nvgLineTo(args.vg, dx - dr, dy);
						nvgClosePath(args.vg);
						nvgFillColor(args.vg, nvgRGBA(120, 235, 255, 255));
						nvgFill(args.vg);
					}

					if (font) {
						char lbl[32];
						compactScaleName(cand.name, compactLbl, lbl, sizeof(lbl));
						nvgFontFaceId(args.vg, font->handle);
						nvgFontSize(args.vg, L <= 5 ? 8.2f : (L <= 8 ? 6.8f : 6.0f));
						nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
						nvgFillColor(args.vg, isWanderLive
							? nvgRGBA(255, 205, 240, 255)
							: (isLivePlay
								? nvgRGBA(255, 232, 150, 255)
								: (isWin ? nvgRGBA(175, 255, 222, isSkip ? 120 : 250)
									: (mIsDark ? nvgRGBA(205, 175, 240, isSkip ? 85 : 165) : nvgRGBA(185, 210, 240, isSkip ? 85 : 165)))));
						nvgText(args.vg, pt.x, pt.y + 0.4f, lbl, nullptr);
					}
				}
				else {
					const float rad = mm2px(isLivePlay ? 1.7f : (isWin ? 1.25f : 0.75f));
					if (isWin || isLivePlay) {
						nvgBeginPath(args.vg);
						nvgCircle(args.vg, pt.x, pt.y, rad * 1.9f);
						nvgFillColor(args.vg, isWanderLive ? nvgRGBA(255, 105, 195, 85)
							: (isLivePlay ? nvgRGBA(255, 190, 55, 72) : nvgRGBA(135, 250, 200, 50)));
						nvgFill(args.vg);
					}
					nvgBeginPath(args.vg);
					nvgCircle(args.vg, pt.x, pt.y, rad);
					nvgFillColor(args.vg, isWanderLive ? nvgRGBA(255, 130, 215, 255)
						: (isLivePlay ? nvgRGBA(255, 210, 90, 255)
							: (isWin ? nvgRGBA(135, 255, 205, 245) : nvgRGBA(190, 140, 245, 130))));
					nvgFill(args.vg);
				}
			}
		}

		// 4. Chord labels + stage beat progress dots along the top + Rich Bottom HUD Strip
		if (font) {
			nvgFontFaceId(args.vg, font->handle);
			const float lblSz = (L <= 6) ? 9.4f : (L <= 10 ? 7.8f : 6.4f);
			nvgFontSize(args.vg, lblSz);
			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
			for (int t = 0; t < L; t++) {
				const float cx = padX + (static_cast<float>(t) + 0.5f) * colW;
				const auto& st = mSolved.steps[t];
				const bool isSkip = (st.stageMode == STAGE_SKIP);
				nvgFillColor(args.vg, isSkip
					? nvgRGBA(150, 125, 170, 95)
					: ((t == mPlayStep)
						? nvgRGBA(255, 220, 112, 255)
						: (t == mEditStep ? nvgRGBA(232, 190, 255, 248) : nvgRGBA(198, 178, 228, 185))));
				nvgText(args.vg, cx, mm2px(2.1f), st.chordLabel, nullptr);

				// Stage beat progress dots under chord label (shown when beats > 1 or stageMode != PLAY)
				const int beats = std::max(1, std::min(st.beats, 8));
				if (beats > 1 || st.stageMode != STAGE_PLAY) {
					const float dotGap = mm2px(L <= 8 ? 1.85f : 1.25f);
					const float dotR = mm2px(L <= 8 ? 0.52f : 0.38f);
					const float startX = cx - 0.5f * static_cast<float>(beats - 1) * dotGap;
					const float dotY = mm2px(7.6f);
					for (int b = 0; b < beats; b++) {
						const bool isCurBeat = (t == mPlayStep && b == mPlayBeat);
						const bool isPastBeat = (t == mPlayStep && b < mPlayBeat);
						nvgBeginPath(args.vg);
						nvgCircle(args.vg, startX + b * dotGap, dotY, isCurBeat ? (dotR * 1.25f) : dotR);
						if (isSkip) {
							nvgFillColor(args.vg, nvgRGBA(160, 90, 110, 110));
						}
						else if (isCurBeat) {
							nvgFillColor(args.vg, nvgRGBA(255, 212, 88, 255));
						}
						else if (isPastBeat) {
							nvgFillColor(args.vg, nvgRGBA(120, 250, 195, 200));
						}
						else {
							nvgFillColor(args.vg, st.stageMode == STAGE_REPEAT
								? nvgRGBA(255, 130, 195, 145)
								: nvgRGBA(190, 155, 235, 115));
						}
						nvgFill(args.vg);
					}
				}
			}

			// Bottom divider + active scale readout & scale pitch list
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, mm2px(3.6f), hudLineY);
			nvgLineTo(args.vg, w - mm2px(3.6f), hudLineY);
			nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(180, 110, 255, 68) : nvgRGBA(150, 195, 245, 68));
			nvgStrokeWidth(args.vg, 0.7f);
			nvgStroke(args.vg);

			const int ps = clamp(mPlayStep, 0, L - 1);
			const auto& activeStep = mSolved.steps[ps];
			const int liveSIdx = clamp(mPlayScaleIdx, 0, std::max(0, activeStep.candCount - 1));
			const auto& activeScale = activeStep.cands[liveSIdx];

			nvgFontSize(args.vg, 7.8f);
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
			nvgFillColor(args.vg, mPlayWandered ? nvgRGBA(255, 155, 225, 252) : nvgRGBA(135, 255, 205, 248));
			char leftHud[96];
			if (activeStep.beats > 1) {
				std::snprintf(leftHud, sizeof(leftHud), "STEP %d/%d (%d/%d) %s -> %s%s",
					ps + 1, L, mPlayBeat + 1, activeStep.beats,
					activeStep.chordLabel, activeScale.name, mPlayWandered ? " [W]" : "");
			}
			else {
				std::snprintf(leftHud, sizeof(leftHud), "STEP %d/%d  %s -> %s%s",
					ps + 1, L, activeStep.chordLabel, activeScale.name,
					mPlayWandered ? " [W]" : "");
			}
			nvgText(args.vg, mm2px(3.6f), h - mm2px(1.8f), leftHud, nullptr);

			// Center-left: live scale tones (Voice 1 = bright cyan + top dot; Voice 2 Counterpoint = rose + bottom dot!)
			const bool isBp = (mSolved.tuning == TUNING_BP);
			const float noteStartX = mm2px(56.5f);
			float nx = noteStartX;
			nvgFontSize(args.vg, 7.3f);
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
			for (int i = 0; i < activeScale.noteCount && nx < mm2px(83.5f); i++) {
				const bool isChord = ((activeScale.chordMask >> i) & 1u) != 0u;
				const bool isChanged = ((activeStep.changedNoteMask >> i) & 1u) != 0u;
				const bool isMel = (i == mActiveMelIdx);
				const bool isCp = (mCpMode != CP_OFF && i == mActiveCpIdx);
				const char* nName = isBp
					? BP13_NAMES[clamp(activeScale.notes[i].pc12, 0, 12)]
					: ROOT12_NAMES[clamp(activeScale.notes[i].pc12, 0, 11)];
				if (isMel) nvgFillColor(args.vg, nvgRGBA(165, 255, 255, 255));
				else if (isCp) nvgFillColor(args.vg, nvgRGBA(255, 145, 225, 255));
				else if (isChanged) nvgFillColor(args.vg, nvgRGBA(255, 115, 185, 248));
				else if (isChord) nvgFillColor(args.vg, nvgRGBA(255, 212, 95, 248));
				else nvgFillColor(args.vg, mIsDark ? nvgRGBA(190, 165, 230, 175) : nvgRGBA(175, 205, 235, 175));
				const float endX = nvgText(args.vg, nx, h - mm2px(1.8f), nName, nullptr);
				const float midX = 0.5f * (nx + endX);
				if (isMel) {
					nvgBeginPath(args.vg);
					nvgCircle(args.vg, midX, h - mm2px(5.55f), mm2px(0.36f));
					nvgFillColor(args.vg, nvgRGBA(130, 255, 245, 255));
					nvgFill(args.vg);
				}
				if (isCp) {
					nvgBeginPath(args.vg);
					nvgCircle(args.vg, midX, h - mm2px(1.05f), mm2px(0.36f));
					nvgFillColor(args.vg, nvgRGBA(255, 120, 210, 255));
					nvgFill(args.vg);
				}
				nx = endX + mm2px(1.20f);
			}

			// 5 Interactive OLED Glass Pills: CP, POLY, SLP, SLD (Slide), RTC (Ratchet) — Left-click: cycle, Right-click: menu!
			const float btnY = h - mm2px(5.65f);
			const float btnH = mm2px(4.35f);
			auto drawHudPill = [&](int pillIdx, float xMm, float wMm, const char* txt, bool active, NVGcolor accent) {
				const float bx = mm2px(xMm);
				const float bw = mm2px(wMm);
				const bool hov = (mHoverPill == pillIdx);
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, bx, btnY, bw, btnH, mm2px(0.95f));
				nvgFillColor(args.vg, active
					? nvgRGBA(static_cast<unsigned char>(accent.r * 255), static_cast<unsigned char>(accent.g * 255), static_cast<unsigned char>(accent.b * 255), hov ? 70 : 42)
					: (hov
						? (mIsDark ? nvgRGBA(72, 34, 118, 175) : nvgRGBA(58, 82, 118, 180))
						: (mIsDark ? nvgRGBA(36, 16, 62, 130) : nvgRGBA(34, 48, 72, 135))));
				nvgFill(args.vg);
				nvgStrokeColor(args.vg, active
					? nvgRGBA(static_cast<unsigned char>(accent.r * 255), static_cast<unsigned char>(accent.g * 255), static_cast<unsigned char>(accent.b * 255), hov ? 255 : 210)
					: (hov
						? (mIsDark ? nvgRGBA(215, 175, 255, 195) : nvgRGBA(190, 220, 255, 200))
						: (mIsDark ? nvgRGBA(165, 115, 225, 90) : nvgRGBA(140, 180, 230, 95))));
				nvgStrokeWidth(args.vg, (active || hov) ? 0.95f : 0.65f);
				nvgStroke(args.vg);

				nvgFontSize(args.vg, 6.2f);
				nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
				nvgFillColor(args.vg, active
					? nvgRGBA(static_cast<unsigned char>(std::min(255.f, accent.r * 255.f + 35.f)),
						static_cast<unsigned char>(std::min(255.f, accent.g * 255.f + 35.f)),
						static_cast<unsigned char>(std::min(255.f, accent.b * 255.f + 35.f)), 255)
					: (hov ? nvgRGBA(240, 230, 255, 245) : (mIsDark ? nvgRGBA(200, 175, 235, 175) : nvgRGBA(190, 215, 245, 185))));
				nvgText(args.vg, bx + bw * 0.5f, btnY + btnH * 0.52f, txt, nullptr);
			};

			static const char* cpTag[NUM_CP_MODES] = {"CP:OFF", "CP:CNT", "CP:HRM", "CP:BAS"};
			drawHudPill(0, 84.8f, 11.4f, cpTag[clamp(mCpMode, 0, NUM_CP_MODES - 1)], mCpMode != CP_OFF, nvgRGB(255, 115, 200));

			char polyTxt[16];
			const int pLen = POLY_LEN_PRESETS[clamp(mPolyPreset, 0, NUM_POLY_PRESETS - 1)];
			if (pLen <= 0) {
				std::snprintf(polyTxt, sizeof(polyTxt), "PLY:SY");
			}
			else {
				std::snprintf(polyTxt, sizeof(polyTxt), "P:%d/%d", (mPolyStep % pLen) + 1, pLen);
			}
			drawHudPill(1, 97.0f, 11.4f, polyTxt, pLen > 0, nvgRGB(105, 248, 195));

			nvgFontSize(args.vg, 7.2f);
			nvgTextAlign(args.vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BOTTOM);
			nvgFillColor(args.vg, mIsDark ? nvgRGBA(225, 195, 255, 220) : nvgRGBA(205, 225, 250, 220));
			char rightHud[32];
			std::snprintf(rightHud, sizeof(rightHud), "d=%d HD=%.1f", mSolved.totalChangedNotes, mSolved.totalTenneyCost);
			nvgText(args.vg, w - mm2px(3.2f), h - mm2px(1.8f), rightHud, nullptr);
		}
	}
};

// Lightweight live overlay for the 3 CV-modulated Articulation HUD pills (SLP, SLD, RTC):
// Decouples LFO modulation on Sleep/Slide/Ratchet CV from re-rendering the full 163.5x72 mm Viterbi graph FBO!
struct ChordGraphHudOverlay : Widget {
	bool mIsDark = true;
	int mSleepPct = 0;
	int mSlideMs = 0;
	int mRatchetPct = 0;
	int mHoverPill = -1;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1) {
			Widget::drawLayer(args, layer);
			return;
		}
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (!font) {
			return;
		}
		nvgFontFaceId(args.vg, font->handle);
		const float h = box.size.y;
		const float btnY = h - mm2px(5.65f);
		const float btnH = mm2px(4.35f);

		auto drawHudPill = [&](int pillIdx, float xMm, float wMm, const char* txt, bool active, NVGcolor accent) {
			const float bx = mm2px(xMm);
			const float bw = mm2px(wMm);
			const bool hov = (mHoverPill == pillIdx);
			nvgBeginPath(args.vg);
			nvgRoundedRect(args.vg, bx, btnY, bw, btnH, mm2px(0.95f));
			nvgFillColor(args.vg, active
				? nvgRGBA(static_cast<unsigned char>(accent.r * 255), static_cast<unsigned char>(accent.g * 255), static_cast<unsigned char>(accent.b * 255), hov ? 70 : 42)
				: (hov
					? (mIsDark ? nvgRGBA(72, 34, 118, 175) : nvgRGBA(58, 82, 118, 180))
					: (mIsDark ? nvgRGBA(36, 16, 62, 130) : nvgRGBA(34, 48, 72, 135))));
			nvgFill(args.vg);
			nvgStrokeColor(args.vg, active
				? nvgRGBA(static_cast<unsigned char>(accent.r * 255), static_cast<unsigned char>(accent.g * 255), static_cast<unsigned char>(accent.b * 255), hov ? 255 : 210)
				: (hov
					? (mIsDark ? nvgRGBA(215, 175, 255, 195) : nvgRGBA(190, 220, 255, 200))
					: (mIsDark ? nvgRGBA(165, 115, 225, 90) : nvgRGBA(140, 180, 230, 95))));
			nvgStrokeWidth(args.vg, (active || hov) ? 0.95f : 0.65f);
			nvgStroke(args.vg);

			nvgFontSize(args.vg, 6.2f);
			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
			nvgFillColor(args.vg, active
				? nvgRGBA(static_cast<unsigned char>(std::min(255.f, accent.r * 255.f + 35.f)),
					static_cast<unsigned char>(std::min(255.f, accent.g * 255.f + 35.f)),
					static_cast<unsigned char>(std::min(255.f, accent.b * 255.f + 35.f)), 255)
				: (hov ? nvgRGBA(240, 230, 255, 245) : (mIsDark ? nvgRGBA(200, 175, 235, 175) : nvgRGBA(190, 215, 245, 185))));
			nvgText(args.vg, bx + bw * 0.5f, btnY + btnH * 0.52f, txt, nullptr);
		};

		char slpTxt[16];
		std::snprintf(slpTxt, sizeof(slpTxt), "SLP:%d%%", mSleepPct);
		drawHudPill(2, 109.2f, 11.0f, slpTxt, mSleepPct > 0, nvgRGB(255, 204, 82));

		char sldTxt[16];
		if (mSlideMs <= 0) std::snprintf(sldTxt, sizeof(sldTxt), "SLD:0");
		else std::snprintf(sldTxt, sizeof(sldTxt), "SLD:%d", mSlideMs);
		drawHudPill(3, 121.0f, 11.2f, sldTxt, mSlideMs > 0, nvgRGB(105, 205, 255));

		char rtcTxt[16];
		std::snprintf(rtcTxt, sizeof(rtcTxt), "RTC:%d%%", mRatchetPct);
		drawHudPill(4, 133.0f, 11.2f, rtcTxt, mRatchetPct > 0, nvgRGB(255, 140, 88));
	}
};

// Reusable native VCV Rack 2 dynamic hover tooltip helper for custom OLED widgets
struct DynamicTooltip {
	ui::Tooltip* tip = nullptr;

	~DynamicTooltip() {
		clear();
	}

	void setText(const std::string& t) {
		if (!settings::tooltips || t.empty() || !APP || !APP->scene) {
			clear();
			return;
		}
		if (!tip) {
			tip = new ui::Tooltip;
			APP->scene->addChild(tip);
		}
		tip->text = t;
	}

	void clear() {
		if (tip) {
			tip->requestDelete();
			tip = nullptr;
		}
	}
};

struct ChordGraphDisplay : Widget {
	XLimitChordScales* mModule = nullptr;
	FramebufferWidget* mBezelFb = nullptr;
	ChordGraphBezel* mBezel = nullptr;
	OledLightFramebuffer* mContentFb = nullptr;
	ChordGraphContent* mContent = nullptr;
	ChordGraphHudOverlay* mHudOverlay = nullptr;
	DynamicTooltip mTooltip;

	bool mInit = false;
	bool mLastDark = true;
	uint64_t mLastVer = 0;
	int mLastPlay = -1;
	int mLastBeat = -1;
	int mLastPlayScale = -1;
	bool mLastWandered = false;
	int mLastEdit = -1;
	int mLastMelIdx = -2;
	int mLastCpIdx = -2;
	int mLastCpMode = -1;
	int mLastPolyPreset = -1;
	int mLastPolyStep = -1;
	int mLastSleepPct = -1;
	int mLastSlidePreset = -1;
	int mLastRatchetPreset = -1;
	int mLastHoverPill = -1;

	ChordGraphDisplay() {
		box.size = mm2px(Vec(163.52f, 72.0f));

		mBezelFb = new FramebufferWidget;
		mBezel = new ChordGraphBezel;
		mBezelFb->box.size = box.size;
		mBezel->box.size = box.size;
		mBezelFb->addChild(mBezel);
		addChild(mBezelFb);

		mContentFb = new OledLightFramebuffer;
		mContent = new ChordGraphContent;
		mContentFb->box.size = box.size;
		mContent->box.size = box.size;
		mContentFb->addChild(mContent);
		addChild(mContentFb);

		mHudOverlay = new ChordGraphHudOverlay;
		mHudOverlay->box.size = box.size;
		addChild(mHudOverlay);

		// Populate nice preview graph for Module Browser
		std::array<ProgressionStep, CS_MAX_STEPS> previewProg{};
		const auto& pr = getFactoryProgressions()[0];
		for (int i = 0; i < pr.length; i++) {
			previewProg[i].rootIdx = pr.roots[i];
			previewProg[i].quality = pr.quals[i];
		}
		solveChordScaleProgression(previewProg, pr.length, pr.tuning, 0, 0.15f, true, true, true, true, false, mContent->mSolved);
		mContent->mPlayScaleIdx = mContent->mSolved.steps[0].chosenIdx;
	}

	void setModule(XLimitChordScales* mod) {
		mModule = mod;
		mInit = false;
		mBezelFb->setDirty();
		mContentFb->setDirty();
	}

	int hitTestHudPill(Vec pos) const {
		if (pos.y < box.size.y - mm2px(6.4f)) return -1;
		const float xMm = pos.x / mm2px(1.f);
		if (xMm >= 84.4f && xMm <= 96.6f) return 0; // CP
		if (xMm >= 96.7f && xMm <= 108.8f) return 1; // PLY
		if (xMm >= 108.9f && xMm <= 120.6f) return 2; // SLP
		if (xMm >= 120.7f && xMm <= 132.6f) return 3; // SLD
		if (xMm >= 132.7f && xMm <= 144.6f) return 4; // RTC
		return -1;
	}

	void openHudPillMenu(int pill) {
		if (!mModule) return;
		XLimitChordScales* mod = mModule;
		ui::Menu* menu = createMenu();
		if (pill == 0) {
			menu->addChild(createMenuLabel("Counterpoint Voice (Ch 2 on Mel & M-Gate)"));
			static const char* cpNames[NUM_CP_MODES] = {
				"Off (1-voice solo melody)",
				"Contrary Motion (2-voice poly Mel)",
				"Consonant Harmony (2-voice poly Mel)",
				"Counterpoint Bass (2-voice poly Mel)"
			};
			for (int i = 0; i < NUM_CP_MODES; i++) {
				menu->addChild(createCheckMenuItem(cpNames[i], "",
					[=]() { return static_cast<int>(std::round(mod->params[XLimitChordScales::CP_MODE_PARAM].getValue())) == i; },
					[=]() { mod->params[XLimitChordScales::CP_MODE_PARAM].setValue(static_cast<float>(i)); }
				));
			}
			menu->addChild(new MenuSeparator);
			menu->addChild(createBoolMenuItem("Harmonic Lock (Tenney consonance)", "",
				[=]() { return mod->params[XLimitChordScales::HARMONIC_LOCK_PARAM].getValue() >= 0.5f; },
				[=](bool v) { mod->params[XLimitChordScales::HARMONIC_LOCK_PARAM].setValue(v ? 1.f : 0.f); }
			));
		}
		else if (pill == 1) {
			menu->addChild(createMenuLabel("Polymetric Melody Loop Length"));
			static const char* polyNames[NUM_POLY_PRESETS] = {
				"Sync (Follow Chords)", "3 steps", "5 steps", "7 steps", "8 steps",
				"9 steps", "11 steps", "13 steps", "16 steps"
			};
			for (int i = 0; i < NUM_POLY_PRESETS; i++) {
				menu->addChild(createCheckMenuItem(polyNames[i], "",
					[=]() { return static_cast<int>(std::round(mod->params[XLimitChordScales::POLY_LEN_PARAM].getValue())) == i; },
					[=]() { mod->params[XLimitChordScales::POLY_LEN_PARAM].setValue(static_cast<float>(i)); }
				));
			}
			menu->addChild(new MenuSeparator);
			static const char* mclkNames[NUM_MCLK_MODES] = {
				"Auto (from Motion fader)", "/4 (Quarter speed)", "/3 (Triplet slow)",
				"/2 (Half speed)", "1x (Beat)", "x2 (Eighths)", "x3 (Triplets)", "x4 (Sixteenths)"
			};
			const int curClk = clamp(static_cast<int>(std::round(mod->params[XLimitChordScales::MEL_CLK_PARAM].getValue())), 0, NUM_MCLK_MODES - 1);
			menu->addChild(createSubmenuItem("Melody clock rate", mclkNames[curClk], [=](Menu* m) {
				for (int i = 0; i < NUM_MCLK_MODES; i++) {
					m->addChild(createCheckMenuItem(mclkNames[i], "",
						[=]() { return static_cast<int>(std::round(mod->params[XLimitChordScales::MEL_CLK_PARAM].getValue())) == i; },
						[=]() { mod->params[XLimitChordScales::MEL_CLK_PARAM].setValue(static_cast<float>(i)); }
					));
				}
			}));
		}
		else if (pill == 2) {
			menu->addChild(createMenuLabel("Organic Sleep / Breathing"));
			static const int pcts[5] = {0, 25, 50, 75, 90};
			for (int p : pcts) {
				menu->addChild(createCheckMenuItem(string::f("%d%%", p), p == 0 ? "Off" : "",
					[=]() { return std::abs(static_cast<int>(std::round(mod->params[XLimitChordScales::SLEEP_PARAM].getValue() * 100.f)) - p) <= 5; },
					[=]() { mod->params[XLimitChordScales::SLEEP_PARAM].setValue(static_cast<float>(p) * 0.01f); }
				));
			}
			menu->addChild(new MenuSeparator);
			const int curM = clamp(static_cast<int>(std::round(mod->params[XLimitChordScales::MEL_GATE_LEN_PARAM].getValue() * 100.f)), 10, 98);
			menu->addChild(createSubmenuItem("Melody gate length (M-Gate)", string::f("%d%%", curM), [=](Menu* m) {
				static const int gPcts[4] = {25, 50, 70, 90};
				static const char* gTag[4] = {"Staccato", "", "Default", "Legato"};
				for (int i = 0; i < 4; i++) {
					const int gp = gPcts[i];
					m->addChild(createCheckMenuItem(string::f("%d%%", gp), gTag[i],
						[=]() { return std::abs(static_cast<int>(std::round(mod->params[XLimitChordScales::MEL_GATE_LEN_PARAM].getValue() * 100.f)) - gp) <= 5; },
						[=]() { mod->params[XLimitChordScales::MEL_GATE_LEN_PARAM].setValue(static_cast<float>(gp) * 0.01f); }
					));
				}
			}));
			const int curC = clamp(static_cast<int>(std::round(mod->params[XLimitChordScales::CHORD_GATE_LEN_PARAM].getValue() * 100.f)), 10, 98);
			menu->addChild(createSubmenuItem("Chord gate length (C-Gate)", string::f("%d%%", curC), [=](Menu* m) {
				static const int cPcts[4] = {25, 50, 85, 98};
				static const char* cTag[4] = {"Staccato", "", "Default", "Legato"};
				for (int i = 0; i < 4; i++) {
					const int cp = cPcts[i];
					m->addChild(createCheckMenuItem(string::f("%d%%", cp), cTag[i],
						[=]() { return std::abs(static_cast<int>(std::round(mod->params[XLimitChordScales::CHORD_GATE_LEN_PARAM].getValue() * 100.f)) - cp) <= 5; },
						[=]() { mod->params[XLimitChordScales::CHORD_GATE_LEN_PARAM].setValue(static_cast<float>(cp) * 0.01f); }
					));
				}
			}));
		}
		else if (pill == 3) {
			menu->addChild(createMenuLabel("Microtonal Slide / Portamento"));
			static const char* sldNames[NUM_SLIDE_PRESETS] = {"Off (0 ms)", "Subtle (35 ms)", "Medium (85 ms)", "Lush (180 ms)"};
			for (int i = 0; i < NUM_SLIDE_PRESETS; i++) {
				const float tv = SLIDE_TIME_SEC[i];
				menu->addChild(createCheckMenuItem(sldNames[i], "",
					[=]() { return std::fabs(mod->params[XLimitChordScales::SLIDE_PARAM].getValue() - tv) < 0.012f; },
					[=]() { mod->params[XLimitChordScales::SLIDE_PARAM].setValue(tv); }
				));
			}
			menu->addChild(new MenuSeparator);
			menu->addChild(createBoolMenuItem("Chord glide (apply slide to Chord Out)", "",
				[=]() { return mod->params[XLimitChordScales::CHORD_GLIDE_PARAM].getValue() >= 0.5f; },
				[=](bool v) { mod->params[XLimitChordScales::CHORD_GLIDE_PARAM].setValue(v ? 1.f : 0.f); }
			));
			menu->addChild(createBoolMenuItem("Legato melody ties (bind slurred notes)", "",
				[=]() { return mod->params[XLimitChordScales::LEGATO_TIES_PARAM].getValue() >= 0.5f; },
				[=](bool v) { mod->params[XLimitChordScales::LEGATO_TIES_PARAM].setValue(v ? 1.f : 0.f); }
			));
		}
		else if (pill == 4) {
			menu->addChild(createMenuLabel("Ratchet Bursts (2x-4x)"));
			static const char* rtcNames[NUM_RATCHET_PRESETS] = {"Off (0%)", "Subtle (20%)", "Lively (45%)", "Dense (75%)"};
			for (int i = 0; i < NUM_RATCHET_PRESETS; i++) {
				const float rv = RATCHET_PROB_PRESETS[i];
				menu->addChild(createCheckMenuItem(rtcNames[i], "",
					[=]() { return std::fabs(mod->params[XLimitChordScales::RATCHET_PARAM].getValue() - rv) < 0.05f; },
					[=]() { mod->params[XLimitChordScales::RATCHET_PARAM].setValue(rv); }
				));
			}
			menu->addChild(new MenuSeparator);
			menu->addChild(createBoolMenuItem("Ratchet scale climb (arpeggiate bursts)", "",
				[=]() { return mod->params[XLimitChordScales::RATCHET_CLIMB_PARAM].getValue() >= 0.5f; },
				[=](bool v) { mod->params[XLimitChordScales::RATCHET_CLIMB_PARAM].setValue(v ? 1.f : 0.f); }
			));
		}
	}

	void updateHoverTooltip(Vec pos) {
		const int pill = hitTestHudPill(pos);
		if (pill != mLastHoverPill) {
			const bool oldInFb = (mLastHoverPill == 0 || mLastHoverPill == 1);
			const bool newInFb = (pill == 0 || pill == 1);
			mLastHoverPill = pill;
			mContent->mHoverPill = pill;
			mHudOverlay->mHoverPill = pill;
			if (oldInFb || newInFb) {
				mContentFb->setDirty();
			}
		}
		if (!mModule) {
			mTooltip.clear();
			return;
		}
		if (pill == 0) {
			static const char* cpLong[NUM_CP_MODES] = {"Off (Solo)", "Contrary Motion", "Consonant Harmony", "Counterpoint Bass"};
			int v = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::CP_MODE_PARAM].getValue())), 0, NUM_CP_MODES - 1);
			mTooltip.setText(string::f("Counterpoint Voice (Ch 2): %s\nLeft-click: cycle | Right-click: options & Harmonic Lock", cpLong[v]));
			return;
		}
		if (pill == 1) {
			int pre = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::POLY_LEN_PARAM].getValue())), 0, NUM_POLY_PRESETS - 1);
			int pLen = POLY_LEN_PRESETS[pre];
			std::string lenStr = (pLen <= 0) ? "Sync (Follow Chords)" : string::f("%d-step polymetric loop", pLen);
			mTooltip.setText(string::f("Polymeter: %s\nLeft-click: cycle length | Right-click: length & clock rate", lenStr.c_str()));
			return;
		}
		if (pill == 2) {
			int pct = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::SLEEP_PARAM].getValue() * 100.f)), 0, 100);
			mTooltip.setText(string::f("Organic Sleep / Breathing: %d%%\nLeft-click: cycle | Right-click: sleep & gate lengths", pct));
			return;
		}
		if (pill == 3) {
			int ms = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::SLIDE_PARAM].getValue() * 1000.f)), 0, 250);
			mTooltip.setText(string::f("Microtonal Slide / Portamento: %d ms\nLeft-click: cycle | Right-click: chord glide & legato ties", ms));
			return;
		}
		if (pill == 4) {
			int pct = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::RATCHET_PARAM].getValue() * 100.f)), 0, 100);
			mTooltip.setText(string::f("Ratchet Bursts (2x-4x): %d%%\nLeft-click: cycle | Right-click: rate & scale climb", pct));
			return;
		}

		// Hovering over graph columns / scale pills
		const auto& solved = mContent->mSolved;
		const int L = std::max(1, std::min(solved.length, CS_MAX_STEPS));
		const bool showLoop = solved.loopMode && (L >= 2);
		const float padX = mm2px(showLoop ? 5.2f : 3.6f);
		const float topY = mm2px(10.6f);
		const float botY = showLoop ? (box.size.y - mm2px(12.0f)) : (box.size.y - mm2px(8.0f));
		const float plotW = box.size.x - 2.f * padX;
		const float plotH = botY - topY;
		const float colW = plotW / static_cast<float>(L);

		if (pos.x >= padX && pos.x <= box.size.x - padX && pos.y < botY) {
			const int col = clamp(static_cast<int>(std::floor(((pos.x - padX) / plotW) * static_cast<float>(L))), 0, L - 1);
			const auto& ss = solved.steps[col];
			static constexpr int MAX_VIS = 6;
			const int kCnt = std::min(ss.candCount, MAX_VIS);
			const bool drawPills = (L <= 10);
			const float pillW = drawPills ? std::min(mm2px(26.0f), colW * 0.74f) : mm2px(4.8f);
			const float pillH = mm2px(L <= 6 ? 5.4f : 4.7f);
			const float cx = padX + (static_cast<float>(col) + 0.5f) * colW;
			if (kCnt > 0 && std::fabs(pos.x - cx) <= pillW * 0.5f + mm2px(0.6f)) {
				for (int k = 0; k < kCnt; k++) {
					const float frac = (kCnt == 1) ? 0.5f : (static_cast<float>(k) / static_cast<float>(kCnt - 1));
					const float py = topY + mm2px(3.2f) + frac * (plotH - mm2px(6.4f));
					if (std::fabs(pos.y - py) <= pillH * 0.5f + mm2px(0.5f)) {
						int candIdx = (ss.chosenIdx >= kCnt && k == kCnt - 1) ? ss.chosenIdx : k;
						candIdx = clamp(candIdx, 0, ss.candCount - 1);
						const bool isPinned = (ss.pinnedIdx == candIdx);
						mTooltip.setText(string::f("Step %d: %s (%s)%s\nClick: %s | Shift+Click: jump playhead",
							col + 1, ss.cands[candIdx].name, ss.cands[candIdx].parentName,
							isPinned ? " [PINNED]" : "", isPinned ? "unpin scale" : "pin scale"));
						return;
					}
				}
			}
			static const char* stgNames[NUM_STAGE_MODES] = {"Play", "Repeat", "Hold", "Skip"};
			mTooltip.setText(string::f("Step %d: %s (%d %s, %d%%, %s)\nClick: select step to edit | Shift+Click: jump playhead",
				col + 1, ss.chordLabel, ss.beats, ss.beats == 1 ? "beat" : "beats",
				static_cast<int>(std::round(ss.prob * 100.f)),
				stgNames[clamp(ss.stageMode, 0, NUM_STAGE_MODES - 1)]));
			return;
		}
		mTooltip.clear();
	}

	void onHover(const event::Hover& e) override {
		updateHoverTooltip(e.pos);
		e.consume(this);
		Widget::onHover(e);
	}

	void onLeave(const event::Leave& e) override {
		mTooltip.clear();
		if (mLastHoverPill != -1) {
			const bool oldInFb = (mLastHoverPill == 0 || mLastHoverPill == 1);
			mLastHoverPill = -1;
			mContent->mHoverPill = -1;
			mHudOverlay->mHoverPill = -1;
			if (oldInFb) {
				mContentFb->setDirty();
			}
		}
		Widget::onLeave(e);
	}

	void onButton(const event::Button& e) override {
		if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_RIGHT) {
			const int pill = hitTestHudPill(e.pos);
			if (pill >= 0) {
				mTooltip.clear();
				openHudPillMenu(pill);
				e.consume(this);
				return;
			}
		}
		if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			const int pill = hitTestHudPill(e.pos);
			if (pill == 0) {
				int cur = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::CP_MODE_PARAM].getValue())), 0, NUM_CP_MODES - 1);
				mModule->params[XLimitChordScales::CP_MODE_PARAM].setValue(static_cast<float>((cur + 1) % NUM_CP_MODES));
				updateHoverTooltip(e.pos);
				e.consume(this);
				return;
			}
			if (pill == 1) {
				int cur = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::POLY_LEN_PARAM].getValue())), 0, NUM_POLY_PRESETS - 1);
				mModule->params[XLimitChordScales::POLY_LEN_PARAM].setValue(static_cast<float>((cur + 1) % NUM_POLY_PRESETS));
				updateHoverTooltip(e.pos);
				e.consume(this);
				return;
			}
			if (pill == 2) {
				const float cur = mModule->params[XLimitChordScales::SLEEP_PARAM].getValue();
				const float next = (cur < 0.12f) ? 0.25f : ((cur < 0.37f) ? 0.50f : ((cur < 0.62f) ? 0.75f : 0.f));
				mModule->params[XLimitChordScales::SLEEP_PARAM].setValue(next);
				updateHoverTooltip(e.pos);
				e.consume(this);
				return;
			}
			if (pill == 3) {
				const float cur = mModule->params[XLimitChordScales::SLIDE_PARAM].getValue();
				const float next = (cur < 0.015f) ? 0.035f : ((cur < 0.060f) ? 0.085f : ((cur < 0.140f) ? 0.180f : 0.f));
				mModule->params[XLimitChordScales::SLIDE_PARAM].setValue(next);
				updateHoverTooltip(e.pos);
				e.consume(this);
				return;
			}
			if (pill == 4) {
				const float cur = mModule->params[XLimitChordScales::RATCHET_PARAM].getValue();
				const float next = (cur < 0.10f) ? 0.20f : ((cur < 0.35f) ? 0.45f : ((cur < 0.65f) ? 0.75f : 0.f));
				mModule->params[XLimitChordScales::RATCHET_PARAM].setValue(next);
				updateHoverTooltip(e.pos);
				e.consume(this);
				return;
			}

			const auto& solved = mContent->mSolved;
			const int L = std::max(1, std::min(solved.length, CS_MAX_STEPS));
			const bool showLoop = solved.loopMode && (L >= 2);
			const float padX = mm2px(showLoop ? 5.2f : 3.6f);
			const float topY = mm2px(10.6f);
			const float botY = showLoop ? (box.size.y - mm2px(12.0f)) : (box.size.y - mm2px(8.0f));
			const float plotW = box.size.x - 2.f * padX;
			const float plotH = botY - topY;
			const float colW = plotW / static_cast<float>(L);

			if (e.pos.x >= padX && e.pos.x <= box.size.x - padX) {
				int col = clamp(static_cast<int>(std::floor(((e.pos.x - padX) / plotW) * static_cast<float>(L))), 0, L - 1);
				if ((e.mods & GLFW_MOD_SHIFT) != 0) {
					mModule->mPlayStep.store(col, std::memory_order_relaxed);
				}
				else {
					mModule->params[XLimitChordScales::STEP_PARAM].setValue(static_cast<float>(col + 1));
					mModule->mEditStep.store(col, std::memory_order_relaxed);
					if (!mModule->inputs[XLimitChordScales::CLK_INPUT].isConnected()) {
						mModule->mPlayStep.store(col, std::memory_order_relaxed);
					}

					const auto& ss = solved.steps[col];
					static constexpr int MAX_VIS = 6;
					const int kCnt = std::min(ss.candCount, MAX_VIS);
					const bool drawPills = (L <= 10);
					const float pillW = drawPills ? std::min(mm2px(26.0f), colW * 0.74f) : mm2px(4.8f);
					const float pillH = mm2px(L <= 6 ? 5.4f : 4.7f);
					const float cx = padX + (static_cast<float>(col) + 0.5f) * colW;

					if (kCnt > 0 && std::fabs(e.pos.x - cx) <= pillW * 0.5f + mm2px(0.6f)) {
						for (int k = 0; k < kCnt; k++) {
							const float frac = (kCnt == 1) ? 0.5f : (static_cast<float>(k) / static_cast<float>(kCnt - 1));
							const float py = topY + mm2px(3.2f) + frac * (plotH - mm2px(6.4f));
							if (std::fabs(e.pos.y - py) <= pillH * 0.5f + mm2px(0.5f)) {
								int candIdx = (ss.chosenIdx >= kCnt && k == kCnt - 1) ? ss.chosenIdx : k;
								candIdx = clamp(candIdx, 0, ss.candCount - 1);
								mModule->requestScalePinToggle(col, ss.cands[candIdx].name);
								break;
							}
						}
					}
				}
				e.consume(this);
				return;
			}
		}
		Widget::onButton(e);
	}

	void step() override {
		const bool isDark = resolveModuleDark(mModule);
		const bool themeChanged = !mInit || (isDark != mLastDark);
		if (themeChanged) {
			mBezel->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool dirty = themeChanged;
		if (mModule) {
			const uint64_t ver = mModule->mUiVersion.load(std::memory_order_acquire);
			if (!mInit || ver != mLastVer) {
				std::lock_guard<std::mutex> lock(mModule->mUiMutex);
				mContent->mSolved = mModule->mUiSolved;
				mLastVer = ver;
				dirty = true;
			}
			const int ps = mModule->mPlayStep.load(std::memory_order_relaxed);
			const int pb = mModule->mPlayBeat.load(std::memory_order_relaxed);
			const int psc = mModule->mPlayScaleIdx.load(std::memory_order_relaxed);
			const bool pw = mModule->mPlayWandered.load(std::memory_order_relaxed);
			const int es = mModule->mEditStep.load(std::memory_order_relaxed);
			const int melIdx = mModule->mUiActiveMelScaleIdx.load(std::memory_order_relaxed);
			const int cpIdx = mModule->mUiActiveCpScaleIdx.load(std::memory_order_relaxed);
			const int cpMode = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::CP_MODE_PARAM].getValue())), 0, NUM_CP_MODES - 1);
			const int polyPre = clamp(static_cast<int>(std::round(mModule->params[XLimitChordScales::POLY_LEN_PARAM].getValue())), 0, NUM_POLY_PRESETS - 1);
			const int polySt = mModule->mUiPolyStep.load(std::memory_order_relaxed);
			const int slpPct = mModule->mUiEffSleepPct.load(std::memory_order_relaxed);
			const int sldPre = mModule->mUiEffSlideMs.load(std::memory_order_relaxed);
			const int rtcPre = mModule->mUiEffRatchetPct.load(std::memory_order_relaxed);
			mHudOverlay->mSleepPct = slpPct;
			mHudOverlay->mSlideMs = sldPre;
			mHudOverlay->mRatchetPct = rtcPre;
			if (ps != mLastPlay || pb != mLastBeat || psc != mLastPlayScale || pw != mLastWandered
				|| es != mLastEdit || melIdx != mLastMelIdx || cpIdx != mLastCpIdx
				|| cpMode != mLastCpMode || polyPre != mLastPolyPreset || polySt != mLastPolyStep) {
				mContent->mPlayStep = ps;
				mContent->mPlayBeat = pb;
				mContent->mPlayScaleIdx = psc;
				mContent->mPlayWandered = pw;
				mContent->mEditStep = es;
				mContent->mActiveMelIdx = melIdx;
				mContent->mActiveCpIdx = cpIdx;
				mContent->mCpMode = cpMode;
				mContent->mPolyPreset = polyPre;
				mContent->mPolyStep = polySt;
				mLastPlay = ps;
				mLastBeat = pb;
				mLastPlayScale = psc;
				mLastWandered = pw;
				mLastEdit = es;
				mLastMelIdx = melIdx;
				mLastCpIdx = cpIdx;
				mLastCpMode = cpMode;
				mLastPolyPreset = polyPre;
				mLastPolyStep = polySt;
				dirty = true;
			}
		}

		mHudOverlay->mIsDark = isDark;
		if (dirty) {
			mContent->mIsDark = isDark;
			mContentFb->setDirty();
		}
		mLastDark = isDark;
		mInit = true;
		Widget::step();
	}
};

// Split Generative Seed + Live [A|B] Scene OLED pill (with native hover tooltips)
struct SeedOledDisplay : Widget {
	XLimitChordScales* mModule = nullptr;
	DynamicTooltip mTooltip;
	int mHoverZone = -1; // 1=Seed, 2=SceneA, 3=SceneB

	SeedOledDisplay() {
		box.size = mm2px(Vec(27.0f, 6.6f));
	}

	int hitTestZone(Vec pos) const {
		const float xMm = pos.x / mm2px(1.f);
		if (xMm < 16.8f) return 1; // SEED / FRZ
		if (xMm < 21.9f) return 2; // Scene A
		return 3; // Scene B
	}

	void updateTooltip(Vec pos) {
		mHoverZone = hitTestZone(pos);
		if (!mModule) {
			mTooltip.clear();
			return;
		}
		if (mHoverZone == 1) {
			const int seedVal = mModule->mUiEffectiveSeed.load(std::memory_order_relaxed);
			mTooltip.setText(string::f("Generative Seed: %03d\nLeft-click: roll new seed", seedVal));
		}
		else {
			const int tgt = (mHoverZone == 2) ? 0 : 1;
			const int cur = mModule->mActiveScene.load(std::memory_order_relaxed);
			const char* status = (cur == tgt) ? "Active" : "Inactive";
			mTooltip.setText(string::f("Scene %c (%s)\nClick: switch | Shift+Click: copy current here",
				tgt == 0 ? 'A' : 'B', status));
		}
	}

	void onHover(const event::Hover& e) override {
		updateTooltip(e.pos);
		e.consume(this);
		Widget::onHover(e);
	}

	void onLeave(const event::Leave& e) override {
		mHoverZone = -1;
		mTooltip.clear();
		Widget::onLeave(e);
	}

	void draw(const DrawArgs& args) override {
		const bool isDark = resolveModuleDark(mModule);
		drawOledPillSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, isDark);
		Widget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
			if (font) {
				const bool isDark = resolveModuleDark(mModule);
				const bool frozen = mModule && (mModule->params[XLimitChordScales::FREEZE_PARAM].getValue() >= 0.5f);
				const int seedVal = mModule ? mModule->mUiEffectiveSeed.load(std::memory_order_relaxed) : 42;
				const int activeSc = mModule ? mModule->mActiveScene.load(std::memory_order_relaxed) : 0;

				const float splitX = mm2px(16.8f);
				const float h = box.size.y;

				// Left half: SEED / FRZ readout
				char buf[24];
				std::snprintf(buf, sizeof(buf), "%s %03d", frozen ? "FRZ" : "SEED", seedVal);
				const NVGcolor col = frozen
					? nvgRGBA(120, 240, 255, 255)
					: (isDark ? nvgRGBA(255, 214, 108, mHoverZone == 1 ? 255 : 240) : nvgRGBA(225, 240, 255, 250));
				drawOledCenteredText(args.vg, font->handle, splitX * 0.5f, h * 0.5f, buf, 8.0f, col);

				// Vertical divider inside pill
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, splitX, mm2px(1.0f));
				nvgLineTo(args.vg, splitX, h - mm2px(1.0f));
				nvgStrokeColor(args.vg, isDark ? nvgRGBA(185, 110, 255, 95) : nvgRGBA(150, 195, 245, 95));
				nvgStrokeWidth(args.vg, 0.7f);
				nvgStroke(args.vg);

				// Right half: Live [A | B] Scene Switcher
				const float cellW = (box.size.x - splitX - mm2px(0.8f)) * 0.5f;
				for (int s = 0; s < 2; s++) {
					const float cx = splitX + mm2px(0.4f) + (static_cast<float>(s) + 0.5f) * cellW;
					const bool isAct = (activeSc == s);
					const bool isHov = (mHoverZone == (s + 2));
					if (isAct || isHov) {
						nvgBeginPath(args.vg);
						nvgRoundedRect(args.vg, cx - cellW * 0.44f, mm2px(1.0f), cellW * 0.88f, h - mm2px(2.0f), mm2px(0.8f));
						nvgFillColor(args.vg, isAct
							? (s == 0 ? nvgRGBA(255, 204, 82, isHov ? 70 : 46) : nvgRGBA(105, 248, 195, isHov ? 70 : 46))
							: nvgRGBA(165, 120, 235, 45));
						nvgFill(args.vg);
						nvgStrokeColor(args.vg, isAct
							? (s == 0 ? nvgRGBA(255, 204, 82, 225) : nvgRGBA(105, 248, 195, 225))
							: nvgRGBA(205, 165, 255, 165));
						nvgStrokeWidth(args.vg, 0.75f);
						nvgStroke(args.vg);
					}
					const NVGcolor sCol = isAct
						? (s == 0 ? nvgRGBA(255, 224, 130, 255) : nvgRGBA(140, 255, 210, 255))
						: (isHov ? nvgRGBA(235, 220, 255, 240) : (isDark ? nvgRGBA(175, 145, 215, 150) : nvgRGBA(165, 195, 230, 160)));
					drawOledCenteredText(args.vg, font->handle, cx, h * 0.5f, s == 0 ? "A" : "B", 8.0f, sCol);
				}
			}
		}
		Widget::drawLayer(args, layer);
	}

	void onButton(const event::Button& e) override {
		if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			const int zone = hitTestZone(e.pos);
			const bool isShift = (e.mods & GLFW_MOD_SHIFT) != 0;
			if (zone == 1) {
				const int nextSeed = static_cast<int>(random::u32() % 1000u);
				mModule->params[XLimitChordScales::SEED_PARAM].setValue(static_cast<float>(nextSeed));
			}
			else {
				const int tgt = (zone == 2) ? 0 : 1;
				mModule->mPendingSceneCmd.store(isShift ? (tgt + 3) : (tgt + 1), std::memory_order_release);
			}
			updateTooltip(e.pos);
			e.consume(this);
			return;
		}
		Widget::onButton(e);
	}
};

struct ChordRootDropdown : ParamWidget {
	ChordRootDropdown() {
		box.size = mm2px(Vec(18.8f, 6.0f));
	}

	void draw(const DrawArgs& args) override {
		auto* mod = static_cast<XLimitChordScales*>(module);
		bool isDark = resolveModuleDark(mod);
		drawOledPillSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, isDark);
		ParamWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
			if (font) {
				auto* mod = static_cast<XLimitChordScales*>(module);
				bool isDark = resolveModuleDark(mod);
				const bool isBp = mod && (static_cast<int>(std::round(mod->params[XLimitChordScales::TUNING_PARAM].getValue())) == TUNING_BP);
				const int maxRoot = isBp ? 12 : 11;
				int val = 2; // Preview default: D (Dm7)
				if (mod) {
					val = clamp(static_cast<int>(std::round(mod->params[XLimitChordScales::ROOT_PARAM].getValue())), 0, maxRoot);
				}
				const char* lbl = isBp ? BP13_NAMES[val] : ROOT12_NAMES[val];

				const NVGcolor col = isDark ? nvgRGBA(255, 224, 130, 250) : nvgRGBA(232, 242, 255, 248);
				const float caretMargin = mm2px(3.2f);
				const float textCx = (box.size.x - caretMargin) * 0.5f + mm2px(0.4f);
				const float cy = box.size.y * 0.5f;
				drawOledCenteredText(args.vg, font->handle, textCx, cy, lbl, 9.6f, col);

				const float ax = box.size.x - mm2px(2.0f);
				const float ay = cy;
				const float aw = mm2px(0.9f);
				const float ah = mm2px(0.6f);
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
				auto* mod = static_cast<XLimitChordScales*>(module);
				const bool isBp = mod && (static_cast<int>(std::round(mod->params[XLimitChordScales::TUNING_PARAM].getValue())) == TUNING_BP);
				const int count = isBp ? 13 : 12;
				int cur = clamp(static_cast<int>(std::round(pq->getValue())), 0, count - 1);

				ui::Menu* menu = createMenu();
				menu->addChild(createMenuLabel(isBp ? "Chord root (Bohlen-Pierce)" : "Chord root"));
				for (int i = 0; i < count; i++) {
					const char* lbl = isBp ? BP13_NAMES[i] : ROOT12_NAMES[i];
					menu->addChild(createCheckMenuItem(lbl, "",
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

struct XLimitChordScalesWidget : ModuleWidget {
	using Screw = VsScrew<XLimitChordScales>;
	using Port = VsPort<XLimitChordScales>;
	using CsDrop = OledDropdownParam<XLimitChordScales>;
	using Slider = VsSlider<XLimitChordScales>;

	XLimitChordScalesWidget(XLimitChordScales* module) {
		setModule(module);
		setPanel(new VsPanel<XLimitChordScales>(module, pluginInstance,
			"res/XLimitChordScales.svg", "res/XLimitChordScales-dark.svg", 2));

		auto addScrew = [&](Vec pos) {
			Screw* s = createWidget<Screw>(pos);
			s->setModule(module);
			addChild(s);
		};
		addScrew(Vec(RACK_GRID_WIDTH, 0));
		addScrew(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0));
		addScrew(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));
		addScrew(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));

		// Panoramic Full-Height Viterbi Chord-Scale Graph OLED (163.52 x 72.0 mm)
		auto* graph = createWidget<ChordGraphDisplay>(mm2px(Vec(4.6f, 21.5f)));
		graph->setModule(module);
		addChild(graph);

		// Right-Side 12 HP Generative Control Center (x = 171.5..229.08 mm)
		auto* seedOled = createWidgetCentered<SeedOledDisplay>(mm2px(Vec(185.0f, 25.5f)));
		seedOled->mModule = module;
		addChild(seedOled);

		addParam(createParamCentered<Trimpot>(mm2px(Vec(206.8f, 25.5f)), module, XLimitChordScales::SEED_PARAM));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(221.5f, 25.5f)), module, XLimitChordScales::FREEZE_PARAM, XLimitChordScales::FREEZE_LIGHT));

		// 4 Vertical Cosmic Faders: STEP (Beats, Prob) | GLOBAL (Wander, Motion)
		auto* sBeats = createParamCentered<Slider>(mm2px(Vec(178.9f, 50.0f)), module, XLimitChordScales::BEATS_PARAM);
		sBeats->configure(Vec(7.6f, 22.2f), nvgRGB(255, 204, 78), nvgRGB(235, 165, 30), 0.f, 8);
		addParam(sBeats);

		auto* sProb = createParamCentered<Slider>(mm2px(Vec(193.2f, 50.0f)), module, XLimitChordScales::PROB_PARAM);
		sProb->configure(Vec(7.6f, 22.2f), nvgRGB(195, 110, 255), nvgRGB(130, 80, 235), 1.f, 5);
		addParam(sProb);

		auto* sWander = createParamCentered<Slider>(mm2px(Vec(207.5f, 50.0f)), module, XLimitChordScales::WANDER_PARAM);
		sWander->configure(Vec(7.6f, 22.2f), nvgRGB(255, 105, 185), nvgRGB(235, 70, 145), 0.f, 5);
		addParam(sWander);

		auto* sMotion = createParamCentered<Slider>(mm2px(Vec(221.8f, 50.0f)), module, XLimitChordScales::MOTION_PARAM);
		sMotion->configure(Vec(7.6f, 22.2f), nvgRGB(105, 250, 185), nvgRGB(40, 190, 135), 0.35f, 5);
		addParam(sMotion);

		// 4 Bipolar CV Attenuverters paired vertically above their open-panel CV jacks (Monzo VCO style)
		addParam(createParamCentered<Trimpot>(mm2px(Vec(178.9f, 74.2f)), module, XLimitChordScales::TRSP_CV_ATTEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(193.2f, 74.2f)), module, XLimitChordScales::PROB_CV_ATTEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(207.5f, 74.2f)), module, XLimitChordScales::WANDER_CV_ATTEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(221.8f, 74.2f)), module, XLimitChordScales::SEED_CV_ATTEN_PARAM));

		addInput(createInputCentered<Port>(mm2px(Vec(178.9f, 85.8f)), module, XLimitChordScales::TRSP_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(193.2f, 85.8f)), module, XLimitChordScales::PROB_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(207.5f, 85.8f)), module, XLimitChordScales::WANDER_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(221.8f, 85.8f)), module, XLimitChordScales::SEED_CV_INPUT));

		// Bottom Row: 3-jack In box, Step/Len, Root/Chord, Tuning/Quant, Dir/Stage, 4-jack Out box
		addInput(createInputCentered<Port>(mm2px(Vec(12.2f, 111.5f)), module, XLimitChordScales::CLK_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(26.3f, 111.5f)), module, XLimitChordScales::RST_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(40.4f, 111.5f)), module, XLimitChordScales::MELODY_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(54.0f, 104.2f)), module, XLimitChordScales::STEP_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(54.0f, 116.5f)), module, XLimitChordScales::LENGTH_PARAM));

		addParam(createParamCentered<ChordRootDropdown>(mm2px(Vec(69.2f, 104.2f)), module, XLimitChordScales::ROOT_PARAM));

		static const char* chordShort[NUM_CHORD_QUALITIES] = {
			"MAJ7", "MIN7", "DOM7", "m7b5", "DIM7", "7b9", "7ALT", "mM7",
			"MAJ", "MIN", "SUS4", "AUG", "7-OTON", "7-UTON", "SUBMIN", "11-NEUT"
		};
		CsDrop* chordDrop = createParamCentered<CsDrop>(mm2px(Vec(69.2f, 116.5f)), module, XLimitChordScales::CHORD_PARAM);
		chordDrop->configure(Vec(18.8f, 6.0f), XLimitChordScales::CHORD_PARAM, NUM_CHORD_QUALITIES,
			CHORD_MIN7, "Chord quality", chordShort, CHORD_QUALITY_LONG);
		addParam(chordDrop);

		static const char* tunShort[NUM_TUNING_SYSTEMS] = {
			"12-TET", "5-LIMIT JI", "7-LIMIT JI", "11-LIMIT JI", "13-LIMIT JI", "BOHLEN-P 3:1", "FREE X-LIM"
		};
		static const char* tunMenu[NUM_TUNING_SYSTEMS] = {
			"12-TET (Classic Felix Roos mode)",
			"5-Limit Just Intonation (default)",
			"7-Limit JI (Septimal Otonal/Utonal)",
			"11-Limit JI (Neutral / Undecimal)",
			"13-Limit JI (Tridecimal)",
			"Bohlen-Pierce (3:1 Tritave)",
			"Free X-Limit (Emergent Tenney Lattice)"
		};
		CsDrop* tunDrop = createParamCentered<CsDrop>(mm2px(Vec(94.4f, 104.2f)), module, XLimitChordScales::TUNING_PARAM);
		tunDrop->configure(Vec(24.0f, 6.0f), XLimitChordScales::TUNING_PARAM, NUM_TUNING_SYSTEMS,
			TUNING_5LIM, "Tuning system", tunShort, tunMenu);
		addParam(tunDrop);

		static const char* qShort[NUM_QUANT_MODES] = {
			"NEAREST", "DEGREE", "CHORD ONLY", "NO AVOID"
		};
		static const char* qMenu[NUM_QUANT_MODES] = {
			"Nearest scale pitch (default)",
			"Scale-degree mapping",
			"Chord tones only",
			"No avoid notes"
		};
		CsDrop* qDrop = createParamCentered<CsDrop>(mm2px(Vec(94.4f, 116.5f)), module, XLimitChordScales::QUANT_PARAM);
		qDrop->configure(Vec(24.0f, 6.0f), XLimitChordScales::QUANT_PARAM, NUM_QUANT_MODES,
			QUANT_NEAREST, "Melody quantizer", qShort, qMenu);
		addParam(qDrop);

		static const char* dirShort[NUM_PLAY_DIRS] = {
			"FORWARD", "REVERSE", "PENDULUM", "RANDOM", "DRUNK", "TIDE", "GRAVITY"
		};
		static const char* dirMenu[NUM_PLAY_DIRS] = {
			"Forward (1 -> Len)",
			"Reverse (Len -> 1)",
			"Pendulum (ping-pong)",
			"Random step",
			"Drunk walk (±1 step)",
			"Tide (expanding wave)",
			"Gravity (tonic pull to step 1)"
		};
		CsDrop* dirDrop = createParamCentered<CsDrop>(mm2px(Vec(122.4f, 104.2f)), module, XLimitChordScales::DIR_PARAM);
		dirDrop->configure(Vec(24.0f, 6.0f), XLimitChordScales::DIR_PARAM, NUM_PLAY_DIRS,
			DIR_FWD, "Play direction", dirShort, dirMenu);
		addParam(dirDrop);

		static const char* stgShort[NUM_STAGE_MODES] = {
			"PLAY", "REPEAT", "HOLD", "SKIP"
		};
		static const char* stgMenu[NUM_STAGE_MODES] = {
			"Play (trigger once on beat 1)",
			"Repeat (retrigger every beat)",
			"Hold (legato tie, no trigger)",
			"Skip (bypass this step)"
		};
		CsDrop* stgDrop = createParamCentered<CsDrop>(mm2px(Vec(122.4f, 116.5f)), module, XLimitChordScales::STAGE_MODE_PARAM);
		stgDrop->configure(Vec(24.0f, 6.0f), XLimitChordScales::STAGE_MODE_PARAM, NUM_STAGE_MODES,
			STAGE_PLAY, "Step stage mode", stgShort, stgMenu);
		addParam(stgDrop);

		// Harmonic Bias Knob (0% Diatonic -> 100% Colorful / Modal) right under the Chord-Scale Graph
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(141.2f, 111.5f)), module, XLimitChordScales::COLOR_PARAM));

		// 4-Jack Out Box: Chord, C-Gate, Mel, M-Gate
		addOutput(createOutputCentered<Port>(mm2px(Vec(155.4f, 111.5f)), module, XLimitChordScales::CHORD_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(168.6f, 111.5f)), module, XLimitChordScales::CHORD_TRIG_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(181.8f, 111.5f)), module, XLimitChordScales::MELODY_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(195.0f, 111.5f)), module, XLimitChordScales::MELODY_TRIG_OUTPUT));

		// === Column 3 (60 HP Flagship): Articulation & Performance (x = 232.5..300.2 mm) ===
		// Row 1 (cy = 25.5 mm, aligned with SEED / Seed / Freeze): Counterpoint, Polymeter, Mel Clk OLED dropdowns
		static const char* cpShort[NUM_CP_MODES] = {"OFF", "CONTRARY", "HARMONY", "BASS"};
		static const char* cpMenu[NUM_CP_MODES] = {
			"Off (1-voice solo melody)",
			"Contrary Motion (2-voice poly Mel)",
			"Consonant Harmony (2-voice poly Mel)",
			"Counterpoint Bass (2-voice poly Mel)"
		};
		CsDrop* cpDrop = createParamCentered<CsDrop>(mm2px(Vec(244.0f, 25.5f)), module, XLimitChordScales::CP_MODE_PARAM);
		cpDrop->configure(Vec(21.6f, 6.0f), XLimitChordScales::CP_MODE_PARAM, NUM_CP_MODES,
			CP_OFF, "Counterpoint voice (Ch 2)", cpShort, cpMenu);
		addParam(cpDrop);

		static const char* polyShort[NUM_POLY_PRESETS] = {"SYNC", "3 ST", "5 ST", "7 ST", "8 ST", "9 ST", "11 ST", "13 ST", "16 ST"};
		static const char* polyMenu[NUM_POLY_PRESETS] = {
			"Sync (Follow Chords)", "3 steps", "5 steps", "7 steps", "8 steps",
			"9 steps", "11 steps", "13 steps", "16 steps"
		};
		CsDrop* polyDrop = createParamCentered<CsDrop>(mm2px(Vec(267.6f, 25.5f)), module, XLimitChordScales::POLY_LEN_PARAM);
		polyDrop->configure(Vec(21.6f, 6.0f), XLimitChordScales::POLY_LEN_PARAM, NUM_POLY_PRESETS,
			0, "Polymetric melody loop", polyShort, polyMenu);
		addParam(polyDrop);

		static const char* mclkShort[NUM_MCLK_MODES] = {"AUTO", "/4", "/3", "/2", "1X", "X2", "X3", "X4"};
		static const char* mclkMenu[NUM_MCLK_MODES] = {
			"Auto (from Motion fader)", "/4 (Quarter speed)", "/3 (Triplet slow)",
			"/2 (Half speed)", "1x (Beat)", "x2 (Eighths)", "x3 (Triplets)", "x4 (Sixteenths)"
		};
		CsDrop* mclkDrop = createParamCentered<CsDrop>(mm2px(Vec(290.0f, 25.5f)), module, XLimitChordScales::MEL_CLK_PARAM);
		mclkDrop->configure(Vec(19.2f, 6.0f), XLimitChordScales::MEL_CLK_PARAM, NUM_MCLK_MODES,
			MCLK_AUTO, "Melody clock rate", mclkShort, mclkMenu);
		addParam(mclkDrop);

		// Row 2 (cy = 50.0 mm, aligned with Beats/Prob/Wander/Motion): 3 Cosmic Articulation Faders + 2x2 LED Mode Toggles
		auto* sSleep = createParamCentered<Slider>(mm2px(Vec(239.5f, 50.0f)), module, XLimitChordScales::SLEEP_PARAM);
		sSleep->configure(Vec(7.6f, 22.2f), nvgRGB(255, 204, 78), nvgRGB(235, 165, 30), 0.f, 5);
		addParam(sSleep);

		auto* sSlide = createParamCentered<Slider>(mm2px(Vec(253.5f, 50.0f)), module, XLimitChordScales::SLIDE_PARAM);
		sSlide->configure(Vec(7.6f, 22.2f), nvgRGB(105, 205, 255), nvgRGB(40, 145, 230), 0.f, 5);
		addParam(sSlide);

		auto* sRatchet = createParamCentered<Slider>(mm2px(Vec(267.5f, 50.0f)), module, XLimitChordScales::RATCHET_PARAM);
		sRatchet->configure(Vec(7.6f, 22.2f), nvgRGB(255, 140, 88), nvgRGB(230, 95, 45), 0.f, 5);
		addParam(sRatchet);

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(282.0f, 44.2f)), module, XLimitChordScales::HARMONIC_LOCK_PARAM, XLimitChordScales::LOCK_LIGHT));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<BlueLight>>>(
			mm2px(Vec(294.2f, 44.2f)), module, XLimitChordScales::CHORD_GLIDE_PARAM, XLimitChordScales::CHORD_GLIDE_LIGHT));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<BlueLight>>>(
			mm2px(Vec(282.0f, 57.6f)), module, XLimitChordScales::LEGATO_TIES_PARAM, XLimitChordScales::LEGATO_TIES_LIGHT));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(294.2f, 57.6f)), module, XLimitChordScales::RATCHET_CLIMB_PARAM, XLimitChordScales::RATCHET_CLIMB_LIGHT));

		// Row 3 (cy = 74.2 mm, aligned with Generative Attenuverters): Slp/Sld/Rtc Bipolar CV Attenuverters + C-Len, M-Len Gate Trimpots
		addParam(createParamCentered<Trimpot>(mm2px(Vec(239.5f, 74.2f)), module, XLimitChordScales::SLEEP_CV_ATTEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(253.5f, 74.2f)), module, XLimitChordScales::SLIDE_CV_ATTEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(267.5f, 74.2f)), module, XLimitChordScales::RATCHET_CV_ATTEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(282.0f, 74.2f)), module, XLimitChordScales::CHORD_GATE_LEN_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(294.2f, 74.2f)), module, XLimitChordScales::MEL_GATE_LEN_PARAM));

		// Row 4 (cy = 85.8 mm, aligned with Generative CV Jacks): Slp/Sld/Rtc CV Inputs + Scn, Rot Trigger Inputs
		addInput(createInputCentered<Port>(mm2px(Vec(239.5f, 85.8f)), module, XLimitChordScales::SLEEP_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(253.5f, 85.8f)), module, XLimitChordScales::SLIDE_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(267.5f, 85.8f)), module, XLimitChordScales::RATCHET_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(282.0f, 85.8f)), module, XLimitChordScales::SCENE_TRIG_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(294.2f, 85.8f)), module, XLimitChordScales::ROT_TRIG_INPUT));

		// Bottom Row Right (x = 206.0..265.5 mm): Hardware Scenes & Actions Bank (A, B | Copy, <<, >> / Unpin, Rev, Mut)
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(212.5f, 111.5f)), module, XLimitChordScales::SCENE_A_BTN_PARAM, XLimitChordScales::SCENE_A_LIGHT));
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(224.5f, 111.5f)), module, XLimitChordScales::SCENE_B_BTN_PARAM, XLimitChordScales::SCENE_B_LIGHT));
		addParam(createParamCentered<TL1105>(mm2px(Vec(237.2f, 104.8f)), module, XLimitChordScales::COPY_SCENE_BTN_PARAM));
		addParam(createParamCentered<TL1105>(mm2px(Vec(248.4f, 104.8f)), module, XLimitChordScales::ROT_LEFT_BTN_PARAM));
		addParam(createParamCentered<TL1105>(mm2px(Vec(259.6f, 104.8f)), module, XLimitChordScales::ROT_RIGHT_BTN_PARAM));
		addParam(createParamCentered<TL1105>(mm2px(Vec(237.2f, 115.6f)), module, XLimitChordScales::UNPIN_BTN_PARAM));
		addParam(createParamCentered<TL1105>(mm2px(Vec(248.4f, 115.6f)), module, XLimitChordScales::REV_PROG_BTN_PARAM));
		addParam(createParamCentered<TL1105>(mm2px(Vec(259.6f, 115.6f)), module, XLimitChordScales::MUTATE_BTN_PARAM));
	}

	void appendContextMenu(Menu* menu) override {
		auto* module = getModule<XLimitChordScales>();
		if (!module)
			return;

		menu->addChild(new MenuSeparator);
		menu->addChild(createBoolMenuItem("Smooth chord voice leading", "",
			[=]() { return module->params[XLimitChordScales::VOICE_LEAD_PARAM].getValue() >= 0.5f; },
			[=](bool v) { module->params[XLimitChordScales::VOICE_LEAD_PARAM].setValue(v ? 1.f : 0.f); }
		));
		menu->addChild(createBoolMenuItem("Circular loop pathfinding", "",
			[=]() { return module->params[XLimitChordScales::LOOP_PARAM].getValue() >= 0.5f; },
			[=](bool v) { module->params[XLimitChordScales::LOOP_PARAM].setValue(v ? 1.f : 0.f); }
		));

		static const char* tmMenu[9] = {
			"Octave 2:1 (default)",
			"Full Tenney (no prime ignored)",
			"Tritave 3:1 (Bohlen-Pierce)",
			"5:1-equivalent", "7:1-equivalent", "11:1-equivalent",
			"13:1-equivalent", "17:1-equivalent", "19:1-equivalent"
		};
		const int curTuning = clamp(static_cast<int>(std::round(module->params[XLimitChordScales::TUNING_PARAM].getValue())), 0, NUM_TUNING_SYSTEMS - 1);
		const int curTm = (curTuning == TUNING_BP)
			? 2
			: clamp(static_cast<int>(std::round(module->params[XLimitChordScales::TENNEY_METRIC_PARAM].getValue())), 0, 8);
		menu->addChild(createSubmenuItem("Tenney metric (auto by tuning)", tmMenu[curTm],
			[=](Menu* subMenu) {
				const int tNow = clamp(static_cast<int>(std::round(module->params[XLimitChordScales::TUNING_PARAM].getValue())), 0, NUM_TUNING_SYSTEMS - 1);
				const int cur = (tNow == TUNING_BP)
					? 2
					: clamp(static_cast<int>(std::round(module->params[XLimitChordScales::TENNEY_METRIC_PARAM].getValue())), 0, 8);
				for (int i = 0; i < 9; i++) {
					subMenu->addChild(createCheckMenuItem(tmMenu[i], "",
						[=]() { return cur == i; },
						[=]() { module->params[XLimitChordScales::TENNEY_METRIC_PARAM].setValue(static_cast<float>(i)); }
					));
				}
			}
		));

		menu->addChild(createSubmenuItem("Scale families", "",
			[=](Menu* subMenu) {
				subMenu->addChild(createBoolMenuItem("Melodic Minor modes", "",
					[=]() { return module->mAllowMelMin.load(std::memory_order_relaxed); },
					[=](bool v) { module->mAllowMelMin.store(v, std::memory_order_relaxed); module->mForceResolve.store(true, std::memory_order_release); }
				));
				subMenu->addChild(createBoolMenuItem("Harmonic Minor modes", "",
					[=]() { return module->mAllowHarmMin.load(std::memory_order_relaxed); },
					[=](bool v) { module->mAllowHarmMin.store(v, std::memory_order_relaxed); module->mForceResolve.store(true, std::memory_order_release); }
				));
				subMenu->addChild(createBoolMenuItem("Symmetric (Whole-Tone / Diminished)", "",
					[=]() { return module->mAllowSym.load(std::memory_order_relaxed); },
					[=](bool v) { module->mAllowSym.store(v, std::memory_order_relaxed); module->mForceResolve.store(true, std::memory_order_release); }
				));
			}
		));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("Reset stage beats & prob", "", [=]() {
			module->mPendingResetStages.store(true, std::memory_order_release);
		}));

		menu->addChild(new MenuSeparator);
		vsworld::appendGlobalPanelThemeMenu(menu);
	}
};

} // namespace

Model* modelXLimitChordScales = createModel<XLimitChordScales, XLimitChordScalesWidget>("XLimitChordScales");
