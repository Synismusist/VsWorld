#include "plugin.hpp"
#include "SetharesDsp.hpp"
#include "VsWorldExpander.hpp"
#include "VsWorldUi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <vector>

namespace {

using namespace rack;
using namespace vsworld;

struct XLimitMonzoVCO : Module {
	static constexpr int NUM_GENS = EXPANDER_NUM_GENERATORS; // 8 generators, matching X-Limit JI Autotuner
	static constexpr int PARAM_CHECK_DIV = 32;
	static constexpr int ROUGH_CHECK_DIV = 256; // ~187 Hz at 48 kHz (5.3 ms) — eliminates vibrato/glide/CV CPU spikes

	enum ParamId {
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
		PARAMS_LEN
	};
	enum InputId {
		VOCT_INPUT,
		TILT_CV_INPUT,
		SPREAD_CV_INPUT,
		GATE_INPUT,
		SYNC_INPUT,
		FM_INPUT,
		PARTIALS_CV_INPUT,
		TENNEY_CV_INPUT,
		DEROUGH_CV_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		POLY_OUTPUT,
		MIX_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		LINK_LIGHT,
		DEROUGH_LIGHT,
		LIGHTS_LEN
	};

	enum LatticeMode {
		LATTICE_OVERTONE = 0,
		LATTICE_SUBHARMONIC = 1,
		LATTICE_FULL = 2,
		NUM_LATTICE_MODES = 3
	};

	struct GenDim {
		float log2Val;
		float unitTenney;
		int lb;
		int ub;
	};

	struct PartialCand {
		float log2Ratio;
		float ratio;
		float tenney;
	};

	int mNumPartials = 16;

