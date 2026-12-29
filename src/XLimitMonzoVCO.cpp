#include "plugin.hpp"
#include "MonzoFlagshipDsp.hpp"
#include "SetharesDsp.hpp"
#include "MonzoSwarm.hpp"
#include "VsWorldExpander.hpp"
#include "VsWorldUi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace {

using namespace rack;
using namespace vsworld;

// Lightweight dynamic VCV tooltip for interactive OLED tabs & partial draw bars
struct MonzoDynamicTooltip {
	ui::Tooltip* mTip = nullptr;

	~MonzoDynamicTooltip() {
		clear();
	}

	void setText(const std::string& text) {
		if (!settings::tooltips || !APP || !APP->scene) {
			clear();
			return;
		}
		if (!mTip) {
			mTip = new ui::Tooltip;
			APP->scene->addChild(mTip);
		}
		mTip->text = text;
	}

	void clear() {
		if (mTip && APP && APP->scene) {
			APP->scene->removeChild(mTip);
			delete mTip;
		}
		mTip = nullptr;
	}
};

struct XLimitMonzoVCO : Module {
	static constexpr int NUM_GENS = EXPANDER_NUM_GENERATORS; // 8 generators, matching X-Limit JI Autotuner
	static constexpr int PARAM_CHECK_DIV = 32;
	static constexpr int ROUGH_CHECK_DIV = 256; // ~187 Hz at 48 kHz (5.3 ms)

	enum ParamId {
		// Original 34 HP params (exact indices preserved for 100% patch compatibility!)
		H0_PARAM = 0,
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

		D0_PARAM,
		D1_PARAM,
		D2_PARAM,
		D3_PARAM,
		D4_PARAM,
		D5_PARAM,
		D6_PARAM,
		D7_PARAM,

		LINK_PARAM,
		LATTICE_PARAM,
		PARTIALS_PARAM,
		SPREAD_PARAM,

		PITCH_PARAM,
		FINE_PARAM,
		TILT_PARAM,
		TENNEY_BIAS_PARAM,

		DEROUGH_PARAM,
		FM_DEPTH_PARAM,
		PARTIALS_CV_PARAM,
		SPREAD_CV_PARAM,
		TILT_CV_PARAM,
		TENNEY_CV_PARAM,

		// 50 HP Flagship Spectral Sculpt & Space params (appended)
		FORMANT_MODE_PARAM,
		FORMANT_FREQ_PARAM,
		FORMANT_RESO_PARAM,
		FORMANT_KEYTRK_PARAM,
		STRETCH_PARAM,
		PRIME_COLOR_PARAM,
		WIDTH_PARAM,
		DRIFT_PARAM,
		PHASE_MODE_PARAM,
		DECAY_PARAM,
		DAMP_PARAM,
		SUB_PARAM,
		MORPH_PARAM,
		STORE_A_PARAM,
		STORE_B_PARAM,
		CLEAR_EDIT_PARAM,
		FORMANT_CV_PARAM,
		STRETCH_CV_PARAM,
		PRIME_CV_PARAM,
		WIDTH_CV_PARAM,
		DECAY_CV_PARAM,
		MORPH_CV_PARAM,
		FM_MODE_PARAM,
		FOLD_PARAM,
		FOLD_CV_PARAM,
		ATTACK_PARAM,
		BREATH_PARAM,
		RESO_CV_PARAM,
		DRIFT_CV_PARAM,
		ATTACK_CV_PARAM,
		BREATH_CV_PARAM,
		DAMP_CV_PARAM,
		SUB_CV_PARAM,

		// Supersaw swarm (appended)
		SUPER_PARAM,
		SUPER_CV_PARAM,
		VOICES_PARAM,
		VOICES_CV_PARAM,
		DETUNE_PARAM,
		DETUNE_CV_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		// Original 34 HP inputs (preserved)
		VOCT_INPUT = 0,
		TILT_CV_INPUT,
		SPREAD_CV_INPUT,
		GATE_INPUT,
		SYNC_INPUT,
		FM_INPUT,
		PARTIALS_CV_INPUT,
		TENNEY_CV_INPUT,
		DEROUGH_CV_INPUT,

		// Flagship CV inputs (appended)
		FORMANT_CV_INPUT,
		STRETCH_CV_INPUT,
		PRIME_CV_INPUT,
		WIDTH_CV_INPUT,
		DECAY_CV_INPUT,
		MORPH_CV_INPUT,
		FOLD_CV_INPUT,
		RESO_CV_INPUT,
		DRIFT_CV_INPUT,
		ATTACK_CV_INPUT,
		BREATH_CV_INPUT,
		DAMP_CV_INPUT,
		SUB_CV_INPUT,
		SUPER_CV_INPUT,
		VOICES_CV_INPUT,
		DETUNE_CV_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		// Original outputs preserved (POLY_OUTPUT = Poly L, MIX_OUTPUT = Mix L)
		POLY_OUTPUT = 0,
		MIX_OUTPUT,
		// Stereo right channels + clean equave Sub output (appended)
		POLY_R_OUTPUT,
		MIX_R_OUTPUT,
		SUB_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		LINK_LIGHT = 0,
		DEROUGH_LIGHT,
		KEYTRK_LIGHT,
		STORE_A_LIGHT,
		STORE_B_LIGHT,
		LIGHTS_LEN
	};

	enum LatticeMode {
		LATTICE_OVERTONE = 0,
		LATTICE_SUBHARMONIC = 1,
		LATTICE_FULL = 2,
		NUM_LATTICE_MODES = 3
	};

	struct GenDim {
		double log2Val;
		float unitTenney;
		int lb;
		int ub;
		PrimeSignature sig;
	};

	struct PartialCand {
		double log2Ratio;
		double ratio;
		float tenney;
		PrimeSignature sig;
	};

	struct TimbreSnapshot {
		float tilt = 0.95f;
		float tenneyBias = 0.5f;
		int formantMode = FORMANT_OFF;
		float formantFreq = 0.45f;
		float formantReso = 0.45f;
		float stretch = 0.f;
		float primeColor = 0.f;
		float width = 0.35f;
		float drift = 0.f;
		float damp = 0.5f;
		float sub = 0.f;
		float fold = 0.f;
		float attack = 0.f;
		float breath = 0.f;
		float superAmt = 0.f;
		float superVoices = 7.f;
		float superCents = 10.f;
		std::array<float, MAX_PARTIALS> userGain{};

		TimbreSnapshot() {
			userGain.fill(1.f);
		}
	};

	int mNumPartials = 16;

