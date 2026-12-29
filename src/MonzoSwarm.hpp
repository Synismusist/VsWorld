#pragma once
// Supersaw swarm for the Monzo VCO.
//
// Every partial k is surrounded by up to 16 detuned copies. Instead of running 16 oscillators per partial, the copies
// are folded into a slowly moving complex gain:  sum_j g_j sin(phi + theta_j) = A sin(phi) + B cos(phi).
// A and B are updated every UPDATE_DIV samples and ramped in between.
//
// Odd voice counts keep the pure partial in the middle (0, +-1, +-2 ...). Even counts have no middle voice
// (+-1/2, +-3/2 ...), so the pure partial fades out as the amount rises.
//
// What makes it more than a static supersaw:
//  - every copy wanders slowly at random around its place; the average always stays on the exact pitch
//  - the beating of a partial depends only on its absolute frequency, so partials shared by several notes of a just
//    chord move together instead of rubbing against each other
//  - "Harmonic" mode folds the beat rates down by octaves: they stay in just ratios and do not race away at the top
#include <rack.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vsworld {

template <int NUM_PARTIALS>
struct MonzoSwarm {
	using float_4 = rack::simd::float_4;
	static constexpr int MAX_PAIRS = 8;
	static constexpr int MAX_SIDES = 2 * MAX_PAIRS;
	static constexpr int UPDATE_DIV = 16; // one channel per sample, so the load is spread evenly
	static constexpr int LOCK_GROUP = 16;

	struct Channel {
		alignas(16) float theta[MAX_SIDES][NUM_PARTIALS];
		alignas(16) float aL[NUM_PARTIALS], bL[NUM_PARTIALS], aR[NUM_PARTIALS], bR[NUM_PARTIALS];
		alignas(16) float daL[NUM_PARTIALS], dbL[NUM_PARTIALS], daR[NUM_PARTIALS], dbR[NUM_PARTIALS];
		double freq = 0.0;
		int ramp = UPDATE_DIV;
		int lockStart = 0;
		bool fresh = true;

		void identity() {
			for (int k = 0; k < NUM_PARTIALS; k++) {
				aL[k] = aR[k] = 1.f;
				bL[k] = bR[k] = daL[k] = dbL[k] = daR[k] = dbR[k] = 0.f;
			}
			ramp = UPDATE_DIV;
			fresh = true;
		}
	};

	std::array<Channel, 16> ch;
	// Per copy, shared by all voices
	std::array<double, MAX_SIDES> travel{}; // integral of the relative detune, in seconds
	std::array<float, MAX_SIDES> rel{}, gain{}, wander{}, wanderTarget{}, wanderTimer{};
	float amount = 0.f, pairs = 3.f, even = 0.f, spacing = 10.f, centerGain = 1.f;
	float amountPre = 0.f, pairsPre = 3.f, evenPre = 0.f; // first of two smoothing stages, so gains start and stop softly
	bool active = false;
	int counter = 0;
	uint32_t rng = 0x9E3779B9u;

	MonzoSwarm() {
		for (Channel& c : ch) {
			for (auto& t : c.theta) std::fill(std::begin(t), std::end(t), 0.f);
			c.identity();
		}
	}

	float bipolarRandom() {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return static_cast<float>(rng >> 8) * (2.f / 16777216.f) - 1.f;
	}

	static float_4 sinTurns(float_4 p) { // p in [0, 1)
		const float_4 x = 0.5f - rack::simd::fabs(p + p - 1.f);
		const float_4 x2 = x * x;
		return x * (3.14159026f + x2 * (-5.16740577f + x2 * (2.54400022f + x2 * -0.55943500f)));
	}
	static float_4 wrap(float_4 p) { return p - rack::simd::floor(p); }