	std::array<float, MAX_PARTIALS> mActiveRatios{};
	std::array<float, MAX_PARTIALS> mActiveAmps{};
	std::array<float, MAX_PARTIALS> mSmoothedRatios{};
	std::array<float, MAX_PARTIALS> mSmoothedAmps{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mPhases{};
	bool mSpectrumSettled = false;

	// Stage A/B zero-allocation scratch buffers & chosen-partial cache
	std::vector<GenDim> mScratchDims;
	std::vector<PartialCand> mScratchCands;
	std::array<PartialCand, MAX_PARTIALS> mCachedChosen{};
	std::array<uint8_t, MAX_PARTIALS> mFreqOrder{};
	int mCachedChosenCount = 0;

	// Per-channel frequency, phase-increment & effective-gain cache (16-byte aligned for 4-wide SIMD)
	float mCachedSampleTime = 0.f;
	float mDeclickCoeff = 0.9f;
	std::array<float, PORT_MAX_CHANNELS> mCachedPitchSum{};
	std::array<float, PORT_MAX_CHANNELS> mCachedFreq0{};
	std::array<int, PORT_MAX_CHANNELS> mCachedActiveEnd{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mCachedPhaseInc{};
	alignas(16) std::array<std::array<float, MAX_PARTIALS>, PORT_MAX_CHANNELS> mCachedEffAmp{};

	// Per-channel phase-reset Sync triggers & anti-click smoothing
	std::array<dsp::SchmittTrigger, PORT_MAX_CHANNELS> mSyncTriggers{};
	std::array<float, PORT_MAX_CHANNELS> mLastRawSample{};
	std::array<float, PORT_MAX_CHANNELS> mSyncDeclick{};
	dsp::SchmittTrigger mDeRoughGate{};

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

	// UI telemetry snapshot
	mutable std::mutex mUiMutex;
	std::atomic<uint64_t> mUiVersion{0};
	std::array<float, MAX_PARTIALS> mUiRatios{};
	std::array<float, MAX_PARTIALS> mUiAmps{};
	int mUiNumPartials = 16;
	bool mUiLinked = false;
	uint8_t mUiLinkSourceType = 0;
	bool mUiExpanderUseMelody = false;
	int mUiTenneyMetric = 0;
	int mUiLatticeMode = LATTICE_OVERTONE;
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
			configParam(D0_PARAM + i, 0.f, 8.f, defD[i], "Generator Depth");
			paramQuantities[D0_PARAM + i]->snapEnabled = true;
		}

		configSwitch(LINK_PARAM, 0.f, 1.f, 1.f, "Expander Link to adjacent X-Limit JI Autotuner", {"Standalone", "Auto-Link"});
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

		configLight(LINK_LIGHT, "Autotuner Expander Linked");
		lights[LINK_LIGHT].setBrightness(0.f);
		configLight(DEROUGH_LIGHT, "De-Rough Active");
		lights[DEROUGH_LIGHT].setBrightness(1.f);

		configInput(VOCT_INPUT, "V/Oct (normalled from linked X-Limit JI Autotuner when unplugged)");
		configInput(TILT_CV_INPUT, "Tilt CV");
		configInput(SPREAD_CV_INPUT, "Spread CV");
		configInput(GATE_INPUT, "Polyphonic Gate (De-Rough voice activity; normalled from linked Autotuner when unplugged)");
		configInput(SYNC_INPUT, "Phase-Reset Sync (resets partial phases on rising edge)");
		configInput(FM_INPUT, "Linear Thru-Zero FM");
		configInput(PARTIALS_CV_INPUT, "Partials CV");
		configInput(TENNEY_CV_INPUT, "Tenney Simplicity Bias CV");
		configInput(DEROUGH_CV_INPUT, "De-Rough Gate/CV (>= 1V enables De-Rough, <= 0.1V disables; overrides panel toggle)");
		configOutput(POLY_OUTPUT, "Polyphonic Audio");
		configOutput(MIX_OUTPUT, "Mixed Audio");

		for (int k = 0; k < MAX_PARTIALS; k++) {
			mActiveRatios[k] = static_cast<float>(k + 1);
			mSmoothedRatios[k] = static_cast<float>(k + 1);
			mFreqOrder[k] = static_cast<uint8_t>(k);
		}
		computePartialAmps(16, 0.95f, 0.f, mActiveAmps);
		mSmoothedAmps = mActiveAmps;

		mScratchDims.reserve(NUM_GENS);
		mScratchCands.reserve(16384);
		mCachedPitchSum.fill(-999.f);
		mLastRoughPitchSum.fill(-999.f);
		mCachedFreq0.fill(dsp::FREQ_C4);
		mCachedActiveEnd.fill(0);
		for (int c = 0; c < PORT_MAX_CHANNELS; c++) {
			// p = 0.25 corresponds to sin(0) = 0 rising in the branchless triangle-fold SIMD sine
			mPhases[c].fill(0.25f);
			mRoughTarget[c].fill(1.f);
			mRoughSmooth[c].fill(1.f);
		}

		mParamDivider.setDivision(PARAM_CHECK_DIV);
		mRoughDivider.setDivision(ROUGH_CHECK_DIV);
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "expanderSource", json_integer(mExpanderSource.load(std::memory_order_relaxed)));
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (!rootJ) return;
		json_t* srcJ = json_object_get(rootJ, "expanderSource");
		if (srcJ) {
			mExpanderSource.store(clamp(static_cast<int>(json_integer_value(srcJ)), 0, 2), std::memory_order_relaxed);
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
				if (outFromLeft) *outFromLeft = true; // Monzo VCO sits to the RIGHT of source module
				return msg;
			}
		}
		if (isSupported(rightExpander.module) && rightExpander.module->leftExpander.consumerMessage) {
			auto* msg = static_cast<const AutotunerExpanderMessage*>(rightExpander.module->leftExpander.consumerMessage);
			if (msg->valid) {
				if (outFromLeft) *outFromLeft = false; // Monzo VCO sits to the LEFT of source module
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
		if (mode == 2) return true;            // Force Melody
		if (mode == 1) return false;           // Force Chord
		return !fromLeft;                      // Auto: Monzo on LEFT (!fromLeft) = Melody, Monzo on RIGHT (fromLeft) = Chord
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

	// Stage A: rebuild monzo partial lattice only when generators / lattice mode / partials / spread change.
	// Uses pre-allocated scratch buffers for zero heap allocations on the audio thread.
	void buildMonzoLattice(
		const int* hArr,
		const int* sArr,
		const int* lbArr,
		const int* ubArr,
		int numGens,
		int latticeMode,
		int tenneyMetric,
		int wantPartials,
		float minSpreadCents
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
					std::log2(static_cast<float>(h) / static_cast<float>(s)),
					primeTenneyHeight(h, s, tenneyMetric),
					0,
					maxExp
				});
			}
			else {
				const int lb = clamp(lbArr[g], -8, 8);
				const int ub = clamp(ubArr[g], -8, 8);
				if (lb > ub)
					continue;
				mScratchDims.push_back({
					std::log2(static_cast<float>(h) / static_cast<float>(s)),
					primeTenneyHeight(h, s, tenneyMetric),
					lb,
					ub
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
			const float maxLog2 = overtoneOnly ? 8.0f : (subharmonicOnly ? 6.0f : 5.6f);
			struct Builder {
				const std::vector<GenDim>* dims;
				std::vector<PartialCand>* cands;
				int maxCands;
				int maxNodes;
				int nodes;
				float maxLog2;
				bool oneSided;
				bool subharmonicOnly;

				void dfs(size_t idx, float curLog, float curTenney) {
					if (static_cast<int>(cands->size()) >= maxCands || ++nodes > maxNodes)
						return;
					if (idx == dims->size()) {
						if (curLog > 0.02f && curLog <= maxLog2) {
							const float signedLog = subharmonicOnly ? -curLog : curLog;
							cands->push_back({signedLog, std::pow(2.f, signedLog), curTenney});
						}
						return;
					}
					const auto& d = (*dims)[idx];
					if (oneSided) {
						for (int e = 0; e <= d.ub; e++) {
							const float nl = curLog + e * d.log2Val;
							if (nl > maxLog2)
								break;
							dfs(idx + 1, nl, curTenney + e * d.unitTenney);
						}
					}
					else {
						int span = std::max(std::abs(d.lb), std::abs(d.ub));
						for (int mag = 0; mag <= span; mag++) {
							if (mag == 0) {
								if (d.lb <= 0 && 0 <= d.ub) {
									dfs(idx + 1, curLog, curTenney);
								}
							}
							else {
								if (mag >= d.lb && mag <= d.ub) {
									dfs(idx + 1, curLog + mag * d.log2Val, curTenney + mag * d.unitTenney);
								}
								if (-mag >= d.lb && -mag <= d.ub) {
									dfs(idx + 1, curLog - mag * d.log2Val, curTenney + mag * d.unitTenney);
								}
							}
						}
					}
				}
			};
			Builder b{&mScratchDims, &mScratchCands, 16384, 65536, 0, maxLog2, oneSided, subharmonicOnly};
			b.dfs(0, 0.f, 0.f);
		}

		if (oneSided) {
			std::sort(mScratchCands.begin(), mScratchCands.end(), [](const PartialCand& a, const PartialCand& b) {
				const float da = std::fabs(a.log2Ratio);
				const float db = std::fabs(b.log2Ratio);
				if (std::fabs(da - db) > 1e-4f)
					return da < db;
				return a.tenney < b.tenney;
			});
		}
		else {
			std::sort(mScratchCands.begin(), mScratchCands.end(), [](const PartialCand& a, const PartialCand& b) {
				const float scoreA = a.tenney + 0.55f * a.log2Ratio;
				const float scoreB = b.tenney + 0.55f * b.log2Ratio;
				return scoreA < scoreB;
			});
		}

		const float minSpreadOct = minSpreadCents / 1200.f;
		const float effSpread = std::max(0.008f, minSpreadOct);
		int chosenCount = 0;
		mCachedChosen[chosenCount++] = {0.f, 1.f, 0.f};

		for (const auto& c : mScratchCands) {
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
				// Prefer harmonically simpler partials (e.g. keep octaves 8/16 over 7/14 when Spread collides)
				mCachedChosen[collideIdx] = c;
			}
		}

		// Only fall back to integer harmonics when no lattice generators are active at all (all rows 0..0).
		// Never pollute an explicit Monzo lattice (e.g. Bohlen-Pierce odd-only {3, 5, 7}) with foreign even harmonics!
		if (mScratchDims.empty()) {
			const bool oddOnly = (tenneyMetric == 2);
			int harmFallback = oddOnly ? 3 : 2;
			const int step = oddOnly ? 2 : 1;
			while (chosenCount < wantPartials && harmFallback <= 256) {
				const float lgAbs = std::log2(static_cast<float>(harmFallback));
				const float lg = subharmonicOnly ? -lgAbs : lgAbs;
				bool dup = false;
				for (int j = 0; j < chosenCount; j++) {
					if (std::fabs(lg - mCachedChosen[j].log2Ratio) < 0.008f) {
						dup = true;
						break;
					}
				}
				if (!dup) {
					const float ratio = subharmonicOnly ? (1.f / static_cast<float>(harmFallback)) : static_cast<float>(harmFallback);
					mCachedChosen[chosenCount++] = {lg, ratio, lgAbs};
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
			mActiveRatios[k] = mCachedChosen[k].ratio;
			mFreqOrder[k] = static_cast<uint8_t>(k);
		}
		// Keep fading-out partials (k >= chosenCount) at their current smoothed ratio so they fade out cleanly without pitch-gliding!
		for (int k = chosenCount; k < MAX_PARTIALS; k++) {
			mActiveRatios[k] = (mSmoothedRatios[k] > 1e-4f) ? mSmoothedRatios[k] : static_cast<float>(k + 1);
			mFreqOrder[k] = static_cast<uint8_t>(k);
		}
		// Keep partial indices sorted strictly ascending by ratio for O(P) two-pointer De-Rough scans
		std::sort(mFreqOrder.begin(), mFreqOrder.begin() + chosenCount, [&](uint8_t a, uint8_t b) {
			return mActiveRatios[a] < mActiveRatios[b];
		});
	}

	// Stage B: ultra-fast amplitude update from cached chosen partials (runs on Tilt/Tenney modulation without DFS!)
	void recomputeMonzoAmps(float tilt, float tenneyBias) {
		mActiveAmps.fill(0.f);
		float sumSq = 0.f;
		for (int k = 0; k < mCachedChosenCount; k++) {
			const float r = mCachedChosen[k].ratio;
			const float invOrRatio = (r >= 1.f) ? r : (1.f / std::max(1e-4f, r));
			const float tiltGain = std::pow(invOrRatio, -tilt);
			// Exponential Tenney attenuation preserves pure octaves (tenney=0) while cleanly taming 7-limit+ cross-products
			const float tenneyGain = std::pow(2.f, -tenneyBias * 0.38f * mCachedChosen[k].tenney);
			const float a = tiltGain * tenneyGain;
			mActiveAmps[k] = a;
			sumSq += a * a;
		}
		const float norm = (sumSq > 1e-6f) ? (1.f / std::sqrt(sumSq)) : 1.f;
		for (int k = 0; k < mCachedChosenCount; k++) {
			mActiveAmps[k] *= norm;
		}
		mRoughDirty = true;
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

		// Collect only active voices (inactive/silent voices keep their last target for smooth release tails)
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

		// Precompute sorted partial frequencies, amplitudes, and Tenney complexity in preallocated buffers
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

		// 1. Symmetric inter-voice Plomp-Levelt roughness via two-pointer frequency window (aj > ai)
		//    Checks only partials within [0.74*f1, 1.35*f1] and accumulates both voices in one LUT lookup.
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

		// 2. Intra-voice self-roughness via forward frequency window (f2 in [f1, 1.25*f1])
		//    Always attenuates the harmonically more complex partial against simpler neighbors.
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
					// Match exact simplicity priority: simpler Tenney (or lower partial index on tie) wins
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

		// 3. Convert accumulated roughness to per-partial gain + gentle RMS makeup (fundamental k=0 preserved)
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

			const float makeup = (newSq > 1e-6f) ? clamp(std::sqrt(origSq / newSq), 1.f, 1.35f) : 1.f;
			if (makeup > 1.001f) {
				for (int k = 0; k < nP; k++) {
					mRoughTarget[c][k] *= makeup;
				}
			}
		}
		mRoughSettled = false;
	}

	void rebuildChannelCache(int c, float freq0, float dt) {
		const int nP = mNumPartials;
		int lastActive = -1;
		for (int k = 0; k < nP; k++) {
			const float amp = mSmoothedAmps[k] * mRoughSmooth[c][k];
			if (amp <= 2.5e-4f) {
				mCachedPhaseInc[c][k] = 0.f;
				mCachedEffAmp[c][k] = 0.f;
				continue;
			}
			const float fkHz = freq0 * mSmoothedRatios[k];
			const float fkDt = fkHz * dt;
			const float eff = amp * nyquistFade(fkDt) * subsonicFade(fkHz);
			if (eff <= 2.5e-4f) {
				mCachedPhaseInc[c][k] = 0.f;
				mCachedEffAmp[c][k] = 0.f;
				continue;
			}
			mCachedPhaseInc[c][k] = fkDt;
			mCachedEffAmp[c][k] = eff;
			lastActive = k;
		}
		const int activeEnd = (lastActive >= 0) ? (((lastActive + 1) + 3) & ~3) : 0;
		for (int k = lastActive + 1; k < activeEnd; k++) {
			mCachedPhaseInc[c][k] = 0.f;
			mCachedEffAmp[c][k] = 0.f;
		}
		mCachedActiveEnd[c] = activeEnd;
	}

	bool resolveDeRoughOn() {
		if (inputs[DEROUGH_CV_INPUT].isConnected()) {
			mDeRoughGate.process(rescale(inputs[DEROUGH_CV_INPUT].getVoltage(), 0.1f, 1.f, 0.f, 1.f));
			return mDeRoughGate.isHigh();
		}
		mDeRoughGate.reset();
		return params[DEROUGH_PARAM].getValue() >= 0.5f;
	}

	void updateSpectrumIfNeeded() {
		bool expFromLeft = true;
		const AutotunerExpanderMessage* expMsg = findAdjacentAutotuner(&expFromLeft);
		const bool linked = (expMsg != nullptr);
		lights[LINK_LIGHT].setBrightness(linked ? 1.f : 0.f);

		const bool deRoughOn = resolveDeRoughOn();
		lights[DEROUGH_LIGHT].setBrightness(deRoughOn ? 1.f : 0.f);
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
		float tilt = params[TILT_PARAM].getValue();
		if (inputs[TILT_CV_INPUT].isConnected()) {
			tilt = clamp(tilt + inputs[TILT_CV_INPUT].getVoltage() * (0.23f * params[TILT_CV_PARAM].getValue()), 0.2f, 2.5f);
		}
		float tenneyBias = params[TENNEY_BIAS_PARAM].getValue();
		if (inputs[TENNEY_CV_INPUT].isConnected()) {
			tenneyBias = clamp(tenneyBias + inputs[TENNEY_CV_INPUT].getVoltage() * (0.1f * params[TENNEY_CV_PARAM].getValue()), 0.f, 1.f);
		}

		const uint64_t expVer = linked ? expMsg->scaleVersion : 0;
		const uint8_t expSrcType = linked ? expMsg->sourceType : 0;
		const bool linkHeaderChanged = (expSrcType != mLastExpanderSourceType) || (useExpMelody != mLastExpanderUseMelody);
		const bool latticeChanged = !mInit || (linked != mLastLinked)
			|| (latticeMode != mLastLatticeMode)
			|| (linked && expVer != mLastExpanderVer)
			|| (!linked && (curH != mLastH || curS != mLastS || curD != mLastD))
			|| (wantPartials != mLastPartials)
			|| (std::fabs(spread - mLastSpread) > 0.25f);

		const bool ampsChanged = latticeChanged
			|| (std::fabs(tilt - mLastTilt) > 1e-3f)
			|| (std::fabs(tenneyBias - mLastTenneyBias) > 1e-3f);

		auto tryFlushUiSnapshot = [&]() {
			if (!mUiSnapshotDirty) return;
			std::unique_lock<std::mutex> lock(mUiMutex, std::try_to_lock);
			if (!lock.owns_lock()) return;
			mUiRatios = mActiveRatios;
			mUiAmps = mActiveAmps;
			mUiNumPartials = mNumPartials;
			mUiLinked = mPendingUiLinked;
			mUiLinkSourceType = mPendingUiLinkSourceType;
			mUiExpanderUseMelody = mPendingUiExpanderUseMelody;
			if (mPendingUiLatticeChanged) {
				mUiTenneyMetric = mPendingUiMetric;
				mUiLatticeMode = mPendingUiLatticeMode;
				mUiDispH = mPendingDispH;
				mUiDispS = mPendingDispS;
				mUiDispLB = mPendingDispLB;
				mUiDispUB = mPendingDispUB;
				mPendingUiLatticeChanged = false;
			}
			mUiSnapshotDirty = false;
			mUiVersion.fetch_add(1, std::memory_order_release);
		};

		if (!ampsChanged && !linkHeaderChanged) {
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
				buildMonzoLattice(expMsg->h.data(), expMsg->s.data(), expMsg->lb.data(), expMsg->ub.data(),
					NUM_GENS, latticeMode, activeMetric, wantPartials, spread);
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
				// Auto-detect equave prime cleanly from pure integer prime generators (p/1 or 1/p),
				// supporting 2:1, 3:1, 5:1, 7:1, 11:1, 13:1, 17:1, 19:1 without misclassifying 3/2 as 2:1!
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
				buildMonzoLattice(curH.data(), curS.data(), lb.data(), ub.data(),
					NUM_GENS, latticeMode, activeMetric, wantPartials, spread);
			}
		}

		recomputeMonzoAmps(tilt, tenneyBias);
		mSpectrumSettled = false;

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
	}

