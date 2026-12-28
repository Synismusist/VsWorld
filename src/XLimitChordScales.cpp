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
		PARAMS_LEN
	};
	enum InputId {
		CLK_INPUT = 0,
		RST_INPUT,
		MELODY_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		CHORD_OUTPUT = 0,
		MELODY_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		LIGHTS_LEN = 0
	};

	// Editable progression state
	std::array<ProgressionStep, CS_MAX_STEPS> mProg{};
	SolvedProgression mSolved{};

	// Scale family filter toggles (persisted in JSON)
	std::atomic<bool> mAllowMelMin{true};
	std::atomic<bool> mAllowHarmMin{true};
	std::atomic<bool> mAllowSym{false};

	// Playback & edit state
	std::atomic<int> mPlayStep{0};
	std::atomic<int> mEditStep{0};
	std::atomic<bool> mForceResolve{true};
	std::atomic<bool> mSyncKnobsFromStep{false};

	int mLastEditStep = -1;
	int mLastRootKnob = -1;
	int mLastChordKnob = -1;
	int mLastLength = -1;
	int mLastTuning = -1;
	int mLastTenneyMetric = -1;
	float mLastColor = -999.f;
	bool mLastLoop = true;
	bool mLastVoiceLead = true;
	bool mLastAllowMelMin = true;
	bool mLastAllowHarmMin = true;
	bool mLastAllowSym = false;

	dsp::SchmittTrigger mClkTrigger;
	dsp::SchmittTrigger mRstTrigger;
	dsp::ClockDivider mCtrlDivider;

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
	int mPendingPinStep = -1;
	char mPendingPinName[32]{};
	std::atomic<int> mUiActiveMelScaleIdx{-1};
	std::atomic<float> mUiActiveMelOct{-1.f};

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

		configSwitch(REC_PARAM, 0.f, 1.f, 0.f, "Live Chord Step Capture (Rec In + Gate)", {"Off", "Armed"});
		configSwitch(LOOP_PARAM, 0.f, 1.f, 1.f, "Circular Loop Viterbi Pathfinding", {"Open", "Loop"});

		configSwitch(TUNING_PARAM, 0.f, static_cast<float>(NUM_TUNING_SYSTEMS - 1), static_cast<float>(TUNING_5LIM),
			"Tuning System",
			{"12-TET (Classic)", "5-Limit JI", "7-Limit JI", "11-Limit JI", "13-Limit JI", "Bohlen-Pierce (3:1)", "Free X-Limit (Tenney)"});

		configSwitch(TENNEY_METRIC_PARAM, 0.f, 8.f, 0.f, "Tenney Harmonic Metric",
			{"Octave 2:1", "Full Tenney", "Tritave 3:1", "5:1-Equiv", "7:1-Equiv", "11:1-Equiv", "13:1-Equiv", "17:1-Equiv", "19:1-Equiv"});

		configSwitch(QUANT_PARAM, 0.f, static_cast<float>(NUM_QUANT_MODES - 1), static_cast<float>(QUANT_NEAREST),
			"Melody Quantizer Mode",
			{"Nearest Scale Pitch", "Scale-Degree Mapping", "Chord Tones Only", "No Avoid Notes"});

		configParam(COLOR_PARAM, 0.f, 1.f, 0.15f, "Harmonic Color Bias", "%", 0.f, 100.f);
		configSwitch(VOICE_LEAD_PARAM, 0.f, 1.f, 1.f, "Smooth Chord Voice Leading", {"Root Position", "Voice-Led"});

		configInput(CLK_INPUT, "Clock (advances progression step)");
		configInput(RST_INPUT, "Reset (returns to step 1)");
		configInput(MELODY_INPUT, "Melody V/Oct (polyphonic, quantized to active chord-scale)");

		configOutput(CHORD_OUTPUT, "Voice-Led Chord V/Oct (polyphonic)");
		configOutput(MELODY_OUTPUT, "Quantized Melody V/Oct (polyphonic)");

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
			mProg[i].customRecorded = false;
		}
		if (setParams) {
			params[LENGTH_PARAM].setValue(static_cast<float>(pr.length));
			params[TUNING_PARAM].setValue(static_cast<float>(pr.tuning));
			params[TENNEY_METRIC_PARAM].setValue(pr.tuning == TUNING_BP ? 2.f : 0.f);
			params[STEP_PARAM].setValue(1.f);
			params[ROOT_PARAM].setValue(static_cast<float>(mProg[0].rootIdx));
			params[CHORD_PARAM].setValue(static_cast<float>(mProg[0].quality));
		}
		mPlayStep.store(0, std::memory_order_relaxed);
		mEditStep.store(0, std::memory_order_relaxed);
		mLastEditStep = 0;
		mLastRootKnob = mProg[0].rootIdx;
		mLastChordKnob = mProg[0].quality;
		mForceResolve.store(true, std::memory_order_release);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		mAllowMelMin.store(true, std::memory_order_relaxed);
		mAllowHarmMin.store(true, std::memory_order_relaxed);
		mAllowSym.store(false, std::memory_order_relaxed);
		loadFactoryPreset(0, true);
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "allowMelMin", json_boolean(mAllowMelMin.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "allowHarmMin", json_boolean(mAllowHarmMin.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "allowSym", json_boolean(mAllowSym.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "playStep", json_integer(mPlayStep.load(std::memory_order_relaxed)));

		json_t* stepsJ = json_array();
		for (int i = 0; i < CS_MAX_STEPS; i++) {
			json_t* sJ = json_object();
			json_object_set_new(sJ, "root", json_integer(mProg[i].rootIdx));
			json_object_set_new(sJ, "qual", json_integer(mProg[i].quality));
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
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (!rootJ) return;
		if (json_t* j = json_object_get(rootJ, "allowMelMin")) mAllowMelMin.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "allowHarmMin")) mAllowHarmMin.store(json_boolean_value(j), std::memory_order_relaxed);
		if (json_t* j = json_object_get(rootJ, "allowSym")) mAllowSym.store(json_boolean_value(j), std::memory_order_relaxed);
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
				if (json_t* cJ = json_object_get(sJ, "custom")) mProg[i].customRecorded = json_boolean_value(cJ);
				mProg[i].pinnedScale[0] = '\0';
				if (json_t* pJ = json_object_get(sJ, "pinnedScale")) {
					if (const char* ps = json_string_value(pJ)) {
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
						if (json_t* v = json_object_get(nJ, "pc")) p.pc12 = clamp(static_cast<int>(json_integer_value(v)), 0, 11);
						mProg[i].customNotes[mProg[i].customCount++] = p;
					}
				}
			}
		}
		mSyncKnobsFromStep.store(true, std::memory_order_release);
		mForceResolve.store(true, std::memory_order_release);
	}

	// Snap a recorded voltage onto the closest low-Tenney JI pitch inside the active tuning/equave
	JiPitch snapVoltageToJiPitch(float volt, int tuning, int tenneyMetric) {
		const float eqOct = equaveOctFor(tuning, tenneyMetric);
		const float wOct = wrapOct(volt, eqOct);
		if (tuning == TUNING_12TET) {
			int pc = (static_cast<int>(std::round(wOct * 12.f)) % 12 + 12) % 12;
			return makeJiPitch(ROOT12_NUM[pc], ROOT12_DEN[pc], 2, true, pc);
		}
		if (tuning == TUNING_BP) {
			int bestIdx = 0;
			float bestD = 1e9f;
			for (int i = 0; i < 13; i++) {
				JiPitch p = makeJiPitch(BP13_NUM[i], BP13_DEN[i], 3, false);
				float d = circularOctDist(p.oct, wOct, eqOct);
				if (d < bestD) { bestD = d; bestIdx = i; }
			}
			return makeJiPitch(BP13_NUM[bestIdx], BP13_DEN[bestIdx], 3, false);
		}
		// Search a clean 13-limit / 7-limit / 5-limit rational table by pitch proximity + Tenney simplicity
		struct CandRatio { int n; int d; int minT; };
		static const CandRatio ratios[] = {
			{1,1,0}, {16,15,0}, {9,8,0}, {6,5,0}, {5,4,0}, {4,3,0}, {45,32,0}, {3,2,0}, {8,5,0}, {5,3,0}, {9,5,0}, {15,8,0},
			{10,9,0}, {16,9,0}, {64,45,0},
			{8,7,TUNING_7LIM}, {7,6,TUNING_7LIM}, {7,5,TUNING_7LIM}, {10,7,TUNING_7LIM}, {7,4,TUNING_7LIM},
			{12,11,TUNING_11LIM}, {11,9,TUNING_11LIM}, {11,8,TUNING_11LIM}, {16,11,TUNING_11LIM}, {18,11,TUNING_11LIM}, {11,6,TUNING_11LIM},
			{13,12,TUNING_13LIM}, {13,10,TUNING_13LIM}, {13,8,TUNING_13LIM}, {16,13,TUNING_13LIM}
		};
		JiPitch bestP = makeJiPitch(1, 1, 2, false);
		float bestScore = 1e9f;
		for (const auto& r : ratios) {
			if (tuning < r.minT && tuning != TUNING_FREE_XLIM) continue;
			JiPitch p = makeJiPitch(r.n, r.d, 2, false);
			float dOct = circularOctDist(p.oct, wOct, eqOct);
			float score = dOct * 120.f + 0.04f * tenneyHeightRatio(p.num, p.den, tenneyMetric);
			if (score < bestScore) {
				bestScore = score;
				bestP = p;
			}
		}
		return bestP;
	}

	void publishExpanders(
		int tuning,
		int tenneyMetric,
		const SolvedStep& ss,
		int melChannels,
		const std::array<float, PORT_MAX_CHANNELS>& melOut,
		bool melGateConn,
		uint16_t melActiveMask
	) {
		if (tuning != mLastExpTuning || tenneyMetric != mLastExpMetric) {
			mExpScaleVersion++;
			mLastExpTuning = tuning;
			mLastExpMetric = tenneyMetric;
		}
		std::array<int, EXPANDER_NUM_GENERATORS> h{}, s{}, lb{}, ub{};
		fillExpanderLatticeForTuning(tuning, tenneyMetric, h, s, lb, ub);

		auto fillMsg = [&](AutotunerExpanderMessage* msg) {
			msg->valid = true;
			msg->sourceType = 1; // X-Limit Chord Scales
			msg->scaleVersion = mExpScaleVersion;
			msg->tenneyMetric = (tuning == TUNING_BP) ? 2 : tenneyMetric;
			msg->rootVoltage = ss.rootOct;
			msg->gateConnected = false;
			msg->activeMask = static_cast<uint16_t>((1u << std::max(1, ss.chordCount)) - 1u);
			msg->voutChannels = clamp(ss.chordCount, 1, PORT_MAX_CHANNELS);
			for (int i = 0; i < msg->voutChannels; i++) {
				msg->vout[i] = ss.voicedVolts[i];
			}
			msg->hasMelody = true;
			msg->melodyChannels = clamp(melChannels, 1, PORT_MAX_CHANNELS);
			for (int i = 0; i < msg->melodyChannels; i++) {
				msg->melodyVout[i] = melOut[i];
			}
			msg->melodyGateConnected = melGateConn;
			msg->melodyActiveMask = melActiveMask;
			msg->h = h;
			msg->s = s;
			msg->lb = lb;
			msg->ub = ub;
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

	void process(const ProcessArgs& args) override {
		const bool ctrlTick = mCtrlDivider.process();

		const int len = clamp(static_cast<int>(std::round(params[LENGTH_PARAM].getValue())), 1, CS_MAX_STEPS);
		const int tuning = clamp(static_cast<int>(std::round(params[TUNING_PARAM].getValue())), 0, NUM_TUNING_SYSTEMS - 1);
		if (mLastTuning >= 0 && tuning != mLastTuning) {
			// Automatically match the Tenney metric equave to the selected Tuning System
			params[TENNEY_METRIC_PARAM].setValue((tuning == TUNING_BP) ? 2.f : 0.f);
		}
		const int tenneyMetric = (tuning == TUNING_BP)
			? 2
			: clamp(static_cast<int>(std::round(params[TENNEY_METRIC_PARAM].getValue())), 0, 8);
		const int quantMode = clamp(static_cast<int>(std::round(params[QUANT_PARAM].getValue())), 0, NUM_QUANT_MODES - 1);
		const float colorBias = params[COLOR_PARAM].getValue();
		const bool loopMode = (params[LOOP_PARAM].getValue() >= 0.5f);
		const bool voiceLead = (params[VOICE_LEAD_PARAM].getValue() >= 0.5f);

		if (ctrlTick) {
			// Apply any pending UI scale-pill pin toggle without blocking audio thread
			if (mHasPendingPin.load(std::memory_order_acquire)) {
				std::unique_lock<std::mutex> lock(mUiMutex, std::try_to_lock);
				if (lock.owns_lock()) {
					if (mPendingPinStep >= 0 && mPendingPinStep < CS_MAX_STEPS) {
						auto& dst = mProg[mPendingPinStep].pinnedScale;
						if (mPendingPinName[0] != '\0' && std::strcmp(dst, mPendingPinName) == 0) {
							dst[0] = '\0'; // clicking already-pinned pill unpins back to automatic Viterbi
						}
						else {
							std::snprintf(dst, sizeof(dst), "%s", mPendingPinName);
						}
						mForceResolve.store(true, std::memory_order_release);
					}
					mHasPendingPin.store(false, std::memory_order_release);
				}
			}

			// Sync Step / Root / Chord editing knobs cleanly without overwriting when switching steps
			int editStep = clamp(static_cast<int>(std::round(params[STEP_PARAM].getValue())) - 1, 0, len - 1);
			mEditStep.store(editStep, std::memory_order_relaxed);

			const int maxRoot = (tuning == TUNING_BP) ? 12 : 11;
			const int rootKnob = clamp(static_cast<int>(std::round(params[ROOT_PARAM].getValue())), 0, maxRoot);
			const int chordKnob = clamp(static_cast<int>(std::round(params[CHORD_PARAM].getValue())), 0, NUM_CHORD_QUALITIES - 1);

			if (editStep != mLastEditStep || mSyncKnobsFromStep.exchange(false, std::memory_order_acq_rel)) {
				const int r = clamp(mProg[editStep].rootIdx, 0, maxRoot);
				const int q = clamp(mProg[editStep].quality, 0, NUM_CHORD_QUALITIES - 1);
				params[ROOT_PARAM].setValue(static_cast<float>(r));
				params[CHORD_PARAM].setValue(static_cast<float>(q));
				mLastEditStep = editStep;
				mLastRootKnob = r;
				mLastChordKnob = q;
				// Instant audition when no Clock is patched: editing a step lets you hear it immediately!
				if (!inputs[CLK_INPUT].isConnected()) {
					mPlayStep.store(editStep, std::memory_order_relaxed);
				}
			}
			else if (rootKnob != mLastRootKnob || chordKnob != mLastChordKnob) {
				mProg[editStep].rootIdx = rootKnob;
				mProg[editStep].quality = chordKnob;
				mProg[editStep].customRecorded = false;
				mProg[editStep].pinnedScale[0] = '\0';
				mLastRootKnob = rootKnob;
				mLastChordKnob = chordKnob;
				mForceResolve.store(true, std::memory_order_release);
			}

			// Re-solve Viterbi shortest-path graph whenever any progression/tuning/solver parameter changed
			const bool allowMel = mAllowMelMin.load(std::memory_order_relaxed);
			const bool allowHarm = mAllowHarmMin.load(std::memory_order_relaxed);
			const bool allowSym = mAllowSym.load(std::memory_order_relaxed);

			const bool needResolve = mForceResolve.exchange(false, std::memory_order_acq_rel)
				|| (len != mLastLength)
				|| (tuning != mLastTuning)
				|| (tenneyMetric != mLastTenneyMetric)
				|| (std::fabs(colorBias - mLastColor) > 1e-3f)
				|| (loopMode != mLastLoop)
				|| (voiceLead != mLastVoiceLead)
				|| (allowMel != mLastAllowMelMin)
				|| (allowHarm != mLastAllowHarmMin)
				|| (allowSym != mLastAllowSym);

			if (needResolve) {
				solveChordScaleProgression(
					mProg, len, tuning, tenneyMetric, colorBias, loopMode, voiceLead,
					allowMel, allowHarm, allowSym, mSolved
				);
				mLastLength = len;
				mLastTuning = tuning;
				mLastTenneyMetric = tenneyMetric;
				mLastColor = colorBias;
				mLastLoop = loopMode;
				mLastVoiceLead = voiceLead;
				mLastAllowMelMin = allowMel;
				mLastAllowHarmMin = allowHarm;
				mLastAllowSym = allowSym;
				mSolveSerial++;
				mUiSnapshotDirty = true;
			}

			// Non-blocking try_lock snapshot publish so audio thread never stalls on UI drawing
			if (mUiSnapshotDirty) {
				std::unique_lock<std::mutex> lock(mUiMutex, std::try_to_lock);
				if (lock.owns_lock()) {
					mUiSolved = mSolved;
					mUiSnapshotDirty = false;
					mUiVersion.fetch_add(1, std::memory_order_release);
				}
			}
		}

		// Step transport (Reset or Clock; when Clock disconnected, follow Edit Step for instant audition)
		int playStep = clamp(mPlayStep.load(std::memory_order_relaxed), 0, len - 1);
		bool stepChanged = false;

		if (inputs[RST_INPUT].isConnected() && mRstTrigger.process(rescale(inputs[RST_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			if (playStep != 0) stepChanged = true;
			playStep = 0;
		}
		else if (inputs[CLK_INPUT].isConnected() && mClkTrigger.process(rescale(inputs[CLK_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f))) {
			playStep = (playStep + 1) % len;
			stepChanged = true;
		}
		mPlayStep.store(playStep, std::memory_order_relaxed);

		const auto& ss = mSolved.steps[clamp(playStep, 0, std::max(0, mSolved.length - 1))];
		const auto& activeScale = ss.cands[clamp(ss.chosenIdx, 0, std::max(0, ss.candCount - 1))];

		// 1. Chord Out (polyphonic voice-led V/Oct)
		const int chordCh = clamp(ss.chordCount, 1, CS_MAX_CHORD_NOTES);
		outputs[CHORD_OUTPUT].setChannels(chordCh);
		for (int i = 0; i < chordCh; i++) {
			outputs[CHORD_OUTPUT].setVoltage(ss.voicedVolts[i], i);
		}

		// 2. Melody Out (polyphonic chord-scale quantizer with per-channel steady-voltage cache)
		const bool melConnected = inputs[MELODY_INPUT].isConnected();
		const int melCh = melConnected ? std::max(1, inputs[MELODY_INPUT].getChannels()) : 1;
		outputs[MELODY_OUTPUT].setChannels(melCh);

		if (playStep != mCachedQuantPlayStep || quantMode != mCachedQuantMode || mSolveSerial != mCachedQuantSolve) {
			mCachedMelValid.fill(false);
			mCachedQuantPlayStep = playStep;
			mCachedQuantMode = quantMode;
			mCachedQuantSolve = mSolveSerial;
		}

		std::array<float, PORT_MAX_CHANNELS> melOut{};
		int firstMelScaleIdx = -1;
		float firstMelOct = -1.f;
		bool melChanged = (melCh != mLastPubMelCh);

		for (int c = 0; c < melCh; c++) {
			const float vin = melConnected ? inputs[MELODY_INPUT].getVoltage(c) : ss.rootOct;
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
			outputs[MELODY_OUTPUT].setVoltage(qv, c);
			if (!melChanged && std::fabs(qv - mLastPubMelOut[c]) > 1e-5f) {
				melChanged = true;
			}
			if (c == 0 && melConnected) {
				firstMelScaleIdx = sIdx;
				firstMelOct = wrapOct(qv, mSolved.equaveOct);
			}
		}
		if (ctrlTick) {
			mUiActiveMelScaleIdx.store(firstMelScaleIdx, std::memory_order_relaxed);
			mUiActiveMelOct.store(firstMelOct, std::memory_order_relaxed);
		}

		// 3. Publish Expander messages on both sides for X-Limit Monzo VCO (0-sample latency on melody/step changes!)
		if (ctrlTick || stepChanged || melChanged) {
			publishExpanders(tuning, tenneyMetric, ss, melCh, melOut, false, 0xFFFFu);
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
	// Copy root prefix (up to first space) and compact the mode name
	const char* sp = std::strchr(fullName, ' ');
	if (!sp) {
		std::snprintf(out, outSz, "%.8s", fullName);
		return;
	}
	std::string root(fullName, static_cast<size_t>(sp - fullName));
	std::string mode(sp + 1);
	if (mode == "IONIAN") mode = "ION";
	else if (mode == "DORIAN") mode = "DOR";
	else if (mode == "PHRYGIAN") mode = "PHRYG";
	else if (mode == "LYDIAN") mode = "LYD";
	else if (mode == "MIXOLYDIAN") mode = "MIXO";
	else if (mode == "AEOLIAN") mode = "AEOL";
	else if (mode == "LOCRIAN") mode = "LOC";
	else if (mode == "ALTERED") mode = "ALT";
	else if (mode == "PHRYG DOM") mode = "PHR D";
	else if (mode == "MEL MIN") mode = "MELm";
	else if (mode == "HARM MIN") mode = "HRMm";
	else if (mode == "DORIAN b2") mode = "DORb2";
	else if (mode == "DORIAN #4") mode = "DOR#4";
	else if (mode == "LYD AUG") mode = "LYD#5";
	else if (mode == "LYD DOM") mode = "LYDb7";
	else if (mode == "MIXO b6") mode = "MXb6";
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
	int mEditStep = 0;
	int mActiveMelIdx = -1;

	void draw(const DrawArgs& args) override {
		const float w = box.size.x;
		const float h = box.size.y;
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));

		const int L = std::max(1, std::min(mSolved.length, CS_MAX_STEPS));
		const bool showLoop = mSolved.loopMode && (L >= 2);
		const float padX = mm2px(showLoop ? 5.2f : 3.6f);
		const float topY = mm2px(9.0f);
		const float hudLineY = h - mm2px(7.0f);
		const float botY = showLoop ? (h - mm2px(12.0f)) : (h - mm2px(8.0f));
		const float plotW = w - 2.f * padX;
		const float plotH = botY - topY;
		const float colW = plotW / static_cast<float>(L);

		const bool drawPills = (L <= 10);
		const bool compactLbl = (L > 5);
		const float pillW = drawPills ? std::min(mm2px(26.0f), colW * 0.74f) : mm2px(3.2f);
		const float pillH = mm2px(L <= 6 ? 5.6f : 4.8f);

		// Subtle active & edit column highlights
		for (int t = 0; t < L; t++) {
			const float cx = padX + (static_cast<float>(t) + 0.5f) * colW;
			const float colBoxW = std::min(colW * 0.90f, pillW + mm2px(4.5f));
			if (t == mPlayStep) {
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, cx - colBoxW * 0.5f, mm2px(1.8f), colBoxW, botY - mm2px(2.0f), mm2px(1.2f));
				nvgFillColor(args.vg, mIsDark ? nvgRGBA(255, 175, 45, 24) : nvgRGBA(90, 190, 255, 30));
				nvgFill(args.vg);
			}
			if (t == mEditStep) {
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, cx - colBoxW * 0.5f, mm2px(1.8f), colBoxW, botY - mm2px(2.0f), mm2px(1.2f));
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
				nodePos[t][k] = Vec(cx, topY + mm2px(3.5f) + frac * (plotH - mm2px(7.0f)));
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

			// Soft outer bloom + crisp luminous return path
			traceWrapPath();
			nvgStrokeColor(args.vg, nvgRGBA(wrapCol.r * 255, wrapCol.g * 255, wrapCol.b * 255, 48));
			nvgStrokeWidth(args.vg, 3.8f);
			nvgStroke(args.vg);

			traceWrapPath();
			nvgStrokeColor(args.vg, wrapCol);
			nvgStrokeWidth(args.vg, 1.45f);
			nvgStroke(args.vg);

			// Crisp arrowhead entering Step 1's winning pill
			const float ahW = mm2px(1.55f);
			const float ahH = mm2px(1.05f);
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, xStart - mm2px(0.25f), yStart);
			nvgLineTo(args.vg, xStart - mm2px(0.25f) - ahW, yStart - ahH);
			nvgLineTo(args.vg, xStart - mm2px(0.25f) - ahW, yStart + ahH);
			nvgClosePath(args.vg);
			nvgFillColor(args.vg, wrapCol);
			nvgFill(args.vg);

			// Centered wrap-around Δ badge + subtle leftward return chevrons on the bottom loop rail
			if (font) {
				const float bx = w * 0.5f;
				const float by = loopY;
				const float chevOff = mm2px(3.2f);
				const float ch = mm2px(0.85f);
				// Small directional chevron pointing left on either side of the loop badge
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

		// 3. Scale Name Pills (for L <= 10) or Crisp Nodes (for L = 11..16)
		for (int t = 0; t < L; t++) {
			const auto& ss = mSolved.steps[t];
			for (int k = 0; k < visCount[t]; k++) {
				const bool isWin = (k == winVisIdx[t]);
				const bool isPlayWin = isWin && (t == mPlayStep);
				const Vec pt = nodePos[t][k];
				const auto& cand = ss.cands[visCandIdx[t][k]];

				if (drawPills) {
					const float rx = mm2px(1.15f);
					const float x0 = pt.x - pillW * 0.5f;
					const float y0 = pt.y - pillH * 0.5f;

					if (isWin) {
						nvgBeginPath(args.vg);
						nvgRoundedRect(args.vg, x0 - 1.5f, y0 - 1.5f, pillW + 3.f, pillH + 3.f, rx + 1.f);
						nvgFillColor(args.vg, isPlayWin ? nvgRGBA(255, 195, 60, 46) : nvgRGBA(105, 250, 185, 36));
						nvgFill(args.vg);
					}

					nvgBeginPath(args.vg);
					nvgRoundedRect(args.vg, x0, y0, pillW, pillH, rx);
					if (isPlayWin) {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(58, 36, 12, 240) : nvgRGBA(30, 48, 66, 240));
					}
					else if (isWin) {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(16, 46, 42, 238) : nvgRGBA(18, 44, 52, 238));
					}
					else {
						nvgFillColor(args.vg, mIsDark ? nvgRGBA(20, 8, 36, 215) : nvgRGBA(18, 24, 36, 215));
					}
					nvgFill(args.vg);

					const bool isPinnedWin = isWin && (ss.pinnedIdx >= 0) && (visCandIdx[t][k] == ss.pinnedIdx);
					nvgStrokeColor(args.vg, isPinnedWin
						? nvgRGBA(120, 225, 255, 255)
						: (isPlayWin
							? nvgRGBA(255, 208, 82, 248)
							: (isWin ? nvgRGBA(115, 250, 195, 235)
								: (mIsDark ? nvgRGBA(175, 110, 240, 110) : nvgRGBA(145, 185, 235, 110)))));
					nvgStrokeWidth(args.vg, isPinnedWin ? 1.55f : (isWin ? 1.25f : 0.75f));
					nvgStroke(args.vg);

					// Subtle cyan diamond pin indicator on the left side of a manually pinned scale pill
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
						nvgFillColor(args.vg, isPlayWin
							? nvgRGBA(255, 232, 150, 255)
							: (isWin ? nvgRGBA(175, 255, 222, 250)
								: (mIsDark ? nvgRGBA(205, 175, 240, 165) : nvgRGBA(185, 210, 240, 165))));
						nvgText(args.vg, pt.x, pt.y + 0.4f, lbl, nullptr);
					}
				}
				else {
					const float rad = mm2px(isPlayWin ? 1.7f : (isWin ? 1.25f : 0.75f));
					if (isWin) {
						nvgBeginPath(args.vg);
						nvgCircle(args.vg, pt.x, pt.y, rad * 1.9f);
						nvgFillColor(args.vg, isPlayWin ? nvgRGBA(255, 190, 55, 72) : nvgRGBA(135, 250, 200, 50));
						nvgFill(args.vg);
					}
					nvgBeginPath(args.vg);
					nvgCircle(args.vg, pt.x, pt.y, rad);
					nvgFillColor(args.vg, isPlayWin ? nvgRGBA(255, 210, 90, 255)
						: (isWin ? nvgRGBA(135, 255, 205, 245) : nvgRGBA(190, 140, 245, 130)));
					nvgFill(args.vg);
				}
			}
		}

		// 4. Chord labels along the top + Rich Bottom HUD Strip (Active Scale + Notes + Δ / Tenney HD)
		if (font) {
			nvgFontFaceId(args.vg, font->handle);
			const float lblSz = (L <= 6) ? 9.6f : (L <= 10 ? 8.0f : 6.6f);
			nvgFontSize(args.vg, lblSz);
			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
			for (int t = 0; t < L; t++) {
				const float cx = padX + (static_cast<float>(t) + 0.5f) * colW;
				nvgFillColor(args.vg, (t == mPlayStep)
					? nvgRGBA(255, 220, 112, 255)
					: (t == mEditStep ? nvgRGBA(232, 190, 255, 248) : nvgRGBA(198, 178, 228, 185)));
				nvgText(args.vg, cx, mm2px(2.4f), mSolved.steps[t].chordLabel, nullptr);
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
			const auto& activeScale = activeStep.cands[clamp(activeStep.chosenIdx, 0, std::max(0, activeStep.candCount - 1))];

			nvgFontSize(args.vg, 8.2f);
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
			nvgFillColor(args.vg, nvgRGBA(135, 255, 205, 248));
			char leftHud[96];
			std::snprintf(leftHud, sizeof(leftHud), "STEP %d/%d  %s -> %s (%s)",
				ps + 1, L, activeStep.chordLabel, activeScale.name, activeScale.parentName);
			nvgText(args.vg, mm2px(3.6f), h - mm2px(1.8f), leftHud, nullptr);

			// Center-right: live scale tones (highlight chord tones / active melody tone)
			const bool isBp = (mSolved.tuning == TUNING_BP);
			const float noteStartX = w * 0.56f;
			float nx = noteStartX;
			nvgFontSize(args.vg, 7.8f);
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
			for (int i = 0; i < activeScale.noteCount && nx < w - mm2px(32.f); i++) {
				const bool isChord = ((activeScale.chordMask >> i) & 1u) != 0u;
				const bool isChanged = ((activeStep.changedNoteMask >> i) & 1u) != 0u;
				const bool isMel = (i == mActiveMelIdx);
				const char* nName = isBp
					? BP13_NAMES[clamp(activeScale.notes[i].pc12, 0, 12)]
					: ROOT12_NAMES[clamp(activeScale.notes[i].pc12, 0, 11)];
				if (isMel) nvgFillColor(args.vg, nvgRGBA(255, 255, 255, 255));
				else if (isChanged) nvgFillColor(args.vg, nvgRGBA(255, 115, 185, 248));
				else if (isChord) nvgFillColor(args.vg, nvgRGBA(255, 212, 95, 248));
				else nvgFillColor(args.vg, mIsDark ? nvgRGBA(190, 165, 230, 175) : nvgRGBA(175, 205, 235, 175));
				nx = nvgText(args.vg, nx, h - mm2px(1.8f), nName, nullptr) + mm2px(1.6f);
			}

			nvgFontSize(args.vg, 8.0f);
			nvgTextAlign(args.vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BOTTOM);
			nvgFillColor(args.vg, mIsDark ? nvgRGBA(225, 195, 255, 220) : nvgRGBA(205, 225, 250, 220));
			char rightHud[32];
			std::snprintf(rightHud, sizeof(rightHud), "d=%d  HD=%.1f", mSolved.totalChangedNotes, mSolved.totalTenneyCost);
			nvgText(args.vg, w - mm2px(3.6f), h - mm2px(1.8f), rightHud, nullptr);
		}
	}
};

struct ChordGraphDisplay : Widget {
	XLimitChordScales* mModule = nullptr;
	FramebufferWidget* mBezelFb = nullptr;
	ChordGraphBezel* mBezel = nullptr;
	OledLightFramebuffer* mContentFb = nullptr;
	ChordGraphContent* mContent = nullptr;

	bool mInit = false;
	bool mLastDark = true;
	uint64_t mLastVer = 0;
	int mLastPlay = -1;
	int mLastEdit = -1;
	int mLastMelIdx = -2;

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

		// Populate nice preview graph for Module Browser
		std::array<ProgressionStep, CS_MAX_STEPS> previewProg{};
		const auto& pr = getFactoryProgressions()[0];
		for (int i = 0; i < pr.length; i++) {
			previewProg[i].rootIdx = pr.roots[i];
			previewProg[i].quality = pr.quals[i];
		}
		solveChordScaleProgression(previewProg, pr.length, pr.tuning, 0, 0.15f, true, true, true, true, false, mContent->mSolved);
	}

	void setModule(XLimitChordScales* mod) {
		mModule = mod;
		mInit = false;
		mBezelFb->setDirty();
		mContentFb->setDirty();
	}

	void onButton(const event::Button& e) override {
		if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			const auto& solved = mContent->mSolved;
			const int L = std::max(1, std::min(solved.length, CS_MAX_STEPS));
			const bool showLoop = solved.loopMode && (L >= 2);
			const float padX = mm2px(showLoop ? 5.2f : 3.6f);
			const float topY = mm2px(9.0f);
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

					// Direct scale-pill hit test: clicking a candidate pill pins/unpins that scale for Viterbi!
					const auto& ss = solved.steps[col];
					static constexpr int MAX_VIS = 6;
					const int kCnt = std::min(ss.candCount, MAX_VIS);
					const bool drawPills = (L <= 10);
					const float pillW = drawPills ? std::min(mm2px(26.0f), colW * 0.74f) : mm2px(4.8f);
					const float pillH = mm2px(L <= 6 ? 5.6f : 4.8f);
					const float cx = padX + (static_cast<float>(col) + 0.5f) * colW;

					if (kCnt > 0 && std::fabs(e.pos.x - cx) <= pillW * 0.5f + mm2px(0.6f)) {
						for (int k = 0; k < kCnt; k++) {
							const float frac = (kCnt == 1) ? 0.5f : (static_cast<float>(k) / static_cast<float>(kCnt - 1));
							const float py = topY + mm2px(3.5f) + frac * (plotH - mm2px(7.0f));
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
			const int es = mModule->mEditStep.load(std::memory_order_relaxed);
			const int melIdx = mModule->mUiActiveMelScaleIdx.load(std::memory_order_relaxed);
			if (ps != mLastPlay || es != mLastEdit || melIdx != mLastMelIdx) {
				mContent->mPlayStep = ps;
				mContent->mEditStep = es;
				mContent->mActiveMelIdx = melIdx;
				mLastPlay = ps;
				mLastEdit = es;
				mLastMelIdx = melIdx;
				dirty = true;
			}
		}

		if (dirty) {
			mContent->mIsDark = isDark;
			mContentFb->setDirty();
		}
		mLastDark = isDark;
		mInit = true;
		Widget::step();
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

		// Panoramic Full-Width Viterbi Chord-Scale Graph OLED (163.52 x 72.0 mm!)
		auto* graph = createWidget<ChordGraphDisplay>(mm2px(Vec(4.6f, 21.5f)));
		graph->setModule(module);
		addChild(graph);

		// Bottom Row: 3-jack In box, Step/Len Trimpots, Root/Chord Dropdowns, Tuning/Quantizer Dropdowns, 2-jack Out box
		addInput(createInputCentered<Port>(mm2px(Vec(12.2f, 111.5f)), module, XLimitChordScales::CLK_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(26.3f, 111.5f)), module, XLimitChordScales::RST_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(40.4f, 111.5f)), module, XLimitChordScales::MELODY_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(53.5f, 104.2f)), module, XLimitChordScales::STEP_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(53.5f, 116.5f)), module, XLimitChordScales::LENGTH_PARAM));

		addParam(createParamCentered<ChordRootDropdown>(mm2px(Vec(68.5f, 104.2f)), module, XLimitChordScales::ROOT_PARAM));

		static const char* chordShort[NUM_CHORD_QUALITIES] = {
			"MAJ7", "MIN7", "DOM7", "m7b5", "DIM7", "7b9", "7ALT", "mM7",
			"MAJ", "MIN", "SUS4", "AUG", "7-OTON", "7-UTON", "SUBMIN", "11-NEUT"
		};
		CsDrop* chordDrop = createParamCentered<CsDrop>(mm2px(Vec(68.5f, 116.5f)), module, XLimitChordScales::CHORD_PARAM);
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
		CsDrop* tunDrop = createParamCentered<CsDrop>(mm2px(Vec(93.7f, 104.2f)), module, XLimitChordScales::TUNING_PARAM);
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
		CsDrop* qDrop = createParamCentered<CsDrop>(mm2px(Vec(93.7f, 116.5f)), module, XLimitChordScales::QUANT_PARAM);
		qDrop->configure(Vec(24.0f, 6.0f), XLimitChordScales::QUANT_PARAM, NUM_QUANT_MODES,
			QUANT_NEAREST, "Melody quantizer", qShort, qMenu);
		addParam(qDrop);

		addOutput(createOutputCentered<Port>(mm2px(Vec(114.9f, 111.5f)), module, XLimitChordScales::CHORD_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(126.9f, 111.5f)), module, XLimitChordScales::MELODY_OUTPUT));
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
		vsworld::appendGlobalPanelThemeMenu(menu);
	}
};

} // namespace

Model* modelXLimitChordScales = createModel<XLimitChordScales, XLimitChordScalesWidget>("XLimitChordScales");