	// Call once per sample. Targets: amount 0..1, voices 1..16, spacing in cents.
	void tick(float dt, float amountTarget, int voices, float spacingTarget) {
		counter = (counter + 1) & (UPDATE_DIV - 1);
		if (counter != 0) return;
		const float pairsTarget = static_cast<float>(voices / 2);
		const float evenTarget = (voices & 1) ? 0.f : 1.f;
		if (!active) {
			if (amountTarget <= 1e-4f) return;
			active = true;
			amount = amountPre = 0.f;
			pairs = pairsPre = pairsTarget;
			even = evenPre = evenTarget;
			spacing = spacingTarget;
			for (Channel& c : ch) c.identity();
		}
		const float step = dt * UPDATE_DIV;
		auto smooth = [step](float& pre, float& v, float target, float rate) {
			const float k = std::min(1.f, step * rate);
			pre += (target - pre) * k;
			v += (pre - v) * k;
		};
		smooth(amountPre, amount, amountTarget, 150.f);
		smooth(pairsPre, pairs, pairsTarget, 40.f);
		smooth(evenPre, even, evenTarget, 40.f);
		spacing += (spacingTarget - spacing) * std::min(1.f, step * 30.f);
		if (amountTarget <= 1e-4f && amount < 1e-5f) {
			amount = 0.f;
			active = false;
			return;
		}

		std::array<float, MAX_SIDES> cents;
		float sumG = 0.f, mean = 0.f, sumSq = 0.f;
		for (int j = 0; j < MAX_SIDES; j++) {
			wanderTimer[j] -= step;
			if (wanderTimer[j] <= 0.f) {
				wanderTimer[j] = 0.7f + 0.5f * bipolarRandom();
				wanderTarget[j] = bipolarRandom();
			}
			wander[j] += (wanderTarget[j] - wander[j]) * std::min(1.f, step * 2.5f);
			const int pair = j / 2;
			const float in = rack::math::clamp(pairs - static_cast<float>(pair), 0.f, 1.f);
			const float g = in * in * (3.f - 2.f * in);
			cents[j] = spacing * (((j & 1) ? -1.f : 1.f) * (static_cast<float>(pair + 1) - 0.5f * even) + 0.6f * wander[j]);
			gain[j] = g;
			sumG += g;
			mean += g * cents[j];
			sumSq += g * g;
		}
		mean /= std::max(1.f, sumG);
		for (int j = 0; j < MAX_SIDES; j++) {
			rel[j] = gain[j] > 0.f ? std::exp2((cents[j] - mean) * (1.f / 1200.f)) - 1.f : 0.f;
			travel[j] += static_cast<double>(rel[j]) * step;
			if (std::fabs(travel[j]) > 200.0) travel[j] = 0.0; // keeps precision over hours, the lock below hides it
		}
		const float center = 1.f - amount * even;
		const float norm = 1.f / std::sqrt(center * center + amount * amount * sumSq);
		centerGain = center * norm;
		for (float& g : gain) g *= amount * norm;
	}

	// Frequency that sets the beat rate of a partial at f Hz
	static double beatFreq(double f, bool harmonic) {
		if (!harmonic) return f;
		constexpr double C = 261.62556530059863 * 1.02; // band edges sit just above the octaves of C
		return f * (f < 2.0 * C ? 1.0 : f < 8.0 * C ? 0.5 : f < 32.0 * C ? 0.25 : 0.125);
	}
	static float_4 beatFreq(float_4 f, bool harmonic) {
		if (!harmonic) return f;
		constexpr float C = 261.625565f * 1.02f;
		return f * rack::simd::ifelse(f < 2.f * C, 1.f, rack::simd::ifelse(f < 8.f * C, 0.5f, rack::simd::ifelse(f < 32.f * C, 0.25f, 0.125f)));
	}

	bool due(int c) const { return active && counter == c; }