	void process(const ProcessArgs& args) override {
		const bool ctrlTick = mParamDivider.process();
		if (ctrlTick) {
			updateSpectrumIfNeeded();
		}

		bool liveFromLeft = true;
		const AutotunerExpanderMessage* liveExp = findAdjacentAutotuner(&liveFromLeft);
		const bool useExpVoct = (!inputs[VOCT_INPUT].isConnected() && liveExp != nullptr);
		const bool useExpMel = useExpVoct && resolveUseExpanderMelody(liveExp, liveFromLeft);
		const int channels = useExpVoct
			? clamp(useExpMel ? liveExp->melodyChannels : liveExp->voutChannels, 1, PORT_MAX_CHANNELS)
			: std::max(1, inputs[VOCT_INPUT].getChannels());
		outputs[POLY_OUTPUT].setChannels(channels);

		const float pitchOct = params[PITCH_PARAM].getValue() + params[FINE_PARAM].getValue() / 12.f;
		const float dt = args.sampleTime;

		const bool dtChanged = (dt != mCachedSampleTime);
		if (dtChanged) {
			mCachedSampleTime = dt;
			mDeclickCoeff = std::exp(-dt / 0.00025f);
		}

		bool spectrumMoved = false;
		if (ctrlTick && !mSpectrumSettled) {
			const float smoothAlpha = std::min(1.f, static_cast<float>(PARAM_CHECK_DIV) * dt * 80.f);
			float maxDelta = 0.f;
			for (int k = 0; k < MAX_PARTIALS; k++) {
				const float dr = mActiveRatios[k] - mSmoothedRatios[k];
				const float da = mActiveAmps[k] - mSmoothedAmps[k];
				mSmoothedRatios[k] += smoothAlpha * dr;
				mSmoothedAmps[k] += smoothAlpha * da;
				maxDelta = std::max(maxDelta, std::max(std::fabs(dr), std::fabs(da)));
			}
			spectrumMoved = true;
			if (maxDelta < 1e-5f) {
				mSmoothedRatios = mActiveRatios;
				mSmoothedAmps = mActiveAmps;
				mSpectrumSettled = true;
			}
		}

		// Resolve voice activity gate (local Gate input overrides expander Gate from Autotuner)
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
				// Keep last held chord mask during external ADSR release tails
				activeMask = mHeldActiveMask;
			}
		}
		else {
			activeMask = static_cast<uint16_t>((channels >= 16) ? 0xFFFFu : ((1u << channels) - 1u));
		}

		std::array<float, PORT_MAX_CHANNELS> chVolts{};
		std::array<bool, PORT_MAX_CHANNELS> chPitchChanged{};
		for (int c = 0; c < channels; c++) {
			const float v = useExpVoct
				? (useExpMel ? liveExp->melodyVout[c] : liveExp->vout[c])
				: inputs[VOCT_INPUT].getPolyVoltage(c);
			chVolts[c] = v;
			const float pitchSum = clamp(v + pitchOct, -6.f, 7.f);
			if (pitchSum != mCachedPitchSum[c]) {
				mCachedPitchSum[c] = pitchSum;
				mCachedFreq0[c] = dsp::FREQ_C4 * std::pow(2.f, pitchSum);
				chPitchChanged[c] = true;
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

		// Control-rate adaptive polyphonic Plomp-Levelt roughness damping (hard-capped at ROUGH_CHECK_DIV = 256 samples)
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
			const float rAlpha = clamp(static_cast<float>(PARAM_CHECK_DIV) * dt * 38.f, 0.f, 1.f);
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

		const bool syncConnected = inputs[SYNC_INPUT].isConnected();
		const float fmDepth = params[FM_DEPTH_PARAM].getValue();
		const bool fmActive = inputs[FM_INPUT].isConnected() && (std::fabs(fmDepth) > 1e-5f);

		using simd::float_4;
		// Degree-7 minimax odd polynomial for sin(pi*x) on [-0.5, 0.5]: max error 1.17e-6 (-118.6 dB THD)
		const float_4 c1(3.14159026f);
		const float_4 c3(-5.16740577f);
		const float_4 c5(2.54400022f);
		const float_4 c7(-0.55943500f);
		const float_4 vHalf(0.5f);
		const float_4 vOne(1.f);
		const float_4 vZero(0.f);

		float mixSum = 0.f;
		const float mixScale = 1.f / std::sqrt(static_cast<float>(channels));

		for (int c = 0; c < channels; c++) {
			if (chPitchChanged[c] || spectrumMoved || roughMoved || dtChanged) {
				rebuildChannelCache(c, mCachedFreq0[c], dt);
			}

			auto& ph = mPhases[c];
			if (syncConnected) {
				if (mSyncTriggers[c].process(rescale(inputs[SYNC_INPUT].getPolyVoltage(c), 0.1f, 1.f, 0.f, 1.f))) {
					mSyncDeclick[c] += mLastRawSample[c];
					ph.fill(0.25f);
				}
			}
			else {
				mSyncTriggers[c].reset();
			}

			float sample = 0.f;
			const int activeEnd = mCachedActiveEnd[c];
			const auto& inc = mCachedPhaseInc[c];
			const auto& amp = mCachedEffAmp[c];

			if (!fmActive) {
				float_4 acc0(0.f);
				float_4 acc1(0.f);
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
					acc0 += float_4::load(&amp[k]) * s0;
					acc1 += float_4::load(&amp[k + 4]) * s1;
				}
				if (k < activeEnd) {
					float_4 p0 = float_4::load(&ph[k]) + float_4::load(&inc[k]);
					p0 -= simd::ifelse(p0 >= vOne, vOne, vZero);
					p0.store(&ph[k]);

					float_4 x0 = vHalf - simd::fabs(p0 + p0 - vOne);
					float_4 x0_2 = x0 * x0;
					float_4 s0 = x0 * (c1 + x0_2 * (c3 + x0_2 * (c5 + x0_2 * c7)));
					acc0 += float_4::load(&amp[k]) * s0;
				}
				const float_4 acc = acc0 + acc1;
				sample = acc[0] + acc[1] + acc[2] + acc[3];
			}
			else {
				// Vectorized Linear Thru-Zero FM: preserves Just Intonation center pitch even under deep modulation
				const float fmV = inputs[FM_INPUT].getPolyVoltage(c);
				const float fmScale = clamp(1.f + (fmV * 0.2f) * (fmDepth * 3.f), -12.f, 12.f);
				const float absFmScale = std::fabs(fmScale);
				const bool highMod = (absFmScale > 1.05f);
				const float_4 fmScaleV(fmScale);
				const float_4 absFmScaleV(absFmScale);
				const float_4 nyqHi(0.47f);
				const float_4 nyqInvSpan(1.f / 0.09f);
				float_4 acc(0.f);
				for (int k = 0; k < activeEnd; k += 4) {
					float_4 incV = float_4::load(&inc[k]);
					float_4 p = float_4::load(&ph[k]) + incV * fmScaleV;
					p -= simd::floor(p);
					p.store(&ph[k]);

					float_4 x = vHalf - simd::fabs(p + p - vOne);
					float_4 x2 = x * x;
					float_4 s = x * (c1 + x2 * (c3 + x2 * (c5 + x2 * c7)));
					float_4 a = float_4::load(&amp[k]);
					if (highMod) {
						a *= simd::clamp((nyqHi - incV * absFmScaleV) * nyqInvSpan, vZero, vOne);
					}
					acc += a * s;
				}
				sample = acc[0] + acc[1] + acc[2] + acc[3];
			}

			if (std::fabs(mSyncDeclick[c]) > 1e-6f) {
				sample += mSyncDeclick[c];
				mSyncDeclick[c] *= mDeclickCoeff;
			}
			else {
				mSyncDeclick[c] = 0.f;
			}
			mLastRawSample[c] = sample;

			const float outV = softLimit5V(sample * 4.5f);
			outputs[POLY_OUTPUT].setVoltage(outV, c);
			mixSum += outV;
		}

		outputs[MIX_OUTPUT].setVoltage(softLimit5V(mixSum * mixScale));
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
	std::array<float, MAX_PARTIALS> mRatios{};
	std::array<float, MAX_PARTIALS> mAmps{};
	std::array<float, DISSONANCE_CURVE_POINTS> mCurve{};

	MonzoOledContent() {
		static constexpr float defR[16] = {
			1.f, 2.f, 3.f, 4.f, 5.f, 6.f, 8.f, 9.f,
			10.f, 12.f, 15.f, 16.f, 18.f, 20.f, 24.f, 25.f
		};
		for (int k = 0; k < 16; k++) mRatios[k] = defR[k];
		computePartialAmps(16, 0.95f, 0.f, mAmps);
		computeDissonanceCurve(mRatios.data(), mAmps.data(), 16, 261.6256f, 1.f, mCurve);
	}

	void draw(const DrawArgs& args) override {
		const float w = box.size.x;
		const float h = box.size.y;
		const float padX = mm2px(2.5f);
		const float plotX = padX;
		const float plotW = w - 2.f * padX;

		// 1. Upper band: Monzo partials
		const float specTop = mm2px(4.7f);
		const float specBot = mm2px(13.3f);
		const float specH = specBot - specTop;

		nvgBeginPath(args.vg);
		nvgMoveTo(args.vg, plotX, specBot);
		nvgLineTo(args.vg, plotX + plotW, specBot);
		nvgStrokeColor(args.vg, mIsDark ? nvgRGBA(185, 115, 255, 60) : nvgRGBA(165, 200, 255, 55));
		nvgStrokeWidth(args.vg, 0.7f);
		nvgStroke(args.vg);

		const bool isSub = (mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC);
		float maxLogRatio = 4.6f;
		for (int k = 0; k < mNumPartials; k++) {
			if (mAmps[k] <= 1e-3f) continue;
			const float r = std::max(1e-4f, mRatios[k]);
			const float lg = isSub ? -std::log2(r) : std::log2(r);
			if (lg > maxLogRatio) maxLogRatio = std::min(8.0f, lg);
		}
		for (int k = 0; k < mNumPartials; k++) {
			const float a = mAmps[k];
			if (a <= 1e-3f) continue;
			const float r = std::max(1e-4f, mRatios[k]);
			const float lg = isSub ? -std::log2(r) : std::log2(r);
			if (lg < 0.f || lg > maxLogRatio) continue;
			const float normX = isSub ? (1.f - lg / maxLogRatio) : (lg / maxLogRatio);
			const float bx = plotX + normX * plotW;
			const float bh = std::min(1.f, a * 1.45f) * specH;
			const float hue = (isSub ? (-lg) : lg) - std::floor(isSub ? (-lg) : lg);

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

		// 2. Lower band: Sethares Dissonance Curve
		const float curveTop = mm2px(15.1f);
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

struct MonzoOledLiveDots : Widget {
	const std::array<float, DISSONANCE_CURVE_POINTS>* mCurve = nullptr;
	float mSpanOct = 1.f;
	std::array<float, PORT_MAX_CHANNELS> mActiveIntervals{};
	int mActiveIntervalCount = 0;

	void draw(const DrawArgs& args) override {
		if (!mCurve || mActiveIntervalCount <= 0)
			return;
		const float padX = mm2px(2.5f);
		const float plotW = box.size.x - 2.f * padX;
		const float curveTop = mm2px(15.1f);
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
	OledLightFramebuffer* mDotsFb = nullptr;
	MonzoOledLiveDots* mDots = nullptr;

	bool mInit = false;
	bool mLastDark = true;
	uint64_t mLastVersion = 0;
	int mLastIvCount = -1;
	std::array<float, PORT_MAX_CHANNELS> mLastIvs{};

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

		mDotsFb = new OledLightFramebuffer;
		mDots = new MonzoOledLiveDots;
		mDots->mCurve = &mContent->mCurve;
		mDotsFb->box.size = box.size;
		mDots->box.size = box.size;
		mDotsFb->addChild(mDots);
		addChild(mDotsFb);
	}

	void setModule(XLimitMonzoVCO* mod) {
		mModule = mod;
		mInit = false;
		mBezelFb->setDirty();
		mContentFb->setDirty();
		mDotsFb->setDirty();
	}

	void step() override {
		const bool isDark = resolveModuleDark(mModule);
		const bool themeChanged = !mInit || (isDark != mLastDark);
		if (themeChanged) {
			mBezel->mIsDark = isDark;
			mBezelFb->setDirty();
		}

		bool curveDirty = themeChanged;
		bool dotsDirty = themeChanged;
		if (mModule) {
			const uint64_t ver = mModule->mUiVersion.load(std::memory_order_acquire);
			if (!mInit || ver != mLastVersion) {
				{
					std::lock_guard<std::mutex> lock(mModule->mUiMutex);
					mContent->mRatios = mModule->mUiRatios;
					mContent->mAmps = mModule->mUiAmps;
					mContent->mNumPartials = mModule->mUiNumPartials;
					mContent->mLinked = mModule->mUiLinked;
					mContent->mLinkSourceType = mModule->mUiLinkSourceType;
					mContent->mExpanderUseMelody = mModule->mUiExpanderUseMelody;
					mContent->mTenneyMetric = mModule->mUiTenneyMetric;
					mContent->mLatticeMode = mModule->mUiLatticeMode;
				}
				// Compute Sethares dissonance curve strictly OUTSIDE mUiMutex so audio thread never stalls!
				const int eqPrime = ignoredPrimeForTenneyMetric(mContent->mTenneyMetric);
				const float spanOct = std::log2(static_cast<float>((eqPrime >= 2) ? eqPrime : 2));
				const float refF0 = (mContent->mLatticeMode == XLimitMonzoVCO::LATTICE_SUBHARMONIC) ? 523.2511f : 261.6256f;
				computeDissonanceCurve(mContent->mRatios.data(), mContent->mAmps.data(),
					mContent->mNumPartials, refF0, spanOct, mContent->mCurve);
				mDots->mSpanOct = spanOct;
				mLastVersion = ver;
				curveDirty = true;
				dotsDirty = true;
			}

			const int ivCount = mModule->mActiveIntervalCount.load(std::memory_order_acquire);
			if (ivCount != mLastIvCount) dotsDirty = true;
			for (int c = 0; c < ivCount; c++) {
				const float iv = mModule->mActiveIntervals[c].load(std::memory_order_relaxed);
				if (std::fabs(iv - mLastIvs[c]) > 0.002f) {
					mLastIvs[c] = iv;
					dotsDirty = true;
				}
				mDots->mActiveIntervals[c] = iv;
			}
			mDots->mActiveIntervalCount = ivCount;
			mLastIvCount = ivCount;
		}

		if (curveDirty) {
			mContent->mIsDark = isDark;
			mContentFb->setDirty();
		}
		if (dotsDirty) {
			mDotsFb->setDirty();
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
	using LatticeDrop = OledDropdownParam<XLimitMonzoVCO>;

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

		// Left side: 8-row Monzo table aligned identically to X-Limit JI Autotuner (y = 26.0 + i * 9.0)
		auto* readouts = createWidget<MonzoGenReadouts>(mm2px(Vec(26.3f, 21.5f)));
		readouts->setModule(module);
		addChild(readouts);

		for (int i = 0; i < XLimitMonzoVCO::NUM_GENS; i++) {
			const float y = 26.0f + i * 9.0f;
			addParam(createParamCentered<Trimpot>(mm2px(Vec(13.5f, y)), module, XLimitMonzoVCO::H0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(21.8f, y)), module, XLimitMonzoVCO::S0_PARAM + i));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(48.8f, y)), module, XLimitMonzoVCO::D0_PARAM + i));
		}

		// Right side: Wide OLED Display (94.12 x 33.0 mm)
		auto* oled = createWidget<MonzoOledDisplay>(mm2px(Vec(74.0f, 21.5f)));
		oled->setModule(module);
		addChild(oled);

		// Right side Row 1: Link Latch + Wide Lattice Mode Dropdown + De-Rough Latch + DeR CV Jack
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(
			mm2px(Vec(80.5f, 60.6f)), module, XLimitMonzoVCO::LINK_PARAM, XLimitMonzoVCO::LINK_LIGHT));

		static const char* latShort[3] = { "OVERTONE", "SUBHARMONIC", "FULL LATTICE" };
		static const char* latMenu[3] = {
			"Overtone lattice (e >= 0, default)",
			"Subharmonic / undertone lattice (e <= 0)",
			"Full lattice (signed e, experimental)"
		};
		LatticeDrop* latDrop = createParamCentered<LatticeDrop>(
			mm2px(Vec(114.5f, 60.6f)), module, XLimitMonzoVCO::LATTICE_PARAM);
		latDrop->configure(Vec(50.0f, 6.2f), XLimitMonzoVCO::LATTICE_PARAM, 3,
			XLimitMonzoVCO::LATTICE_OVERTONE, "Lattice mode", latShort, latMenu);
		addParam(latDrop);

		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(147.0f, 60.6f)), module, XLimitMonzoVCO::DEROUGH_PARAM, XLimitMonzoVCO::DEROUGH_LIGHT));
		addInput(createInputCentered<Port>(mm2px(Vec(161.0f, 60.6f)), module, XLimitMonzoVCO::DEROUGH_CV_INPUT));

		// Right side Row 2: 4 Spectrum Main Knobs (medium RoundSmallBlackKnob)
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(85.5f, 76.0f)), module, XLimitMonzoVCO::PARTIALS_PARAM));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(109.2f, 76.0f)), module, XLimitMonzoVCO::SPREAD_PARAM));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(132.9f, 76.0f)), module, XLimitMonzoVCO::TILT_PARAM));
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(156.6f, 76.0f)), module, XLimitMonzoVCO::TENNEY_BIAS_PARAM));

		// Right side Row 3: Each bipolar Trimpot attenuverter paired side-by-side with its CV Jack directly below its knob
		addParam(createParamCentered<Trimpot>(mm2px(Vec(80.5f, 89.8f)), module, XLimitMonzoVCO::PARTIALS_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(89.8f, 89.8f)), module, XLimitMonzoVCO::PARTIALS_CV_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(104.2f, 89.8f)), module, XLimitMonzoVCO::SPREAD_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(113.5f, 89.8f)), module, XLimitMonzoVCO::SPREAD_CV_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(127.9f, 89.8f)), module, XLimitMonzoVCO::TILT_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(137.2f, 89.8f)), module, XLimitMonzoVCO::TILT_CV_INPUT));

		addParam(createParamCentered<Trimpot>(mm2px(Vec(151.6f, 89.8f)), module, XLimitMonzoVCO::TENNEY_CV_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(160.9f, 89.8f)), module, XLimitMonzoVCO::TENNEY_CV_INPUT));

		// Bottom row: In box (matching Autotuner), Pitch/Fine + FM Atten/Jack pair, Out box, V's World Logo
		addInput(createInputCentered<Port>(mm2px(Vec(12.2f, 111.5f)), module, XLimitMonzoVCO::VOCT_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(26.3f, 111.5f)), module, XLimitMonzoVCO::GATE_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(40.4f, 111.5f)), module, XLimitMonzoVCO::SYNC_INPUT));

		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(57.5f, 111.5f)), module, XLimitMonzoVCO::PITCH_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(70.5f, 111.5f)), module, XLimitMonzoVCO::FINE_PARAM));
		addParam(createParamCentered<Trimpot>(mm2px(Vec(86.0f, 111.5f)), module, XLimitMonzoVCO::FM_DEPTH_PARAM));
		addInput(createInputCentered<Port>(mm2px(Vec(96.2f, 111.5f)), module, XLimitMonzoVCO::FM_INPUT));

		addOutput(createOutputCentered<Port>(mm2px(Vec(114.9f, 111.5f)), module, XLimitMonzoVCO::POLY_OUTPUT));
		addOutput(createOutputCentered<Port>(mm2px(Vec(126.9f, 111.5f)), module, XLimitMonzoVCO::MIX_OUTPUT));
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
		vsworld::appendGlobalPanelThemeMenu(menu);
	}
};

} // namespace

Model* modelXLimitMonzoVCO = createModel<XLimitMonzoVCO, XLimitMonzoVCOWidget>("XLimitMonzoVCO");