	std::array<float, MAX_PARTIALS> mActiveRatios{};
	std::array<float, MAX_PARTIALS> mActiveAmps{};
	std::array<float, MAX_PARTIALS> mSmoothedRatios{};
	std::array<float, MAX_PARTIALS> mSmoothedLog2Ratios{};
	std::array<float, MAX_PARTIALS> mSmoothedAmps{};
	std::array<float, MAX_PARTIALS> mActivePan{};
	std::array<float, MAX_PARTIALS> mCachedBasePanL{};
	std::array<float, MAX_PARTIALS> mCachedBasePanR{};
	std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mPartialDriftSeed{};
	std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mCachedDriftMul{};
	std::array<PrimeSignature, MAX_PARTIALS> mActiveSigs{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mPhases{};
	std::array<float, PORT_MAX_CHANNELS> mSubPhase{};
	bool mSpectrumSettled = false;
	bool mDriftCacheDirty = true;
	bool mPanCacheDirty = true;
	uint8_t mBreathTickDecim = 0;

	// Stage A/B zero-allocation scratch buffers & chosen-partial cache
	std::vector<GenDim> mScratchDims;
	std::vector<PartialCand> mScratchCands;
	std::array<PartialCand, MAX_PARTIALS> mCachedChosen{};
	std::array<uint8_t, MAX_PARTIALS> mFreqOrder{};
	int mCachedChosenCount = 0;

	// Per-channel frequency (float64!), phase-increment & stereo effective-gain cache (16-byte aligned for 4-wide SIMD)
	static constexpr double FREQ_C4_D = 261.62556530059863467785;
	float mCachedSampleTime = 0.f;
	float mDeclickCoeff = 0.9f;
	std::array<double, PORT_MAX_CHANNELS> mCachedPitchSumD{};
	std::array<float, PORT_MAX_CHANNELS> mCachedPitchSum{};
	std::array<float, PORT_MAX_CHANNELS> mLastFullRebuildPitch{};
	std::array<bool, PORT_MAX_CHANNELS> mVoicePitchDirty{};
	std::array<double, PORT_MAX_CHANNELS> mCachedFreq0D{};
	std::array<float, PORT_MAX_CHANNELS> mCachedFreq0{};
	std::array<float, PORT_MAX_CHANNELS> mCachedLog2Freq0{};
	std::array<int, PORT_MAX_CHANNELS> mCachedActiveEnd{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mCachedPhaseInc{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mCachedEffAmpL{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mCachedEffAmpR{};

	// Per-channel phase-reset Sync triggers, stereo anti-click & per-partial physical decay envelopes
	std::array<dsp::SchmittTrigger, PORT_MAX_CHANNELS> mSyncTriggers{};
	std::array<float, PORT_MAX_CHANNELS> mLastRawL{};
	std::array<float, PORT_MAX_CHANNELS> mLastRawR{};
	std::array<float, PORT_MAX_CHANNELS> mSyncDeclickL{};
	std::array<float, PORT_MAX_CHANNELS> mSyncDeclickR{};
	std::array<bool, PORT_MAX_CHANNELS> mPrevVoiceGate{};
	std::array<float, PORT_MAX_CHANNELS> mVoiceAgeSec{};
	std::array<float, PORT_MAX_CHANNELS> mVoiceRelAgeSec{};
	std::array<float, PORT_MAX_CHANNELS> mVoiceLastTrigPitch{};
	std::array<float, PORT_MAX_CHANNELS> mFbHist1{};
	std::array<float, PORT_MAX_CHANNELS> mFbHist2{};
	std::array<MonzoCoreWavefolder, PORT_MAX_CHANNELS> mFolderL{};
	std::array<MonzoCoreWavefolder, PORT_MAX_CHANNELS> mFolderR{};
	std::array<float, PORT_MAX_CHANNELS> mFoldAlpha{};
	std::array<float, PORT_MAX_CHANNELS> mCachedSubEnv{};
	std::array<float, PORT_MAX_CHANNELS> mCachedSubPhaseInc{};
	int mLastSmoothedCount = MAX_PARTIALS;
	float mLastDecay = -999.f;
	bool mPrevEnvActive = false;
	int mLastPhaseMode = PHASE_WARM;
	float mBreathTimeSec = 0.f;
	dsp::SchmittTrigger mDeRoughGate{};
	dsp::SchmittTrigger mStoreATrig{};
	dsp::SchmittTrigger mStoreBTrig{};
	dsp::SchmittTrigger mClearEditTrig{};
	float mStoreAFlash = 0.f;
	float mStoreBFlash = 0.f;

	// Per-voice adaptive Plomp-Levelt roughness damping (De-Rough toggle)
	std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mRoughTarget{};
	std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mRoughSmooth{};
	std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mScratchFSorted{};
	std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mScratchRoughSum{};
	std::array<float, PORT_MAX_CHANNELS> mLastRoughPitchSum{};
	bool mRoughSettled = true;
	bool mRoughDirty = true;
	bool mLastDeRough = true;
	int mLastRoughChannels = -1;
	uint16_t mLastRoughMask = 0xFFFFu;
	uint16_t mHeldActiveMask = 0xFFFFu;
	bool mExpanderGateConnected = false;
	uint16_t mExpanderActiveMask = 0xFFFFu;

	// Effective live/morphed timbre parameters (evaluated at ctrlTick)
	int mEffFormantModeA = FORMANT_OFF;
	int mEffFormantModeB = FORMANT_OFF;
	float mEffFormantFreq = 0.45f;
	float mEffFormantReso = 0.45f;
	bool mEffFormantKeyTrk = false;
	float mEffMorphBlend = 0.f;
	float mEffStretch = 0.f;
	float mEffPrimeColor = 0.f;
	float mEffWidth = 0.35f;
	float mEffDrift = 0.f;
	float mEffDecay = 0.f;
	float mEffDamp = 0.5f;
	float mEffSub = 0.f;
	float mEffFold = 0.f;
	float mEffAttack = 0.f;
	float mEffBreath = 0.f;
	float mEffSuper = 0.f;
	int mEffSuperVoices = 7;
	float mEffSuperCents = 10.f;
	MonzoSwarm<MAX_PARTIALS> mSwarm;
	std::atomic<bool> mSwarmHarmonic{true};
	int mActiveEquavePrime = 2;
	bool mPerVoiceShapeDirty = true;
	PreparedFormant mPreparedFormantA{};
	PreparedFormant mPreparedFormantB{};
	PreparedSpectralEnv mPreparedEnv{};

	// Interactive OLED partial-edit gains (lock-free atomic array, 1.0 = default, 0.0 = muted, 2.0 = +6 dB)
	std::array<std::atomic<float>, MAX_PARTIALS> mUserPartialGain{};
	std::atomic<bool> mUserPartialDirty{false};

	// Click-free A <-> B Timbre Snapshots + panel reference snapshot for jump-free live offset
	TimbreSnapshot mSnapA{};
	TimbreSnapshot mSnapB{};
	TimbreSnapshot mRefSnap{};
	bool mHasStoredA = false;
	bool mHasStoredB = false;
	bool mHasRefSnap = false;

	dsp::ClockDivider mParamDivider;
	dsp::ClockDivider mRoughDivider;

	// Expander V/Oct source when linked to X-Limit Chord Scales:
	// 0 = Auto (Monzo on left = Melody, Monzo on right = Chord), 1 = Chord / Primary, 2 = Melody
	std::atomic<int> mExpanderSource{0};

	// Cache for rebuild detection
	bool mInit = false;
	bool mLastLinked = false;
	uint8_t mLastExpanderSourceType = 0;
	bool mLastExpanderUseMelody = false;
	int mLastLatticeMode = -1;
	uint64_t mLastExpanderVer = 0;
	std::array<int, NUM_GENS> mLastH{};
	std::array<int, NUM_GENS> mLastS{};
	std::array<int, NUM_GENS> mLastD{};
	int mLastPartials = -1;
	float mLastSpread = -999.f;
	float mLastTilt = -999.f;
	float mLastTenneyBias = -999.f;
	float mLastStretch = -999.f;
	float mLastPrimeColor = -999.f;
	int mLastFormantModeA = -1;
	int mLastFormantModeB = -1;
	float mLastFormantFreq = -999.f;
	float mLastFormantReso = -999.f;
	bool mLastFormantKeyTrk = false;
	float mLastWidth = -999.f;
	float mLastDrift = -999.f;
	float mLastDamp = -999.f;
	float mLastAttack = -999.f;
	float mLastBreath = -999.f;
	float mLastMorph = -999.f;

	// UI telemetry snapshot
	mutable std::mutex mUiMutex;
	std::atomic<uint64_t> mUiVersion{0};
	std::atomic<uint64_t> mUiCurveVersion{0};
	bool mPendingUiCurveChanged = false;
	std::array<float, MAX_PARTIALS> mUiRatios{};
	std::array<float, MAX_PARTIALS> mUiAmps{};
	std::array<float, MAX_PARTIALS> mUiUserGain{};
	int mUiNumPartials = 16;
	bool mUiLinked = false;
	uint8_t mUiLinkSourceType = 0;
	bool mUiExpanderUseMelody = false;
	int mUiTenneyMetric = 0;
	int mUiLatticeMode = LATTICE_OVERTONE;
	int mUiFormantModeA = FORMANT_OFF;
	int mUiFormantModeB = FORMANT_OFF;
	float mUiFormantFreq = 0.45f;
	float mUiFormantReso = 0.45f;
	bool mUiFormantKeyTrk = false;
	float mUiMorph = 0.f;
	float mUiWidth = 0.35f;
	bool mUiSnapshotDirty = false;
	bool mPendingUiLatticeChanged = false;
	int mPendingUiMetric = 0;
	int mPendingUiLatticeMode = LATTICE_OVERTONE;
	bool mPendingUiLinked = false;
	uint8_t mPendingUiLinkSourceType = 0;
	bool mPendingUiExpanderUseMelody = false;
	std::array<int, NUM_GENS> mPendingDispH{{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	std::array<int, NUM_GENS> mPendingDispS{{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	std::array<int, NUM_GENS> mPendingDispLB{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
	std::array<int, NUM_GENS> mPendingDispUB{{ 4, 2, 1, 0, 0, 0, 0, 0 }};
	std::array<int, NUM_GENS> mUiDispH{{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	std::array<int, NUM_GENS> mUiDispS{{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	std::array<int, NUM_GENS> mUiDispLB{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
	std::array<int, NUM_GENS> mUiDispUB{{ 4, 2, 1, 0, 0, 0, 0, 0 }};
	std::array<std::atomic<float>, PORT_MAX_CHANNELS> mActiveIntervals{};
	std::atomic<int> mActiveIntervalCount{0};

	XLimitMonzoVCO() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		static constexpr float defH[NUM_GENS] = { 2.f, 3.f, 5.f, 7.f, 11.f, 13.f, 17.f, 19.f };
		static constexpr float defD[NUM_GENS] = { 4.f, 2.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f };
		for (int i = 0; i < NUM_GENS; i++) {
			configParam(H0_PARAM + i, 1.f, 1024.f, defH[i], "Generator Harmonic");
			paramQuantities[H0_PARAM + i]->snapEnabled = true;
			configParam(S0_PARAM + i, 1.f, 1024.f, 1.f, "Generator Subharmonic");
			paramQuantities[S0_PARAM + i]->snapEnabled = true;
			configParam(D0_PARAM + i, 0.f, 8.f, defD[i], "Range (steps)");
			paramQuantities[D0_PARAM + i]->snapEnabled = true;
		}

		configSwitch(LINK_PARAM, 0.f, 1.f, 1.f, "Expander Link to adjacent Autotuner / Chord Scales", {"Standalone", "Auto-Link"});
		configSwitch(LATTICE_PARAM, 0.f, 2.f, static_cast<float>(LATTICE_OVERTONE), "Lattice mode",
			{"Overtone (e >= 0)", "Subharmonic (e <= 0)", "Full Lattice (signed e)"});
		configParam(PARTIALS_PARAM, 4.f, static_cast<float>(MAX_PARTIALS), 16.f, "Partials");
		paramQuantities[PARTIALS_PARAM]->snapEnabled = true;
		configParam(SPREAD_PARAM, 0.f, 200.f, 35.f, "Minimum Partial Spacing", " cents");

		configParam(PITCH_PARAM, -4.f, 4.f, 0.f, "Pitch", " oct");
		configParam(FINE_PARAM, -1.f, 1.f, 0.f, "Fine tune", " semitones");
		configParam(TILT_PARAM, 0.2f, 2.5f, 0.95f, "Spectral Tilt");
		configParam(TENNEY_BIAS_PARAM, 0.f, 1.f, 0.5f, "Tenney Simplicity Bias", "%", 0.f, 100.f);
		configSwitch(DEROUGH_PARAM, 0.f, 1.f, 1.f, "De-Rough (adaptive polyphonic Plomp-Levelt roughness damping)", {"Off", "On"});
		configParam(FM_DEPTH_PARAM, -1.f, 1.f, 0.f, "Linear Thru-Zero FM Depth", "%", 0.f, 100.f);
		configParam(PARTIALS_CV_PARAM, -1.f, 1.f, 0.f, "Partials CV Attenuverter", "%", 0.f, 100.f);
		configParam(SPREAD_CV_PARAM, -1.f, 1.f, 0.f, "Spread CV Attenuverter", "%", 0.f, 100.f);
		configParam(TILT_CV_PARAM, -1.f, 1.f, 0.f, "Tilt CV Attenuverter", "%", 0.f, 100.f);
		configParam(TENNEY_CV_PARAM, -1.f, 1.f, 0.f, "Tenney CV Attenuverter", "%", 0.f, 100.f);

		// 50 HP Flagship Spectral Sculpt & Space parameters
		configSwitch(FORMANT_MODE_PARAM, 0.f, static_cast<float>(NUM_FORMANT_MODES - 1), static_cast<float>(FORMANT_OFF),
			"Spectral Formant Body", {"Off", "Vocal (u-o-a-e-i)", "Choir", "Bowed String", "Bell", "Comb / Phaser"});
		configParam(FORMANT_FREQ_PARAM, 0.f, 1.f, 0.45f, "Formant Center / Vowel Sweep", "%", 0.f, 100.f);
		configParam(FORMANT_RESO_PARAM, 0.f, 1.f, 0.45f, "Formant Resonance / Emphasis", "%", 0.f, 100.f);
		configSwitch(FORMANT_KEYTRK_PARAM, 0.f, 1.f, 0.f, "Formant Key Tracking (Fixed Acoustic Body vs Pitch-Tracked)",
			{"Fixed Body", "Key-Tracked"});
		configParam(STRETCH_PARAM, -1.f, 1.f, 0.f, "Inharmonic Stretch (0% Pure JI -> +Piano/Bell, -Compressed)", "%", 0.f, 100.f);
		configParam(PRIME_COLOR_PARAM, -1.f, 1.f, 0.f, "Prime-Limit Color (-100% 2/3 Warmth <-> +100% 7+ Sparkle)", "%", 0.f, 100.f);
		configParam(WIDTH_PARAM, 0.f, 1.f, 0.35f, "Spectral Stereo Width (Partial Panning)", "%", 0.f, 100.f);
		configParam(DRIFT_PARAM, 0.f, 1.f, 0.f, "Organic Upper-Partial Drift (Fundamental stays pure JI)", "%", 0.f, 100.f);
		configSwitch(PHASE_MODE_PARAM, 0.f, static_cast<float>(NUM_PHASE_MODES - 1), static_cast<float>(PHASE_WARM),
			"Partial Phase Dispersion Mode", {"Zero (Punchy Sync)", "Warm (Golden Crest)", "Dispersed (Liquid)", "Free (Ensemble)"});
		configParam(DECAY_PARAM, 0.f, 1.f, 0.f, "Per-Partial Spectral Decay (0% Drone VCO -> Pluck/Bell)", "%", 0.f, 100.f);
		configParam(DAMP_PARAM, 0.f, 1.f, 0.5f, "High-Partial Spectral Damping (0% Bell -> 100% Warm Pluck)", "%", 0.f, 100.f);
		configParam(SUB_PARAM, 0.f, 1.f, 0.f, "Equave Sub-Fundamental Anchor (-1 Oct / -1 Tritave in BP)", "%", 0.f, 100.f);
		configParam(MORPH_PARAM, 0.f, 1.f, 0.f, "Timbre A <-> B Spectral Morph", "%", 0.f, 100.f);
		configButton(STORE_A_PARAM, "Store Current Timbre into Snapshot A");
		configButton(STORE_B_PARAM, "Store Current Timbre into Snapshot B");
		configButton(CLEAR_EDIT_PARAM, "Reset Manual OLED Partial Edits");

		configParam(FORMANT_CV_PARAM, -1.f, 1.f, 0.f, "Formant CV Attenuverter", "%", 0.f, 100.f);
		configParam(STRETCH_CV_PARAM, -1.f, 1.f, 0.f, "Stretch CV Attenuverter", "%", 0.f, 100.f);
		configParam(PRIME_CV_PARAM, -1.f, 1.f, 0.f, "Prime Color CV Attenuverter", "%", 0.f, 100.f);
		configParam(WIDTH_CV_PARAM, -1.f, 1.f, 0.f, "Stereo Width CV Attenuverter", "%", 0.f, 100.f);
		configParam(DECAY_CV_PARAM, -1.f, 1.f, 0.f, "Decay CV Attenuverter", "%", 0.f, 100.f);
		configParam(MORPH_CV_PARAM, -1.f, 1.f, 0.f, "Timbre Morph CV Attenuverter", "%", 0.f, 100.f);
		configSwitch(FM_MODE_PARAM, 0.f, static_cast<float>(NUM_FM_MODES - 1), static_cast<float>(FM_TZ_LIN),
			"FM / Self-Feedback Mode (when FM is unplugged, FM ± drives Self-Feedback)",
			{"TZ-FM (Thru-Zero Linear)", "PM (Phase Modulation)", "SELF (Internal Self-PM Feedback)"});
		configParam(FOLD_PARAM, 0.f, 1.f, 0.f, "Wavefolder & Warm Drive (pure JI harmonic folding)", "%", 0.f, 100.f);
		configParam(FOLD_CV_PARAM, -1.f, 1.f, 0.f, "Wavefolder CV Attenuverter", "%", 0.f, 100.f);
		configParam(ATTACK_PARAM, 0.f, 1.f, 0.f, "Spectral Envelope Attack (0% Instant Pluck -> Slow Swelling Pad)", "%", 0.f, 100.f);
		configParam(BREATH_PARAM, 0.f, 1.f, 0.f, "Organic Spectral Breath (internal slow per-voice animation)", "%", 0.f, 100.f);
		configParam(RESO_CV_PARAM, -1.f, 1.f, 0.f, "Formant Resonance CV Attenuverter", "%", 0.f, 100.f);
		configParam(DRIFT_CV_PARAM, -1.f, 1.f, 0.f, "Upper-Partial Drift CV Attenuverter", "%", 0.f, 100.f);
		configParam(ATTACK_CV_PARAM, -1.f, 1.f, 0.f, "Spectral Attack CV Attenuverter", "%", 0.f, 100.f);
		configParam(BREATH_CV_PARAM, -1.f, 1.f, 0.f, "Organic Breath CV Attenuverter", "%", 0.f, 100.f);
		configParam(DAMP_CV_PARAM, -1.f, 1.f, 0.f, "High-Partial Damp CV Attenuverter", "%", 0.f, 100.f);
		configParam(SUB_CV_PARAM, -1.f, 1.f, 0.f, "Equave Sub Level CV Attenuverter", "%", 0.f, 100.f);
		configParam(SUPER_PARAM, 0.f, 1.f, 0.f, "Supersaw (level of the detuned voices around every partial)", "%", 0.f, 100.f);
		configParam(SUPER_CV_PARAM, -1.f, 1.f, 0.f, "Supersaw CV Attenuverter", "%", 0.f, 100.f);
		configParam(VOICES_PARAM, 1.f, 16.f, 7.f, "Supersaw voices (even counts have no pure voice in the middle)");
		paramQuantities[VOICES_PARAM]->snapEnabled = true;
		configParam(VOICES_CV_PARAM, -1.f, 1.f, 0.f, "Supersaw Voices CV Attenuverter", "%", 0.f, 100.f);
		configParam(DETUNE_PARAM, 1.f, 40.f, 10.f, "Supersaw spacing between neighbouring voices", " cents");
		configParam(DETUNE_CV_PARAM, -1.f, 1.f, 0.f, "Supersaw Spacing CV Attenuverter", "%", 0.f, 100.f);

		configLight(LINK_LIGHT, "Expander Linked");
		configLight(DEROUGH_LIGHT, "De-Rough Active");
		configLight(KEYTRK_LIGHT, "Formant Key-Tracking Active");
		configLight(STORE_A_LIGHT, "Timbre Snapshot A");
		configLight(STORE_B_LIGHT, "Timbre Snapshot B");
		lights[LINK_LIGHT].setBrightness(0.f);
		lights[DEROUGH_LIGHT].setBrightness(1.f);
		lights[KEYTRK_LIGHT].setBrightness(0.f);
		lights[STORE_A_LIGHT].setBrightness(1.f);
		lights[STORE_B_LIGHT].setBrightness(0.f);

		configInput(VOCT_INPUT, "V/Oct (normalled from linked Autotuner / Chord Scales when unplugged)");
		configInput(TILT_CV_INPUT, "Tilt CV (±10 V)");
		configInput(SPREAD_CV_INPUT, "Spread CV (±10 V)");
		configInput(GATE_INPUT, "Polyphonic Gate (De-Rough & Pluck Decay; normalled from linked module)");
		configInput(SYNC_INPUT, "Phase-Reset Sync (resets partial phases on rising edge)");
		configInput(FM_INPUT, "FM / Phase Mod Input (unplug for automatic Self-PM Feedback via FM ±)");
		configInput(PARTIALS_CV_INPUT, "Partials CV (±10 V)");
		configInput(TENNEY_CV_INPUT, "Tenney Simplicity Bias CV (±10 V)");
		configInput(DEROUGH_CV_INPUT, "De-Rough Gate/CV (>= 1V enables, <= 0.1V disables; overrides toggle)");
		configInput(FORMANT_CV_INPUT, "Formant Center CV (±10 V)");
		configInput(STRETCH_CV_INPUT, "Inharmonic Stretch CV (±10 V)");
		configInput(PRIME_CV_INPUT, "Prime-Limit Color CV (±10 V)");
		configInput(WIDTH_CV_INPUT, "Spectral Stereo Width CV (±10 V)");
		configInput(DECAY_CV_INPUT, "Spectral Decay CV (±10 V)");
		configInput(MORPH_CV_INPUT, "Timbre A <-> B Morph CV (±10 V)");
		configInput(FOLD_CV_INPUT, "Wavefolder CV (±10 V)");
		configInput(RESO_CV_INPUT, "Formant Resonance CV (±10 V)");
		configInput(DRIFT_CV_INPUT, "Upper-Partial Drift CV (±10 V)");
		configInput(ATTACK_CV_INPUT, "Spectral Attack CV (±10 V)");
		configInput(BREATH_CV_INPUT, "Organic Breath CV (±10 V)");
		configInput(DAMP_CV_INPUT, "High-Partial Damp CV (±10 V)");
		configInput(SUB_CV_INPUT, "Equave Sub Level CV (±10 V)");
		configInput(SUPER_CV_INPUT, "Supersaw CV (±10 V)");
		configInput(VOICES_CV_INPUT, "Supersaw Voices CV (±10 V)");
		configInput(DETUNE_CV_INPUT, "Supersaw Spacing CV (±10 V)");

		configOutput(POLY_OUTPUT, "Polyphonic Left / Mono Audio");
		configOutput(MIX_OUTPUT, "Stereo Mix Left / Mono Audio");
		configOutput(POLY_R_OUTPUT, "Polyphonic Right Audio");
		configOutput(MIX_R_OUTPUT, "Stereo Mix Right Audio");
		configOutput(SUB_OUTPUT, "Clean Polyphonic Equave Sub-Fundamental (-1 Oct / -1 Tritave)");

		// Pre-load musical default A & B Timbre Snapshots so Morph works right out of the box!
		initDefaultSnapshots();

		for (int k = 0; k < MAX_PARTIALS; k++) {
			mActiveRatios[k] = static_cast<float>(k + 1);
			mSmoothedRatios[k] = static_cast<float>(k + 1);
			mSmoothedLog2Ratios[k] = std::log2(static_cast<float>(k + 1));
			mFreqOrder[k] = static_cast<uint8_t>(k);
			mUserPartialGain[k].store(1.f, std::memory_order_relaxed);
			mUiUserGain[k] = 1.f;
			mActiveSigs[k] = extractPrimeSignature(k + 1, 1);
			mActivePan[k] = computePartialPan(k, mActiveSigs[k].maxPrime);
			constantPowerPanGains(mActivePan[k], mEffWidth, mCachedBasePanL[k], mCachedBasePanR[k]);
		}
		computePartialAmps(16, 0.95f, 0.f, mActiveAmps);
		mSmoothedAmps = mActiveAmps;

		mScratchDims.reserve(NUM_GENS);
		mScratchCands.reserve(16384);
		mCachedPitchSumD.fill(-999.0);
		mCachedPitchSum.fill(-999.f);
		mLastFullRebuildPitch.fill(-999.f);
		mVoicePitchDirty.fill(true);
		mLastRoughPitchSum.fill(-999.f);
		mVoiceLastTrigPitch.fill(-999.f);
		mCachedFreq0D.fill(FREQ_C4_D);
		mCachedFreq0.fill(dsp::FREQ_C4);
		mCachedLog2Freq0.fill(LOG2_C4_HZ);
		mCachedActiveEnd.fill(0);
		mFoldAlpha.fill(0.08f);
		mCachedSubEnv.fill(1.f);
		mCachedSubPhaseInc.fill(0.f);
		mVoiceAgeSec.fill(0.f);
		mVoiceRelAgeSec.fill(-1.f);
		mSubPhase.fill(0.25f);
		for (int c = 0; c < PORT_MAX_CHANNELS; c++) {
			for (int k = 0; k < MAX_PARTIALS; k++) {
				mPhases[c][k] = computeInitialPartialPhase(PHASE_WARM, k, c);
				const float seed = std::sin(static_cast<float>(k) * 12.9898f + static_cast<float>(c) * 78.233f) * 43758.5453f;
				mPartialDriftSeed[c][k] = (seed - std::floor(seed)) * 2.f - 1.f;
				mCachedDriftMul[c][k] = 1.f;
			}
			mRoughTarget[c].fill(1.f);
			mRoughSmooth[c].fill(1.f);
		}

		mParamDivider.setDivision(PARAM_CHECK_DIV);
		mRoughDivider.setDivision(ROUGH_CHECK_DIV);
	}

	void initDefaultSnapshots() {
		mSnapA = TimbreSnapshot{};
		mSnapA.tilt = 0.95f;
		mSnapA.tenneyBias = 0.50f;
		mSnapA.formantMode = FORMANT_OFF;
		mSnapA.formantFreq = 0.45f;
		mSnapA.formantReso = 0.45f;
		mSnapA.stretch = 0.f;
		mSnapA.primeColor = -0.15f;
		mSnapA.width = 0.25f;
		mSnapA.drift = 0.f;
		mSnapA.damp = 0.50f;
		mSnapA.sub = 0.f;

		mSnapB = TimbreSnapshot{};
		mSnapB.tilt = 0.62f;
		mSnapB.tenneyBias = 0.22f;
		mSnapB.formantMode = FORMANT_CHOIR;
		mSnapB.formantFreq = 0.62f;
		mSnapB.formantReso = 0.58f;
		mSnapB.stretch = 0.16f;
		mSnapB.primeColor = 0.68f;
		mSnapB.width = 0.88f;
		mSnapB.drift = 0.34f;
		mSnapB.damp = 0.28f;
		mSnapB.sub = 0.32f;
		mSnapB.fold = 0.22f;
		mSnapB.attack = 0.f;
		mSnapB.breath = 0.42f;

		mRefSnap = TimbreSnapshot{};
		mHasStoredA = false;
		mHasStoredB = false;
		mHasRefSnap = false;
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		initDefaultSnapshots();
		for (int k = 0; k < MAX_PARTIALS; k++) {
			mUserPartialGain[k].store(1.f, std::memory_order_relaxed);
		}
		mUserPartialDirty.store(true, std::memory_order_release);
		mInit = false;
	}

	void applyTimbreToPanel(const TimbreSnapshot& s) {
		params[TILT_PARAM].setValue(clamp(s.tilt, 0.2f, 2.5f));
		params[TENNEY_BIAS_PARAM].setValue(clamp(s.tenneyBias, 0.f, 1.f));
		params[FORMANT_MODE_PARAM].setValue(static_cast<float>(clamp(s.formantMode, 0, NUM_FORMANT_MODES - 1)));
		params[FORMANT_FREQ_PARAM].setValue(clamp(s.formantFreq, 0.f, 1.f));
		params[FORMANT_RESO_PARAM].setValue(clamp(s.formantReso, 0.f, 1.f));
		params[STRETCH_PARAM].setValue(clamp(s.stretch, -1.f, 1.f));
		params[PRIME_COLOR_PARAM].setValue(clamp(s.primeColor, -1.f, 1.f));
		params[WIDTH_PARAM].setValue(clamp(s.width, 0.f, 1.f));
		params[DRIFT_PARAM].setValue(clamp(s.drift, 0.f, 1.f));
		params[DAMP_PARAM].setValue(clamp(s.damp, 0.f, 1.f));
		params[SUB_PARAM].setValue(clamp(s.sub, 0.f, 1.f));
		params[FOLD_PARAM].setValue(clamp(s.fold, 0.f, 1.f));
		params[ATTACK_PARAM].setValue(clamp(s.attack, 0.f, 1.f));
		params[BREATH_PARAM].setValue(clamp(s.breath, 0.f, 1.f));
		params[SUPER_PARAM].setValue(clamp(s.superAmt, 0.f, 1.f));
		params[VOICES_PARAM].setValue(std::round(clamp(s.superVoices, 1.f, 16.f)));
		params[DETUNE_PARAM].setValue(clamp(s.superCents, 1.f, 40.f));
		for (int k = 0; k < MAX_PARTIALS; k++) {
			mUserPartialGain[k].store(clamp(s.userGain[k], 0.f, 2.f), std::memory_order_relaxed);
		}
		mRefSnap = s;
		mHasRefSnap = true;
		mUserPartialDirty.store(true, std::memory_order_release);
	}

	static json_t* snapToJson(const TimbreSnapshot& s) {
		json_t* j = json_object();
		json_object_set_new(j, "tilt", json_real(s.tilt));
		json_object_set_new(j, "tenneyBias", json_real(s.tenneyBias));
		json_object_set_new(j, "formantMode", json_integer(s.formantMode));
		json_object_set_new(j, "formantFreq", json_real(s.formantFreq));
		json_object_set_new(j, "formantReso", json_real(s.formantReso));
		json_object_set_new(j, "stretch", json_real(s.stretch));
		json_object_set_new(j, "primeColor", json_real(s.primeColor));
		json_object_set_new(j, "width", json_real(s.width));
		json_object_set_new(j, "drift", json_real(s.drift));
		json_object_set_new(j, "damp", json_real(s.damp));
		json_object_set_new(j, "sub", json_real(s.sub));
		json_object_set_new(j, "fold", json_real(s.fold));
		json_object_set_new(j, "attack", json_real(s.attack));
		json_object_set_new(j, "breath", json_real(s.breath));
		json_object_set_new(j, "superAmt", json_real(s.superAmt));
		json_object_set_new(j, "superVoices", json_real(s.superVoices));
		json_object_set_new(j, "superCents", json_real(s.superCents));
		json_t* ug = json_array();
		for (int k = 0; k < MAX_PARTIALS; k++) {
			json_array_append_new(ug, json_real(s.userGain[k]));
		}
		json_object_set_new(j, "userGain", ug);
		return j;
	}

	static void snapFromJson(json_t* j, TimbreSnapshot& s) {
		if (!j || !json_is_object(j)) return;
		if (json_t* x = json_object_get(j, "tilt")) s.tilt = clamp(static_cast<float>(json_number_value(x)), 0.2f, 2.5f);
		if (json_t* x = json_object_get(j, "tenneyBias")) s.tenneyBias = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "formantMode")) s.formantMode = clamp(static_cast<int>(json_integer_value(x)), 0, NUM_FORMANT_MODES - 1);
		if (json_t* x = json_object_get(j, "formantFreq")) s.formantFreq = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "formantReso")) s.formantReso = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "stretch")) s.stretch = clamp(static_cast<float>(json_number_value(x)), -1.f, 1.f);
		if (json_t* x = json_object_get(j, "primeColor")) s.primeColor = clamp(static_cast<float>(json_number_value(x)), -1.f, 1.f);
		if (json_t* x = json_object_get(j, "width")) s.width = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "drift")) s.drift = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "damp")) s.damp = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "sub")) s.sub = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "fold")) s.fold = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "attack")) s.attack = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "breath")) s.breath = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "superAmt")) s.superAmt = clamp(static_cast<float>(json_number_value(x)), 0.f, 1.f);
		if (json_t* x = json_object_get(j, "superVoices")) s.superVoices = clamp(static_cast<float>(json_number_value(x)), 1.f, 16.f);
		if (json_t* x = json_object_get(j, "superCents")) s.superCents = clamp(static_cast<float>(json_number_value(x)), 1.f, 40.f);
		if (json_t* ug = json_object_get(j, "userGain")) {
			if (json_is_array(ug)) {
				const size_t n = std::min(json_array_size(ug), static_cast<size_t>(MAX_PARTIALS));
				for (size_t k = 0; k < n; k++) {
					s.userGain[k] = clamp(static_cast<float>(json_number_value(json_array_get(ug, k))), 0.f, 2.f);
				}
			}
		}
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "expanderSource", json_integer(mExpanderSource.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "swarmHarmonic", json_boolean(mSwarmHarmonic.load(std::memory_order_relaxed)));
		json_object_set_new(rootJ, "hasStoredA", json_boolean(mHasStoredA));
		json_object_set_new(rootJ, "hasStoredB", json_boolean(mHasStoredB));
		json_object_set_new(rootJ, "hasRefSnap", json_boolean(mHasRefSnap));
		json_object_set_new(rootJ, "snapA", snapToJson(mSnapA));
		json_object_set_new(rootJ, "snapB", snapToJson(mSnapB));
		json_object_set_new(rootJ, "refSnap", snapToJson(mRefSnap));
		json_t* ug = json_array();
		for (int k = 0; k < MAX_PARTIALS; k++) {
			json_array_append_new(ug, json_real(mUserPartialGain[k].load(std::memory_order_relaxed)));
		}
		json_object_set_new(rootJ, "userPartialGain", ug);
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (!rootJ) return;
		if (json_t* srcJ = json_object_get(rootJ, "expanderSource")) {
			mExpanderSource.store(clamp(static_cast<int>(json_integer_value(srcJ)), 0, 2), std::memory_order_relaxed);
		}
		if (json_t* x = json_object_get(rootJ, "swarmHarmonic")) mSwarmHarmonic.store(json_boolean_value(x), std::memory_order_relaxed);
		if (json_t* x = json_object_get(rootJ, "hasStoredA")) mHasStoredA = json_boolean_value(x);
		if (json_t* x = json_object_get(rootJ, "hasStoredB")) mHasStoredB = json_boolean_value(x);
		if (json_t* x = json_object_get(rootJ, "hasRefSnap")) mHasRefSnap = json_boolean_value(x);
		if (json_t* x = json_object_get(rootJ, "snapA")) snapFromJson(x, mSnapA);
		if (json_t* x = json_object_get(rootJ, "snapB")) snapFromJson(x, mSnapB);
		if (json_t* x = json_object_get(rootJ, "refSnap")) {
			snapFromJson(x, mRefSnap);
			mHasRefSnap = true;
		}
		else {
			mHasRefSnap = false;
		}
		if (json_t* ug = json_object_get(rootJ, "userPartialGain")) {
			if (json_is_array(ug)) {
				const size_t n = std::min(json_array_size(ug), static_cast<size_t>(MAX_PARTIALS));
				for (size_t k = 0; k < n; k++) {
					mUserPartialGain[k].store(clamp(static_cast<float>(json_number_value(json_array_get(ug, k))), 0.f, 2.f), std::memory_order_relaxed);
				}
				mUserPartialDirty.store(true, std::memory_order_release);
			}
		}
	}

	const AutotunerExpanderMessage* findAdjacentAutotuner(bool* outFromLeft = nullptr) {
		if (params[LINK_PARAM].getValue() < 0.5f) {
			return nullptr;
		}
		auto isSupported = [](Module* m) -> bool {
			return m && (m->model == modelXLimitJIAutotuner || m->model == modelXLimitChordScales);
		};
		if (isSupported(leftExpander.module) && leftExpander.module->rightExpander.consumerMessage) {
			auto* msg = static_cast<const AutotunerExpanderMessage*>(leftExpander.module->rightExpander.consumerMessage);
			if (msg->valid) {
				if (outFromLeft) *outFromLeft = true;
				return msg;
			}
		}
		if (isSupported(rightExpander.module) && rightExpander.module->leftExpander.consumerMessage) {
			auto* msg = static_cast<const AutotunerExpanderMessage*>(rightExpander.module->leftExpander.consumerMessage);
			if (msg->valid) {
				if (outFromLeft) *outFromLeft = false;
				return msg;
			}
		}
		return nullptr;
	}

	bool resolveUseExpanderMelody(const AutotunerExpanderMessage* msg, bool fromLeft) const {
		if (!msg || !msg->hasMelody) {
			return false;
		}
		const int mode = mExpanderSource.load(std::memory_order_relaxed);
		if (mode == 2) return true;
		if (mode == 1) return false;
		return !fromLeft;
	}

	static float primeTenneyHeight(int num, int den, int tenneyMetric) {
		const int ignoredPrime = ignoredPrimeForTenneyMetric(tenneyMetric);
		auto factorCost = [&](int n) -> float {
			float cost = 0.f;
			int x = n;
			while ((x & 1) == 0) {
				if (ignoredPrime != 2) cost += 1.f;
				x >>= 1;
			}
			for (int p = 3; p * p <= x; p += 2) {
				while (x % p == 0) {
					if (p != ignoredPrime) cost += std::log2(static_cast<float>(p));
					x /= p;
				}
			}
			if (x > 1 && x != ignoredPrime) {
				cost += std::log2(static_cast<float>(x));
			}
			return cost;
		};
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
		return factorCost(num) + factorCost(den);
	}

	static PrimeSignature combinePrimeSig(const PrimeSignature& a, const PrimeSignature& g, int e) {
		PrimeSignature out = a;
		if (e == 0) return out;
		out.e2 = static_cast<int8_t>(clamp(static_cast<int>(a.e2) + e * static_cast<int>(g.e2), -30, 30));
		out.e3 = static_cast<int8_t>(clamp(static_cast<int>(a.e3) + e * static_cast<int>(g.e3), -30, 30));
		out.e5 = static_cast<int8_t>(clamp(static_cast<int>(a.e5) + e * static_cast<int>(g.e5), -30, 30));
		out.e7 = static_cast<int8_t>(clamp(static_cast<int>(a.e7) + e * static_cast<int>(g.e7), -30, 30));
		if (g.maxPrime > out.maxPrime) out.maxPrime = g.maxPrime;
		return out;
	}

	// Stage A1: rebuild & sort monzo candidate set ONLY when generators / lattice mode / tenney metric change.
	// (NEVER runs on Partials CV or Spread CV modulation -> 100x-500x faster!)
	void rebuildMonzoCandidates(
		const int* hArr,
		const int* sArr,
		const int* lbArr,
		const int* ubArr,
		int numGens,
		int latticeMode,
		int tenneyMetric
	) {
		const bool overtoneOnly = (latticeMode == LATTICE_OVERTONE);
		const bool subharmonicOnly = (latticeMode == LATTICE_SUBHARMONIC);
		const bool oneSided = overtoneOnly || subharmonicOnly;

		mScratchDims.clear();
		for (int g = 0; g < numGens; g++) {
			if (lbArr[g] > ubArr[g] || (lbArr[g] == 0 && ubArr[g] == 0))
				continue;
			int h = std::max(1, hArr[g]);
			int s = std::max(1, sArr[g]);
			if (h == s)
				continue;

			if (oneSided) {
				if (h < s) {
					std::swap(h, s);
				}
				const int maxExp = clamp(std::max(std::abs(lbArr[g]), std::abs(ubArr[g])), 1, 9);
				mScratchDims.push_back({
					std::log2(static_cast<double>(h) / static_cast<double>(s)),
					primeTenneyHeight(h, s, tenneyMetric),
					0,
					maxExp,
					extractPrimeSignature(h, s)
				});
			}
			else {
				const int lb = clamp(lbArr[g], -8, 8);
				const int ub = clamp(ubArr[g], -8, 8);
				if (lb > ub)
					continue;
				mScratchDims.push_back({
					std::log2(static_cast<double>(h) / static_cast<double>(s)),
					primeTenneyHeight(h, s, tenneyMetric),
					lb,
					ub,
					extractPrimeSignature(h, s)
				});
			}
		}

		if (oneSided && mScratchDims.size() > 1) {
			std::sort(mScratchDims.begin(), mScratchDims.end(), [](const GenDim& a, const GenDim& b) {
				return a.log2Val > b.log2Val;
			});
		}

		mScratchCands.clear();
		if (!mScratchDims.empty()) {
			const double maxLog2 = overtoneOnly ? 8.0 : (subharmonicOnly ? 6.0 : 5.6);
			struct Builder {
				const std::vector<GenDim>* dims;
				std::vector<PartialCand>* cands;
				int maxCands;
				int maxNodes;
				int nodes;
				double maxLog2;
				bool oneSided;
				bool subharmonicOnly;

				void dfs(size_t idx, double curLog, float curTenney, const PrimeSignature& curSig) {
					if (static_cast<int>(cands->size()) >= maxCands || ++nodes > maxNodes)
						return;
					if (idx == dims->size()) {
						if (curLog > 0.02 && curLog <= maxLog2) {
							const double signedLog = subharmonicOnly ? -curLog : curLog;
							PrimeSignature outSig = curSig;
							if (subharmonicOnly) {
								outSig.e2 = static_cast<int8_t>(-outSig.e2);
								outSig.e3 = static_cast<int8_t>(-outSig.e3);
								outSig.e5 = static_cast<int8_t>(-outSig.e5);
								outSig.e7 = static_cast<int8_t>(-outSig.e7);
							}
							cands->push_back({signedLog, std::pow(2.0, signedLog), curTenney, outSig});
						}
						return;
					}
					const auto& d = (*dims)[idx];
					if (oneSided) {
						for (int e = 0; e <= d.ub; e++) {
							const double nl = curLog + e * d.log2Val;
							if (nl > maxLog2)
								break;
							dfs(idx + 1, nl, curTenney + e * d.unitTenney, combinePrimeSig(curSig, d.sig, e));
						}
					}
					else {
						int span = std::max(std::abs(d.lb), std::abs(d.ub));
						for (int mag = 0; mag <= span; mag++) {
							if (mag == 0) {
								if (d.lb <= 0 && 0 <= d.ub) {
									dfs(idx + 1, curLog, curTenney, curSig);
								}
							}
							else {
								if (mag >= d.lb && mag <= d.ub) {
									dfs(idx + 1, curLog + mag * d.log2Val, curTenney + mag * d.unitTenney,
										combinePrimeSig(curSig, d.sig, mag));
								}
								if (-mag >= d.lb && -mag <= d.ub) {
									dfs(idx + 1, curLog - mag * d.log2Val, curTenney + mag * d.unitTenney,
										combinePrimeSig(curSig, d.sig, -mag));
								}
							}
						}
					}
				}
			};
			Builder b{&mScratchDims, &mScratchCands, 16384, 65536, 0, maxLog2, oneSided, subharmonicOnly};
			b.dfs(0, 0.0, 0.f, PrimeSignature{});
		}

		if (oneSided) {
			std::sort(mScratchCands.begin(), mScratchCands.end(), [](const PartialCand& a, const PartialCand& b) {
				const double da = std::fabs(a.log2Ratio);
				const double db = std::fabs(b.log2Ratio);
				if (std::fabs(da - db) > 1e-6)
					return da < db;
				return a.tenney < b.tenney;
			});
		}
		else {
			std::sort(mScratchCands.begin(), mScratchCands.end(), [](const PartialCand& a, const PartialCand& b) {
				const double scoreA = static_cast<double>(a.tenney) + 0.55 * a.log2Ratio;
				const double scoreB = static_cast<double>(b.tenney) + 0.55 * b.log2Ratio;
				return scoreA < scoreB;
			});
		}
	}

	// Stage A2: ultra-fast partial selection from cached sorted candidates (runs on Partials / Spread CV without DFS!)
	void selectPartialsFromCandidates(int latticeMode, int tenneyMetric, int wantPartials, float minSpreadCents) {
		const bool overtoneOnly = (latticeMode == LATTICE_OVERTONE);
		const bool subharmonicOnly = (latticeMode == LATTICE_SUBHARMONIC);
		const bool oneSided = overtoneOnly || subharmonicOnly;

		const double minSpreadOct = static_cast<double>(minSpreadCents) / 1200.0;
		const double effSpread = std::max(0.008, minSpreadOct);
		int chosenCount = 0;
		mCachedChosen[chosenCount++] = {0.0, 1.0, 0.f, PrimeSignature{}};

		for (const auto& c : mScratchCands) {
			if (oneSided && chosenCount >= wantPartials) {
				// mScratchCands is sorted by |log2Ratio| ascending; once past last chosen + effSpread, no collision is possible!
				if (std::fabs(c.log2Ratio) >= std::fabs(mCachedChosen[chosenCount - 1].log2Ratio) + effSpread) {
					break;
				}
			}
			int collideIdx = -1;
			int collideCount = 0;
			for (int j = 0; j < chosenCount; j++) {
				if (std::fabs(c.log2Ratio - mCachedChosen[j].log2Ratio) < effSpread) {
					collideIdx = j;
					collideCount++;
				}
			}
			if (collideCount == 0) {
				if (chosenCount < wantPartials) {
					mCachedChosen[chosenCount++] = c;
				}
			}
			else if (collideCount == 1 && collideIdx > 0 && c.tenney + 1e-4f < mCachedChosen[collideIdx].tenney) {
				mCachedChosen[collideIdx] = c;
			}
		}

		if (mScratchDims.empty()) {
			const bool oddOnly = (tenneyMetric == 2);
			int harmFallback = oddOnly ? 3 : 2;
			const int step = oddOnly ? 2 : 1;
			while (chosenCount < wantPartials && harmFallback <= 256) {
				const double lgAbs = std::log2(static_cast<double>(harmFallback));
				const double lg = subharmonicOnly ? -lgAbs : lgAbs;
				bool dup = false;
				for (int j = 0; j < chosenCount; j++) {
					if (std::fabs(lg - mCachedChosen[j].log2Ratio) < 0.008) {
						dup = true;
						break;
					}
				}
				if (!dup) {
					const double ratio = subharmonicOnly ? (1.0 / static_cast<double>(harmFallback)) : static_cast<double>(harmFallback);
					PrimeSignature sig = subharmonicOnly ? extractPrimeSignature(1, harmFallback) : extractPrimeSignature(harmFallback, 1);
					mCachedChosen[chosenCount++] = {lg, ratio, static_cast<float>(lgAbs), sig};
				}
				harmFallback += step;
			}
		}

		std::sort(mCachedChosen.begin(), mCachedChosen.begin() + chosenCount, [](const PartialCand& a, const PartialCand& b) {
			return std::fabs(a.log2Ratio) < std::fabs(b.log2Ratio);
		});

		mCachedChosenCount = chosenCount;
		mNumPartials = chosenCount;
		for (int k = 0; k < chosenCount; k++) {
			mActiveSigs[k] = mCachedChosen[k].sig;
			mActivePan[k] = computePartialPan(k, mCachedChosen[k].sig.maxPrime);
		}
		mPanCacheDirty = true;
	}

	// Stage B: ultra-fast zero-std::pow ratio stretch + amplitude shaping from cached partials
	// (runs on Tilt / Tenney / Stretch / Prime / Morph without DFS and without per-partial std::pow!)
	void recomputeMonzoSpectrum(float tilt, float tenneyBias, float stretch, float primeColor, const std::array<float, MAX_PARTIALS>& userGain) {
		mActiveAmps.fill(0.f);
		float sumSq = 0.f;

		// Precompute the 5 prime-color tiers ONCE before the partial loop (ZERO std::pow inside loop!)
		const bool hasPrimeColor = (std::fabs(primeColor) > 1e-4f);
		float primeTierGain[5] = { 1.f, 1.f, 1.f, 1.f, 1.f };
		if (hasPrimeColor) {
			primeTierGain[0] = computePrimeColorGain(2, primeColor);
			primeTierGain[1] = computePrimeColorGain(3, primeColor);
			primeTierGain[2] = computePrimeColorGain(5, primeColor);
			primeTierGain[3] = computePrimeColorGain(7, primeColor);
			primeTierGain[4] = computePrimeColorGain(11, primeColor);
		}

		const bool hasStretch = (std::fabs(stretch) > 1e-4f);
		const float expPower = 1.f + 0.24f * stretch;
		const float stiffB = (stretch > 0.f) ? (0.0018f * stretch * stretch) : 0.f;
		const float tenneyScale = tenneyBias * 0.38f;
		bool ratiosSorted = true;
		float prevR = -1.f;

		for (int k = 0; k < mCachedChosenCount; k++) {
			const float baseLg = static_cast<float>(mCachedChosen[k].log2Ratio);
			const float absBaseLg = std::fabs(baseLg);
			float r = static_cast<float>(mCachedChosen[k].ratio);
			float absWarpedLg = absBaseLg;

			if (hasStretch && absBaseLg > 1e-5f) {
				const bool isSub = (baseLg < 0.f);
				const float baseMag = isSub ? (1.f / std::max(1e-4f, r)) : r;
				absWarpedLg = absBaseLg * expPower;
				float warped = fastExp2Pos(absWarpedLg);
				if (stiffB > 0.f) {
					const float stiffMul = std::sqrt(1.f + stiffB * baseMag * baseMag);
					warped *= stiffMul;
					// Fast log2 adjustment for tilt (ln(1+e) approx only when needed)
					if (stiffMul > 1.001f) {
						absWarpedLg = std::log2(std::max(1.0001f, std::min(256.f, warped)));
					}
				}
				warped = std::max(1.0001f, std::min(256.f, warped));
				r = isSub ? (1.f / warped) : warped;
			}

			mActiveRatios[k] = r;
			mFreqOrder[k] = static_cast<uint8_t>(k);
			if (r < prevR) ratiosSorted = false;
			prevR = r;

			const float tiltGain = fastExp2Neg(tilt * absWarpedLg);
			const float tenneyGain = (tenneyScale > 1e-5f) ? fastExp2Neg(tenneyScale * mCachedChosen[k].tenney) : 1.f;
			float primeGain = 1.f;
			if (hasPrimeColor && k > 0) {
				const uint8_t mp = mCachedChosen[k].sig.maxPrime;
				const int ti = (mp <= 2) ? 0 : ((mp == 3) ? 1 : ((mp == 5) ? 2 : ((mp == 7) ? 3 : 4)));
				primeGain = primeTierGain[ti];
			}
			const float uGain = clamp(userGain[k], 0.f, 2.f);
			const float a = tiltGain * tenneyGain * primeGain * uGain;
			mActiveAmps[k] = a;
			sumSq += a * a;
		}
		for (int k = mCachedChosenCount; k < MAX_PARTIALS; k++) {
			mActiveRatios[k] = (mSmoothedRatios[k] > 1e-4f) ? mSmoothedRatios[k] : static_cast<float>(k + 1);
			mFreqOrder[k] = static_cast<uint8_t>(k);
		}
		if (!ratiosSorted) {
			std::sort(mFreqOrder.begin(), mFreqOrder.begin() + mCachedChosenCount, [&](uint8_t a, uint8_t b) {
				return mActiveRatios[a] < mActiveRatios[b];
			});
		}
		const float norm = (sumSq > 1e-6f) ? (1.f / std::sqrt(sumSq)) : 1.f;
		for (int k = 0; k < mCachedChosenCount; k++) {
			mActiveAmps[k] *= norm;
		}
		mRoughDirty = true;
	}

	float evalBlendedFormantGain(float fkHz, float freq0, float freqOffset = 0.f) const {
		if (mEffFormantModeA == FORMANT_OFF && mEffFormantModeB == FORMANT_OFF) {
			return 1.f;
		}
		const float effPos = clamp(mEffFormantFreq + freqOffset, 0.f, 1.f);
		const float gA = computeFormantGain(mEffFormantModeA, fkHz, freq0, effPos, mEffFormantReso, mEffFormantKeyTrk);
		if (mEffMorphBlend <= 0.f || mEffFormantModeA == mEffFormantModeB) {
			return gA;
		}
		const float gB = computeFormantGain(mEffFormantModeB, fkHz, freq0, effPos, mEffFormantReso, mEffFormantKeyTrk);
		return gA + (gB - gA) * mEffMorphBlend;
	}

	void computeVoiceRoughnessTargets(int channels, uint16_t activeMask, bool deRoughOn) {
		const int nP = mNumPartials;
		if (!deRoughOn) {
			for (int c = 0; c < channels; c++) {
				mRoughTarget[c].fill(1.f);
			}
			mRoughSettled = false;
			return;
		}

		std::array<int, PORT_MAX_CHANNELS> activeCh{};
		int activeCnt = 0;
		for (int c = 0; c < channels; c++) {
			if (((activeMask >> c) & 1u) != 0u) {
				activeCh[activeCnt++] = c;
			}
		}
		if (activeCnt == 0) {
			return;
		}

		const auto& plLut = getPlompLeveltLut();
		std::array<float, MAX_PARTIALS> sortedAmp{};
		std::array<float, MAX_PARTIALS> sortedTenney{};
		auto& fSorted = mScratchFSorted;
		auto& roughSum = mScratchRoughSum;

		for (int p = 0; p < nP; p++) {
			const int k = mFreqOrder[p];
			sortedAmp[p] = mActiveAmps[k];
			sortedTenney[p] = mCachedChosen[k].tenney;
		}
		for (int ai = 0; ai < activeCnt; ai++) {
			const float f0 = mCachedFreq0[activeCh[ai]];
			for (int p = 0; p < nP; p++) {
				fSorted[ai][p] = f0 * mActiveRatios[mFreqOrder[p]];
				roughSum[ai][p] = 0.f;
			}
		}

		constexpr float INV_INTER_MAX = 1.f / 1.35f;
		for (int ai = 0; ai < activeCnt; ai++) {
			const auto& fA = fSorted[ai];
			auto& rA = roughSum[ai];
			for (int aj = ai + 1; aj < activeCnt; aj++) {
				const auto& fB = fSorted[aj];
				auto& rB = roughSum[aj];
				int lo = 0;
				for (int p = 0; p < nP; p++) {
					const float a1 = sortedAmp[p];
					if (a1 <= 1e-5f)
						continue;
					const float f1 = fA[p];
					const float fLo = f1 * INV_INTER_MAX;
					const float fHi = f1 * 1.35f;
					while (lo < nP && fB[lo] < fLo) {
						lo++;
					}
					for (int q = lo; q < nP; q++) {
						const float f2 = fB[q];
						if (f2 > fHi)
							break;
						const float a2 = sortedAmp[q];
						if (a2 <= 1e-5f)
							continue;
						const float fMin = (f1 < f2) ? f1 : f2;
						const float fMax = (f1 < f2) ? f2 : f1;
						const float d = plompLeveltUnitOrdered(fMin, fMax, plLut);
						rA[p] += a2 * d;
						rB[q] += a1 * d;
					}
				}
			}
		}

		for (int ai = 0; ai < activeCnt; ai++) {
			const auto& fA = fSorted[ai];
			auto& rA = roughSum[ai];
			for (int p = 0; p < nP; p++) {
				const float a1 = sortedAmp[p];
				if (a1 <= 1e-5f)
					continue;
				const float f1 = fA[p];
				const float fHi = f1 * 1.25f;
				const float tn1 = sortedTenney[p];
				const uint8_t k1 = mFreqOrder[p];
				for (int q = p + 1; q < nP; q++) {
					const float f2 = fA[q];
					if (f2 > fHi)
						break;
					const float a2 = sortedAmp[q];
					if (a2 <= 1e-5f)
						continue;
					const float d = 0.65f * plompLeveltUnitOrdered(f1, f2, plLut);
					const float tn2 = sortedTenney[q];
					const uint8_t k2 = mFreqOrder[q];
					const bool qSimpler = (tn2 < tn1 - 1e-4f) || (std::fabs(tn2 - tn1) <= 1e-4f && k2 < k1);
					if (qSimpler) {
						rA[p] += a2 * d;
					}
					else {
						rA[q] += a1 * d;
					}
				}
			}
		}

		for (int ai = 0; ai < activeCnt; ai++) {
			const int c = activeCh[ai];
			const auto& rA = roughSum[ai];
			mRoughTarget[c][0] = 1.f;
			float origSq = mActiveAmps[0] * mActiveAmps[0];
			float newSq = origSq;

			for (int p = 0; p < nP; p++) {
				const int k = mFreqOrder[p];
				if (k == 0)
					continue;
				const float a1 = sortedAmp[p];
				if (a1 <= 1e-5f) {
					mRoughTarget[c][k] = 1.f;
					continue;
				}
				const float g = clamp(1.f / (1.f + 3.4f * rA[p]), 0.08f, 1.f);
				mRoughTarget[c][k] = g;
				origSq += a1 * a1;
				newSq += (a1 * g) * (a1 * g);
			}

			const float makeup = (newSq > 1e-6f) ? clamp(std::sqrt(origSq / newSq), 1.f, 1.18f) : 1.f;
			if (makeup > 1.001f) {
				for (int k = 0; k < nP; k++) {
					mRoughTarget[c][k] *= makeup;
				}
			}
		}
		mRoughSettled = false;
	}

	void refreshPanCache() {
		const int nP = mNumPartials;
		for (int k = 0; k < nP; k++) {
			constantPowerPanGains((k == 0) ? 0.f : mActivePan[k], mEffWidth, mCachedBasePanL[k], mCachedBasePanR[k]);
		}
		mPanCacheDirty = false;
	}

	void refreshDriftCache() {
		const int nP = mNumPartials;
		const float drift = mEffDrift;
		if (drift <= 1e-4f) {
			for (int c = 0; c < PORT_MAX_CHANNELS; c++) {
				for (int k = 0; k < nP; k++) {
					mCachedDriftMul[c][k] = 1.f;
				}
			}
		}
		else {
			constexpr float LN2_OVER_1200 = 0.0005776226504666f;
			for (int c = 0; c < PORT_MAX_CHANNELS; c++) {
				mCachedDriftMul[c][0] = 1.f;
				for (int k = 1; k < nP; k++) {
					const float octSpan = std::min(4.f, std::fabs(mSmoothedLog2Ratios[k]));
					const float x = mPartialDriftSeed[c][k] * drift * (2.5f + 3.2f * octSpan) * LN2_OVER_1200;
					mCachedDriftMul[c][k] = 1.f + x + 0.5f * x * x;
				}
			}
		}
		mDriftCacheDirty = false;
	}

	void rebuildChannelCache(int c, double freq0D, float log2Freq0, float dt, bool gateHigh) {
		const float freq0 = static_cast<float>(freq0D);
		const int nP = mNumPartials;
		const float ageSec = mVoiceAgeSec[c];
		const float relAgeSec = mVoiceRelAgeSec[c];
		const bool hasEnv = (mPreparedEnv.hasAtk || mPreparedEnv.hasDec);
		const bool hasFormant = (mEffFormantModeA != FORMANT_OFF || mEffFormantModeB != FORMANT_OFF);
		const bool hasBreath = (mEffBreath > 0.005f);
		const bool blendFormantB = hasFormant && (mEffMorphBlend > 0.f) && (mEffFormantModeA != mEffFormantModeB);

		// Prepare per-voice Formant structs ONLY when Breath modulates formant center; otherwise reuse ctrlTick cache!
		PreparedFormant voicePfA = mPreparedFormantA;
		PreparedFormant voicePfB = mPreparedFormantB;
		float breathPanOff = 0.f;
		if (hasBreath) {
			const float breathFrmOff = fastSinTurns((mBreathTimeSec * 0.72f + static_cast<float>(c) * 1.17f) * 0.15915494f) * 0.16f * mEffBreath;
			breathPanOff = fastSinTurns((mBreathTimeSec * 0.53f + static_cast<float>(c) * 1.73f) * 0.15915494f) * 0.28f * mEffBreath;
			if (hasFormant) {
				const float effPos = clamp(mEffFormantFreq + breathFrmOff, 0.f, 1.f);
				voicePfA = prepareFormant(mEffFormantModeA, effPos, mEffFormantReso, mEffFormantKeyTrk);
				if (blendFormantB) {
					voicePfB = prepareFormant(mEffFormantModeB, effPos, mEffFormantReso, mEffFormantKeyTrk);
				}
			}
		}

		const float baseLogF = mEffFormantKeyTrk ? LOG2_C4_HZ : log2Freq0;
		const double freq0DtD = freq0D * static_cast<double>(dt);
		const float breathTimeTurns = mBreathTimeSec * 0.15915494f;
		const float breathVoicePhase = static_cast<float>(c) * (1.31f * 0.15915494f);
		const bool exactStaticRatios = mSpectrumSettled && (std::fabs(mEffStretch) <= 1e-4f);

		int lastActive = -1;
		for (int k = 0; k < nP; k++) {
			const float baseAmp = mSmoothedAmps[k] * mRoughSmooth[c][k];
			if (baseAmp <= 2.5e-4f) {
				mCachedPhaseInc[c][k] = 0.f;
				mCachedEffAmpL[c][k] = 0.f;
				mCachedEffAmpR[c][k] = 0.f;
				continue;
			}
			const double ratioD = exactStaticRatios ? mCachedChosen[k].ratio : static_cast<double>(mSmoothedRatios[k]);
			const double rDriftD = ratioD * static_cast<double>(mCachedDriftMul[c][k]);
			const float fkHz = static_cast<float>(freq0D * rDriftD);
			const float fkDt = static_cast<float>(freq0DtD * rDriftD);
			float eff = baseAmp * nyquistFade(fkDt) * subsonicFade(fkHz);
			if (hasFormant) {
				const float logF = baseLogF + mSmoothedLog2Ratios[k];
				float gF = evalPreparedFormant(voicePfA, logF);
				if (blendFormantB) {
					const float gB = evalPreparedFormant(voicePfB, logF);
					gF += (gB - gF) * mEffMorphBlend;
				}
				eff *= gF;
			}
			if (hasBreath && k >= 2) {
				const float ph = breathTimeTurns * (0.41f + 0.09f * static_cast<float>(k & 7))
					+ static_cast<float>(k) * (0.91f * 0.15915494f) + breathVoicePhase;
				const float wave = fastSinTurns(ph);
				eff *= std::max(0.25f, 1.f + 0.30f * mEffBreath * wave);
			}
			if (hasEnv) {
				eff *= evalPreparedSpectralEnv(mPreparedEnv, ageSec, relAgeSec, gateHigh, std::fabs(mSmoothedLog2Ratios[k]));
			}
			if (eff <= 2.5e-4f) {
				mCachedPhaseInc[c][k] = 0.f;
				mCachedEffAmpL[c][k] = 0.f;
				mCachedEffAmpR[c][k] = 0.f;
				continue;
			}
			float gL, gR;
			if (!hasBreath || k == 0) {
				gL = mCachedBasePanL[k];
				gR = mCachedBasePanR[k];
			}
			else {
				constantPowerPanGainsFast(clamp(mActivePan[k] + breathPanOff, -1.f, 1.f), mEffWidth, gL, gR);
			}
			mCachedPhaseInc[c][k] = fkDt;
			mCachedEffAmpL[c][k] = eff * gL;
			mCachedEffAmpR[c][k] = eff * gR;
			lastActive = k;
		}
		const int activeEnd = (lastActive >= 0) ? (((lastActive + 1) + 3) & ~3) : 0;
		for (int k = lastActive + 1; k < activeEnd; k++) {
			mCachedPhaseInc[c][k] = 0.f;
			mCachedEffAmpL[c][k] = 0.f;
			mCachedEffAmpR[c][k] = 0.f;
		}
		mCachedActiveEnd[c] = activeEnd;
		mFoldAlpha[c] = computeMonzoFoldAlpha(freq0, dt);
		const double fSubD = freq0D / static_cast<double>(std::max(2, mActiveEquavePrime));
		mCachedSubPhaseInc[c] = static_cast<float>(fSubD * static_cast<double>(dt));
		mCachedSubEnv[c] = subsonicFade(static_cast<float>(fSubD)) * (hasEnv ? evalPreparedSpectralEnv(mPreparedEnv, ageSec, relAgeSec, gateHigh, 0.f) : 1.f);
		mLastFullRebuildPitch[c] = mCachedPitchSum[c];
		mVoicePitchDirty[c] = false;
	}

	bool resolveDeRoughOn() {
		if (inputs[DEROUGH_CV_INPUT].isConnected()) {
			mDeRoughGate.process(rescale(inputs[DEROUGH_CV_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f));
			return mDeRoughGate.isHigh();
		}
		mDeRoughGate.reset();
		return params[DEROUGH_PARAM].getValue() >= 0.5f;
	}

	TimbreSnapshot captureLiveTimbre() {
		TimbreSnapshot s;
		s.tilt = clamp(params[TILT_PARAM].getValue(), 0.2f, 2.5f);
		s.tenneyBias = clamp(params[TENNEY_BIAS_PARAM].getValue(), 0.f, 1.f);
		s.formantMode = clamp(static_cast<int>(std::round(params[FORMANT_MODE_PARAM].getValue())), 0, NUM_FORMANT_MODES - 1);
		s.formantFreq = clamp(params[FORMANT_FREQ_PARAM].getValue(), 0.f, 1.f);
		s.formantReso = clamp(params[FORMANT_RESO_PARAM].getValue(), 0.f, 1.f);
		s.stretch = clamp(params[STRETCH_PARAM].getValue(), -1.f, 1.f);
		s.primeColor = clamp(params[PRIME_COLOR_PARAM].getValue(), -1.f, 1.f);
		s.width = clamp(params[WIDTH_PARAM].getValue(), 0.f, 1.f);
		s.drift = clamp(params[DRIFT_PARAM].getValue(), 0.f, 1.f);
		s.damp = clamp(params[DAMP_PARAM].getValue(), 0.f, 1.f);
		s.sub = clamp(params[SUB_PARAM].getValue(), 0.f, 1.f);
		s.fold = clamp(params[FOLD_PARAM].getValue(), 0.f, 1.f);
		s.attack = clamp(params[ATTACK_PARAM].getValue(), 0.f, 1.f);
		s.breath = clamp(params[BREATH_PARAM].getValue(), 0.f, 1.f);
		s.superAmt = clamp(params[SUPER_PARAM].getValue(), 0.f, 1.f);
		s.superVoices = clamp(params[VOICES_PARAM].getValue(), 1.f, 16.f);
		s.superCents = clamp(params[DETUNE_PARAM].getValue(), 1.f, 40.f);
		for (int k = 0; k < MAX_PARTIALS; k++) {
			s.userGain[k] = clamp(mUserPartialGain[k].load(std::memory_order_relaxed), 0.f, 2.f);
		}
		return s;
	}

	void updateSpectrumIfNeeded(float ctrlDt) {
		bool expFromLeft = true;
		const AutotunerExpanderMessage* expMsg = findAdjacentAutotuner(&expFromLeft);
		const bool linked = (expMsg != nullptr);
		lights[LINK_LIGHT].setBrightness(linked ? 1.f : 0.f);

		const bool deRoughOn = resolveDeRoughOn();
		lights[DEROUGH_LIGHT].setBrightness(deRoughOn ? 1.f : 0.f);

		const bool keyTrk = (params[FORMANT_KEYTRK_PARAM].getValue() >= 0.5f);
		lights[KEYTRK_LIGHT].setBrightness(keyTrk ? 1.f : 0.f);

		// Pure panel knob state + Morph position (evaluated BEFORE Store A/B so capture matches audible timbre!)
		const TimbreSnapshot live = captureLiveTimbre();
		if (mHasStoredA && !mHasRefSnap) {
			mRefSnap = live;
			mHasRefSnap = true;
		}

		float morphAmt = params[MORPH_PARAM].getValue();
		if (inputs[MORPH_CV_INPUT].isConnected()) {
			morphAmt = clamp(morphAmt + inputs[MORPH_CV_INPUT].getVoltage() * (0.1f * params[MORPH_CV_PARAM].getValue()), 0.f, 1.f);
		}

		// Unified continuous A <-> B Morph + live panel delta (ZERO jump at Morph=0% or 100%, live knobs stay active!)
		auto evalMorphedNoCv = [&](int& outFmtA, int& outFmtB) -> TimbreSnapshot {
			const TimbreSnapshot& srcA = mHasStoredA ? mSnapA : live;
			const float m = morphAmt;
			const float invM = 1.f - m;
			const bool useDelta = mHasStoredA;
			auto blend = [&](float a, float b, float cur, float ref, float lo, float hi) -> float {
				const float d = useDelta ? (cur - ref) : 0.f;
				return clamp(a * invM + b * m + d, lo, hi);
			};

			TimbreSnapshot r;
			r.tilt = blend(srcA.tilt, mSnapB.tilt, live.tilt, mRefSnap.tilt, 0.2f, 2.5f);
			r.tenneyBias = blend(srcA.tenneyBias, mSnapB.tenneyBias, live.tenneyBias, mRefSnap.tenneyBias, 0.f, 1.f);
			r.formantFreq = blend(srcA.formantFreq, mSnapB.formantFreq, live.formantFreq, mRefSnap.formantFreq, 0.f, 1.f);
			r.formantReso = blend(srcA.formantReso, mSnapB.formantReso, live.formantReso, mRefSnap.formantReso, 0.f, 1.f);
			r.stretch = blend(srcA.stretch, mSnapB.stretch, live.stretch, mRefSnap.stretch, -1.f, 1.f);
			r.primeColor = blend(srcA.primeColor, mSnapB.primeColor, live.primeColor, mRefSnap.primeColor, -1.f, 1.f);
			r.width = blend(srcA.width, mSnapB.width, live.width, mRefSnap.width, 0.f, 1.f);
			r.drift = blend(srcA.drift, mSnapB.drift, live.drift, mRefSnap.drift, 0.f, 1.f);
			r.damp = blend(srcA.damp, mSnapB.damp, live.damp, mRefSnap.damp, 0.f, 1.f);
			r.sub = blend(srcA.sub, mSnapB.sub, live.sub, mRefSnap.sub, 0.f, 1.f);
			r.fold = blend(srcA.fold, mSnapB.fold, live.fold, mRefSnap.fold, 0.f, 1.f);
			r.attack = blend(srcA.attack, mSnapB.attack, live.attack, mRefSnap.attack, 0.f, 1.f);
			r.breath = blend(srcA.breath, mSnapB.breath, live.breath, mRefSnap.breath, 0.f, 1.f);
			r.superAmt = blend(srcA.superAmt, mSnapB.superAmt, live.superAmt, mRefSnap.superAmt, 0.f, 1.f);
			r.superVoices = blend(srcA.superVoices, mSnapB.superVoices, live.superVoices, mRefSnap.superVoices, 1.f, 16.f);
			r.superCents = blend(srcA.superCents, mSnapB.superCents, live.superCents, mRefSnap.superCents, 1.f, 40.f);
			for (int k = 0; k < MAX_PARTIALS; k++) {
				r.userGain[k] = blend(srcA.userGain[k], mSnapB.userGain[k], live.userGain[k], mRefSnap.userGain[k], 0.f, 2.f);
			}
			if (useDelta && live.formantMode != mRefSnap.formantMode) {
				outFmtA = live.formantMode;
				outFmtB = live.formantMode;
				r.formantMode = live.formantMode;
			}
			else {
				outFmtA = srcA.formantMode;
				outFmtB = mSnapB.formantMode;
				r.formantMode = (m >= 0.5f) ? outFmtB : outFmtA;
			}
			return r;
		};

		// Handle Store A, Store B & Clear Partial Edits buttons
		bool storeChanged = false;
		if (mStoreATrig.process(params[STORE_A_PARAM].getValue() >= 0.5f)) {
			int tmpA = 0, tmpB = 0;
			mSnapA = evalMorphedNoCv(tmpA, tmpB);
			mHasStoredA = true;
			mRefSnap = live;
			mHasRefSnap = true;
			mStoreAFlash = 0.25f;
			storeChanged = true;
		}
		if (mStoreBTrig.process(params[STORE_B_PARAM].getValue() >= 0.5f)) {
			int tmpA = 0, tmpB = 0;
			mSnapB = evalMorphedNoCv(tmpA, tmpB);
			mHasStoredB = true;
			mRefSnap = live;
			mHasRefSnap = true;
			mStoreBFlash = 0.25f;
			storeChanged = true;
		}
		if (mClearEditTrig.process(params[CLEAR_EDIT_PARAM].getValue() >= 0.5f)) {
			for (int k = 0; k < MAX_PARTIALS; k++) {
				mUserPartialGain[k].store(1.f, std::memory_order_relaxed);
			}
			mUserPartialDirty.store(true, std::memory_order_release);
		}
		mStoreAFlash = std::max(0.f, mStoreAFlash - ctrlDt);
		mStoreBFlash = std::max(0.f, mStoreBFlash - ctrlDt);

		const bool useExpMelody = resolveUseExpanderMelody(expMsg, expFromLeft);
		if (linked) {
			mExpanderGateConnected = useExpMelody ? expMsg->melodyGateConnected : expMsg->gateConnected;
			mExpanderActiveMask = useExpMelody ? expMsg->melodyActiveMask : expMsg->activeMask;
		}
		else {
			mExpanderGateConnected = false;
			mExpanderActiveMask = 0xFFFFu;
		}

		const int latticeMode = clamp(static_cast<int>(std::round(params[LATTICE_PARAM].getValue())), 0, NUM_LATTICE_MODES - 1);

		std::array<int, NUM_GENS> curH{};
		std::array<int, NUM_GENS> curS{};
		std::array<int, NUM_GENS> curD{};
		for (int i = 0; i < NUM_GENS; i++) {
			curH[i] = clamp(static_cast<int>(std::round(params[H0_PARAM + i].getValue())), 1, 1024);
			curS[i] = clamp(static_cast<int>(std::round(params[S0_PARAM + i].getValue())), 1, 1024);
			curD[i] = clamp(static_cast<int>(std::round(params[D0_PARAM + i].getValue())), 0, 8);
		}

		float wantPartialsF = params[PARTIALS_PARAM].getValue();
		if (inputs[PARTIALS_CV_INPUT].isConnected()) {
			wantPartialsF += inputs[PARTIALS_CV_INPUT].getVoltage() * (12.4f * params[PARTIALS_CV_PARAM].getValue());
		}
		const int wantPartials = clamp(static_cast<int>(std::round(wantPartialsF)), 4, MAX_PARTIALS);

		float spread = params[SPREAD_PARAM].getValue();
		if (inputs[SPREAD_CV_INPUT].isConnected()) {
			spread = clamp(spread + inputs[SPREAD_CV_INPUT].getVoltage() * (20.f * params[SPREAD_CV_PARAM].getValue()), 0.f, 200.f);
		}

		float decayAmt = params[DECAY_PARAM].getValue();
		if (inputs[DECAY_CV_INPUT].isConnected()) {
			decayAmt = clamp(decayAmt + inputs[DECAY_CV_INPUT].getVoltage() * (0.1f * params[DECAY_CV_PARAM].getValue()), 0.f, 1.f);
		}

		// Store A / B LED feedback: true 0%..100% Morph mix + bright flash on capture
		lights[STORE_A_LIGHT].setBrightness(mStoreAFlash > 0.f ? 1.f : clamp(1.f - morphAmt, 0.f, 1.f));
		lights[STORE_B_LIGHT].setBrightness(mStoreBFlash > 0.f ? 1.f : clamp(morphAmt, 0.f, 1.f));

		// Evaluate continuous A <-> B morph (no Morph=0 discontinuity!) and apply live CV modulation on top
		int fmtModeA = FORMANT_OFF;
		int fmtModeB = FORMANT_OFF;
		const TimbreSnapshot eff = evalMorphedNoCv(fmtModeA, fmtModeB);

		const float cvTilt = inputs[TILT_CV_INPUT].isConnected()
			? (inputs[TILT_CV_INPUT].getVoltage() * (0.23f * params[TILT_CV_PARAM].getValue())) : 0.f;
		const float cvTenney = inputs[TENNEY_CV_INPUT].isConnected()
			? (inputs[TENNEY_CV_INPUT].getVoltage() * (0.1f * params[TENNEY_CV_PARAM].getValue())) : 0.f;
		const float cvFormant = inputs[FORMANT_CV_INPUT].isConnected()
			? (inputs[FORMANT_CV_INPUT].getVoltage() * (0.1f * params[FORMANT_CV_PARAM].getValue())) : 0.f;
		const float cvReso = inputs[RESO_CV_INPUT].isConnected()
			? (inputs[RESO_CV_INPUT].getVoltage() * (0.1f * params[RESO_CV_PARAM].getValue())) : 0.f;
		const float cvStretch = inputs[STRETCH_CV_INPUT].isConnected()
			? (inputs[STRETCH_CV_INPUT].getVoltage() * (0.1f * params[STRETCH_CV_PARAM].getValue())) : 0.f;
		const float cvPrime = inputs[PRIME_CV_INPUT].isConnected()
			? (inputs[PRIME_CV_INPUT].getVoltage() * (0.1f * params[PRIME_CV_PARAM].getValue())) : 0.f;
		const float cvWidth = inputs[WIDTH_CV_INPUT].isConnected()
			? (inputs[WIDTH_CV_INPUT].getVoltage() * (0.1f * params[WIDTH_CV_PARAM].getValue())) : 0.f;
		const float cvDrift = inputs[DRIFT_CV_INPUT].isConnected()
			? (inputs[DRIFT_CV_INPUT].getVoltage() * (0.1f * params[DRIFT_CV_PARAM].getValue())) : 0.f;
		const float cvFold = inputs[FOLD_CV_INPUT].isConnected()
			? (inputs[FOLD_CV_INPUT].getVoltage() * (0.1f * params[FOLD_CV_PARAM].getValue())) : 0.f;
		const float cvAttack = inputs[ATTACK_CV_INPUT].isConnected()
			? (inputs[ATTACK_CV_INPUT].getVoltage() * (0.1f * params[ATTACK_CV_PARAM].getValue())) : 0.f;
		const float cvDamp = inputs[DAMP_CV_INPUT].isConnected()
			? (inputs[DAMP_CV_INPUT].getVoltage() * (0.1f * params[DAMP_CV_PARAM].getValue())) : 0.f;
		const float cvBreath = inputs[BREATH_CV_INPUT].isConnected()
			? (inputs[BREATH_CV_INPUT].getVoltage() * (0.1f * params[BREATH_CV_PARAM].getValue())) : 0.f;
		const float cvSub = inputs[SUB_CV_INPUT].isConnected()
			? (inputs[SUB_CV_INPUT].getVoltage() * (0.1f * params[SUB_CV_PARAM].getValue())) : 0.f;

		const float tilt = clamp(eff.tilt + cvTilt, 0.2f, 2.5f);
		const float tenneyBias = clamp(eff.tenneyBias + cvTenney, 0.f, 1.f);
		const float fmtFreq = clamp(eff.formantFreq + cvFormant, 0.f, 1.f);
		const float fmtReso = clamp(eff.formantReso + cvReso, 0.f, 1.f);
		const float stretch = clamp(eff.stretch + cvStretch, -1.f, 1.f);
		const float primeColor = clamp(eff.primeColor + cvPrime, -1.f, 1.f);
		const float width = clamp(eff.width + cvWidth, 0.f, 1.f);
		const float drift = clamp(eff.drift + cvDrift, 0.f, 1.f);
		const float damp = clamp(eff.damp + cvDamp, 0.f, 1.f);
		const float sub = clamp(eff.sub + cvSub, 0.f, 1.f);
		const float fold = clamp(eff.fold + cvFold, 0.f, 1.f);
		const float attack = clamp(eff.attack + cvAttack, 0.f, 1.f);
		const float breath = clamp(eff.breath + cvBreath, 0.f, 1.f);
		const std::array<float, MAX_PARTIALS>& effUserGain = eff.userGain;

		mEffFormantModeA = fmtModeA;
		mEffFormantModeB = fmtModeB;
		mEffFormantFreq = fmtFreq;
		mEffFormantReso = fmtReso;
		mEffFormantKeyTrk = keyTrk;
		mEffMorphBlend = morphAmt;
		mEffStretch = stretch;
		mEffPrimeColor = primeColor;
		mEffWidth = width;
		mEffDrift = drift;
		mEffDecay = decayAmt;
		mEffDamp = damp;
		mEffSub = sub;
		mEffFold = fold;
		mEffAttack = attack;
		mEffBreath = breath;
		auto superCv = [&](int input, int att) {
			return inputs[input].isConnected() ? inputs[input].getVoltage() * 0.1f * params[att].getValue() : 0.f;
		};
		mEffSuper = clamp(eff.superAmt + superCv(SUPER_CV_INPUT, SUPER_CV_PARAM), 0.f, 1.f);
		mEffSuperVoices = static_cast<int>(std::round(clamp(eff.superVoices + 15.f * superCv(VOICES_CV_INPUT, VOICES_CV_PARAM), 1.f, 16.f)));
		mEffSuperCents = clamp(eff.superCents + 40.f * superCv(DETUNE_CV_INPUT, DETUNE_CV_PARAM), 1.f, 40.f);
		if (breath > 0.005f) {
			mBreathTimeSec += ctrlDt;
			if (mBreathTimeSec > 6283.185f) mBreathTimeSec -= 6283.185f;
			if ((++mBreathTickDecim & 1u) == 0u) {
				mPerVoiceShapeDirty = true;
			}
		}

		const uint64_t expVer = linked ? expMsg->scaleVersion : 0;
		const uint8_t expSrcType = linked ? expMsg->sourceType : 0;
		const bool linkHeaderChanged = (expSrcType != mLastExpanderSourceType) || (useExpMelody != mLastExpanderUseMelody);
		const bool userEditChanged = mUserPartialDirty.exchange(false, std::memory_order_acq_rel);

		const bool candsChanged = !mInit || (linked != mLastLinked)
			|| (latticeMode != mLastLatticeMode)
			|| (linked && expVer != mLastExpanderVer)
			|| (!linked && (curH != mLastH || curS != mLastS || curD != mLastD));

		const bool latticeChanged = candsChanged
			|| (wantPartials != mLastPartials)
			|| (std::fabs(spread - mLastSpread) > 0.25f);

		const bool specChanged = latticeChanged
			|| userEditChanged
			|| storeChanged
			|| (std::fabs(tilt - mLastTilt) > 1e-3f)
			|| (std::fabs(tenneyBias - mLastTenneyBias) > 1e-3f)
			|| (std::fabs(stretch - mLastStretch) > 1e-3f)
			|| (std::fabs(primeColor - mLastPrimeColor) > 1e-3f)
			|| (std::fabs(morphAmt - mLastMorph) > 1e-3f);

		const bool formantChanged = !mInit
			|| (fmtModeA != mLastFormantModeA)
			|| (fmtModeB != mLastFormantModeB)
			|| (std::fabs(fmtFreq - mLastFormantFreq) > 1e-3f)
			|| (std::fabs(fmtReso - mLastFormantReso) > 1e-3f)
			|| (keyTrk != mLastFormantKeyTrk)
			|| (std::fabs(morphAmt - mLastMorph) > 1e-3f);

		const bool widthChanged = !mInit || (std::fabs(width - mLastWidth) > 1e-3f);
		const bool driftChanged = !mInit || (std::fabs(drift - mLastDrift) > 1e-3f);
		const bool envParamChanged = !mInit
			|| (std::fabs(damp - mLastDamp) > 1e-3f)
			|| (std::fabs(attack - mLastAttack) > 1e-3f)
			|| (std::fabs(decayAmt - mLastDecay) > 1e-3f);

		const bool perVoiceShapeChanged = specChanged
			|| formantChanged
			|| widthChanged
			|| driftChanged
			|| envParamChanged
			|| (std::fabs(breath - mLastBreath) > 1e-3f);

		if (widthChanged) mPanCacheDirty = true;
		if (driftChanged || latticeChanged) mDriftCacheDirty = true;

		if (formantChanged) {
			mPreparedFormantA = prepareFormant(mEffFormantModeA, mEffFormantFreq, mEffFormantReso, mEffFormantKeyTrk);
			if (mEffMorphBlend > 0.f && mEffFormantModeA != mEffFormantModeB) {
				mPreparedFormantB = prepareFormant(mEffFormantModeB, mEffFormantFreq, mEffFormantReso, mEffFormantKeyTrk);
			}
		}
		if (envParamChanged) {
			mPreparedEnv = prepareSpectralEnv(mEffAttack, mEffDecay, mEffDamp);
			mLastDecay = decayAmt;
		}

		if (perVoiceShapeChanged) {
			mPerVoiceShapeDirty = true;
		}

		auto tryFlushUiSnapshot = [&]() {
			if (!mUiSnapshotDirty) return;
			std::unique_lock<std::mutex> lock(mUiMutex, std::try_to_lock);
			if (!lock.owns_lock()) return;
			mUiRatios = mActiveRatios;
			mUiAmps = mActiveAmps;
			for (int k = 0; k < MAX_PARTIALS; k++) {
				mUiUserGain[k] = mUserPartialGain[k].load(std::memory_order_relaxed);
			}
			mUiNumPartials = mNumPartials;
			mUiLinked = mPendingUiLinked;
			mUiLinkSourceType = mPendingUiLinkSourceType;
			mUiExpanderUseMelody = mPendingUiExpanderUseMelody;
			mUiFormantModeA = mEffFormantModeA;
			mUiFormantModeB = mEffFormantModeB;
			mUiFormantFreq = mEffFormantFreq;
			mUiFormantReso = mEffFormantReso;
			mUiFormantKeyTrk = mEffFormantKeyTrk;
			mUiMorph = mEffMorphBlend;
			mUiWidth = mEffWidth;
			if (mPendingUiLatticeChanged) {
				mUiTenneyMetric = mPendingUiMetric;
				mUiLatticeMode = mPendingUiLatticeMode;
				mUiDispH = mPendingDispH;
				mUiDispS = mPendingDispS;
				mUiDispLB = mPendingDispLB;
				mUiDispUB = mPendingDispUB;
				mPendingUiLatticeChanged = false;
			}
			if (mPendingUiCurveChanged) {
				mPendingUiCurveChanged = false;
				mUiCurveVersion.fetch_add(1, std::memory_order_release);
			}
			mUiSnapshotDirty = false;
			mUiVersion.fetch_add(1, std::memory_order_release);
		};

		if (!specChanged && !perVoiceShapeChanged && !linkHeaderChanged) {
			tryFlushUiSnapshot();
			return;
		}

		std::array<int, NUM_GENS> dispH = curH;
		std::array<int, NUM_GENS> dispS = curS;
		std::array<int, NUM_GENS> dispLB{};
		std::array<int, NUM_GENS> dispUB{};
		int activeMetric = mPendingUiMetric;

		if (latticeChanged) {
			if (linked) {
				activeMetric = expMsg->tenneyMetric;
				dispH = expMsg->h;
				dispS = expMsg->s;
				dispLB = expMsg->lb;
				dispUB = expMsg->ub;
				if (candsChanged) {
					rebuildMonzoCandidates(expMsg->h.data(), expMsg->s.data(), expMsg->lb.data(), expMsg->ub.data(),
						NUM_GENS, latticeMode, activeMetric);
				}
			}
			else {
				std::array<int, NUM_GENS> lb{};
				std::array<int, NUM_GENS> ub{};
				for (int i = 0; i < NUM_GENS; i++) {
					lb[i] = -curD[i];
					ub[i] = curD[i];
					if (latticeMode == LATTICE_OVERTONE) {
						dispLB[i] = 0;
						dispUB[i] = curD[i];
					}
					else if (latticeMode == LATTICE_SUBHARMONIC) {
						dispLB[i] = -curD[i];
						dispUB[i] = 0;
					}
					else {
						dispLB[i] = -curD[i];
						dispUB[i] = curD[i];
					}
				}
				static constexpr int eqPrimes[8] = { 2, 3, 5, 7, 11, 13, 17, 19 };
				static constexpr int eqMetrics[8] = { 0, 2, 3, 4, 5, 6, 7, 8 };
				activeMetric = 0;
				int bestPrime = 999999;
				for (int i = 0; i < NUM_GENS; i++) {
					if (curD[i] <= 0) continue;
					int a = curH[i], b = curS[i];
					int g = a, t = b;
					while (t != 0) { int r = g % t; g = t; t = r; }
					if (g > 1) { a /= g; b /= g; }
					int p = (b == 1) ? a : ((a == 1) ? b : 0);
					for (int k = 0; k < 8; k++) {
						if (p == eqPrimes[k] && p < bestPrime) {
							bestPrime = p;
							activeMetric = eqMetrics[k];
						}
					}
				}
				if (candsChanged) {
					rebuildMonzoCandidates(curH.data(), curS.data(), lb.data(), ub.data(),
						NUM_GENS, latticeMode, activeMetric);
				}
			}
			selectPartialsFromCandidates(latticeMode, activeMetric, wantPartials, spread);
			const int eqP = ignoredPrimeForTenneyMetric(activeMetric);
			mActiveEquavePrime = (eqP >= 2) ? eqP : 2;
		}

		if (specChanged) {
			recomputeMonzoSpectrum(tilt, tenneyBias, stretch, primeColor, effUserGain);
			mSpectrumSettled = false;
			mPendingUiCurveChanged = true;
		}

		mPendingUiLinked = linked;
		mPendingUiLinkSourceType = expSrcType;
		mPendingUiExpanderUseMelody = useExpMelody;
		if (latticeChanged) {
			mPendingUiLatticeChanged = true;
			mPendingUiMetric = activeMetric;
			mPendingUiLatticeMode = latticeMode;
			mPendingDispH = dispH;
			mPendingDispS = dispS;
			mPendingDispLB = dispLB;
			mPendingDispUB = dispUB;
		}
		mUiSnapshotDirty = true;
		tryFlushUiSnapshot();

		mInit = true;
		mLastLinked = linked;
		mLastExpanderSourceType = expSrcType;
		mLastExpanderUseMelody = useExpMelody;
		mLastLatticeMode = latticeMode;
		mLastExpanderVer = expVer;
		mLastH = curH;
		mLastS = curS;
		mLastD = curD;
		mLastPartials = wantPartials;
		mLastSpread = spread;
		mLastTilt = tilt;
		mLastTenneyBias = tenneyBias;
		mLastStretch = stretch;
		mLastPrimeColor = primeColor;
		mLastFormantModeA = fmtModeA;
		mLastFormantModeB = fmtModeB;
		mLastFormantFreq = fmtFreq;
		mLastFormantReso = fmtReso;
		mLastFormantKeyTrk = keyTrk;
		mLastWidth = width;
		mLastDrift = drift;
		mLastDamp = damp;
		mLastAttack = attack;
		mLastBreath = breath;
		mLastMorph = morphAmt;
	}

	void process(const ProcessArgs& args) override {
		const float dt = args.sampleTime;
		const bool ctrlTick = mParamDivider.process();
		const float ctrlDt = static_cast<float>(PARAM_CHECK_DIV) * dt;
		if (ctrlTick) {
			updateSpectrumIfNeeded(ctrlDt);
		}

		bool liveFromLeft = true;
		const AutotunerExpanderMessage* liveExp = findAdjacentAutotuner(&liveFromLeft);
		const bool useExpVoct = (!inputs[VOCT_INPUT].isConnected() && liveExp != nullptr);
		const bool useExpMel = useExpVoct && resolveUseExpanderMelody(liveExp, liveFromLeft);
		const int channels = useExpVoct
			? clamp(useExpMel ? liveExp->melodyChannels : liveExp->voutChannels, 1, PORT_MAX_CHANNELS)
			: std::max(1, inputs[VOCT_INPUT].getChannels());
		outputs[POLY_OUTPUT].setChannels(channels);
		const bool polyRConn = outputs[POLY_R_OUTPUT].isConnected();
		if (polyRConn) {
			outputs[POLY_R_OUTPUT].setChannels(channels);
		}
		const bool mixRConn = outputs[MIX_R_OUTPUT].isConnected();
		const bool subOutConn = outputs[SUB_OUTPUT].isConnected();
		if (subOutConn) {
			outputs[SUB_OUTPUT].setChannels(channels);
		}

		const double pitchOctD = static_cast<double>(params[PITCH_PARAM].getValue()) + static_cast<double>(params[FINE_PARAM].getValue()) / 12.0;

		const bool dtChanged = (dt != mCachedSampleTime);
		if (dtChanged) {
			mCachedSampleTime = dt;
			mDeclickCoeff = std::exp(-dt / 0.00025f);
		}

		// Handle Phase Mode changes cleanly with anti-click transition
		const int phaseMode = clamp(static_cast<int>(std::round(params[PHASE_MODE_PARAM].getValue())), 0, NUM_PHASE_MODES - 1);
		if (phaseMode != mLastPhaseMode) {
			for (int c = 0; c < PORT_MAX_CHANNELS; c++) {
				mSyncDeclickL[c] += mLastRawL[c];
				mSyncDeclickR[c] += mLastRawR[c];
				for (int k = 0; k < MAX_PARTIALS; k++) {
					mPhases[c][k] = computeInitialPartialPhase(phaseMode, k, c);
				}
			}
			mLastPhaseMode = phaseMode;
		}

		bool spectrumMoved = false;
		if (ctrlTick && !mSpectrumSettled) {
			const float smoothAlpha = std::min(1.f, ctrlDt * 80.f);
			const int smoothLim = std::min(MAX_PARTIALS, std::max(mNumPartials, mLastSmoothedCount));
			float maxDelta = 0.f;
			float maxRatioDelta = 0.f;
			for (int k = 0; k < smoothLim; k++) {
				const float dr = mActiveRatios[k] - mSmoothedRatios[k];
				const float da = mActiveAmps[k] - mSmoothedAmps[k];
				mSmoothedRatios[k] += smoothAlpha * dr;
				mSmoothedAmps[k] += smoothAlpha * da;
				maxRatioDelta = std::max(maxRatioDelta, std::fabs(dr));
				maxDelta = std::max(maxDelta, std::max(std::fabs(dr), std::fabs(da)));
			}
			spectrumMoved = true;
			if (maxDelta < 1e-5f) {
				for (int k = 0; k < smoothLim; k++) {
					mSmoothedRatios[k] = mActiveRatios[k];
					mSmoothedAmps[k] = mActiveAmps[k];
				}
				mLastSmoothedCount = mNumPartials;
				mSpectrumSettled = true;
				maxRatioDelta = 1.f;
			}
			else if (mNumPartials > mLastSmoothedCount) {
				mLastSmoothedCount = mNumPartials;
			}
			if (maxRatioDelta > 1e-5f) {
				const int nP = mNumPartials;
				for (int k = 0; k < nP; k++) {
					mSmoothedLog2Ratios[k] = std::log2(std::max(1e-4f, mSmoothedRatios[k]));
				}
				mDriftCacheDirty = true;
			}
		}

		// Resolve voice activity gate (local Gate overrides expander Gate from Autotuner / Chord Scales)
		const bool localGateConn = inputs[GATE_INPUT].isConnected();
		const bool gateConnected = localGateConn || mExpanderGateConnected;
		uint16_t rawActiveMask = 0;
		if (localGateConn) {
			for (int c = 0; c < channels; c++) {
				if (inputs[GATE_INPUT].getPolyVoltage(c) >= 0.5f) {
					rawActiveMask |= static_cast<uint16_t>(1u << c);
				}
			}
		}
		else if (mExpanderGateConnected) {
			rawActiveMask = mExpanderActiveMask;
		}
		uint16_t activeMask = 0;
		if (gateConnected) {
			if (rawActiveMask != 0) {
				mHeldActiveMask = rawActiveMask;
				activeMask = rawActiveMask;
			}
			else {
				activeMask = mHeldActiveMask;
			}
		}
		else {
			activeMask = static_cast<uint16_t>((channels >= 16) ? 0xFFFFu : ((1u << channels) - 1u));
		}

		const bool envActive = (mEffAttack > 0.01f || mEffDecay > 0.01f);
		const bool envToggled = (envActive != mPrevEnvActive);
		mPrevEnvActive = envActive;

		std::array<float, PORT_MAX_CHANNELS> chVolts{};
		std::array<bool, PORT_MAX_CHANNELS> chPitchChanged{};
		std::array<bool, PORT_MAX_CHANNELS> chEnvMoved{};
		std::array<bool, PORT_MAX_CHANNELS> chGateHigh{};
		for (int c = 0; c < channels; c++) {
			const double vD = useExpVoct
				? (liveExp->hasVoutD
					? (useExpMel ? liveExp->melodyVoutD[c] : liveExp->voutD[c])
					: static_cast<double>(useExpMel ? liveExp->melodyVout[c] : liveExp->vout[c]))
				: static_cast<double>(inputs[VOCT_INPUT].getPolyVoltage(c));
			const float v = static_cast<float>(vD);
			chVolts[c] = v;
			const double pitchSumD = std::max(-6.0, std::min(7.0, vD + pitchOctD));
			if (pitchSumD != mCachedPitchSumD[c]) {
				const double oldFreq0D = mCachedFreq0D[c];
				const double newFreq0D = FREQ_C4_D * std::pow(2.0, pitchSumD);
				const float pitchSum = static_cast<float>(pitchSumD);
				mCachedPitchSumD[c] = pitchSumD;
				mCachedPitchSum[c] = pitchSum;
				mCachedFreq0D[c] = newFreq0D;
				mCachedFreq0[c] = static_cast<float>(newFreq0D);
				mCachedLog2Freq0[c] = LOG2_C4_HZ + pitchSum;
				if (!ctrlTick && oldFreq0D > 1e-3 && std::fabs(pitchSum - mLastFullRebuildPitch[c]) < 0.08f) {
					// Fast sample-accurate SIMD phase-inc rescale for smooth vibrato/glide; defer formant/amp rebuild to ctrlTick!
					const float ratioMul = static_cast<float>(newFreq0D / oldFreq0D);
					const simd::float_4 vMul(ratioMul);
					const int activeEnd = mCachedActiveEnd[c];
					auto& inc = mCachedPhaseInc[c];
					for (int k = 0; k < activeEnd; k += 4) {
						(simd::float_4::load(&inc[k]) * vMul).store(&inc[k]);
					}
					mCachedSubPhaseInc[c] *= ratioMul;
					mVoicePitchDirty[c] = true;
				}
				else {
					chPitchChanged[c] = true;
				}
			}

			// Per-partial Physical-Modeling Attack / Decay / Release triggers
			const bool gateHigh = ((rawActiveMask >> c) & 1u) != 0u;
			const bool gateRise = gateConnected && gateHigh && !mPrevVoiceGate[c];
			const bool gateFall = gateConnected && !gateHigh && mPrevVoiceGate[c];
			mPrevVoiceGate[c] = gateHigh;
			chGateHigh[c] = gateConnected ? gateHigh : true;

			if (envActive) {
				bool strike = gateRise;
				if (!gateConnected) {
					if (envToggled || std::fabs(v - mVoiceLastTrigPitch[c]) > 0.015f) {
						strike = true;
						mVoiceLastTrigPitch[c] = v;
					}
				}
				if (strike) {
					mVoiceAgeSec[c] = 0.f;
					mVoiceRelAgeSec[c] = -1.f;
					chEnvMoved[c] = true;
				}
				else if (gateFall) {
					mVoiceRelAgeSec[c] = 0.f;
					chEnvMoved[c] = true;
				}
				else if (ctrlTick) {
					if (mVoiceAgeSec[c] >= 0.f && mVoiceAgeSec[c] < 36.f) {
						mVoiceAgeSec[c] += ctrlDt;
						chEnvMoved[c] = true;
					}
					if (mVoiceRelAgeSec[c] >= 0.f && mVoiceRelAgeSec[c] < 20.f) {
						mVoiceRelAgeSec[c] += ctrlDt;
						chEnvMoved[c] = true;
					}
				}
			}
			else if (envToggled) {
				mVoiceAgeSec[c] = 0.f;
				mVoiceRelAgeSec[c] = -1.f;
				chEnvMoved[c] = true;
			}
		}

		if (ctrlTick) {
			if (channels > 1) {
				const uint16_t dotMask = gateConnected ? rawActiveMask : static_cast<uint16_t>(0xFFFFu);
				float minV = 1e9f;
				int dotActiveCnt = 0;
				for (int c = 0; c < channels; c++) {
					if (((dotMask >> c) & 1u) != 0u) {
						if (chVolts[c] < minV) minV = chVolts[c];
						dotActiveCnt++;
					}
				}
				int ivCnt = 0;
				if (dotActiveCnt > 1) {
					for (int c = 0; c < channels; c++) {
						if (((dotMask >> c) & 1u) == 0u) continue;
						const float dv = chVolts[c] - minV;
						if (dv > 0.005f) {
							mActiveIntervals[ivCnt++].store(dv, std::memory_order_relaxed);
						}
					}
				}
				mActiveIntervalCount.store(ivCnt, std::memory_order_release);
			}
			else {
				mActiveIntervalCount.store(0, std::memory_order_release);
			}
		}

		// Control-rate adaptive polyphonic Plomp-Levelt roughness damping
		bool roughMoved = false;
		const bool roughTick = mRoughDivider.process();
		if (roughTick) {
			const bool deRoughOn = resolveDeRoughOn();
			bool roughPitchChanged = false;
			for (int c = 0; c < channels; c++) {
				if (((activeMask >> c) & 1u) != 0u && std::fabs(mCachedPitchSum[c] - mLastRoughPitchSum[c]) > 0.0005f) {
					roughPitchChanged = true;
					break;
				}
			}
			if (mRoughDirty || roughPitchChanged || deRoughOn != mLastDeRough
				|| channels != mLastRoughChannels || activeMask != mLastRoughMask) {
				computeVoiceRoughnessTargets(channels, activeMask, deRoughOn);
				for (int c = 0; c < channels; c++) {
					if (((activeMask >> c) & 1u) != 0u) {
						mLastRoughPitchSum[c] = mCachedPitchSum[c];
					}
				}
				mRoughDirty = false;
				mLastDeRough = deRoughOn;
				mLastRoughChannels = channels;
				mLastRoughMask = activeMask;
			}
		}
		if (ctrlTick && !mRoughSettled) {
			const float rAlpha = clamp(ctrlDt * 38.f, 0.f, 1.f);
			float maxDelta = 0.f;
			const int nP = mNumPartials;
			for (int c = 0; c < channels; c++) {
				for (int k = 0; k < nP; k++) {
					const float dg = mRoughTarget[c][k] - mRoughSmooth[c][k];
					mRoughSmooth[c][k] += rAlpha * dg;
					maxDelta = std::max(maxDelta, std::fabs(dg));
				}
			}
			roughMoved = true;
			if (maxDelta < 1e-4f) {
				for (int c = 0; c < channels; c++) {
					mRoughSmooth[c] = mRoughTarget[c];
				}
				mRoughSettled = true;
			}
		}

		const bool shapeDirtyNow = mPerVoiceShapeDirty;
		mPerVoiceShapeDirty = false;

		const bool syncConnected = inputs[SYNC_INPUT].isConnected();
		const float fmDepth = params[FM_DEPTH_PARAM].getValue();
		const int fmMode = clamp(static_cast<int>(std::round(params[FM_MODE_PARAM].getValue())), 0, NUM_FM_MODES - 1);
		const bool fmConn = inputs[FM_INPUT].isConnected();
		const bool hasFmAmt = (std::fabs(fmDepth) > 1e-5f);
		// Automatic Self-Phase-Feedback whenever FM jack is unplugged OR FM mode is explicitly set to SELF!
		const bool useSelfFb = hasFmAmt && (!fmConn || fmMode == FM_SELF_FB);
		const bool useExtPm = hasFmAmt && fmConn && (fmMode == FM_PHASE_MOD);
		const bool useExtTzFm = hasFmAmt && fmConn && (fmMode == FM_TZ_LIN);
		const float foldAmt = mEffFold;
		const bool foldActive = (foldAmt > 1e-4f);
		const MonzoFoldParams foldParams = foldActive ? prepareMonzoFoldParams(foldAmt) : MonzoFoldParams{};
		const float subLevel = mEffSub;
		const bool stereoActive = (polyRConn || mixRConn) && (mEffWidth > 1e-4f);

		using simd::float_4;
		const float_4 c1(3.14159026f);
		const float_4 c3(-5.16740577f);
		const float_4 c5(2.54400022f);
		const float_4 c7(-0.55943500f);
		const float_4 vHalf(0.5f);
		const float_4 vOne(1.f);
		const float_4 vZero(0.f);

		float mixSumL = 0.f;
		float mixSumR = 0.f;
		// Phase-coherent Just Intonation chords align constructively at their virtual fundamental:
		// 1/N^0.72 keeps polyphonic MIX inside the 100% linear headroom of softLimit5V (0% clipping/IMD rattle!).
		const float mixScale = (channels <= 1) ? 1.f : (1.f / std::pow(static_cast<float>(channels), 0.72f));

		if (mPanCacheDirty) {
			refreshPanCache();
		}
		if (mDriftCacheDirty) {
			refreshDriftCache();
		}

		mSwarm.tick(dt, mEffSuper, mEffSuperVoices, mEffSuperCents);
		const bool swarmHarmonic = mSwarmHarmonic.load(std::memory_order_relaxed);

		for (int c = 0; c < channels; c++) {
			if (chPitchChanged[c] || (ctrlTick && mVoicePitchDirty[c]) || spectrumMoved || roughMoved || dtChanged || shapeDirtyNow || chEnvMoved[c]) {
				rebuildChannelCache(c, mCachedFreq0D[c], mCachedLog2Freq0[c], dt, chGateHigh[c]);
			}

			auto& ph = mPhases[c];
			if (syncConnected) {
				if (mSyncTriggers[c].process(rescale(inputs[SYNC_INPUT].getPolyVoltage(c), 0.1f, 1.f, 0.f, 1.f))) {
					mSyncDeclickL[c] += mLastRawL[c];
					mSyncDeclickR[c] += mLastRawR[c];
					for (int k = 0; k < MAX_PARTIALS; k++) {
						ph[k] = computeInitialPartialPhase(phaseMode, k, c);
					}
					mSubPhase[c] = 0.25f;
					mFbHist1[c] = 0.f;
					mFbHist2[c] = 0.f;
					mFolderL[c].reset();
					mFolderR[c].reset();
					if (envActive) {
						mVoiceAgeSec[c] = 0.f;
						mVoiceRelAgeSec[c] = -1.f;
						rebuildChannelCache(c, mCachedFreq0D[c], mCachedLog2Freq0[c], dt, chGateHigh[c]);
					}
				}
			}
			else {
				mSyncTriggers[c].reset();
			}

			float sampleL = 0.f;
			float sampleR = 0.f;
			const int activeEnd = mCachedActiveEnd[c];
			const auto& inc = mCachedPhaseInc[c];
			const auto& ampL = mCachedEffAmpL[c];
			const auto& ampR = mCachedEffAmpR[c];

			if (mSwarm.active) {
				if (mSwarm.due(c)) {
					mSwarm.update(c, dt, mNumPartials, mCachedFreq0D[c], mCachedLog2Freq0[c], mSmoothedRatios.data(),
						mSmoothedLog2Ratios.data(), swarmHarmonic, stereoActive, mEffWidth);
				}
				float fmScale = 1.f, phaseMod = 0.f;
				if (useSelfFb) {
					phaseMod = 0.5f * (mFbHist1[c] + mFbHist2[c]) * fmDepth * 0.24f;
				}
				else if (useExtPm) {
					phaseMod = (inputs[FM_INPUT].getPolyVoltage(c) * 0.2f) * fmDepth * 0.85f;
				}
				else if (useExtTzFm) {
					fmScale = clamp(1.f + (inputs[FM_INPUT].getPolyVoltage(c) * 0.2f) * (fmDepth * 3.f), -12.f, 12.f);
				}
				mSwarm.render(c, activeEnd, ph.data(), inc.data(), ampL.data(), ampR.data(), fmScale, phaseMod, stereoActive, sampleL, sampleR);
			}
			else if (!useExtTzFm && !useExtPm && !useSelfFb) {
				if (stereoActive) {
					float_4 accL0(0.f), accL1(0.f);
					float_4 accR0(0.f), accR1(0.f);
					int k = 0;
					for (; k + 7 < activeEnd; k += 8) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						float_4 p1 = float_4::load(&ph[k + 4]) + float_4::load(&inc[k + 4]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p1 -= simd::ifelse(p1 >= vOne, vOne, vZero);
						p0.store(&ph[k]);
						p1.store(&ph[k + 4]);

						float_4 x0 = vHalf - simd::fabs(p0 + p0 - vOne);
						float_4 x1 = vHalf - simd::fabs(p1 + p1 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 x1_2 = x1 * x1;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						float_4 s1 = x1 * (c1 + x1_2 * (c3 + x1_2 * (c5 + x1_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
						accL1 += float_4::load(&ampL[k + 4]) * s1;
						accR0 += float_4::load(&ampR[k]) * s0;
						accR1 += float_4::load(&ampR[k + 4]) * s1;
					}
					if (k < activeEnd) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p0.store(&ph[k]);

						float_4 x0 = vHalf - simd::fabs(p0 + p0 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
						accR0 += float_4::load(&ampR[k]) * s0;
					}
					const float_4 accL = accL0 + accL1;
					const float_4 accR = accR0 + accR1;
					sampleL = accL[0] + accL[1] + accL[2] + accL[3];
					sampleR = accR[0] + accR[1] + accR[2] + accR[3];
				}
				else {
					float_4 accL0(0.f), accL1(0.f);
					int k = 0;
					for (; k + 7 < activeEnd; k += 8) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						float_4 p1 = float_4::load(&ph[k + 4]) + float_4::load(&inc[k + 4]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p1 -= simd::ifelse(p1 >= vOne, vOne, vZero);
						p0.store(&ph[k]);
						p1.store(&ph[k + 4]);

						float_4 x0 = vHalf - simd::fabs(p0 + p0 - vOne);
						float_4 x1 = vHalf - simd::fabs(p1 + p1 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 x1_2 = x1 * x1;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						float_4 s1 = x1 * (c1 + x1_2 * (c3 + x1_2 * (c5 + x1_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
						accL1 += float_4::load(&ampL[k + 4]) * s1;
					}
					if (k < activeEnd) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p0.store(&ph[k]);

						float_4 x0 = vHalf - simd::fabs(p0 + p0 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
					}
					const float_4 accL = accL0 + accL1;
					sampleL = accL[0] + accL[1] + accL[2] + accL[3];
					sampleR = sampleL;
				}
			}
			else if (useExtPm || useSelfFb) {
				// True Phase Modulation OR Stabilized 2-Tap Self-Phase-Feedback (8-wide unrolled SIMD!)
				float modOff = useSelfFb
					? (0.5f * (mFbHist1[c] + mFbHist2[c]) * fmDepth * 0.24f)
					: ((inputs[FM_INPUT].getPolyVoltage(c) * 0.2f) * fmDepth * 0.85f);
				// Wrap modOff once per voice into [0, 1) so per-partial wrap is a single branchless subtract (ZERO simd::floor!)
				modOff -= std::floor(modOff);
				const float_4 modOffV(modOff);
				if (stereoActive) {
					float_4 accL0(0.f), accL1(0.f), accR0(0.f), accR1(0.f);
					int k = 0;
					for (; k + 7 < activeEnd; k += 8) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						float_4 p1 = float_4::load(&ph[k + 4]) + float_4::load(&inc[k + 4]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p1 -= simd::ifelse(p1 >= vOne, vOne, vZero);
						p0.store(&ph[k]);
						p1.store(&ph[k + 4]);

						float_4 pm0 = p0 + modOffV;
						float_4 pm1 = p1 + modOffV;
						pm0 -= simd::ifelse(pm0 >= vOne, vOne, vZero);
						pm1 -= simd::ifelse(pm1 >= vOne, vOne, vZero);
						float_4 x0 = vHalf - simd::fabs(pm0 + pm0 - vOne);
						float_4 x1 = vHalf - simd::fabs(pm1 + pm1 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 x1_2 = x1 * x1;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						float_4 s1 = x1 * (c1 + x1_2 * (c3 + x1_2 * (c5 + x1_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
						accL1 += float_4::load(&ampL[k + 4]) * s1;
						accR0 += float_4::load(&ampR[k]) * s0;
						accR1 += float_4::load(&ampR[k + 4]) * s1;
					}
					if (k < activeEnd) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p0.store(&ph[k]);
						float_4 pm0 = p0 + modOffV;
						pm0 -= simd::ifelse(pm0 >= vOne, vOne, vZero);
						float_4 x0 = vHalf - simd::fabs(pm0 + pm0 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
						accR0 += float_4::load(&ampR[k]) * s0;
					}
					const float_4 accL = accL0 + accL1;
					const float_4 accR = accR0 + accR1;
					sampleL = accL[0] + accL[1] + accL[2] + accL[3];
					sampleR = accR[0] + accR[1] + accR[2] + accR[3];
				}
				else {
					float_4 accL0(0.f), accL1(0.f);
					int k = 0;
					for (; k + 7 < activeEnd; k += 8) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						float_4 p1 = float_4::load(&ph[k + 4]) + float_4::load(&inc[k + 4]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p1 -= simd::ifelse(p1 >= vOne, vOne, vZero);
						p0.store(&ph[k]);
						p1.store(&ph[k + 4]);

						float_4 pm0 = p0 + modOffV;
						float_4 pm1 = p1 + modOffV;
						pm0 -= simd::ifelse(pm0 >= vOne, vOne, vZero);
						pm1 -= simd::ifelse(pm1 >= vOne, vOne, vZero);
						float_4 x0 = vHalf - simd::fabs(pm0 + pm0 - vOne);
						float_4 x1 = vHalf - simd::fabs(pm1 + pm1 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 x1_2 = x1 * x1;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						float_4 s1 = x1 * (c1 + x1_2 * (c3 + x1_2 * (c5 + x1_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
						accL1 += float_4::load(&ampL[k + 4]) * s1;
					}
					if (k < activeEnd) {
						float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
						p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
						p0.store(&ph[k]);
						float_4 pm0 = p0 + modOffV;
						pm0 -= simd::ifelse(pm0 >= vOne, vOne, vZero);
						float_4 x0 = vHalf - simd::fabs(pm0 + pm0 - vOne);
						float_4 x0_2 = x0 * x0;
						float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
						accL0 += float_4::load(&ampL[k]) * s0;
					}
					const float_4 accL = accL0 + accL1;
					sampleL = accL[0] + accL[1] + accL[2] + accL[3];
					sampleR = sampleL;
				}
			}
			else {
				const float fmV = inputs[FM_INPUT].getPolyVoltage(c);
				const float fmScale = clamp(1.f + (fmV * 0.2f) * (fmDepth * 3.f), -12.f, 12.f);
				const float absFmScale = std::fabs(fmScale);
				const bool highMod = (absFmScale > 1.05f);
				const float_4 fmScaleV(fmScale);
				const float_4 absFmScaleV(absFmScale);
				const float_4 nyqHi(0.47f);
				const float_4 nyqInvSpan(1.f / 0.09f);
				float_4 accL(0.f), accR(0.f);
				for (int k = 0; k < activeEnd; k += 4) {
					float_4 incV = float_4::load(&inc[k]);
					float_4 p = float_4::load(&ph[k]) + incV * fmScaleV;
					p -= simd::floor(p);
					p.store(&ph[k]);

					float_4 x = vHalf - simd::fabs(p + p - vOne);
					float_4 x2 = x * x;
					float_4 s = x * (c1 + x2 * (c3 + x2 * (c5 + x2 * c7)));
					float_4 aL = float_4::load(&ampL[k]);
					if (highMod) {
						float_4 f = simd::clamp((nyqHi - incV * absFmScaleV) * nyqInvSpan, vZero, vOne);
						aL *= f;
						if (stereoActive) {
							accR += (float_4::load(&ampR[k]) * f) * s;
						}
					}
					else if (stereoActive) {
						accR += float_4::load(&ampR[k]) * s;
					}
					accL += aL * s;
				}
				sampleL = accL[0] + accL[1] + accL[2] + accL[3];
				sampleR = stereoActive ? (accR[0] + accR[1] + accR[2] + accR[3]) : sampleL;
			}

			// Update 2-tap averaged feedback history from pure additive sum
			const float monoRaw = stereoActive ? (0.5f * (sampleL + sampleR)) : sampleL;
			mFbHist2[c] = mFbHist1[c];
			mFbHist1[c] = clamp(monoRaw, -2.5f, 2.5f);

			// Pitch-tracked Band-Split ADAA1 West-Coast Wavefolder (zero-cost bypass at Fold=0%, mono fast-path!)
			if (foldActive) {
				const float lpAlpha = mFoldAlpha[c];
				sampleL = mFolderL[c].processFast(sampleL, foldParams, lpAlpha);
				sampleR = stereoActive ? mFolderR[c].processFast(sampleR, foldParams, lpAlpha) : sampleL;
			}
			else if (mFolderL[c].active) {
				mFolderL[c].active = false;
				mFolderR[c].active = false;
			}

			// Equave-Aware Sub-Fundamental Anchor (-1 Oct in 2:1, -1 Tritave 1/3 in Bohlen-Pierce!)
			// Uses cached mCachedSubPhaseInc & mCachedSubEnv -> ZERO pow/log2/exp at 48 kHz audio rate!
			if (subLevel > 1e-4f || subOutConn) {
				float sp = mSubPhase[c] + mCachedSubPhaseInc[c];
				if (sp >= 1.f) sp -= 1.f;
				mSubPhase[c] = sp;
				const float sx = 0.5f - std::fabs(sp + sp - 1.f);
				const float sx2 = sx * sx;
				const float sSub = sx * (3.14159026f + sx2 * (-5.16740577f + sx2 * (2.54400022f - 0.55943500f * sx2)));
				const float cleanSub = sSub * mCachedSubEnv[c];
				if (subOutConn) {
					outputs[SUB_OUTPUT].setVoltage(softLimit5V(cleanSub * 4.5f), c);
				}
				if (subLevel > 1e-4f) {
					const float subMix = cleanSub * (subLevel * 0.55f);
					sampleL += subMix;
					sampleR += subMix;
				}
			}

			if (std::fabs(mSyncDeclickL[c]) > 1e-6f || std::fabs(mSyncDeclickR[c]) > 1e-6f) {
				sampleL += mSyncDeclickL[c];
				sampleR += mSyncDeclickR[c];
				mSyncDeclickL[c] *= mDeclickCoeff;
				mSyncDeclickR[c] *= mDeclickCoeff;
			}
			else {
				mSyncDeclickL[c] = 0.f;
				mSyncDeclickR[c] = 0.f;
			}
			mLastRawL[c] = sampleL;
			mLastRawR[c] = sampleR;

			const float rawL = sampleL * 3.2f;
			const float rawR = stereoActive ? (sampleR * 3.2f) : rawL;
			const float outL = softLimit5V(rawL);
			const float outR = stereoActive ? softLimit5V(rawR) : outL;
			outputs[POLY_OUTPUT].setVoltage(outL, c);
			if (polyRConn) {
				outputs[POLY_R_OUTPUT].setVoltage(outR, c);
			}
			// Sum raw un-limited voices into MIX so polyphonic chords never suffer double-limiting IMD!
			mixSumL += rawL;
			mixSumR += rawR;
		}

		const float mixOutL = softLimit5V(mixSumL * mixScale);
		const float mixOutR = stereoActive ? softLimit5V(mixSumR * mixScale) : mixOutL;
		outputs[MIX_OUTPUT].setVoltage(mixOutL);
		outputs[MIX_R_OUTPUT].setVoltage(mixOutR);
	}
};

struct MonzoOledBezel : Widget {
	bool mIsDark = true;
	void draw(const DrawArgs& args) override {
		drawOledBezel(args.vg, box.size.x, box.size.y, mIsDark);
	}
};

struct MonzoOledContent : Widget {
	bool mIsDark = true;
	bool mLinked = false;
	uint8_t mLinkSourceType = 0;
	bool mExpanderUseMelody = false;
	int mNumPartials = 16;
	int mTenneyMetric = 0;
	int mLatticeMode = XLimitMonzoVCO::LATTICE_OVERTONE;
	int mFormantModeA = FORMANT_OFF;
	int mFormantModeB = FORMANT_OFF;
	float mFormantFreq = 0.45f;
	float mFormantReso = 0.45f;
	bool mFormantKeyTrk = false;
	float mMorph = 0.f;
	std::array<float, MAX_PARTIALS> mRatios{};
	std::array<float, MAX_PARTIALS> mAmps{};
	std::array<float, MAX_PARTIALS> mUserGain{};
	std::array<float, DISSONANCE_CURVE_POINTS> mCurve{};

	MonzoOledContent() {
		static constexpr float defR[16] = {
			1.f, 2.f, 3.f, 4.f, 5.f, 6.f, 8.f, 9.f,
			10.f, 12.f, 15.f, 16.f, 18.f, 20.f, 24.f, 25.f
		};
		mUserGain.fill(1.f);
		for (int k = 0; k < 16; k++) {
			mRatios[k] = defR[k];
		}
		computePartialAmps(16, 0.95f, 0.f, mAmps);
		computeDissonanceCurve(mRatios.data(), mAmps.data(), 16, 261.6256f, 1.f, mCurve);
	}

	float computeMaxLogRatio() const {
		const bool isSub = (mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC);
		float maxLogRatio = 4.6f;
		for (int k = 0; k < mNumPartials; k++) {
			if (mAmps[k] <= 1e-3f && std::fabs(mUserGain[k] - 1.f) < 1e-2f) continue;
			const float r = std::max(1e-4f, mRatios[k]);
			const float lg = isSub ? -std::log2(r) : std::log2(r);
			if (lg > maxLogRatio) maxLogRatio = std::min(8.0f, lg);
		}
		return maxLogRatio;
	}

	void draw(const DrawArgs& args) override {
		const float w = box.size.x;
		const float h = box.size.y;
		const float padX = mm2px(2.5f);
		const float plotX = padX;
		const float plotW = w - 2.f * padX;

		// 1. Upper band: Interactive Monzo partials + Formant response overlay
		const float specTop = mm2px(4.7f);
		const float specBot = mm2px(13.5f);
		const float specH = specBot - specTop;

		nvgBeginPath(args.vg);
		nvgMoveTo(args.vg, plotX, specBot);
		nvgLineTo(args.vg, plotX + plotW, specBot);
		nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(185, 115, 255, 60) : nvgRGBA(165, 200, 255, 55));
		nvgStrokeWidth(args.vg, 0.7f);
		nvgStroke(args.vg);

		const bool isSub = (mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC);
		const float maxLogRatio = computeMaxLogRatio();

		if (mFormantModeA != FORMANT_OFF || mFormantModeB != FORMANT_OFF) {
			nvgBeginPath(args.vg);
			constexpr int F_PTS = 72;
			const float baseLogRef = isSub ? (LOG2_C4_HZ + 1.f) : LOG2_C4_HZ;
			const float baseLogEval = mFormantKeyTrk ? LOG2_C4_HZ : baseLogRef;
			const PreparedFormant pfA = prepareFormant(mFormantModeA, mFormantFreq, mFormantReso, mFormantKeyTrk);
			const bool blendB = (mMorph > 0.f && mFormantModeB != mFormantModeA);
			const PreparedFormant pfB = blendB ? prepareFormant(mFormantModeB, mFormantFreq, mFormantReso, mFormantKeyTrk) : pfA;
			for (int i = 0; i < F_PTS; i++) {
				const float normX = static_cast<float>(i) / static_cast<float>(F_PTS - 1);
				const float lg = isSub ? ((1.f - normX) * maxLogRatio) : (normX * maxLogRatio);
				const float logF = baseLogEval + (isSub ? -lg : lg);
				float g = evalPreparedFormant(pfA, logF);
				if (blendB) {
					g += (evalPreparedFormant(pfB, logF) - g) * mMorph;
				}
				const float fx = plotX + normX * plotW;
				const float fy = specBot - std::min(1.f, g * 0.52f) * specH;
				if (i == 0) nvgMoveTo(args.vg, fx, fy);
				else nvgLineTo(args.vg, fx, fy);
			}
			nvgStrokeColor(args.vg, nvgRGBA(105, 225, 255, 165));
			nvgStrokeWidth(args.vg, 1.05f);
			nvgStroke(args.vg);
		}

		for (int k = 0; k < mNumPartials; k++) {
			const float a = mAmps[k];
			const bool edited = std::fabs(mUserGain[k] - 1.f) > 0.03f;
			if (a <= 1e-3f && !edited) continue;
			const float r = std::max(1e-4f, mRatios[k]);
			const float lg = isSub ? -std::log2(r) : std::log2(r);
			if (lg < 0.f || lg > maxLogRatio) continue;
			const float normX = isSub ? (1.f - lg / maxLogRatio) : (lg / maxLogRatio);
			const float bx = plotX + normX * plotW;
			const float bh = std::min(1.f, a * 1.45f) * specH;
			const float hue = (isSub ? (-lg) : lg) - std::floor(isSub ? (-lg) : lg);

			if (bh > 0.5f) {
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, bx, specBot);
				nvgLineTo(args.vg, bx, specBot - bh);
				nvgStrokeColor(args.vg, nvgHSLA(hue, 0.95f, 0.58f, 65));
				nvgStrokeWidth(args.vg, 3.0f);
				nvgStroke(args.vg);

				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, bx, specBot);
				nvgLineTo(args.vg, bx, specBot - bh);
				nvgStrokeColor(args.vg, nvgHSLA(hue, 0.90f, 0.64f, 240));
				nvgStrokeWidth(args.vg, 1.35f);
				nvgStroke(args.vg);
			}
			if (edited) {
				nvgBeginPath(args.vg);
				nvgCircle(args.vg, bx, specBot - bh, mm2px(0.45f));
				nvgFillColor(args.vg, mUserGain[k] < 0.05f ? nvgRGBA(255, 95, 130, 220) : nvgRGBA(255, 228, 120, 245));
				nvgFill(args.vg);
			}
		}

		// 2. Lower band: Sethares Dissonance Curve
		const float curveTop = mm2px(15.2f);
		const float curveBot = mm2px(28.3f);
		const float curveH = curveBot - curveTop;

		nvgBeginPath(args.vg);
		nvgMoveTo(args.vg, plotX, curveBot);
		for (int i = 0; i < DISSONANCE_CURVE_POINTS; i++) {
			const float fx = plotX + (static_cast<float>(i) / static_cast<float>(DISSONANCE_CURVE_POINTS - 1)) * plotW;
			const float fy = curveBot - mCurve[i] * curveH;
			nvgLineTo(args.vg, fx, fy);
		}
		nvgLineTo(args.vg, plotX + plotW, curveBot);
		nvgClosePath(args.vg);
		NVGpaint fillGrad = nvgLinearGradient(args.vg, 0.f, curveTop, 0.f, curveBot,
			mLinked ? nvgRGBA(80, 235, 175, 80)
				: (mIsDark ? nvgRGBA(190, 75, 255, 85) : nvgRGBA(95, 185, 255, 80)),
			nvgRGBA(0, 0, 0, 0));
		nvgFillPaint(args.vg, fillGrad);
		nvgFill(args.vg);

		nvgBeginPath(args.vg);
		for (int i = 0; i < DISSONANCE_CURVE_POINTS; i++) {
			const float fx = plotX + (static_cast<float>(i) / static_cast<float>(DISSONANCE_CURVE_POINTS - 1)) * plotW;
			const float fy = curveBot - mCurve[i] * curveH;
			if (i == 0) nvgMoveTo(args.vg, fx, fy);
			else nvgLineTo(args.vg, fx, fy);
		}
		nvgStrokeColor(args.vg, mLinked ? nvgRGBA(145, 255, 210, 240)
			: (mIsDark ? nvgRGBA(238, 200, 255, 245) : nvgRGBA(195, 235, 255, 245)));
		nvgStrokeWidth(args.vg, 1.35f);
		nvgStroke(args.vg);

		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (font) {
			nvgFontFaceId(args.vg, font->handle);
			nvgFontSize(args.vg, 7.8f);
			nvgTextLetterSpacing(args.vg, 0.3f);
			NVGcolor hudCol = mIsDark ? nvgRGBA(210, 178, 250, 195) : nvgRGBA(195, 215, 242, 195);
			NVGcolor linkCol = nvgRGBA(105, 250, 185, 245);

			nvgFillColor(args.vg, mLinked ? linkCol : hudCol);
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
			const char* linkTxt = "STANDALONE";
			if (mLinked) {
				if (mLinkSourceType == 1) {
					linkTxt = mExpanderUseMelody ? "LINKED: CHORD SCALES (MELODY)" : "LINKED: CHORD SCALES (CHORD)";
				}
				else {
					linkTxt = "LINKED TO AUTOTUNER";
				}
			}
			nvgText(args.vg, plotX, mm2px(1.5f), linkTxt, nullptr);

			nvgFillColor(args.vg, hudCol);
			nvgTextAlign(args.vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
			char pBuf[24];
			std::snprintf(pBuf, sizeof(pBuf), "%d PARTIALS", mNumPartials);
			nvgText(args.vg, plotX + plotW, mm2px(1.5f), pBuf, nullptr);

			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM);
			nvgText(args.vg, plotX, h - mm2px(1.2f), "1/1", nullptr);

			nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_BOTTOM);
			const char* curveLbl = (mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC)
				? "UNDERTONE DISSONANCE"
				: (mLatticeMode == XLimitMonzoVCO::LATTICE_FULL ? "FULL MONZO DISSONANCE" : "OVERTONE DISSONANCE");
			nvgText(args.vg, plotX + plotW * 0.5f, h - mm2px(1.2f), curveLbl, nullptr);

			nvgTextAlign(args.vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BOTTOM);
			const int eqPrime = ignoredPrimeForTenneyMetric(mTenneyMetric);
			char eqBuf[16];
			std::snprintf(eqBuf, sizeof(eqBuf), "%d/1", (eqPrime >= 2) ? eqPrime : 2);
			nvgText(args.vg, plotX + plotW, h - mm2px(1.2f), eqBuf, nullptr);
		}
	}
};

struct MonzoOledLiveOverlay : Widget {
	const std::array<float, DISSONANCE_CURVE_POINTS>* mCurve = nullptr;
	float mSpanOct = 1.f;
	std::array<float, PORT_MAX_CHANNELS> mActiveIntervals{};
	int mActiveIntervalCount = 0;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1 || !mCurve || mActiveIntervalCount <= 0) {
			Widget::drawLayer(args, layer);
			return;
		}
		const float padX = mm2px(2.5f);
		const float plotW = box.size.x - 2.f * padX;
		const float curveTop = mm2px(15.2f);
		const float curveBot = mm2px(28.3f);
		const float curveH = curveBot - curveTop;

		for (int c = 0; c < mActiveIntervalCount; c++) {
			float iv = mActiveIntervals[c];
			while (iv > mSpanOct) iv -= mSpanOct;
			if (iv < 0.f || iv > mSpanOct)
				continue;
			const float norm = iv / mSpanOct;
			const int idx = clamp(static_cast<int>(std::round(norm * (DISSONANCE_CURVE_POINTS - 1))), 0, DISSONANCE_CURVE_POINTS - 1);
			const float mx = padX + norm * plotW;
			const float my = curveBot - (*mCurve)[idx] * curveH;
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, mx, my, mm2px(1.25f));
			nvgFillColor(args.vg, nvgRGBA(255, 255, 255, 85));
			nvgFill(args.vg);
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, mx, my, mm2px(0.75f));
			nvgFillColor(args.vg, nvgRGBA(255, 255, 255, 255));
			nvgFill(args.vg);
		}
	}
};

struct MonzoOledDisplay : Widget {
	XLimitMonzoVCO* mModule = nullptr;
	FramebufferWidget* mBezelFb = nullptr;
	MonzoOledBezel* mBezel = nullptr;
	OledLightFramebuffer* mContentFb = nullptr;
	MonzoOledContent* mContent = nullptr;
	MonzoOledLiveOverlay* mLiveOverlay = nullptr;
	MonzoDynamicTooltip mTooltip;

	bool mInit = false;
	bool mLastDark = true;
	uint64_t mLastVersion = 0;
	uint64_t mLastCurveVersion = 0;
	int mLastIvCount = -1;
	bool mDraggingPartials = false;

	MonzoOledDisplay() {
		box.size = mm2px(Vec(94.12f, 33.0f));

		mBezelFb = new FramebufferWidget;
		mBezel = new MonzoOledBezel;
		mBezelFb->box.size = box.size;
		mBezel->box.size = box.size;
		mBezelFb->addChild(mBezel);
		addChild(mBezelFb);

		mContentFb = new OledLightFramebuffer;
		mContent = new MonzoOledContent;
		mContentFb->box.size = box.size;
		mContent->box.size = box.size;
		mContentFb->addChild(mContent);
		addChild(mContentFb);

		mLiveOverlay = new MonzoOledLiveOverlay;
		mLiveOverlay->mCurve = &mContent->mCurve;
		mLiveOverlay->box.size = box.size;
		addChild(mLiveOverlay);
	}

	void setModule(XLimitMonzoVCO* mod) {
		mModule = mod;
		mInit = false;
		mBezelFb->setDirty();
		mContentFb->setDirty();
	}

	void applyPartialDrawAt(Vec pos) {
		if (!mModule) return;
		const float padX = mm2px(2.5f);
		const float plotW = box.size.x - 2.f * padX;
		const float specTop = mm2px(4.7f);
		const float specBot = mm2px(13.5f);
		if (pos.y < specTop - mm2px(1.f) || pos.y > specBot + mm2px(1.5f)) return;

		const bool isSub = (mContent->mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC);
		const float maxLogRatio = mContent->computeMaxLogRatio();
		const float normX = clamp((pos.x - padX) / std::max(1.f, plotW), 0.f, 1.f);
		const float targetLog = isSub ? ((1.f - normX) * maxLogRatio) : (normX * maxLogRatio);

		int bestK = -1;
		float bestDist = 0.25f;
		for (int k = 0; k < mContent->mNumPartials; k++) {
			const float r = std::max(1e-4f, mContent->mRatios[k]);
			const float lg = isSub ? -std::log2(r) : std::log2(r);
			const float d = std::fabs(lg - targetLog);
			if (d < bestDist) {
				bestDist = d;
				bestK = k;
			}
		}
		if (bestK >= 0) {
			const float normY = clamp((specBot - pos.y) / std::max(1.f, specBot - specTop), 0.f, 1.f);
			const float newGain = (normY < 0.08f) ? 0.f : (normY * 2.f);
			mModule->mUserPartialGain[bestK].store(newGain, std::memory_order_relaxed);
			mModule->mUserPartialDirty.store(true, std::memory_order_release);
		}
	}

	void onHover(const event::Hover& e) override {
		if (e.pos.y >= mm2px(4.5f) && e.pos.y <= mm2px(14.5f)) {
			mTooltip.setText("Interactive Partial Editor\nLeft-drag: boost or mute individual Monzo partials | Right-click or Clr: reset");
		}
		else {
			mTooltip.clear();
		}
		e.consume(this);
		Widget::onHover(e);
	}

	void onLeave(const event::Leave& e) override {
		mTooltip.clear();
		Widget::onLeave(e);
	}

	void onButton(const event::Button& e) override {
		if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			if (e.pos.y >= mm2px(4.3f) && e.pos.y <= mm2px(14.5f)) {
				mDraggingPartials = true;
				applyPartialDrawAt(e.pos);
				e.consume(this);
				return;
			}
		}
		else if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_RIGHT) {
			if (e.pos.y >= mm2px(4.3f) && e.pos.y <= mm2px(14.5f)) {
				for (int k = 0; k < MAX_PARTIALS; k++) {
					mModule->mUserPartialGain[k].store(1.f, std::memory_order_relaxed);
				}
				mModule->mUserPartialDirty.store(true, std::memory_order_release);
				e.consume(this);
				return;
			}
		}
		else if (e.action == GLFW_RELEASE && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			mDraggingPartials = false;
		}
		Widget::onButton(e);
	}

	void onDragHover(const event::DragHover& e) override {
		if (mDraggingPartials) {
			applyPartialDrawAt(e.pos);
			e.consume(this);
			return;
		}
		Widget::onDragHover(e);
	}

	void step() override {
		const bool isDark = resolveModuleDark(mModule);
		const bool themeChanged = !mInit || (isDark != mLastDark);
		if (themeChanged) {
			mBezel->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool curveDirty = themeChanged;
		if (mModule) {
			const uint64_t ver = mModule->mUiVersion.load(std::memory_order_acquire);
			if (!mInit || ver != mLastVersion) {
				{
					std::lock_guard<std::mutex> lock(mModule->mUiMutex);
					mContent->mRatios = mModule->mUiRatios;
					mContent->mAmps = mModule->mUiAmps;
					mContent->mUserGain = mModule->mUiUserGain;
					mContent->mNumPartials = mModule->mUiNumPartials;
					mContent->mLinked = mModule->mUiLinked;
					mContent->mLinkSourceType = mModule->mUiLinkSourceType;
					mContent->mExpanderUseMelody = mModule->mUiExpanderUseMelody;
					mContent->mTenneyMetric = mModule->mUiTenneyMetric;
					mContent->mLatticeMode = mModule->mUiLatticeMode;
					mContent->mFormantModeA = mModule->mUiFormantModeA;
					mContent->mFormantModeB = mModule->mUiFormantModeB;
					mContent->mFormantFreq = mModule->mUiFormantFreq;
					mContent->mFormantReso = mModule->mUiFormantReso;
					mContent->mFormantKeyTrk = mModule->mUiFormantKeyTrk;
					mContent->mMorph = mModule->mUiMorph;
				}
				const uint64_t curveVer = mModule->mUiCurveVersion.load(std::memory_order_acquire);
				if (!mInit || curveVer != mLastCurveVersion) {
					const int eqPrime = ignoredPrimeForTenneyMetric(mContent->mTenneyMetric);
					const float spanOct = std::log2(static_cast<float>((eqPrime >= 2) ? eqPrime : 2));
					const float refF0 = (mContent->mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC) ? 523.2511f : 261.6256f;
					computeDissonanceCurve(mContent->mRatios.data(), mContent->mAmps.data(),
						mContent->mNumPartials, refF0, spanOct, mContent->mCurve);
					mLiveOverlay->mSpanOct = spanOct;
					mLastCurveVersion = curveVer;
				}
				mLastVersion = ver;
				curveDirty = true;
			}

			const int ivCount = mModule->mActiveIntervalCount.load(std::memory_order_acquire);
			for (int c = 0; c < ivCount; c++) {
				mLiveOverlay->mActiveIntervals[c] = mModule->mActiveIntervals[c].load(std::memory_order_relaxed);
			}
			mLiveOverlay->mActiveIntervalCount = ivCount;
			mLastIvCount = ivCount;
		}

		if (curveDirty) {
			mContent->mIsDark = isDark;
			mContentFb->setDirty();
		}
		mLastDark = isDark;
		mInit = true;
		Widget::step();
	}
};

// Dirty-cached 8-row inline OLED readouts (0 per-frame NanoVG redraw overhead when idle!)
struct MonzoGenReadoutsBezel : Widget {
	bool mIsDark = true;
	void draw(const DrawArgs& args) override {
		const float pillH = mm2px(6.0f);
		for (int i = 0; i < XLimitMonzoVCO::NUM_GENS; i++) {
			const float cy = mm2px(4.5f + i * 9.0f);
			drawOledPillSlot(args.vg, mm2px(0.0f), cy - pillH * 0.5f, mm2px(16.8f), pillH, mIsDark);
			drawOledPillSlot(args.vg, mm2px(27.0f), cy - pillH * 0.5f, mm2px(15.0f), pillH, mIsDark);
		}
	}
};

struct MonzoGenReadoutsText : Widget {
	bool mIsDark = true;
	bool mLinked = false;
	std::array<int, 8> mH{{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	std::array<int, 8> mS{{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	std::array<int, 8> mLB{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
	std::array<int, 8> mUB{{ 4, 2, 1, 0, 0, 0, 0, 0 }};

	void draw(const DrawArgs& args) override {
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (!font)
			return;

		const NVGcolor activeRatioCol = mLinked
			? nvgRGBA(125, 250, 195, 242)
			: (mIsDark ? nvgRGBA(242, 230, 255, 242) : nvgRGBA(232, 242, 255, 242));
		const NVGcolor activeRangeCol = mLinked
			? nvgRGBA(165, 255, 215, 238)
			: (mIsDark ? nvgRGBA(212, 184, 255, 238) : nvgRGBA(190, 222, 255, 238));
		const NVGcolor dimCol = mIsDark ? nvgRGBA(195, 165, 235, 82) : nvgRGBA(180, 198, 225, 82);

		char buf[24];
		for (int i = 0; i < XLimitMonzoVCO::NUM_GENS; i++) {
			const float cy = mm2px(4.5f + i * 9.0f);
			const bool active = (mLB[i] <= mUB[i]) && (mLB[i] != 0 || mUB[i] != 0);

			int rLen = std::snprintf(buf, sizeof(buf), "%d/%d", mH[i], mS[i]);
			float rSize = (rLen <= 5) ? 10.6f : (rLen <= 7 ? 9.2f : 7.8f);
			drawOledCenteredText(args.vg, font->handle, mm2px(8.4f), cy, buf, rSize, active ? activeRatioCol : dimCol);

			int bLen = std::snprintf(buf, sizeof(buf), "%d..%d", mLB[i], mUB[i]);
			float bSize = (bLen <= 5) ? 10.2f : (bLen <= 6 ? 9.0f : 8.0f);
			drawOledCenteredText(args.vg, font->handle, mm2px(34.5f), cy, buf, bSize, active ? activeRangeCol : dimCol);
		}
	}
};

struct MonzoGenReadouts : Widget {
	XLimitMonzoVCO* mModule = nullptr;
	FramebufferWidget* mBezelFb = nullptr;
	MonzoGenReadoutsBezel* mBezel = nullptr;
	OledLightFramebuffer* mTextFb = nullptr;
	MonzoGenReadoutsText* mText = nullptr;

	bool mInit = false;
	bool mLastDark = true;
	uint64_t mLastVersion = 0;

	MonzoGenReadouts() {
		box.size = mm2px(Vec(43.5f, 72.0f));

		mBezelFb = new FramebufferWidget;
		mBezel = new MonzoGenReadoutsBezel;
		mBezelFb->box.size = box.size;
		mBezel->box.size = box.size;
		mBezelFb->addChild(mBezel);
		addChild(mBezelFb);

		mTextFb = new OledLightFramebuffer;
		mText = new MonzoGenReadoutsText;
		mTextFb->box.size = box.size;
		mText->box.size = box.size;
		mTextFb->addChild(mText);
		addChild(mTextFb);
	}

	void setModule(XLimitMonzoVCO* mod) {
		mModule = mod;
		mInit = false;
		mBezelFb->setDirty();
		mTextFb->setDirty();
	}

	void step() override {
		const bool isDark = resolveModuleDark(mModule);
		const bool themeChanged = !mInit || (isDark != mLastDark);
		if (themeChanged) {
			mBezel->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool textDirty = themeChanged;
		if (mModule) {
			const uint64_t ver = mModule->mUiVersion.load(std::memory_order_acquire);
			if (!mInit || ver != mLastVersion) {
				std::lock_guard<std::mutex> lock(mModule->mUiMutex);
				if (mText->mH != mModule->mUiDispH || mText->mS != mModule->mUiDispS
					|| mText->mLB != mModule->mUiDispLB || mText->mUB != mModule->mUiDispUB
					|| mText->mLinked != mModule->mUiLinked) {
					mText->mH = mModule->mUiDispH;
					mText->mS = mModule->mUiDispS;
					mText->mLB = mModule->mUiDispLB;
					mText->mUB = mModule->mUiDispUB;
					mText->mLinked = mModule->mUiLinked;
					textDirty = true;
				}
				mLastVersion = ver;
			}
		}

		if (textDirty) {
			mText->mIsDark = isDark;
			mTextFb->setDirty();
		}
		mLastDark = isDark;
		mInit = true;
		Widget::step();
	}
};

struct XLimitMonzoVCOWidget : ModuleWidget {
	using Screw = VsScrew<XLimitMonzoVCO>;
	using Port = VsPort<XLimitMonzoVCO>;
	using MonzoDrop = OledDropdownParam<XLimitMonzoVCO>;
	using Slider = VsSlider<XLimitMonzoVCO>;

	XLimitMonzoVCOWidget(XLimitMonzoVCO* module) {
		setModule(module);
		setPanel(new VsPanel<XLimitMonzoVCO>(module, pluginInstance,
			"res/XLimitMonzoVCO.svg", "res/XLimitMonzoVCO-dark.svg"));

		auto addScrew = [&](Vec pos) {
			Screw* s = createWidget<Screw>(pos);
			s->setModule(module);
			addChild(s);
		};
		addScrew(Vec(RACK_GRID_WIDTH, 0));
		addScrew(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0));
		addScrew(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));
		addScrew(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));

		// === Column 1 (x = 4.6..70.2 mm): 8-Row Monzo Table (1-to-1 aligned with Autotuner!) ===
		auto* readouts = createWidget<MonzoGenReadouts>(mm2px(Vec(26.3f, 21.5f)));
		readouts->setModule(module);
		addChild(readouts);

		for (int i = 0; i < XLimitMonzoVCO::NUM_GENS; i++) {
			const float y = 26.0f + i * 9.0f;
			addParam(createParamCentered<Trimpot>(mm2px(Vec(13.5f, y)), module, XLimitMonzoVCO::H0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(21.8f, y)), module, XLimitMonzoVCO::S0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(48.8f, y)), module, XLimitMonzoVCO::D0_PARAM + i));
		}

		// === Column 2 (x = 73.6..168.12 mm): Interactive Multi-View OLED & Core Spectrum Controls ===
		auto* oled = createWidget<MonzoOledDisplay>(mm2px(Vec(74.0f, 21.5f)));
		oled->setModule(module);
		addChild(oled);

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(80.5f, 60.6f)), module, XLimitMonzoVCO::LINK_PARAM, XLimitMonzoVCO::LINK_LIGHT));

		static const char* latShort[3] = { "OVERTONE", "SUBHARMONIC", "FULL LATTICE" };
		static const char* latMenu[3] = {
			"Overtone lattice (e >= 0, default)",
			"Subharmonic / undertone lattice (e <= 0)",
			"Full lattice (signed e, experimental)"
		};
		MonzoDrop* latDrop = createParamCentered<MonzoDrop>(
			mm2px(Vec(114.5f, 60.6f)), module, XLimitMonzoVCO::LATTICE_PARAM);
		latDrop->configure(Vec(50.0f, 6.2f), XLimitMonzoVCO::LATTICE_PARAM, 3,
			XLimitMonzoVCO::LATTICE_OVERTONE, "Lattice mode", latShort, latMenu);
		addParam(latDrop);

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(147.0f, 60.6f)), module, XLimitMonzoVCO::DEROUGH_PARAM, XLimitMonzoVCO::DEROUGH_LIGHT));
		addInput(createInputCentered<Port>(mm2px(Vec(161.0f, 60.6f)), module, XLimitMonzoVCO::DEROUGH_CV_INPUT));

		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(85.5f, 76.0f)), module, XLimitMonzoVCO::PARTIALS_PARAM));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(109.2f, 76.0f)), module, XLimitMonzoVCO::SPREAD_PARAM));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(132.9f, 76.0f)), module, XLimitMonzoVCO::TILT_PARAM));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(156.6f, 76.0f)), module, XLimitMonzoVCO::TENNEY_BIAS_PARAM));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(80.5f, 89.8f)), module, XLimitMonzoVCO::PARTIALS_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(89.8f, 89.8f)), module, XLimitMonzoVCO::PARTIALS_CV_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(104.2f, 89.8f)), module, XLimitMonzoVCO::SPREAD_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(113.5f, 89.8f)), module, XLimitMonzoVCO::SPREAD_CV_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(127.9f, 89.8f)), module, XLimitMonzoVCO::TILT_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(137.2f, 89.8f)), module, XLimitMonzoVCO::TILT_CV_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(151.6f, 89.8f)), module, XLimitMonzoVCO::TENNEY_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(160.9f, 89.8f)), module, XLimitMonzoVCO::TENNEY_CV_INPUT));

		// === Column 3 (x = 171.5..330.68 mm): Spectral Sculpt & Space 66 HP Flagship Deck ===
		// Row 1 (cy = 25.5 mm): Formant Dropdown, Phase Dropdown, KeyTrk Latch, Clr Button
		static const char* fmtShort[NUM_FORMANT_MODES] = { "OFF", "VOCAL", "CHOIR", "STRING", "BELL", "COMB" };
		static const char* fmtMenu[NUM_FORMANT_MODES] = {
			"Off (pure Monzo spectrum)",
			"Vocal (u -> o -> a -> e -> i vowel sweep)",
			"Choir (cathedral dual formant + air)",
			"Bowed String (cello -> violin acoustic body)",
			"Bell (metallic chime resonance)",
			"Comb / Phaser (liquid spectral notches)"
		};
		MonzoDrop* fmtDrop = createParamCentered<MonzoDrop>(
			mm2px(Vec(202.0f, 25.5f)), module, XLimitMonzoVCO::FORMANT_MODE_PARAM);
		fmtDrop->configure(Vec(54.0f, 6.0f), XLimitMonzoVCO::FORMANT_MODE_PARAM, NUM_FORMANT_MODES,
			FORMANT_OFF, "Spectral Formant Body", fmtShort, fmtMenu);
		addParam(fmtDrop);

		static const char* phsShort[NUM_PHASE_MODES] = { "ZERO", "WARM", "DISPERSE", "FREE" };
		static const char* phsMenu[NUM_PHASE_MODES] = {
			"Zero (coherent punchy sync)",
			"Warm (golden-angle low-crest bass)",
			"Dispersed (Schroeder liquid phase)",
			"Free (per-voice ensemble spread)"
		};
		MonzoDrop* phsDrop = createParamCentered<MonzoDrop>(
			mm2px(Vec(261.0f, 25.5f)), module, XLimitMonzoVCO::PHASE_MODE_PARAM);
		phsDrop->configure(Vec(50.0f, 6.0f), XLimitMonzoVCO::PHASE_MODE_PARAM, NUM_PHASE_MODES,
			PHASE_WARM, "Partial Phase Mode", phsShort, phsMenu);
		addParam(phsDrop);

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<BlueLight>>>(
			mm2px(Vec(301.5f, 25.5f)), module, XLimitMonzoVCO::FORMANT_KEYTRK_PARAM, XLimitMonzoVCO::KEYTRK_LIGHT));
		addParam(createParamCentered<TL1105>(mm2px(Vec(319.5f, 25.5f)), module, XLimitMonzoVCO::CLEAR_EDIT_PARAM));

		// Row 2 (cy = 50.0 mm, aligned with Chord Scales!): 14 Color-Coded Vertical Cosmic Faders in 3 Banks
		// SPECTRAL (5): Formant, Reso, Fold, Stretch, Prime
		auto* sFmt = createParamCentered<Slider>(mm2px(Vec(177.7f, 50.0f)), module, XLimitMonzoVCO::FORMANT_FREQ_PARAM);
		sFmt->configure(Vec(7.2f, 22.2f), nvgRGB(105, 220, 255), nvgRGB(30, 155, 225), 0.45f, 5);
		addParam(sFmt);

		auto* sRso = createParamCentered<Slider>(mm2px(Vec(188.6f, 50.0f)), module, XLimitMonzoVCO::FORMANT_RESO_PARAM);
		sRso->configure(Vec(7.2f, 22.2f), nvgRGB(88, 185, 255), nvgRGB(28, 125, 215), 0.45f, 5);
		addParam(sRso);

		auto* sFld = createParamCentered<Slider>(mm2px(Vec(199.5f, 50.0f)), module, XLimitMonzoVCO::FOLD_PARAM);
		sFld->configure(Vec(7.2f, 22.2f), nvgRGB(255, 110, 118), nvgRGB(225, 58, 72), 0.f, 5);
		addParam(sFld);

		auto* sStr = createParamCentered<Slider>(mm2px(Vec(210.4f, 50.0f)), module, XLimitMonzoVCO::STRETCH_PARAM);
		sStr->configure(Vec(7.2f, 22.2f), nvgRGB(255, 204, 78), nvgRGB(235, 165, 30), 0.5f, 5);
		addParam(sStr);

		auto* sPrm = createParamCentered<Slider>(mm2px(Vec(221.3f, 50.0f)), module, XLimitMonzoVCO::PRIME_COLOR_PARAM);
		sPrm->configure(Vec(7.2f, 22.2f), nvgRGB(190, 115, 255), nvgRGB(145, 70, 235), 0.5f, 5);
		addParam(sPrm);

		// ENVELOPE (3): Attack, Decay, Damp
		auto* sAtk = createParamCentered<Slider>(mm2px(Vec(234.6f, 50.0f)), module, XLimitMonzoVCO::ATTACK_PARAM);
		sAtk->configure(Vec(7.2f, 22.2f), nvgRGB(255, 175, 92), nvgRGB(230, 125, 38), 0.f, 5);
		addParam(sAtk);

		auto* sDcy = createParamCentered<Slider>(mm2px(Vec(245.5f, 50.0f)), module, XLimitMonzoVCO::DECAY_PARAM);
		sDcy->configure(Vec(7.2f, 22.2f), nvgRGB(255, 132, 82), nvgRGB(230, 88, 40), 0.f, 5);
		addParam(sDcy);

		auto* sDmp = createParamCentered<Slider>(mm2px(Vec(256.4f, 50.0f)), module, XLimitMonzoVCO::DAMP_PARAM);
		sDmp->configure(Vec(7.2f, 22.2f), nvgRGB(255, 112, 135), nvgRGB(220, 65, 92), 0.5f, 5);
		addParam(sDmp);

		// SPACE & VOICE (6): Width, Drift, Breath, Sub, Morph, Super
		auto* sWid = createParamCentered<Slider>(mm2px(Vec(269.7f, 50.0f)), module, XLimitMonzoVCO::WIDTH_PARAM);
		sWid->configure(Vec(7.2f, 22.2f), nvgRGB(105, 250, 185), nvgRGB(40, 190, 135), 0.35f, 5);
		addParam(sWid);

		auto* sDrf = createParamCentered<Slider>(mm2px(Vec(280.6f, 50.0f)), module, XLimitMonzoVCO::DRIFT_PARAM);
		sDrf->configure(Vec(7.2f, 22.2f), nvgRGB(90, 232, 215), nvgRGB(32, 175, 160), 0.08f, 5);
		addParam(sDrf);

		auto* sBrt = createParamCentered<Slider>(mm2px(Vec(291.5f, 50.0f)), module, XLimitMonzoVCO::BREATH_PARAM);
		sBrt->configure(Vec(7.2f, 22.2f), nvgRGB(155, 245, 120), nvgRGB(85, 185, 55), 0.f, 5);
		addParam(sBrt);

		auto* sSub = createParamCentered<Slider>(mm2px(Vec(302.4f, 50.0f)), module, XLimitMonzoVCO::SUB_PARAM);
		sSub->configure(Vec(7.2f, 22.2f), nvgRGB(130, 155, 255), nvgRGB(72, 102, 225), 0.f, 5);
		addParam(sSub);

		auto* sMrp = createParamCentered<Slider>(mm2px(Vec(313.3f, 50.0f)), module, XLimitMonzoVCO::MORPH_PARAM);
		sMrp->configure(Vec(7.2f, 22.2f), nvgRGB(255, 105, 185), nvgRGB(235, 70, 145), 0.f, 5);
		addParam(sMrp);

		auto* sSup = createParamCentered<Slider>(mm2px(Vec(324.2f, 50.0f)), module, XLimitMonzoVCO::SUPER_PARAM);
		sSup->configure(Vec(7.2f, 22.2f), nvgRGB(255, 190, 70), nvgRGB(225, 130, 20), 0.f, 5);
		addParam(sSup);

		// Rows 3-4 (cy = 74.2 & 85.8 mm): 14 Bipolar CV Attenuverters paired vertically above their 14 CV Jacks
		addParam(createParamCentered<Trimpot>(mm2px(Vec(177.7f, 74.2f)), module, XLimitMonzoVCO::FORMANT_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(188.6f, 74.2f)), module, XLimitMonzoVCO::RESO_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(199.5f, 74.2f)), module, XLimitMonzoVCO::FOLD_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(210.4f, 74.2f)), module, XLimitMonzoVCO::STRETCH_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(221.3f, 74.2f)), module, XLimitMonzoVCO::PRIME_CV_PARAM));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(234.6f, 74.2f)), module, XLimitMonzoVCO::ATTACK_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(245.5f, 74.2f)), module, XLimitMonzoVCO::DECAY_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(256.4f, 74.2f)), module, XLimitMonzoVCO::DAMP_CV_PARAM));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(269.7f, 74.2f)), module, XLimitMonzoVCO::WIDTH_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(280.6f, 74.2f)), module, XLimitMonzoVCO::DRIFT_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(291.5f, 74.2f)), module, XLimitMonzoVCO::BREATH_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(302.4f, 74.2f)), module, XLimitMonzoVCO::SUB_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(313.3f, 74.2f)), module, XLimitMonzoVCO::MORPH_CV_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(324.2f, 74.2f)), module, XLimitMonzoVCO::SUPER_CV_PARAM));

		addInput(createInputCentered<Port>(mm2px(Vec(177.7f, 85.8f)), module, XLimitMonzoVCO::FORMANT_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(188.6f, 85.8f)), module, XLimitMonzoVCO::RESO_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(199.5f, 85.8f)), module, XLimitMonzoVCO::FOLD_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(210.4f, 85.8f)), module, XLimitMonzoVCO::STRETCH_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(221.3f, 85.8f)), module, XLimitMonzoVCO::PRIME_CV_INPUT));

		addInput(createInputCentered<Port>(mm2px(Vec(234.6f, 85.8f)), module, XLimitMonzoVCO::ATTACK_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(245.5f, 85.8f)), module, XLimitMonzoVCO::DECAY_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(256.4f, 85.8f)), module, XLimitMonzoVCO::DAMP_CV_INPUT));

		addInput(createInputCentered<Port>(mm2px(Vec(269.7f, 85.8f)), module, XLimitMonzoVCO::WIDTH_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(280.6f, 85.8f)), module, XLimitMonzoVCO::DRIFT_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(291.5f, 85.8f)), module, XLimitMonzoVCO::BREATH_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(302.4f, 85.8f)), module, XLimitMonzoVCO::SUB_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(313.3f, 85.8f)), module, XLimitMonzoVCO::MORPH_CV_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(324.2f, 85.8f)), module, XLimitMonzoVCO::SUPER_CV_INPUT));

		// === Bottom Row (y = 100.0..122.5 mm): EVERY control aligned on exact cy = 111.5 mm baseline! ===
		// Under Col 1 (4.6..70.2): In (V/Oct, Gate, Sync) + Pitch & Fine
		addInput(createInputCentered<Port>(mm2px(Vec(11.7f, 111.5f)), module, XLimitMonzoVCO::VOCT_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(25.7f, 111.5f)), module, XLimitMonzoVCO::GATE_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(39.7f, 111.5f)), module, XLimitMonzoVCO::SYNC_INPUT));

		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(57.4f, 111.5f)), module, XLimitMonzoVCO::PITCH_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(68.4f, 111.5f)), module, XLimitMonzoVCO::FINE_PARAM));

		// Under Col 2 (73.6..168.12): Inline FM Unit (FM -> FM ± -> Mode) + Timbre A/B Bank
		addInput(createInputCentered<Port>(mm2px(Vec(82.1f, 111.5f)), module, XLimitMonzoVCO::FM_INPUT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(93.1f, 111.5f)), module, XLimitMonzoVCO::FM_DEPTH_PARAM));
		static const char* fmShort[NUM_FM_MODES] = { "TZ-FM", "PM", "SELF" };
		static const char* fmMenu[NUM_FM_MODES] = {
			"TZ-FM (Thru-Zero Linear FM; auto Self-FB when unplugged)",
			"PM (True Phase Modulation; auto Self-FB when unplugged)",
			"SELF (Always Internal Self-Phase-Feedback via FM ±)"
		};
		MonzoDrop* fmDrop = createParamCentered<MonzoDrop>(
			mm2px(Vec(109.2f, 111.5f)), module, XLimitMonzoVCO::FM_MODE_PARAM);
		fmDrop->configure(Vec(18.0f, 6.0f), XLimitMonzoVCO::FM_MODE_PARAM, NUM_FM_MODES,
			FM_TZ_LIN, "FM / Self-Feedback Mode", fmShort, fmMenu);
		addParam(fmDrop);

		// Timbre A/B Capture Bank (x = 124.9..141.9 mm)
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(129.5f, 111.5f)), module, XLimitMonzoVCO::STORE_A_PARAM, XLimitMonzoVCO::STORE_A_LIGHT));
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(137.3f, 111.5f)), module, XLimitMonzoVCO::STORE_B_PARAM, XLimitMonzoVCO::STORE_B_LIGHT));

		// 5-Jack Stereo + Clean Sub Out Box (x = 219.2..296.2 mm) + V's World Logo, then Supersaw Box (x = 148.5..212.5 mm). 6.7 mm between all groups
		addOutput(createOutputCentered<Port>(mm2px(Vec(227.7f, 111.5f)), module, XLimitMonzoVCO::POLY_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(242.7f, 111.5f)), module, XLimitMonzoVCO::POLY_R_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(257.7f, 111.5f)), module, XLimitMonzoVCO::MIX_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(272.7f, 111.5f)), module, XLimitMonzoVCO::MIX_R_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(287.7f, 111.5f)), module, XLimitMonzoVCO::SUB_OUTPUT));

		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(155.1f, 111.5f)), module, XLimitMonzoVCO::VOICES_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(164.5f, 111.5f)), module, XLimitMonzoVCO::VOICES_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(173.9f, 111.5f)), module, XLimitMonzoVCO::VOICES_CV_INPUT));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(187.1f, 111.5f)), module, XLimitMonzoVCO::DETUNE_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(196.5f, 111.5f)), module, XLimitMonzoVCO::DETUNE_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(205.9f, 111.5f)), module, XLimitMonzoVCO::DETUNE_CV_INPUT));
	}

	void appendContextMenu(Menu* menu) override {
		auto* module = getModule<XLimitMonzoVCO>();
		if (!module)
			return;

		menu->addChild(new MenuSeparator);
		static const char* srcLabels[3] = {
			"Auto (Left=Melody, Right=Chord)",
			"Chord / Primary",
			"Melody (from Chord Scales)"
		};
		int curSrc = module->mExpanderSource.load(std::memory_order_relaxed);
		menu->addChild(createSubmenuItem("Expander V/Oct source", srcLabels[clamp(curSrc, 0, 2)],
			[=](Menu* subMenu) {
				int cur = module->mExpanderSource.load(std::memory_order_relaxed);
				for (int i = 0; i < 3; i++) {
					subMenu->addChild(createCheckMenuItem(srcLabels[i], "",
						[=]() { return cur == i; },
						[=]() { module->mExpanderSource.store(i, std::memory_order_relaxed); }
					));
				}
			}
		));
		menu->addChild(createSubmenuItem("Supersaw beating", module->mSwarmHarmonic.load(std::memory_order_relaxed) ? "Harmonic" : "Classic",
			[=](Menu* subMenu) {
				static const char* names[2] = { "Harmonic (beat rates stay in just ratios, calm top)", "Classic (same cents for all partials)" };
				for (int i = 0; i < 2; i++) {
					subMenu->addChild(createCheckMenuItem(names[i], "",
						[=]() { return module->mSwarmHarmonic.load(std::memory_order_relaxed) == (i == 0); },
						[=]() { module->mSwarmHarmonic.store(i == 0, std::memory_order_relaxed); }
					));
				}
			}
		));
		menu->addChild(createSubmenuItem("Timbre A / B Snapshots",
			module->mHasStoredA ? "A & B Stored" : "A = Live Knobs",
			[=](Menu* subMenu) {
				subMenu->addChild(createMenuItem("Recall Timbre A to Panel", "", [=]() {
					module->applyTimbreToPanel(module->mSnapA);
				}));
				subMenu->addChild(createMenuItem("Recall Timbre B to Panel", "", [=]() {
					module->applyTimbreToPanel(module->mSnapB);
				}));
				subMenu->addChild(createMenuItem("Unlock Timbre A (Follow Live Knobs)", "", [=]() {
					module->mHasStoredA = false;
					module->mHasRefSnap = false;
					module->mUserPartialDirty.store(true, std::memory_order_release);
				}, !module->mHasStoredA));
			}
		));
		vsworld::appendGlobalPanelThemeMenu(menu);
	}
};

} // namespace

Model* modelXLimitMonzoVCO = createModel<XLimitMonzoVCO, XLimitMonzoVCOWidget>("XLimitMonzoVCO");