	void update(int c, float dt, int numPartials, double freq0, float log2Freq0, const float* ratios, const float* log2Ratios,
		bool harmonic, bool stereo, float width) {
		Channel& s = ch[c];
		const int n4 = std::min(NUM_PARTIALS, (numPartials + 3) & ~3);
		const float step = dt * UPDATE_DIV;

		// Phase lock: pull every copy towards a phase that is a function of absolute frequency and time only
		const bool steady = std::fabs(freq0 - s.freq) <= 1e-5 * freq0;
		s.freq = freq0;
		if (steady || s.fresh) {
			const int groups = std::max(1, (n4 + LOCK_GROUP - 1) / LOCK_GROUP);
			const int first = s.fresh ? 0 : s.lockStart;
			const int last = s.fresh ? NUM_PARTIALS : std::min(n4, first + LOCK_GROUP);
			const double pull = s.fresh ? 1.0 : std::min(1.0, 4.0 * step * groups);
			for (int k = first; k < last; k++) {
				const double w = beatFreq(freq0 * ratios[k], harmonic);
				const double lg = static_cast<double>(log2Freq0) + log2Ratios[k];
				for (int j = 0; j < MAX_SIDES; j++) {
					if (gain[j] <= 0.f && !s.fresh) continue;
					double e = w * travel[j] + lg * (37.17 + 11.39 * j) - s.theta[j][k];
					e -= std::floor(e + 0.5);
					const double t = s.theta[j][k] + pull * e;
					s.theta[j][k] = static_cast<float>(t - std::floor(t));
				}
			}
			s.lockStart = last >= n4 ? 0 : last;
			s.fresh = false;
		}

		std::array<float, MAX_SIDES> gL, gR;
		const float spread = stereo ? std::min(1.f, 1.5f * width) : 0.f;
		for (int j = 0; j < MAX_SIDES; j++) {
			// Sides are chosen so both ears hear the same average pitch where possible:
			// 1+2-3 = 0 (7 voices), 1+2-3+4-5-6+7 = 0 (15), 1-3-5+7 = 0 (8), 1-3-5+7+9-11-13+15 = 0 (16)
			static const float oddSide[MAX_PAIRS] = { 1.f, 1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f };
			static const float evenSide[MAX_PAIRS] = { 1.f, -1.f, -1.f, 1.f, 1.f, -1.f, -1.f, 1.f };
			const float side = oddSide[j / 2] + even * (evenSide[j / 2] - oddSide[j / 2]);
			const float pan = ((j & 1) ? -spread : spread) * side;
			gL[j] = gain[j] * std::sqrt(1.f - pan);
			gR[j] = gain[j] * std::sqrt(1.f + pan);
		}

		constexpr float INV = 1.f / UPDATE_DIV;
		const float f0 = static_cast<float>(freq0);
		const float done = static_cast<float>(std::min(s.ramp, static_cast<int>(UPDATE_DIV)));
		for (int k = 0; k < n4; k += 4) {
			const float_4 w = beatFreq(f0 * float_4::load(&ratios[k]), harmonic) * step;
			float_4 aL(centerGain), aR(centerGain), bL(0.f), bR(0.f);
			for (int j = 0; j < MAX_SIDES; j++) {
				if (gain[j] <= 0.f) continue;
				float_4 t = wrap(float_4::load(&s.theta[j][k]) + w * rel[j]);
				t.store(&s.theta[j][k]);
				const float_4 sn = sinTurns(t), cs = sinTurns(wrap(t + 0.25f));
				aL += gL[j] * cs;
				bL += gL[j] * sn;
				aR += gR[j] * cs;
				bR += gR[j] * sn;
			}
			auto ramp = [&](float* v, float* d, float_4 target) {
				float_4 cur = float_4::load(v) + float_4::load(d) * done;
				cur.store(v);
				float_4 slope = (target - cur) * INV;
				slope.store(d);
			};
			ramp(&s.aL[k], &s.daL[k], aL);
			ramp(&s.bL[k], &s.dbL[k], bL);
			ramp(&s.aR[k], &s.daR[k], aR);
			ramp(&s.bR[k], &s.dbR[k], bR);
		}
		s.ramp = 0;
	}

	// Replaces the plain partial loop. fmScale / phaseMod cover through-zero FM and phase modulation.
	void render(int c, int activeEnd, float* ph, const float* inc, const float* ampL, const float* ampR,
		float fmScale, float phaseMod, bool stereo, float& outL, float& outR) {
		Channel& s = ch[c];
		s.ramp = std::min(s.ramp + 1, static_cast<int>(UPDATE_DIV));
		const float t = static_cast<float>(s.ramp);
		const float absFm = std::fabs(fmScale);
		const bool fade = absFm > 1.05f;
		float_4 accL(0.f), accR(0.f);
		for (int k = 0; k < activeEnd; k += 4) {
			const float_4 incV = float_4::load(&inc[k]);
			float_4 p = wrap(float_4::load(&ph[k]) + incV * fmScale);
			p.store(&ph[k]);
			const float_4 q = wrap(p + phaseMod);
			const float_4 sn = sinTurns(q), cs = sinTurns(wrap(q + 0.25f));
			const float_4 f = fade ? rack::simd::clamp((0.47f - incV * absFm) * (1.f / 0.09f), 0.f, 1.f) : float_4(1.f);
			accL += f * float_4::load(&ampL[k]) * ((float_4::load(&s.aL[k]) + t * float_4::load(&s.daL[k])) * sn
				+ (float_4::load(&s.bL[k]) + t * float_4::load(&s.dbL[k])) * cs);
			if (stereo) {
				accR += f * float_4::load(&ampR[k]) * ((float_4::load(&s.aR[k]) + t * float_4::load(&s.daR[k])) * sn
					+ (float_4::load(&s.bR[k]) + t * float_4::load(&s.dbR[k])) * cs);
			}
		}
		outL = accL[0] + accL[1] + accL[2] + accL[3];
		outR = stereo ? accR[0] + accR[1] + accR[2] + accR[3] : outL;
	}
};

} // namespace vsworld
