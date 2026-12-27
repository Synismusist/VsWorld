#include "plugin.hpp"
#include "VsWorldExpander.hpp"
#include "VsWorldUi.hpp"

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
		PARAMS_LEN
	};
	enum InputId {
		VIN_INPUT,
		ROOT_INPUT,
		GATE_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		VOUT_OUTPUT,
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

	// Scale prime basis saved for pairwise Tenney chord solving
	int mNumPrimes = 0;
	std::array<float, MAX_UNIQUE_PRIMES> mUniqueLog2{};
	std::array<std::array<int8_t, MAX_UNIQUE_PRIMES>, NUM_GENERATORS> mGenPrimeExp{};

	// Reusable scratch buffers for zero-allocation chord solving
	std::array<std::array<ChordCandidate, CHORD_MAX_CANDS>, PORT_MAX_CHANNELS> mChordCands{};
	std::array<int, PORT_MAX_CHANNELS> mChordCandCounts{};
	std::array<float, CHORD_MAX_PAIRS * CHORD_MAX_CANDS * CHORD_MAX_CANDS> mPairDist{};

	mutable std::mutex mDisplayMutex;
	std::atomic<uint64_t> mScaleVersion{0};
	std::array<std::atomic<float>, PORT_MAX_CHANNELS> mAnglesUsed{};
	std::atomic<int> mAnglesUsedCount{0};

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
	uint64_t mLastPublishedExpanderVersion = 0;
	float mLastPublishedExpanderRoot = -999.f;
	bool mLastPublishedExpanderGate = false;
	uint16_t mLastPublishedExpanderMask = 0xFFFFu;
	int mLastPublishedExpanderChannels = -1;
	std::array<float, PORT_MAX_CHANNELS> mLastPublishedExpanderVout{};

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

		configInput(VIN_INPUT, "V/Oct");
		configInput(ROOT_INPUT, "Root V/Oct");
		configInput(GATE_INPUT, "Polyphonic Gate (optional — restricts chord solving & display to held voices)");
		configOutput(VOUT_OUTPUT, "V/Oct");

		configBypass(VIN_INPUT, VOUT_OUTPUT);

		leftExpander.producerMessage = &mLeftExpanderMsg[0];
		leftExpander.consumerMessage = &mLeftExpanderMsg[1];
		rightExpander.producerMessage = &mRightExpanderMsg[0];
		rightExpander.consumerMessage = &mRightExpanderMsg[1];

		mParamDivider.setDivision(PARAM_CHECK_DIV);
	}

	void publishExpanderMessage(float rootF, bool gateConnected, uint16_t activeMask, int channels) {
		const uint64_t ver = mScaleVersion.load(std::memory_order_relaxed);
		bool changed = (ver != mLastPublishedExpanderVersion)
			|| (rootF != mLastPublishedExpanderRoot)
			|| (gateConnected != mLastPublishedExpanderGate)
			|| (activeMask != mLastPublishedExpanderMask)
			|| (channels != mLastPublishedExpanderChannels);
		if (!changed) {
			for (int c = 0; c < channels; c++) {
				if (mCachedVout[c] != mLastPublishedExpanderVout[c]) {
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
			msg->scaleVersion = ver;
			msg->tenneyMetric = getTenneyMetric();
			msg->rootVoltage = rootF;
			msg->gateConnected = gateConnected;
			msg->activeMask = activeMask;
			msg->voutChannels = channels;
			for (int c = 0; c < channels; c++) {
				msg->vout[c] = mCachedVout[c];
			}
			for (int i = 0; i < NUM_GENERATORS; i++) {
				msg->h[i] = static_cast<int>(mCurrParams[i]);
				msg->s[i] = static_cast<int>(mCurrParams[8 + i]);
				msg->lb[i] = static_cast<int>(mCurrParams[16 + i]);
				msg->ub[i] = static_cast<int>(mCurrParams[24 + i]);
			}
		};
		fillMsg(static_cast<vsworld::AutotunerExpanderMessage*>(leftExpander.producerMessage));
		leftExpander.requestMessageFlip();
		fillMsg(static_cast<vsworld::AutotunerExpanderMessage*>(rightExpander.producerMessage));
		rightExpander.requestMessageFlip();
		mLastPublishedExpanderVersion = ver;
		mLastPublishedExpanderRoot = rootF;
		mLastPublishedExpanderGate = gateConnected;
		mLastPublishedExpanderMask = activeMask;
		mLastPublishedExpanderChannels = channels;
		for (int c = 0; c < channels; c++) {
			mLastPublishedExpanderVout[c] = mCachedVout[c];
		}
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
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

	void copyScaleAngles(std::vector<float>& angles, std::vector<float>& anglesSpiral) const {
		std::lock_guard<std::mutex> lock(mDisplayMutex);
		angles = mAngles;
		anglesSpiral = mAnglesSpiral;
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
		filterAngles(mVoltageList, newAngles, 0.0, 1.0);
		filterAngles(mVoltageList, newAnglesSpiral, -1.001, 2.0);
		{
			std::lock_guard<std::mutex> lock(mDisplayMutex);
			mAngles.swap(newAngles);
			mAnglesSpiral.swap(newAnglesSpiral);
		}
		mScaleVersion.fetch_add(1, std::memory_order_release);

		mVoltageListZeroIdx = findClosestToZeroIndex(mVoltageList);
		mBuiltMonzoCount.store(mVoltageList.size(), std::memory_order_relaxed);
		return true;
	}

	double findClosestInSorted(double target) const {
		const auto& vec = mVoltageList;
		if (vec.empty())
			return target;

		auto lower = std::lower_bound(vec.begin(), vec.end(), target,
			[](const Monzo& a, double b) { return a.pitch < b; });

		if (lower == vec.end())
			return vec.back().pitch;
		if (lower == vec.begin())
			return vec.front().pitch;

		double prev = (lower - 1)->pitch;
		double next = lower->pitch;
		return (std::abs(prev - target) < std::abs(next - target)) ? prev : next;
	}

	double findClosestGuess(double target, double bounds) const {
		const auto& vec = mVoltageList;
		if (vec.empty())
			return target;

		auto lower = std::lower_bound(vec.begin(), vec.end(), target - bounds,
			[](const Monzo& a, double b) { return a.pitch < b; });
		auto upper = std::lower_bound(lower, vec.end(), target + bounds,
			[](const Monzo& a, double b) { return a.pitch < b; });

		if (lower == upper) {
			// No monzo within [target - bounds, target + bounds); lower is already lower_bound(target)
			if (lower == vec.end())
				return vec.back().pitch;
			if (lower == vec.begin())
				return vec.front().pitch;
			double prev = (lower - 1)->pitch;
			double next = lower->pitch;
			return (std::abs(prev - target) < std::abs(next - target)) ? prev : next;
		}

		auto minValueIt = std::min_element(lower, upper,
			[](const Monzo& a, const Monzo& b) { return a.tenney < b.tenney; });
		return minValueIt->pitch;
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

	void solveChordGuess(int channels, const double* targets, double bounds, bool includeRoot, double* outHarmonics) {
		const auto& vec = mVoltageList;
		if (vec.empty()) {
			for (int c = 0; c < channels; c++) {
				outHarmonics[c] = targets[c];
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
				const Monzo* chosen = nullptr;
				if (lower == vec.end())
					chosen = &vec.back();
				else if (lower == vec.begin())
					chosen = &vec.front();
				else {
					double prev = (lower - 1)->pitch;
					double next = lower->pitch;
					chosen = (std::abs(prev - target) < std::abs(next - target)) ? &(*(lower - 1)) : &(*lower);
				}
				ChordCandidate& cand = mChordCands[c][0];
				cand.pitch = chosen->pitch;
				const float err = static_cast<float>(std::abs(chosen->pitch - target));
				cand.rootTenney = includeRoot ? chosen->tenney : (err * 1e-2f + chosen->tenney * 1e-4f);
				cand.tiePenalty = includeRoot ? (err * 1e-3f) : 0.f;
				fillCandidatePrimeExp(*chosen, cand);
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

			for (auto it = lower; it != upper; ++it) {
				const float key = it->tenney + static_cast<float>(std::abs(it->pitch - target)) * 1e-3f;
				insertUnique(&(*it), key, tenneySlots);
			}

			if (!includeRoot && count < CHORD_MAX_CANDS) {
				// Also add closest-pitch candidates (for keys far from Root)
				std::array<const Monzo*, 4> nearPtrs{};
				std::array<float, 4> nearErrs{};
				int nearCount = 0;
				for (auto it = lower; it != upper; ++it) {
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

		for (int c = 0; c < channels; c++) {
			outHarmonics[c] = mChordCands[c][bestChoice[c]].pitch;
		}
	}

	void process(const ProcessArgs& args) override {
		const bool forced = mForceParamCheck.exchange(false, std::memory_order_acquire);
		if (forced || mParamDivider.process()) {
			updateCurrentParams();
			updateButtonLights();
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
				}
				else {
					mHistoricParams = mCurrParams;
					mLastBuiltTenneyMetric = curMetric;
					mScaleBuilt = false;
					mOutOfMemory = true;
					lights[MONZO_LIGHT].setBrightness(1.f);
				}
			}
		}

		const int channels = std::max(1, inputs[VIN_INPUT].getChannels());
		outputs[VOUT_OUTPUT].setChannels(channels);

		const float rootF = inputs[ROOT_INPUT].getVoltage();
		const double baseVoltage = static_cast<double>(rootF);
		const uint64_t scaleVersion = mScaleVersion.load(std::memory_order_relaxed);
		const ProcessMode mode = mActiveMode;
		const ChordMode chordMode = (mode == MODE_GUESS && channels > 1) ? mChordMode : CHORD_OFF;
		const int modeKey = static_cast<int>(mode) + (static_cast<int>(chordMode) * 16);
		const double modeParam = (mode == MODE_GUESS) ? mGuessBoundsOct
			: (mode == MODE_REMAP) ? mRemapKeysPerOct
			: 0.0;

		const bool globalDirty = (scaleVersion != mCachedScaleVersion)
			|| (modeKey != mCachedMode)
			|| (modeParam != mCachedModeParam)
			|| (rootF != mCachedRoot);

		// Optional polyphonic Gate input: when connected, only held voices (gate >= 0.5V)
		// participate in pairwise Tenney chord solving and the Tuning Circle display.
		// Released voices hold their last quantized voltage for smooth ADSR release tails.
		const bool gateConnected = inputs[GATE_INPUT].isConnected();
		uint16_t activeMask = 0;
		std::array<int, PORT_MAX_CHANNELS> activeIdx{};
		int activeCount = 0;
		for (int c = 0; c < channels; c++) {
			const bool active = !gateConnected || (inputs[GATE_INPUT].getPolyVoltage(c) >= 0.5f);
			if (active) {
				activeMask |= static_cast<uint16_t>(1u << c);
				activeIdx[activeCount++] = c;
			}
		}

		const bool maskChanged = (gateConnected != mCachedGateConnected)
			|| (activeMask != mCachedActiveMask)
			|| (channels != mCachedChannels);

		if (chordMode != CHORD_OFF) {
			bool anyActiveChanged = globalDirty || maskChanged;
			std::array<float, PORT_MAX_CHANNELS> vins{};
			for (int c = 0; c < channels; c++) {
				vins[c] = inputs[VIN_INPUT].getPolyVoltage(c);
				const bool active = ((activeMask >> c) & 1u) != 0;
				if (!active && !mChannelValid[c]) {
					// Initialize unseen inactive channel once so it never outputs stale 0V
					const double h = findClosestGuess(static_cast<double>(vins[c]) - baseVoltage, mGuessBoundsOct);
					mCachedVin[c] = vins[c];
					mCachedHarmonic[c] = static_cast<float>(h);
					mCachedVout[c] = static_cast<float>(clampD(baseVoltage + h, -10.0, 10.0));
					mChannelValid[c] = true;
				}
				if (active && (!mChannelValid[c] || vins[c] != mCachedVin[c])) {
					anyActiveChanged = true;
				}
			}

			if (!anyActiveChanged) {
				for (int c = 0; c < channels; c++) {
					outputs[VOUT_OUTPUT].setVoltage(mCachedVout[c], c);
				}
				publishExpanderMessage(rootF, gateConnected, activeMask, channels);
				return;
			}

			if (activeCount >= 2) {
				std::array<double, PORT_MAX_CHANNELS> activeTargets{};
				std::array<double, PORT_MAX_CHANNELS> activeHarmonics{};
				for (int i = 0; i < activeCount; i++) {
					activeTargets[i] = static_cast<double>(vins[activeIdx[i]]) - baseVoltage;
				}
				solveChordGuess(activeCount, activeTargets.data(), mGuessBoundsOct, chordMode == CHORD_WITH_ROOT, activeHarmonics.data());

				for (int i = 0; i < activeCount; i++) {
					const int c = activeIdx[i];
					const float voutF = static_cast<float>(clampD(baseVoltage + activeHarmonics[i], -10.0, 10.0));
					mCachedVin[c] = vins[c];
					mCachedVout[c] = voutF;
					mCachedHarmonic[c] = static_cast<float>(activeHarmonics[i]);
					mChannelValid[c] = true;
					mAnglesUsed[i].store(mCachedHarmonic[c], std::memory_order_relaxed);
				}
			}
			else if (activeCount == 1) {
				const int c = activeIdx[0];
				const double h = findClosestGuess(static_cast<double>(vins[c]) - baseVoltage, mGuessBoundsOct);
				const float voutF = static_cast<float>(clampD(baseVoltage + h, -10.0, 10.0));
				mCachedVin[c] = vins[c];
				mCachedVout[c] = voutF;
				mCachedHarmonic[c] = static_cast<float>(h);
				mChannelValid[c] = true;
				mAnglesUsed[0].store(mCachedHarmonic[c], std::memory_order_relaxed);
			}

			for (int c = 0; c < channels; c++) {
				outputs[VOUT_OUTPUT].setVoltage(mCachedVout[c], c);
			}
			mAnglesUsedCount.store(activeCount, std::memory_order_release);

			mCachedScaleVersion = scaleVersion;
			mCachedMode = modeKey;
			mCachedModeParam = modeParam;
			mCachedRoot = rootF;
			mCachedChannels = channels;
			mCachedActiveMask = activeMask;
			mCachedGateConnected = gateConnected;
			publishExpanderMessage(rootF, gateConnected, activeMask, channels);
			return;
		}

		const int maxIdx = static_cast<int>(mVoltageList.size()) - 1;

		for (int c = 0; c < channels; c++) {
			const float vinF = inputs[VIN_INPUT].getPolyVoltage(c);
			const bool active = ((activeMask >> c) & 1u) != 0;

			if (!active && mChannelValid[c]) {
				// Hold last quantized pitch while gate is low (clean ADSR release tail)
				outputs[VOUT_OUTPUT].setVoltage(mCachedVout[c], c);
				continue;
			}
			if (!globalDirty && c < mCachedChannels && mChannelValid[c] && vinF == mCachedVin[c]) {
				outputs[VOUT_OUTPUT].setVoltage(mCachedVout[c], c);
				continue;
			}

			const double currVoltage = static_cast<double>(vinF);
			double harmonicVoltage = 0.0;
			double vout = 0.0;

			if (mode == MODE_REMAP) {
				if (maxIdx < 0) {
					harmonicVoltage = 0.0;
					vout = clampD(currVoltage, -10.0, 10.0);
				}
				else {
					int step = static_cast<int>(std::round(mRemapKeysPerOct * (currVoltage - baseVoltage)));
					int idx = clamp(step + mVoltageListZeroIdx, 0, maxIdx);
					harmonicVoltage = mVoltageList[idx].pitch;
					vout = clampD(baseVoltage + harmonicVoltage, -10.0, 10.0);
				}
			}
			else if (mode == MODE_GUESS) {
				harmonicVoltage = findClosestGuess(currVoltage - baseVoltage, mGuessBoundsOct);
				vout = clampD(baseVoltage + harmonicVoltage, -10.0, 10.0);
			}
			else {
				harmonicVoltage = findClosestInSorted(currVoltage - baseVoltage);
				vout = clampD(baseVoltage + harmonicVoltage, -10.0, 10.0);
			}

			const float voutF = static_cast<float>(vout);
			mCachedVin[c] = vinF;
			mCachedVout[c] = voutF;
			mCachedHarmonic[c] = static_cast<float>(harmonicVoltage);
			mChannelValid[c] = true;
			outputs[VOUT_OUTPUT].setVoltage(voutF, c);
		}

		for (int i = 0; i < activeCount; i++) {
			mAnglesUsed[i].store(mCachedHarmonic[activeIdx[i]], std::memory_order_relaxed);
		}
		mAnglesUsedCount.store(activeCount, std::memory_order_release);

		mCachedScaleVersion = scaleVersion;
		mCachedMode = modeKey;
		mCachedModeParam = modeParam;
		mCachedRoot = rootF;
		mCachedChannels = channels;
		mCachedActiveMask = activeMask;
		mCachedGateConnected = gateConnected;
		publishExpanderMessage(rootF, gateConnected, activeMask, channels);
	}
};

namespace {

inline double tuningFractionalPart(double value) {
	return value - std::floor(value);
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
		0.f,
		135.f / 128.f,
		16.f / 15.f,
		10.f / 9.f,
		9.f / 8.f,
		6.f / 5.f,
		5.f / 4.f,
		4.f / 3.f,
		27.f / 20.f,
		45.f / 32.f,
		64.f / 45.f,
		3.f / 2.f,
		8.f / 5.f,
		5.f / 3.f,
		27.f / 16.f,
		16.f / 9.f,
		9.f / 5.f,
		15.f / 8.f
	};
	std::vector<float> mAnglesSpiral;

	bool mIsDark = true;
	bool mCircleMode = true;
	bool mFreqSpace = false;
	bool mHasModule = false;

	TuningCircleBg() = default;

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
		nvgFontSize(args.vg, 10.5f);
		nvgTextLetterSpacing(args.vg, 0.5f);

		NVGcolor hudColor = mIsDark
			? nvgRGBA(205, 170, 255, 175)
			: nvgRGBA(190, 210, 235, 185);
		nvgFillColor(args.vg, hudColor);

		const float padX = mm2px(2.8f);
		const float padTop = mm2px(5.0f);
		const float padBot = box.size.y - mm2px(2.5f);

		// Top-left: Pitch / Freq space indicator
		nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
		nvgText(args.vg, padX, padTop, mFreqSpace ? "FREQ" : "PITCH", nullptr);

		// Bottom-left: 1 OCT / 3 OCT mode indicator
		nvgText(args.vg, padX, padBot, mCircleMode ? "1 OCT" : "3 OCT", nullptr);

		// Bottom-right: visible scale steps count
		size_t noteCount = mCircleMode ? mAngles.size() : mAnglesSpiral.size();
		char countBuf[24];
		std::snprintf(countBuf, sizeof(countBuf), "%u", static_cast<unsigned>(noteCount));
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
		for (int k = 0; k < 12; k++) {
			float t = static_cast<float>(k) / 12.f;
			float angleRad = (mFreqSpace ? (std::exp2(t) - 1.f - 0.25f) : (t - 0.25f)) * 2.0f * M_PI;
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

		// Scale spokes in outer ring (rMiddle -> rOuter)
		const float spokeR0 = rMiddle + mm2px(0.55f);
		const float spokeR1 = rOuter - mm2px(0.25f);
		const bool drawGlow = mAngles.size() <= 160;

		for (float normalizedAngle : mAngles) {
			float angleRad = (mFreqSpace
				? (std::exp2(normalizedAngle) - 1.f - 0.25f)
				: (normalizedAngle - 0.25f)) * 2.0f * M_PI;

			float ca = std::cos(angleRad);
			float sa = std::sin(angleRad);
			float x1 = centerX + spokeR0 * ca;
			float y1 = centerY + spokeR0 * sa;
			float x2 = centerX + spokeR1 * ca;
			float y2 = centerY + spokeR1 * sa;

			NVGcolor c = tuningHsvToRgb(tuningFractionalPart(normalizedAngle), 1.f, 1.f);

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

	std::array<float, PORT_MAX_CHANNELS> mAnglesUsed{{ 0.f, 3.f / 2.f, 5.f / 4.f, 15.f / 8.f }};
	int mAnglesUsedCount = 4;

	bool mIsDark = true;
	bool mCircleMode = true;
	bool mFreqSpace = false;
	bool mHasModule = false;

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
			float normalizedAngle = tuningFractionalPart(mAnglesUsed[i]);
			float angleRad = (mFreqSpace
				? (std::exp2(normalizedAngle) - 1.f - 0.25f)
				: (normalizedAngle - 0.25f)) * 2.0f * M_PI;

			float ca = std::cos(angleRad);
			float sa = std::sin(angleRad);
			float x1 = centerX + r0 * ca;
			float y1 = centerY + r0 * sa;
			float x2 = centerX + r1 * ca;
			float y2 = centerY + r1 * sa;

			NVGcolor c = tuningHsvToRgb(normalizedAngle, 0.9999f, 0.9999f);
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

struct TuningCircle : Widget {

	XLimitJIAutotuner* mModule = nullptr;

	FramebufferWidget* mBezelFb = nullptr;
	TuningCircleBezel* mBezelWidget = nullptr;

	LightFramebufferWidget* mBgFb = nullptr;
	TuningCircleBg* mBgWidget = nullptr;

	LightFramebufferWidget* mUsedFb = nullptr;
	TuningCircleUsed* mUsedWidget = nullptr;

	bool mInitialized = false;
	bool mLastDark = true;
	bool mLastCircleMode = true;
	bool mLastFreqSpace = false;
	uint64_t mLastScaleVersion = 0;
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
	}

	void onResize(const ResizeEvent& e) override {
		Widget::onResize(e);
		mBezelFb->box.size = box.size;
		mBezelWidget->box.size = box.size;
		mBgFb->box.size = box.size;
		mBgWidget->box.size = box.size;
		mUsedFb->box.size = box.size;
		mUsedWidget->box.size = box.size;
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

		bool themeChanged = !mInitialized || (isDark != mLastDark);
		if (themeChanged) {
			mBezelWidget->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool modeChanged = themeChanged
			|| circleMode != mLastCircleMode
			|| freqSpace != mLastFreqSpace;

		bool bgDirty = modeChanged || (scaleVersion != mLastScaleVersion);
		if (bgDirty) {
			if (mModule) {
				mModule->copyScaleAngles(mBgWidget->mAngles, mBgWidget->mAnglesSpiral);
			}
			mBgWidget->mIsDark = isDark;
			mBgWidget->mCircleMode = circleMode;
			mBgWidget->mFreqSpace = freqSpace;
			mBgFb->setDirty();
			mLastScaleVersion = scaleVersion;
		}

		if (mModule) {
			std::array<float, PORT_MAX_CHANNELS> currentUsed{};
			int usedCount = mModule->copyUsedAngles(currentUsed);
			bool usedDirty = modeChanged || (usedCount != mLastUsedCount);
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


struct XLimitJIAutotunerWidget : ModuleWidget {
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

		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(11.8f, 111.5f)), module, XLimitJIAutotuner::VIN_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(26.0f, 111.5f)), module, XLimitJIAutotuner::GATE_INPUT));
		addInput(createInputCentered<AutotunerPort>(mm2px(Vec(40.2f, 111.5f)), module, XLimitJIAutotuner::ROOT_INPUT));

		addOutput(createOutputCentered<AutotunerPort>(mm2px(Vec(125.0f, 111.5f)), module, XLimitJIAutotuner::VOUT_OUTPUT));

		addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(89.2f, 14.35f)), module, XLimitJIAutotuner::MONZO_LIGHT));

		TuningCircle* myWidget = createWidget<TuningCircle>(mm2px(Vec(96.2f, 21.5f)));
		myWidget->setSize(mm2px(Vec(72.0f, 72.0f)));
		myWidget->setModule(module);
		addChild(myWidget);

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(54.2f, 117.2f)), module, XLimitJIAutotuner::REMAP_PARAM, XLimitJIAutotuner::REMAP_LIGHT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(63.7f, 117.2f)), module, XLimitJIAutotuner::REMAPKEYS_PARAM));

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(54.2f, 104.5f)), module, XLimitJIAutotuner::GUESS_PARAM, XLimitJIAutotuner::GUESS_LIGHT));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(63.7f, 104.5f)), module, XLimitJIAutotuner::GUESSBOUND_PARAM));
		addParam(createParamCentered<ChordModeDropdown>(mm2px(Vec(86.2f + 26.0f * 0.5f, 104.5f)), module, XLimitJIAutotuner::EUCLID_PARAM));
		addParam(createParamCentered<TenneyMetricDropdown>(mm2px(Vec(86.2f + 26.0f * 0.5f, 117.2f)), module, XLimitJIAutotuner::TENNEY_METRIC_PARAM));

		auto* spaceBtn = createParamCentered<OledCircleToggleButton>(mm2px(Vec(163.8f, 25.9f)), module, XLimitJIAutotuner::SPACE_PARAM);
		spaceBtn->configure(2.15f);
		spaceBtn->box.pos = mm2px(Vec(163.8f, 25.9f)).minus(spaceBtn->box.size.div(2));
		addParam(spaceBtn);

		auto* imageBtn = createParamCentered<OledCircleToggleButton>(mm2px(Vec(132.2f, 57.5f)), module, XLimitJIAutotuner::IMAGE_PARAM);
		imageBtn->configure(2.90f);
		imageBtn->box.pos = mm2px(Vec(132.2f, 57.5f)).minus(imageBtn->box.size.div(2));
		addParam(imageBtn);
	}

	void appendContextMenu(Menu* menu) override {
		XLimitJIAutotuner* module = getModule<XLimitJIAutotuner>();
		if (!module)
			return;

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