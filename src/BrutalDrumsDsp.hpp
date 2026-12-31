#pragma once
#include <simd/Vector.hpp>
#include <simd/functions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

// Brutal Drums: a kick, its rumble and its distorted 16ths as one sound, fully synthesized.
//  Kick   = a hit skin sphere with a microphone inside. Tone l has the pitch sqrt(1 + skin^2 l(l+1)) and is heard
//           as (r/a)^l, so the centre hears exactly one falling sine and the wall hears all tones.
//  Rumble = the same sphere rings on, its phase shaken by slow noise.
//  Grind  = a second, smaller kick on every 16th: a round Bessel membrane with a falling pitch, heard by two
//           microphones on opposite sides and distorted hard. Only its highs are left, more dirt shakes it to noise.
//  Perc   = short hits on a round skin with snare wires and a small room.
//  Tops   = a hihat (a stick and noise in twelve very short delays) and a ride (a wave running around in a sheet).
// Every hit restarts all phases and noises, so equal hits sound equal.
namespace brutaldrums {

static constexpr int SPHERE_TONES = 6;
static constexpr int MEMBRANE_MODES = 24;
static constexpr int STEPS = 4; // 16ths per beat

struct Params {
	// Kick
	float tune = 80.f;    // Hz, where the pitch comes to rest
	float drop = 6.f;    // start pitch / rest pitch
	float fall = 14.f;    // ms, how fast it falls
	float decay = 0.035f;   // s
	float mic = 0.3966f;     // 0 = centre of the sphere, 1 = wall
	float skin = 0.9562f;   // distance of the tones, 0 = all in unison
	float punch = 0.6f;   // 0..1, snap of the pitch and click
	float knock = 0.5f;   // 0..1, high tones of sphere and membrane in the attack
	float kickDirt = 0.5f; // 0..1
	float bessel = 0.5f;    // 0..1, a struck membrane layered over the sphere
	float tension = 1.9f;   // lowest tone of the membrane / tune of the sphere
	// Rumble
	float rumble = 0.42f; // 0..1
	float growl = 0.3875f;  // 0..1, how much the noise shakes the sphere
	float speed = 106.9f;   // Hz, how fast it shakes
	float whoosh = 0.2304f;  // 0..1, filtered noise between the kicks
	float tone = 0.2503f;   // 0..1
	float duck = 1.f;    // 0..1, how long the kick keeps the rumble away
	float rumbleWidth = 0.5f; // 0..1, stereo above the bass
	// 16ths
	float grind = 0.3638f;    // 0..1
	float topHz = 75.19f;   // Hz
	float dirt = 0.7425f;    // 0..1
	float cut = 219.6f;    // Hz
	float groove = 0.6642f; // 0..1: straight, rolling, offbeat, gallop
	float swell = 0.63f;   // 0..1, attack
	float smear = 0.7556f;  // 0..1, release
	float grindWidth = 0.5f; // 0..1, stereo
	// Percussion
	float perc = 0.5f;        // 0..1
	float percPattern = 1.f;  // number of the rhythm
	float percGhosts = 0.65f; // 0..1: only the strong hits to all alike
	float percHz = 600.f;     // Hz
	float percTones = 0.5f;   // 0..1, distance of the high and low hits
	float percDecay = 0.4f;   // 0..1
	float percSkin = 0.5f;    // 0..1: dry thud to ringing skin
	float wires = 0.45f;      // 0..1, snare
	float percRoom = 0.3f;    // 0..1
	float percDirt = 0.4f;    // 0..1
	float percWidth = 0.5f;   // 0..1, stereo
	// Tops
	float hats = 0.5f;      // 0..1
	float ride = 0.5f;      // 0..1
	float pattern = 0.f;    // number of the rhythm
	float ghosts = 0.5f;    // 0..1: only the strong hits to all alike
	float open = 0.75f;     // 0..1: closed to open
	float topsPitch = 0.5f; // 0..1
	float topsDirt = 0.5f;  // 0..1, scratches
	float vocode = 0.5f;    // 0..1, the tops speak through a rough tone
	float stick = 0.4f;     // 0..1
	float bend = 0.4f;      // 0..1: overtones harmonic to bent
	float metal = 0.55f;    // 0..1: sizzling to ringing
	float ring = 0.5f;      // 0..1, how long the ride sounds
	float wash = 0.4f;      // 0..1: clear ping to wash
	float topsWidth = 0.5f; // 0..1, stereo
	// Sum
	float hole = 0.8008f;   // 0..1 = 0..-30 dB
	float drive = 0.7217f;  // 0..1
	float glue = 0.1f;    // 0..1, the bass wave squeezes the highs
};

// Fixed voicing
struct Voicing {
	float rum0 = 1.09f, rum1 = 1.41f, rum2 = 0.696f;
	float rumDrive = 2.14f;
	float topFm = 0.6f;
	float step0 = 0.304f;
	float holeHz = 595.f;
	float topDrop = 1.75f;  // the 16ths fall from topHz * (1 + topDrop) to topHz
	float topFallMs = 12.f;
	float topSpread = 0.24f; // level of the higher modes against the fundamental
	float width = 0.5f;
	float rise = 0.6f;     // ms, attack of the kick body
	float clickMs = 8.f;  // ms, length of the bright click
	float fade = 11.f;    // ms, the old rumble fades into the gap
	float bite = 0.15f;   // highs of the body on top of the limiter
	float knockSkin = 0.36f, knockSphere = 2.85f; // the two halves of the knock, equally loud
};

inline float sin2pi(float p) {
	p -= std::floor(p + 0.5f); // -0.5..0.5
	const float x = p * (8.f - 16.f * std::fabs(p));
	return x * (0.775f + 0.225f * std::fabs(x));
}

// e^x for x < 80, relative error below 1e-6. Much faster than std::exp, and loops over it can be vectorized
inline float fastExp(float x) {
	const float y = (x > -87.f ? x : -87.f) * 1.44269504f;
	const float whole = std::floor(y);
	const float f = y - whole;
	const float m = 1.f + f * (0.693147180f + f * (0.240226461f + f * (0.0555040957f + f * (0.00961833311f + f * (0.00133389835f + f * 0.000154353139f)))));
	const int32_t bits = (static_cast<int32_t>(whole) + 127) << 23;
	float scale;
	std::memcpy(&scale, &bits, sizeof(scale));
	return m * scale;
}

// base^x, with the natural logarithm of the base
inline float fastPow(float logBase, float x) {
	return fastExp(logBase * x);
}

// Factor per sample of a decay, e^-x for small x. Has to be exact, it is multiplied thousands of times
inline float decayStep(float x) {
	return x < 0.06f ? 1.f - x * (1.f - x * (0.5f - x * (1.f / 6.f - x * (1.f / 24.f)))) : std::exp(-x);
}

inline float softClip(float x) {
	if (x > 4.9f) return 1.f;
	if (x < -4.9f) return -1.f;
	const float x2 = x * x;
	return x * (135135.f + x2 * (17325.f + x2 * (378.f + x2))) / (135135.f + x2 * (62370.f + x2 * (3150.f + 28.f * x2)));
}

// Topology-preserving state variable filter
struct Svf {
	float s1 = 0.f, s2 = 0.f, g = 0.f, k = 1.4142f, a1 = 1.f;
	void set(float hz, float sr, float q = 0.7071f) {
		g = std::tan(3.14159265f * std::min(hz / sr, 0.47f));
		k = 1.f / q;
		a1 = 1.f / (1.f + g * (g + k));
	}
	void copyTuning(const Svf& other) {
		g = other.g;
		k = other.k;
		a1 = other.a1;
	}
	void reset() {
		s1 = s2 = 0.f;
	}
	inline void tick(float x, float& lp, float& bp, float& hp) {
		hp = (x - (g + k) * s1 - s2) * a1;
		const float v1 = g * hp;
		bp = v1 + s1;
		s1 = bp + v1;
		const float v2 = g * bp;
		lp = v2 + s2;
		s2 = lp + v2;
	}
	inline float low(float x) {
		float l, b, h;
		tick(x, l, b, h);
		return l;
	}
	inline float high(float x) {
		float l, b, h;
		tick(x, l, b, h);
		return h;
	}
	// Bell cut: gain^2 = linear gain in the middle
	inline float bell(float x, float gain) {
		float l, b, h;
		tick(x, l, b, h);
		return x + (gain - 1.f) * k * b;
	}
};

using rack::simd::float_4;

inline float_4 softClip(float_4 x) {
	x = rack::simd::fmax(rack::simd::fmin(x, float_4(4.9f)), float_4(-4.9f));
	const float_4 x2 = x * x;
	return x * (135135.f + x2 * (17325.f + x2 * (378.f + x2))) / (135135.f + x2 * (62370.f + x2 * (3150.f + 28.f * x2)));
}

inline float_4 sin2pi(float_4 p) {
	p -= rack::simd::floor(p + 0.5f);
	const float_4 x = p * (8.f - 16.f * rack::simd::fabs(p));
	return x * (0.775f + 0.225f * rack::simd::fabs(x));
}

inline float sum(float_4 x) {
	return x[0] + x[1] + x[2] + x[3];
}

inline float_4 pair(float a, float b) {
	return float_4(a, b, 0.f, 0.f);
}

// Four filters side by side, each with its own tuning
struct Svf4 {
	float_4 s1 = 0.f, s2 = 0.f, g = 0.f, k = 1.4142f, a1 = 1.f;
	void set(int lane, float hz, float sr, float q = 0.7071f) {
		Svf f;
		f.set(hz, sr, q);
		g[lane] = f.g;
		k[lane] = f.k;
		a1[lane] = f.a1;
	}
	void reset() {
		s1 = s2 = 0.f;
	}
	void reset(int lane) {
		s1[lane] = s2[lane] = 0.f;
	}
	inline void tick(float_4 x, float_4& lp, float_4& bp, float_4& hp) {
		hp = (x - (g + k) * s1 - s2) * a1;
		const float_4 v1 = g * hp;
		bp = v1 + s1;
		s1 = bp + v1;
		const float_4 v2 = g * bp;
		lp = v2 + s2;
		s2 = lp + v2;
	}
	inline float_4 low(float_4 x) {
		float_4 l, b, h;
		tick(x, l, b, h);
		return l;
	}
	inline float_4 high(float_4 x) {
		float_4 l, b, h;
		tick(x, l, b, h);
		return h;
	}
	// As loud as the input in the middle
	inline float_4 band(float_4 x) {
		float_4 l, b, h;
		tick(x, l, b, h);
		return k * b;
	}
};

// A fixed delay between two samples: whole samples and the rest, worked out only when it changes
struct Tap {
	int back = 2;
	float rest = 0.f;
	void set(float delay) {
		back = static_cast<int>(std::ceil(delay));
		rest = static_cast<float>(back) - delay;
	}
};

// Smallest ring for a delay, as a mask. The arrays are large enough for the highest sample rate, but walking through all of them
// would push everything else out of the cache
inline int ringMask(float samples, int size) {
	int n = 64;
	while (n < size && static_cast<float>(n) < samples + 8.f) n *= 2;
	return n - 1;
}

// The same noise at every sample rate
struct NoiseTable {
	static constexpr int SIZE = 16384;
	float v[SIZE];
	NoiseTable() {
		uint32_t s = 0x9E3779B9u;
		for (int i = 0; i < SIZE; i++) {
			s ^= s << 13;
			s ^= s >> 17;
			s ^= s << 5;
			v[i] = static_cast<float>(s >> 8) * (2.f / 16777215.f) - 1.f;
		}
	}
	inline float at(double pos) const {
		const int64_t i = static_cast<int64_t>(pos);
		const float f = static_cast<float>(pos - static_cast<double>(i));
		const float a = v[i & (SIZE - 1)];
		return a + (v[(i + 1) & (SIZE - 1)] - a) * f;
	}
	inline float smooth(double pos) const { // Catmull-Rom
		const int64_t i = static_cast<int64_t>(pos) + 1;
		const float f = static_cast<float>(pos - static_cast<double>(i - 1));
		const float a = v[(i - 1) & (SIZE - 1)], b = v[i & (SIZE - 1)], c = v[(i + 1) & (SIZE - 1)], d = v[(i + 2) & (SIZE - 1)];
		return b + 0.5f * f * (c - a + f * (2.f * a - 5.f * b + 4.f * c - d + f * (3.f * (b - c) + d - a)));
	}
};

inline const NoiseTable& noiseTable() {
	static const NoiseTable table;
	return table;
}

// Zeros of the Bessel functions J_m relative to the first one, and their order m
static const float MEMBRANE_RATIO[MEMBRANE_MODES] = {
	1.0000f, 1.5933f, 2.1355f, 2.2954f, 2.6531f, 2.9173f, 3.1555f, 3.5001f, 3.5985f, 3.6475f, 4.0589f, 4.1317f,
	4.2304f, 4.6010f, 4.6102f, 4.8319f, 4.9033f, 5.0836f, 5.1308f, 5.4121f, 5.5404f, 5.5530f, 5.6509f, 5.9765f
};
static const int MEMBRANE_ORDER[MEMBRANE_MODES] = {
	0, 1, 2, 0, 3, 1, 4, 2, 0, 5, 3, 6, 1, 4, 7, 2, 0, 8, 5, 3, 1, 9, 6, 4
};

// How loud each mode is when hit at 0.62 and heard at 0.7 of the radius: J_m(0.62 z) J_m(0.7 z) / J_m+1(z)^2.
// Two microphones on opposite sides: even orders are equal in both (mid), odd ones opposite (side)
static const float MEMBRANE_WEIGHT[MEMBRANE_MODES] = {
	0.190f, 0.705f, 0.910f, 0.312f, 1.000f, 0.321f, 0.999f, 0.041f, -0.029f, 0.937f, -0.098f, 0.839f,
	-0.051f, -0.073f, 0.726f, 0.194f, 0.140f, 0.611f, 0.088f, 0.468f, 0.525f, 0.503f, 0.331f, 0.623f
};

// Knock: high tones of the same membrane, 4 to 16.5 times its lowest one. The skin has three times as many there. Of each
// narrow group the strongest stands for all, closer tones cannot be told apart in the short time they sound.
// Weight: J_m(0.45 z) / |J_m+1(z)|
static constexpr int KNOCK_SKIN = 62;
static const float KNOCK_RATIO[KNOCK_SKIN] = {
	4.059f, 4.230f, 4.601f, 4.903f, 5.084f, 5.131f, 5.412f, 5.540f, 5.977f, 6.153f, 6.483f, 6.529f,
	6.746f, 7.071f, 7.169f, 7.468f, 7.605f, 7.859f, 7.893f, 8.131f, 8.450f, 8.652f, 8.660f, 8.999f,
	9.239f, 9.391f, 9.541f, 9.679f, 9.988f, 10.077f, 10.369f, 10.608f, 10.707f, 10.923f, 11.133f, 11.310f,
	11.470f, 11.654f, 11.904f, 12.012f, 12.286f, 12.549f, 12.739f, 12.843f, 13.082f, 13.228f, 13.385f, 13.611f,
	13.819f, 14.135f, 14.202f, 14.483f, 14.657f, 14.762f, 15.021f, 15.175f, 15.351f, 15.555f, 15.868f, 16.086f,
	16.118f, 16.317f
};
static const float KNOCK_WEIGHT[KNOCK_SKIN] = {
	1.300f, -1.006f, 1.300f, -0.344f, 0.169f, 1.300f, 0.721f, -1.300f, 1.300f, -1.300f, 0.050f, 1.300f,
	-1.296f, 1.300f, 0.605f, -0.675f, 1.300f, 0.014f, 0.317f, 1.300f, 1.016f, 1.300f, -1.300f, 1.300f,
	-1.300f, 0.572f, 1.300f, 1.300f, -0.368f, 1.300f, -0.181f, 1.300f, 1.300f, 0.532f, 1.300f, 1.300f,
	1.300f, 1.300f, 0.749f, 1.300f, -1.262f, 1.300f, 1.300f, -0.697f, 1.300f, 1.300f, 1.300f, 1.300f,
	1.300f, 1.300f, -1.300f, 1.300f, 1.300f, -1.300f, 1.300f, 1.300f, -1.300f, 1.300f, -1.300f, 1.300f,
	-1.300f, 1.300f
};
// And the spherical harmonics 10 to 32 of the kick sphere
static constexpr int KNOCK_FIRST = 10, KNOCK_SPHERE = 23;

// Level of the four 16ths. The first one is the kick itself, so it stays in the background
inline void grooveLevels(float groove, float step0, float* out) {
	static const float pattern[4][STEPS] = {
		{1.f, 0.9f, 0.9f, 0.9f},  // straight
		{0.6f, 0.45f, 0.7f, 1.f}, // rolling
		{1.f, 0.52f, 1.f, 0.7f},  // offbeat
		{0.8f, 0.06f, 1.f, 0.9f}  // gallop
	};
	const float p = std::max(0.f, std::min(groove, 1.f)) * 3.f;
	const int i = std::min(static_cast<int>(p), 2);
	const float f = p - static_cast<float>(i);
	for (int s = 0; s < STEPS; s++) {
		out[s] = pattern[i][s] + (pattern[i + 1][s] - pattern[i][s]) * f;
	}
	out[0] *= step0;
}

// Four all-passes in a row: the same colour, but another shape than the input
struct Spread {
	float buf[4][2048] = {};
	int pos = 0, mask = 2047, len[4] = {1, 1, 1, 1};
	void reset() {
		for (auto& b : buf) std::fill(b, b + 2048, 0.f);
		pos = 0;
	}
	void set(float sr, float size) {
		static const float ms[4] = {0.71f, 1.37f, 2.23f, 3.61f};
		for (int i = 0; i < 4; i++) len[i] = std::min(2047, static_cast<int>(0.001f * ms[i] * size * sr) + 1);
		mask = ringMask(static_cast<float>(len[3]), 2048);
		pos = 0;
	}
	inline float process(float x) {
		for (int i = 0; i < 4; i++) {
			const float d = buf[i][(pos - len[i]) & mask];
			const float y = d - 0.6f * x;
			buf[i][pos] = x + 0.6f * y + 1e-18f;
			x = y;
		}
		pos = (pos + 1) & mask;
		return x;
	}
};

// Hihat: a stick (short falling sine) and shaped noise hit twelve very short delays, one per group of modes of the sheet.
// Four of them sit close around one low note and stay dark, eight spread out and only keep their highs. A frequency
// shifter bends the overtones out of the harmonic series, two delays in a row add the ring, a last short delay colours it all.
// Only what lies above the grind is kept, and a layer of bright noise on top is the air
struct Hilbert {
	// Left and right, two chains each
	float_4 x1[4], x2[4], y1[4], y2[4], last;
	Hilbert() { reset(); }
	void reset() {
		for (int i = 0; i < 4; i++) x1[i] = x2[i] = y1[i] = y2[i] = 0.f;
		last = 0.f;
	}
	// Result: real part left and right, imaginary part left and right
	inline float_4 process(float left, float right) {
		static const float c[8] = {0.6923878f, 0.9360654f, 0.9882295f, 0.9987488f, 0.4021921f, 0.8561711f, 0.9722910f, 0.9952885f};
		float_4 q(left, right, left, right);
		for (int i = 0; i < 4; i++) {
			const float a = c[i] * c[i], b = c[i + 4] * c[i + 4];
			const float_4 y = float_4(a, a, b, b) * (q + y2[i]) - x2[i];
			x2[i] = x1[i];
			x1[i] = q;
			y2[i] = y1[i];
			y1[i] = y;
			q = y;
		}
		const float_4 out(last[0], last[1], q[2], q[3]);
		last = q;
		return out;
	}
};

struct Hat {
	static constexpr int COMBS = 12;
	static constexpr int LOW = 2; // per side
	static constexpr int SIZE = 2048;
	float buf[COMBS + 6][SIZE] = {}; // the last six: two in a row and the colour, left and right
	float_4 damp[COMBS / 4], apX[COMBS / 4], apY[COMBS / 4];
	Tap tap[COMBS + 6];
	int pos = 0, mask = SIZE - 1;
	float ringRate = 0.f;
	float env = 0.f, envSmooth = 0.f, mul = 0.f, mulOpen = 0.f, mulClosed = 0.f, attack = 0.f, feedback = 0.f, fbOpen = 0.f, fbClosed = 0.f, dampCoef = 0.5f;
	float stick = 0.f, stickEnv = 0.f, stickMul = 0.f, stickPhase = 0.f, stickHz = 0.f, age = 0.f, shift = 0.f, shiftPhase = 0.f, ring = 0.f, dt = 0.f;
	// Left and right of the dark and the bright half, then left and right of metal and air
	Svf4 split, split2, out, out2, top;
	Hilbert hil;
	float used[6] = {-1.f, -1.f, -1.f, -1.f, -1.f, -1.f};
	int quiet = SIZE; // samples since the last sound
	Hat() { reset(); }
	void clear() {
		std::fill(&buf[0][0], &buf[0][0] + (COMBS + 6) * SIZE, 0.f);
	}
	void reset() {
		clear();
		for (int i = 0; i < COMBS / 4; i++) damp[i] = apX[i] = apY[i] = 0.f;
		env = envSmooth = stickEnv = 0.f;
		quiet = SIZE;
		for (Svf4* f : {&split, &split2, &out, &out2, &top}) f->reset();
		hil.reset();
	}
	// open: rings on. A closed hit also closes the one that still rings
	void hit(float level, bool open) {
		quiet = 0;
		env = level;
		mul = open ? mulOpen : mulClosed;
		feedback = open ? fbOpen : fbClosed;
		stickEnv = level;
		stickPhase = shiftPhase = age = 0.f;
	}
	void set(float open, float metal, float pitch, float stick_, float bend, float sr) {
		const float now[6] = {open, metal, pitch, stick_, bend, sr};
		if (std::equal(now, now + 6, used)) return;
		std::copy(now, now + 6, used);
		static const float hz[COMBS] = {712.f, 668.f, 1129.f, 1693.f, 2411.f, 3373.f, 745.f, 694.f, 1213.f, 1571.f, 2593.f, 3137.f};
		static const float extra[6] = {2130.f, 3710.f, 2905.f, 2270.f, 3490.f, 2755.f};
		const float p = std::pow(2.f, 1.6f * (pitch - 0.5f));
		dt = 1.f / sr;
		if (sr != ringRate) {
			// The lowest tone at the lowest pitch
			ringRate = sr;
			mask = ringMask(sr / (hz[1] * 0.574f), SIZE);
			clear();
			pos = 0;
		}
		mulOpen = std::exp(-1.f / (sr * 0.012f * std::pow(14.f, open)));
		mulClosed = std::exp(-1.f / (sr * 0.009f * std::pow(3.f, open)));
		attack = 1.f - std::exp(-1.f / (sr * 0.0004f));
		fbOpen = 0.45f + 0.5f * metal;
		fbClosed = 0.85f * fbOpen;
		ring = metal * metal;
		stick = stick_;
		stickMul = std::exp(-1.f / (sr * 0.0022f));
		stickHz = 7000.f * p;
		shift = 420.f * bend * p;
		dampCoef = 1.f - std::exp(-6.2831853f * std::min(15000.f, 0.45f * sr) / sr);
		for (int i = 0; i < COMBS + 6; i++) {
			const float f = p * (i < COMBS ? hz[i] : extra[i - COMBS]);
			tap[i].set(std::min(std::max(sr / f - (i < COMBS ? 1.5f : 0.f), 2.f), static_cast<float>(SIZE - 3)));
		}
		for (int c = 0; c < 2; c++) {
			split.set(c, 2300.f * p, sr);
			split2.set(c, 5200.f * p, sr);
			split.set(2 + c, std::min(6500.f * p, 0.3f * sr), sr);
			split2.set(2 + c, std::min(5200.f * p, 0.3f * sr), sr);
			for (Svf4* f : {&out, &out2}) {
				f->set(c, std::min(6000.f * p, 0.3f * sr), sr);
				f->set(2 + c, std::min(7500.f * std::sqrt(p), 0.35f * sr), sr);
			}
			top.set(c, 12500.f, sr);
		}
	}
	inline float read(int i) const {
		const int k = pos - tap[i].back;
		const float a = buf[i][k & mask];
		return a + (buf[i][(k + 1) & mask] - a) * tap[i].rest;
	}
	inline void process(float noiseL, float noiseR, float airL, float airR, float& left, float& right) {
		left = right = 0.f;
		if (quiet >= SIZE) return;
		envSmooth += attack * (env - envSmooth);
		env *= mul;
		float tick = 0.f;
		if (stickEnv > 1e-5f) {
			stickPhase += stickHz * (1.f + 2.2f * fastExp(-age / 0.0009f)) * dt;
			tick = stick * stickEnv * sin2pi(stickPhase);
			stickEnv *= stickMul;
			age += dt;
		}
		// The first half of the combs is left, the first two of each half are dark
		const float inL = noiseL * envSmooth + 1.6f * tick + 1e-18f, inR = noiseR * envSmooth + 1.6f * tick + 1e-18f;
		const float_4 in[COMBS / 4] = {float_4(inL), float_4(inL, inL, inR, inR), float_4(inR)};
		float y[COMBS];
		for (int g = 0; g < COMBS / 4; g++) {
			const float_4 d(read(4 * g), read(4 * g + 1), read(4 * g + 2), read(4 * g + 3));
			damp[g] += dampCoef * (d - damp[g]);
			const float_4 ap = -0.55f * damp[g] + apX[g] + 0.55f * apY[g];
			apX[g] = damp[g];
			apY[g] = ap;
			// The end of the hit also mutes the metal
			const float_4 z = in[g] + feedback * ap;
			for (int i = 0; i < 4; i++) {
				buf[4 * g + i][pos] = z[i];
				y[4 * g + i] = ap[i];
			}
		}
		const float gain = 0.9f * std::sqrt(1.f - feedback * feedback);
		shiftPhase += shift * dt;
		const float c = sin2pi(shiftPhase + 0.25f), s = sin2pi(shiftPhase);
		float_4 lp, bp, hp;
		split2.tick(split.high(float_4(y[0] - y[1], y[6] - y[7], y[2] - y[3] + y[4] - y[5], y[8] - y[9] + y[10] - y[11])), lp, bp, hp);
		float x[2] = {1.15f * lp[0] + hp[2], 1.15f * lp[1] + hp[3]};
		for (int k = 0; k < 2; k++) {
			// Two delays in a row
			const int a = COMBS + 3 * k;
			const float r1 = x[k] + 0.72f * read(a);
			buf[a][pos] = r1 + 1e-18f;
			const float r2 = 0.5f * r1 + 0.72f * read(a + 1);
			buf[a + 1][pos] = r2 + 1e-18f;
			x[k] += 0.55f * ring * (r2 - x[k]);
		}
		const float_4 h = hil.process(x[0], x[1]);
		for (int k = 0; k < 2; k++) {
			const int a = COMBS + 3 * k;
			x[k] = shift > 0.f ? h[k] * c - h[2 + k] * s : h[k];
			buf[a + 2][pos] = x[k] + 1e-18f;
			x[k] = 0.8f * (x[k] + 0.45f * read(a + 2));
		}
		const float_4 z = out2.high(out.high(float_4(x[0] * gain + 0.5f * tick, x[1] * gain + 0.5f * tick, airL, airR)));
		const float air = 0.8f * envSmooth;
		const float_4 sum = top.low(pair(3.6f * z[0] + air * z[2], 3.6f * z[1] + air * z[3]));
		pos = (pos + 1) & mask;
		left = sum[0];
		right = sum[1];
		quiet = std::fabs(left) + std::fabs(right) + envSmooth > 1e-6f ? 0 : quiet + 1;
	}
};

// Ride. The stick starts a wave that runs around in a short loop: all-passes and a wobbling delay smear it to a
// wash, and the wave shifts its own delay and sizzles, so a loud wash turns brighter. The wash feeds short delays, one per group of
// modes, a frequency shifter bends their overtones, a last short delay colours everything
struct Ride {
	static constexpr int COMBS = 10; // five per side
	static constexpr int SIZE = 2048;
	static constexpr int LOOP = 4096;
	static constexpr int PASSES = 4;
	static constexpr int GUARD = 4; // the first samples once more behind the end, so four in a row can always be read
	float wave[LOOP] = {}, pass[PASSES][SIZE] = {}, buf[COMBS + 2][SIZE + GUARD] = {};
	int back[COMBS + 2] = {};
	float fir[COMBS + 2][4] = {}; // the cubic between the samples
	float damp[COMBS] = {}, feedback[COMBS] = {}, weight[COMBS] = {};
	int passLen[PASSES] = {};
	int pos = 0, mask = SIZE - 1, passMask = SIZE - 1, loopMask = LOOP - 1;
	float ringRate = 0.f;
	float level = 0.f, energy = 0.f, stickPhase = 0.f, shiftPhase = 0.f;
	float loopDelay = 100.f, wobble = 0.f, loopGain = 0.f, bend = 0.f, slow = 0.f, slowCoef = 0.f, tone = 0.f, toneCoef = 0.5f;
	float sizzle = 0.f, air = 0.f, airCoef = 0.f;
	float dampCoef = 0.5f, stickHz = 0.f, stickS = 0.002f, stickMix = 0.f, shift = 0.f, dt = 0.f, energyCoef = 0.f;
	double age = 1e3;
	bool sounding = false;
	Svf airHp, loopHp, stickHp;
	Svf4 outHp, outHp2, outLp, shelf; // left, right
	Hilbert hil;
	float used[4] = {-1.f, -1.f, -1.f, -1.f};

	void clear() {
		std::fill(wave, wave + LOOP, 0.f);
		std::fill(&pass[0][0], &pass[0][0] + PASSES * SIZE, 0.f);
		std::fill(&buf[0][0], &buf[0][0] + (COMBS + 2) * (SIZE + GUARD), 0.f);
	}
	void reset() {
		clear();
		std::fill(damp, damp + COMBS, 0.f);
		air = slow = tone = energy = level = 0.f;
		age = 1e3;
		sounding = false;
		loopHp.reset();
		airHp.reset();
		stickHp.reset();
		for (Svf4* f : {&outHp, &outHp2, &outLp, &shelf}) f->reset();
		hil.reset();
	}
	void hit(float strength) {
		level = strength;
		age = 0.0;
		stickPhase = 0.f;
		shiftPhase = 0.f;
		sounding = true;
		energy = std::max(energy, 1.f);
	}
	void set(float pitch, float decay, float wash, float sr) {
		const float now[4] = {pitch, decay, wash, sr};
		if (std::equal(now, now + 4, used)) return;
		std::copy(now, now + 4, used);
		static const float hz[COMBS] = {2890.f, 3190.f, 3470.f, 5230.f, 931.f, 2960.f, 3110.f, 3590.f, 4870.f, 887.f};
		static const float ms[PASSES] = {0.41f, 0.97f, 1.63f, 0.23f};
		const float p = std::pow(2.f, 1.6f * (pitch - 0.5f));
		dt = 1.f / sr;
		if (sr != ringRate) {
			// The lowest tone and the longest way at the lowest pitch. The positions of all rings come from the longest one
			ringRate = sr;
			mask = ringMask(sr / (hz[9] * 0.574f), SIZE);
			passMask = ringMask(0.001f * ms[2] / 0.574f * sr, SIZE);
			loopMask = std::max(ringMask(0.0061f / 0.574f * sr * 1.1f + 0.001f * sr, LOOP), std::max(mask, passMask));
			clear();
			pos = 0;
		}
		const float t60 = 0.35f * std::pow(9.f, decay);
		const float loopS = 0.0061f / p;
		loopDelay = loopS * sr;
		float around = loopS;
		for (int i = 0; i < PASSES; i++) {
			passLen[i] = std::max(1, std::min(static_cast<int>(ms[i] * 0.001f / p * sr), SIZE - 1));
			around += 1.6f * static_cast<float>(passLen[i]) * dt;
		}
		loopGain = std::min(0.995f, std::pow(10.f, -3.f * around / t60));
		wobble = 0.05f * loopDelay;
		// How far the wave shifts its own delay
		bend = (0.00002f + 0.0002f * wash) * sr;
		slowCoef = 1.f - std::exp(-6.2831853f * std::min(3200.f * p, 0.4f * sr) * dt);
		toneCoef = 1.f - std::exp(-6.2831853f * std::min(14000.f * std::sqrt(p), 0.42f * sr) * dt);
		loopHp.set(1100.f * p, sr);
		dampCoef = 1.f - std::exp(-6.2831853f * std::min(14000.f, 0.42f * sr) * dt);
		for (int i = 0; i < COMBS + 2; i++) {
			const float f = p * (i < COMBS ? hz[i] : (i == COMBS ? 2310.f : 2140.f));
			Tap tap;
			tap.set(std::min(std::max(sr / f - (i < COMBS ? 0.6f : 0.f), 2.f), static_cast<float>(SIZE - 4)));
			back[i] = tap.back;
			const float x = tap.rest;
			fir[i][0] = 0.5f * x * (-1.f + x * (2.f - x));
			fir[i][1] = 1.f + 0.5f * x * x * (-5.f + 3.f * x);
			fir[i][2] = 0.5f * x * (1.f + x * (4.f - 3.f * x));
			fir[i][3] = 0.5f * x * x * (x - 1.f);
			if (i < COMBS) {
				const bool bell = i % 5 == 4;
				const float most = bell ? 0.975f : 0.72f;
				feedback[i] = std::min(most, std::pow(10.f, -3.f / (f * t60 * (bell ? 1.2f : 0.7f))));
				weight[i] = std::sqrt(1.f - feedback[i] * feedback[i]) * (i % 5 & 1 ? -1.f : 1.f) * (bell ? 0.8f - 0.6f * wash : 1.f);
			}
		}
		stickHz = 5500.f * p;
		stickS = 0.0013f;
		stickMix = 0.28f - 0.2f * wash;
		shift = 260.f * p;
		stickHp.set(2500.f, sr);
		for (int c = 0; c < 2; c++) {
			// Only what lies above the grind
			outHp.set(c, std::min(4800.f * p, 0.3f * sr), sr);
			outHp2.set(c, std::min(4800.f * p, 0.3f * sr), sr);
			outLp.set(c, 14000.f, sr);
			shelf.set(c, 8000.f, sr);
		}
		energyCoef = 1.f - std::exp(-dt / 0.02f);
		sizzle = 0.8f + 2.f * wash;
		airCoef = 1.f - std::exp(-dt / 0.006f);
		airHp.set(std::min(5000.f * p, 0.3f * sr), sr);
	}
	static inline float read(const float* b, int size, float at) {
		const int k = static_cast<int>(at);
		const float a = b[k & (size - 1)];
		const float f = at - static_cast<float>(k);
		const float z = b[(k - 1) & (size - 1)], c = b[(k + 1) & (size - 1)], d = b[(k + 2) & (size - 1)];
		return a + 0.5f * f * (c - z + f * (2.f * z - 5.f * a + 4.f * c - d + f * (3.f * (a - c) + d - z)));
	}
	inline float readBuf(int i, int at) const {
		const float* b = buf[i] + ((at - back[i] - 1) & mask);
		const float* f = fir[i];
		return f[0] * b[0] + f[1] * b[1] + f[2] * b[2] + f[3] * b[3];
	}
	inline void writeBuf(int i, int at, float x) {
		buf[i][at] = x;
		if (at < GUARD) buf[i][mask + 1 + at] = x;
	}
	inline void process(const NoiseTable& noise, float& left, float& right) {
		const float t = static_cast<float>(age);
		float stick = 0.f, strike = 0.f;
		if (t < 0.04f) {
			stickPhase += stickHz * (1.f + 2.5f * fastExp(-t / (0.4f * stickS))) * dt;
			const float n = noise.at(age * 40000.0 + 23000.0);
			stick = level * sin2pi(stickPhase) * fastExp(-t / stickS);
			strike = stick + level * 0.35f * n * fastExp(-t / 0.003f);
		}
		// The wave goes round
		const float w = loopDelay + wobble * noise.smooth(age * 23.0 + 4000.0) + bend * slow;
		float y = read(wave, loopMask + 1, static_cast<float>(pos + loopMask + 1) - std::max(2.f, std::min(w, static_cast<float>(loopMask - 3))));
		tone += toneCoef * (y - tone);
		// Every round costs a little of the highs
		y = loopHp.high(0.88f * y + 0.12f * tone);
		static const float g[PASSES] = {0.62f, -0.55f, 0.58f, 0.7f};
		for (int i = 0; i < PASSES; i++) {
			const float d = pass[i][(pos - passLen[i]) & passMask];
			const float v = y - g[i] * d;
			pass[i][pos & passMask] = v + 1e-18f;
			y = d + g[i] * v;
		}
		slow += slowCoef * (y - slow);
		wave[pos] = 1.5f * softClip((strike + loopGain * y) / 1.5f) + 1e-18f;
		// The metal
		air += airCoef * (std::fabs(y) - air);
		const float in = y + sizzle * air * std::min(1.5f, 0.5f + 5.f * air) * airHp.high(noise.at(age * 48000.0 + 31000.0)) + 0.3f * strike;
		float side[2] = {0.f, 0.f};
		const int at = pos & mask;
		for (int i = 0; i < COMBS; i++) {
			const float d = readBuf(i, at);
			damp[i] += dampCoef * (d - damp[i]);
			writeBuf(i, at, in + feedback[i] * damp[i] + 1e-18f);
			side[i >= COMBS / 2] += weight[i] * damp[i];
		}
		shiftPhase += shift * dt;
		shiftPhase -= std::floor(shiftPhase);
		const float c = sin2pi(shiftPhase + 0.25f), s = sin2pi(shiftPhase);
		const float click = stickMix * stickHp.high(stick);
		const float_4 h = hil.process(side[0], side[1]);
		for (int k = 0; k < 2; k++) {
			const float x = h[k] * c - h[2 + k] * s;
			writeBuf(COMBS + k, at, x + 1e-18f);
			side[k] = 0.8f * (x + 0.45f * readBuf(COMBS + k, at));
		}
		float_4 out = pair(side[0], side[1]);
		out += 1.6f * shelf.high(out);
		out = outLp.low(outHp2.high(outHp.high(out)));
		for (int k = 0; k < 2; k++) side[k] = out[k] + click;
		left = side[0];
		right = side[1];
		energy += energyCoef * (std::fabs(y) + std::fabs(left) - energy);
		if (energy < 1e-5f && t > 0.1f) {
			sounding = false;
		}
		pos = (pos + 1) & loopMask;
		age += dt;
	}
};

// Makes hats and ride scratch: a sampler with a low, shaky rate folds the highs down to 1..6 kHz, then a hard distortion.
// It works relative to the loudness of the moment, so the hits keep their dynamics and every level scratches alike
struct Scratch {
	Svf4 hp, hp2, lp; // left, right
	float amount = 0.f, drive = 1.f, rate = 0.f, follow = 0.f, release = 0.f, phase = 0.f;
	float_4 held = 0.f, loud = 0.f;
	void reset() {
		hp.reset();
		hp2.reset();
		lp.reset();
		held = loud = 0.f;
		phase = 0.f;
	}
	void set(float dirt, float sr) {
		amount = dirt;
		drive = 0.8f + 5.f * dirt * dirt;
		rate = 15000.f * std::pow(2.f, -1.1f * dirt) / sr;
		follow = 1.f - std::exp(-1.f / (0.0003f * sr));
		release = std::exp(-1.f / (0.012f * sr));
		for (int c = 0; c < 2; c++) {
			hp.set(c, 1300.f, sr);
			hp2.set(c, 1300.f, sr);
			lp.set(c, 12500.f, sr);
		}
	}
	inline void process(float& left, float& right, float noise) {
		const float_4 x = pair(left, right), a = rack::simd::fabs(x);
		loud = rack::simd::ifelse(a > loud, loud + follow * (a - loud), loud * release);
		phase += rate * (1.f + 0.6f * noise);
		if (phase >= 1.f) {
			phase -= static_cast<float>(static_cast<int>(phase));
			held = x;
		}
		const float_4 e = loud + 1e-6f;
		const float_4 y = 0.9f * e * lp.low(hp2.high(hp.high(softClip(drive * held / e))));
		const float_4 z = x * (1.f - 0.35f * amount) + 1.4f * amount * y;
		left = z[0];
		right = z[1];
	}
};

// Vocoder. The loudness of the tops in each band opens a lower band of a rough tone, so they speak between 1 and 6 kHz
struct Vocoder {
	static constexpr int BANDS = 8;
	Svf4 ear[BANDS / 4], ear2[BANDS / 4], voice[2][BANDS / 4];
	float_4 env[BANDS / 4], gain[BANDS / 4];
	float attack = 0.f, release = 0.f;
	float used[2] = {-1.f, -1.f};
	Vocoder() {
		for (float_4& g : gain) g = 0.f;
		reset();
	}
	void reset() {
		for (int i = 0; i < BANDS / 4; i++) {
			ear[i].reset();
			ear2[i].reset();
			voice[0][i].reset();
			voice[1][i].reset();
			env[i] = 0.f;
		}
	}
	void set(float pitch, float sr) {
		if (pitch == used[0] && sr == used[1]) return;
		used[0] = pitch;
		used[1] = sr;
		const float p = std::pow(2.f, 1.6f * (pitch - 0.5f));
		attack = 1.f - std::exp(-1.f / (0.0006f * sr));
		release = 1.f - std::exp(-1.f / (0.009f * sr));
		for (int i = 0; i < BANDS; i++) {
			const float x = static_cast<float>(i) / (BANDS - 1);
			const int k = i / 4, lane = i % 4;
			ear[k].set(lane, std::min(5200.f * p * std::pow(2.6f, x), 0.4f * sr), sr, 7.f);
			ear2[k].set(lane, std::min(5200.f * p * std::pow(2.6f, x), 0.4f * sr), sr, 7.f);
			for (int c = 0; c < 2; c++) voice[c][k].set(lane, 1000.f * std::sqrt(p) * std::pow(6.f, x), sr, 5.f);
			gain[k][lane] = 20.f * (0.55f + 0.45f * x) * (i & 1 ? 1.f : 0.75f);
		}
	}
	inline void process(float tops, float toneL, float toneR, float& left, float& right) {
		float_4 l = 0.f, r = 0.f;
		for (int i = 0; i < BANDS / 4; i++) {
			const float_4 a = rack::simd::fabs(ear2[i].band(ear[i].band(float_4(tops))));
			env[i] += rack::simd::ifelse(a > env[i], float_4(attack), float_4(release)) * (a - env[i]);
			const float_4 g = gain[i] * env[i];
			l += g * voice[0][i].band(float_4(toneL));
			r += g * voice[1][i].band(float_4(toneR));
		}
		left = l[0] + l[1] + l[2] + l[3];
		right = r[0] + r[1] + r[2] + r[3];
	}
};

// Rhythms of the tops, two beats long, hihat and ride. Lower case is quieter: a ghost note, x and o medium, X and O strong, o and O
// open. The ghost fader pulls the quiet ones up or down
struct TopsPattern {
	const char* name;
	const char* hat;
	const char* ride;
};
static constexpr int TOPS_PATTERNS = 16;
static constexpr int TOPS_STEPS = 2 * STEPS;
static const TopsPattern TOPS_PATTERN[TOPS_PATTERNS] = {
	{"Offbeat", "..O...O.", "..X...X."},
	{"Offbeat, ghosts", "aaOaaaOa", "..X...X."},
	{"Offbeat, pickup", "..O...Ox", "..X...X."},
	{"Offbeat, double", ".aOx.aOx", "..X...X."},
	{"Late double", "aaXXaaXX", "..X...XX"},
	{"Early double", "aXO.aXO.", ".xX..xX."},
	{"8ths", "x.O.x.O.", "x.X.x.X."},
	{"8ths, even", "X.X.X.X.", "X.X.X.X."},
	{"8ths, ghosts", "xaOxxaOx", "X.X.X.X."},
	{"On the beat", "XaxaXaxa", "X.x.X.x."},
	{"Swap", "a.O.XaO.", "..X.X.X."},
	{"Question, answer", "xaOaXaOx", "x.X.X.Xx"},
	{"Triplet feel", "aXa.xaO.", ".X..X.X."},
	{"Gallop", "X.XxX.Xx", "X.X.X.X."},
	{"16ths", "xxOxxxOx", "x.X.x.X."},
	{"Rolling", "XXXXXXXX", "X.X.X.X."}
};

// A fill lasts one bar. It lies over the rhythm that is playing, the louder one of both is heard. More and more 16ths come in,
// R is a strong hit with a second one a 32nd later
static constexpr int FILL_BEATS = 4;
static constexpr int FILL_STEPS = FILL_BEATS * STEPS;
static const char FILL_HAT[] = ".x.x" "xx.X" "XxXX" "XXRR";
static const char FILL_RIDE[] = "...." "x.X." "X.X." "XxXX";
static const char FILL_PERC[] = ".x.x" "xXaX" "XxXX" "XXRR";
static const char FILL_TONE[] = "0-0+" "0+0-" "+00-" "++0-";

inline float patternLevel(char c, float power) {
	const float level = c == '.' ? 0.f : c == 'a' ? 0.3f : (c == 'x' || c == 'o') ? 0.6f : 1.f;
	return level > 0.f && level < 1.f ? std::pow(level, power) : level;
}

// Rhythms of the percussion, two beats long. Levels as in the tops, below them the tone of each hit: - low, 0 middle, + high
struct PercPattern {
	const char* name;
	const char* hit;
	const char* tone;
};
static constexpr int PERC_PATTERNS = 20;
static const PercPattern PERC_PATTERN[PERC_PATTERNS] = {
	{"16ths", "XXXXxXxX", "0000-0+-"},
	{"Broken 16ths", "XXxXXaxx", "00+-00+-"},
	{"Push", "XXaXXxXX", "+0+--00+"},
	{"Dip", "XXXXaXxX", "0--+0+0-"},
	{"Beat, answer", "x.a.X.aa", "-+0+-000"},
	{"Syncopated", "aXxaaxxa", "-0++0--+"},
	{"Stomp", "XaXXXaax", "0---0+0+"},
	{"Climb", "aaXxXXxx", "--+0++0-"},
	{"Downbeats", "XaaxX.a.", "--000+0+"},
	{"Pairs", "XxaxXxa.", "00+000+0"},
	{"8ths", "XaX.xaXa", "0-0-0+--"},
	{"Echo", "Xa..Xxaa", "00+00-+0"},
	{"Late hit", "ax.xa..X", "--+000+-"},
	{"Gallop", "aaX.xX.x", "000+0-+-"},
	{"Triplet feel", "Xx.Xx.XX", "-0+-000+"},
	{"Question, answer", "a.a...Xx", "-00000+-"},
	{"Snare", "....X...", "00000000"},
	{"Snare, ghosts", ".a..X.aa", "0000000+"},
	{"Snare, roll", "....X.xX", "000000-+"},
	{"Offbeat", "..X...X.", "00-000+0"}
};

// Percussion: a hit of a few milliseconds, noise and a square wave in tune with the skin, runs into a drum skin. Each tone of the skin
// is a feedback of its own, tuned to a zero of the Bessel functions. The body is a dry burst of noise around the same pitch, so it
// does not ring like a bell. Below it the snare wires, around it a small room.
// Two voices take turns, so a hit does not retune the one that still rings
struct Perc {
	static constexpr int MODES = 8;
	static constexpr int ROOM = 4; // two per side
	static constexpr int SIZE = 32768;
	struct Voice {
		float_4 re[MODES / 4], im[MODES / 4], c[MODES / 4], s[MODES / 4];
		float hz = 600.f, age = 1.f, level = 0.f, soft = 0.f, pan = 0.f, wire = 0.f;
		int control = 0;
		float body = 0.f;
		bool on = false;
		Voice() {
			for (int i = 0; i < MODES / 4; i++) re[i] = im[i] = c[i] = s[i] = 0.f;
		}
	} voice[2];
	float room[ROOM][SIZE] = {};
	float_4 roomLp = 0.f;
	Tap roomTap[ROOM];
	int pos = 0, now = 0, mask = SIZE - 1;
	float ringRate = 0.f;
	float quiet = 1.f; // s since the last sound
	float hz = 600.f, tones = 0.f, ring = 0.1f, wires = 0.f, wireMul = 0.f, drive = 1.f, norm = 1.f, roomLevel = 0.f, sr = 48000.f, dt = 1.f / 48000.f;
	float bodyMul = 0.f, skinLevel = 0.f, dry = 0.f;
	float mul[MODES] = {}, wireRise = 0.f, roomCoef = 0.5f;
	float_4 gain[MODES / 4];
	Svf4 first, wireLp, outHp; // first: high-pass of the wires left and right, body of both voices
	Perc() {
		for (float_4& g : gain) g = 0.f;
	}

	void clear() {
		std::fill(&room[0][0], &room[0][0] + ROOM * SIZE, 0.f);
	}
	void reset() {
		for (Voice& v : voice) v = Voice();
		clear();
		roomLp = 0.f;
		quiet = 1.f;
		pos = now = 0;
		for (Svf4* f : {&first, &wireLp, &outHp}) f->reset();
	}
	void set(float hz_, float tones_, float decay, float skin, float wires_, float room_, float dirt, float sr_) {
		hz = hz_;
		tones = 7.f * tones_;
		ring = 0.0035f * std::pow(28.f, decay) * (0.5f + skin);
		skinLevel = 0.8f * skin * (0.4f + 0.6f * skin);
		dry = 36.f * (1.f - 0.6f * skin);
		wires = 3.2f * wires_ * std::sqrt(wires_);
		drive = 0.5f + 7.f * dirt * dirt;
		norm = 1.f / softClip(drive);
		roomLevel = 0.7f * room_;
		sr = sr_;
		dt = 1.f / sr;
		for (int i = 0; i < MODES; i++) {
			mul[i] = std::exp(-dt / ring * (1.f + 0.45f * static_cast<float>(i)));
			gain[i / 4][i % 4] = i ? 1.1f / (1.f + 0.2f * static_cast<float>(i)) : 1.f;
		}
		const float length = 0.009f * std::pow(12.f, decay);
		bodyMul = std::exp(-dt / length);
		// A low drum shakes the wires for longer
		wireMul = std::exp(-dt / ((0.008f + 0.7f * length) * std::sqrt(600.f / hz)));
		wireRise = 1.f - std::exp(-dt / 0.0004f);
		roomCoef = 1.f - std::exp(-6.2831853f * 3500.f * dt);
		static const float ms[ROOM] = {23.9f, 37.1f, 28.3f, 33.7f};
		if (sr != ringRate) {
			ringRate = sr;
			mask = ringMask(0.001f * ms[1] * sr, SIZE);
			clear();
			pos = 0;
		}
		for (int i = 0; i < ROOM; i++) roomTap[i].set(std::min(0.001f * ms[i] * sr, static_cast<float>(SIZE - 3)));
		for (int c = 0; c < 2; c++) {
			first.set(c, 1200.f, sr);
			wireLp.set(c, 7500.f, sr);
			outHp.set(c, 190.f, sr);
		}
	}
	bool sounding() const {
		return quiet < 0.1f;
	}
	// tone: -1, 0 or 1
	void hit(float level, int tone) {
		now ^= 1;
		Voice& v = voice[now];
		v.level = level;
		v.wire = std::sqrt(level); // a ghost note is quiet on the skin, but the wires still rattle
		v.age = v.soft = 0.f;
		v.control = 0;
		v.on = true;
		v.pan = 0.8f * static_cast<float>(tone);
		v.hz = hz * std::pow(2.f, tones * static_cast<float>(tone) / 12.f);
		v.body = level;
		first.set(2 + now, std::min(0.85f * v.hz, 0.3f * sr), sr, 0.35f);
		quiet = 0.f;
	}
	inline void process(float noise, float wireL, float wireR, float& mid, float& side) {
		static const float ratio[MODES] = {1.f, 1.5933f, 2.1355f, 2.2954f, 2.6531f, 2.9173f, 3.1555f, 3.5001f};
		float body = 0.f, pan = 0.f, tick = 0.f, rattle = 0.f, dryIn[2] = {0.f, 0.f}, ringing[2] = {0.f, 0.f};
		for (int n = 0; n < 2; n++) {
			Voice& v = voice[n];
			if (!v.on) continue;
			if (--v.control < 0) {
				// A hard hit stretches the skin, so it starts higher
				v.control = v.age < 0.06f ? 15 : 1 << 30;
				const float f = v.hz * (1.f + 0.35f * v.level * fastExp(-v.age / 0.009f));
				for (int i = 0; i < MODES; i++) {
					// Has to be exact, a feedback multiplies every error
					const float x = f * ratio[i] * dt;
					const float m = x < 0.45f ? mul[i] : 0.f;
					v.c[i / 4][i % 4] = m * std::cos(6.2831853f * x);
					v.s[i / 4][i % 4] = m * std::sin(6.2831853f * x);
				}
			}
			float in = 0.f;
			if (v.age < 0.015f) {
				const float env = v.level * fastExp(-v.age / 0.0022f);
				const float burst = env * noise;
				in = (1.1f * env * softClip(4.f * sin2pi(v.hz * 1.15f * v.age)) + 0.8f * burst) * 2200.f * dt;
				tick += burst;
			}
			float_4 y = 0.f;
			for (int i = 0; i < MODES / 4; i++) {
				const float_4 re = v.re[i] + in * gain[i], im = v.im[i];
				v.re[i] = re * v.c[i] - im * v.s[i];
				v.im[i] = re * v.s[i] + im * v.c[i];
				y += v.im[i];
			}
			ringing[n] = skinLevel * (y[0] + y[1] + y[2] + y[3]);
			dryIn[n] = v.body * wireL;
			v.body *= bodyMul;
			v.soft += wireRise * (v.wire - v.soft);
			v.wire *= wireMul;
			v.age += dt;
			rattle += v.soft;
		}
		const float shake = wires * rattle;
		float_4 low, band, high;
		first.tick(float_4(wireL * shake + 0.35f * tick, wireR * shake + 0.35f * tick, dryIn[0], dryIn[1]), low, band, high);
		for (int n = 0; n < 2; n++) {
			Voice& v = voice[n];
			if (!v.on) continue;
			const float y = ringing[n] + dry * band[2 + n];
			body += y;
			pan += v.pan * y;
			if (v.age > 0.02f && v.wire < 1e-4f && v.body < 1e-5f && std::fabs(v.re[0][0]) + std::fabs(v.im[0][0]) < 1e-5f) {
				v = Voice();
				first.reset(2 + n);
			}
		}
		quiet = voice[0].on || voice[1].on ? 0.f : quiet + dt;
		const float_4 wire = wireLp.low(high);
		mid = 0.3f * body + 0.6f * (wire[0] + wire[1]);
		side = 0.55f * pan + 0.6f * (wire[0] - wire[1]);
		if (roomLevel > 0.f) {
			// Four walls, crossed so the echoes get denser
			float d[ROOM];
			for (int i = 0; i < ROOM; i++) {
				const int k = pos - roomTap[i].back;
				const float a = room[i][k & mask];
				d[i] = a + (room[i][(k + 1) & mask] - a) * roomTap[i].rest;
			}
			float_4 w(d[0], d[1], d[2], d[3]);
			roomLp += roomCoef * (w - roomLp);
			w = roomLp;
			const float all = 0.5f * (w[0] + w[1] + w[2] + w[3]);
			const float_4 in = float_4(mid + side, mid + side, mid - side, mid - side) + 0.5f * (w - all) + 1e-18f;
			for (int i = 0; i < ROOM; i++) room[i][pos] = in[i];
			pos = (pos + 1) & mask;
			mid += 0.5f * roomLevel * (w[0] - w[1] + w[2] - w[3]);
			side += 0.5f * roomLevel * (w[0] + w[1] - w[2] - w[3]);
		}
		const float_4 out = outHp.high(norm * softClip(drive * pair(mid, side)));
		mid = out[0];
		side = out[1];
	}
};

struct Engine {
	Voicing voicing;
	Params params;
	float sampleRate = 48000.f;
	float dt = 1.f / 48000.f;

	// Hit
	bool active = false;
	double time = 0.0; // since the last hit
	float accent = 1.f;
	float beat = 0.375f; // s
	int step = STEPS;    // last 16th that was played in this beat
	bool externalSteps = false;
	double stepTime = 0.0;

	float kickPhase = 0.f;
	float spherePhase = 0.f;
	float fall = 0.f, snapEnv = 0.f;
	float topEnv = 0.f, topEnvSmooth = 0.f;
	float topPhase = 0.f;
	float kickRest = 0.f, rumbleRest = 0.f, lastKick = 0.f, lastRumble = 0.f, restMul = 0.f;
	float clickLp = 0.f, clickCoef = 0.5f;

	// Slowly updated
	int control = 0;
	float snap = 0.f, clickLevel = 0.f, kickDrive = 0.f, kickNorm = 1.f, duckDepth = 0.f, duckS = 0.05f;
	float glueDrive = 1.f;
	// Two groups of four, the last two stay silent
	float ratio[8] = {};
	float micGain[8] = {};
	float toneEnv[8] = {};
	float toneMul[8] = {};
	float fallMul = 0.f, snapMul = 0.f, topMul = 0.f, topAttack = 0.f;
	float level[STEPS] = {};
	float topDrive = 1.f, rumbleGain = 0.f, grindGain = 0.f, holeGain = 1.f, busDrive = 1.f, busNorm = 1.f;
	float rumbleEnv = 1.f;

	Svf rumbleHp, rumbleLp, rumbleLp2, hole1, hole2, busHp, sideHp;

	Svf4 topHp, topHp2, topLp; // middle, side
	float membraneOdd[MEMBRANE_MODES] = {}, membraneWeight[MEMBRANE_MODES] = {}; // without the lowest tone

	// Second kick layer: circular membrane, its tones are zeros of the Bessel functions
	static constexpr int SKIN_MODES = 8;
	float skinPhase = 0.f, skinGain = 0.f, skinGlide = 0.f, skinGlideMul = 0.f, skinContact = 0.f, skinContactMul = 0.f;
	float skinEnv[SKIN_MODES] = {};
	float skinMul[SKIN_MODES] = {};
	Svf skinHp;

	// Hit: a bright click at once, then a short gap, then the body
	bool waiting = false; // the click is out, the body still to come
	double rumbleTime = 0.0;
	float late = 0.f;     // s from the click to the body
	Spread spreadRumble, spreadGrind, spreadRumbleOut;
	Hat hat;
	Ride ride;
	Scratch scratch;
	Vocoder vocoder;
	Perc percussion;
	float percLevel[TOPS_STEPS] = {}, percGain = 0.f;
	int percTone[TOPS_STEPS] = {};
	float vocodePhase = 0.f;
	bool second = false; // second beat of the pattern
	float hatLevel[TOPS_STEPS] = {}, rideLevel[TOPS_STEPS] = {}, rideGain = 0.f, topsSide = 0.f;
	bool hatOpen[TOPS_STEPS] = {};
	float hatsGain = 0.f;
	float fillHat[FILL_STEPS] = {}, fillRide[FILL_STEPS] = {}, fillPerc[FILL_STEPS] = {};
	int fillBeat = -1; // beat of the fill, -1 = none
	double fillAge = 0.0; // s since it was asked for
	float rollHat = 0.f, rollPerc = 0.f; // hits still to come in the middle of this 16th
	int rollTone = 0;
	float knockSkinPhase = 0.f, knockSpherePhase = 0.f, knockGlide = 0.f, knockGlideMul = 0.f, knockRest = 0.f, lastKnock = 0.f;
	float knockLegendre[KNOCK_SPHERE] = {};
	float knockSphereRatio[KNOCK_SPHERE] = {};
	float knockSphereGain[KNOCK_SPHERE] = {};
	float knockSkinGain[KNOCK_SKIN] = {};
	float knockSkinLevel[KNOCK_SKIN] = {};
	float knockSphereLevel[KNOCK_SPHERE] = {};
	float holeRoot = 1.f, topFall = 0.f, topFallMul = 0.f;
	// The settings the values above were made for
	Params usedParams;
	Voicing usedVoicing;
	bool stale = true;
	float knockStart[KNOCK_SKIN + KNOCK_SPHERE] = {};
	Svf rumbleSideHp, rumbleSideHp2, rumbleSideHp3, rumbleOutHp, rumbleOutHp2, rumbleOutHp3, rumbleSideHole, rumbleSideHole2, topSideHp;
	float click = 0.f, slam = 0.f, parallel = 0.f;
	float oldEnv = 0.f, clickEnv = 0.f, clickMul = 0.f, fadeMul = 0.f;
	Svf clickHp, clickLpf, biteHp, parHp, parHp2, parLp;

	// All but the kick can be switched off. Fades within 5 ms, exactly 1 when on
	enum Part { RUMBLE, GRIND, PERC, TOPS, PARTS };
	bool partOn[PARTS] = {true, true, true, true};
	float partGain[PARTS] = {1.f, 1.f, 1.f, 1.f};
	float rumbleSilent = 0.f, grindSilent = 0.f; // seconds

	// Sound from outside, about -1..1. Runs through the same drive and glue as the drums
	bool extOn = false;
	float extLeft = 0.f, extRight = 0.f;
	Svf extSideHp;

	// Outputs, about -1..1
	float outKick = 0.f, outRumble = 0.f, outGrind = 0.f, outTops = 0.f, outLeft = 0.f, outRight = 0.f;
	float outPerc = 0.f, outPercSide = 0.f;
	// The sides of the parts: left = part + side, right = part - side
	float outRumbleSide = 0.f, outGrindSide = 0.f, outTopsSide = 0.f;

	Engine() {
		// All tones starting together would be a single spike. Each one has its own phase, the same in every hit
		// (the factor was searched for a low peak)
		for (int i = 1; i < MEMBRANE_MODES; i++) {
			membraneOdd[i] = static_cast<float>(MEMBRANE_ORDER[i] & 1);
			membraneWeight[i] = MEMBRANE_WEIGHT[i];
		}
		for (int i = 0; i < KNOCK_SKIN + KNOCK_SPHERE; i++) {
			const double turn = 0.946826 * i * i;
			knockStart[i] = static_cast<float>(turn - std::floor(turn));
		}
		// Legendre polynomials P_l(cos 40 deg), the microphone is 40 degrees beside the hit
		double before = 1.0, now = std::cos(0.6981317);
		for (int l = 2; l < KNOCK_FIRST + KNOCK_SPHERE; l++) {
			const double next = ((2 * l - 1) * std::cos(0.6981317) * now - (l - 1) * before) / l;
			before = now;
			now = next;
			if (l >= KNOCK_FIRST) knockLegendre[l - KNOCK_FIRST] = static_cast<float>(now);
		}
		noiseTable();
		setSampleRate(48000.f);
	}

	void setSampleRate(float sr) {
		sampleRate = std::max(sr, 8000.f);
		stale = true;
		dt = 1.f / sampleRate;
		restMul = std::exp(-dt / 0.0012f);
		clickCoef = 1.f - std::exp(-6.2831853f * 9000.f * dt);
		spreadRumble.set(sampleRate, 1.61f);
		spreadRumbleOut.set(sampleRate, 1.61f);
		spreadGrind.set(sampleRate, 0.83f);
		reset();
	}

	void reset() {
		active = false;
		time = 0.0;
		step = STEPS;
		topEnv = topEnvSmooth = 0.f;
		knockRest = lastKnock = 0.f;
		kickRest = rumbleRest = lastKick = lastRumble = 0.f;
		clickLp = clickEnv = 0.f;
		waiting = false;
		rumbleTime = 0.0;
		rumbleEnv = 0.f;
		control = 0;
		Svf* all[] = {&rumbleHp, &rumbleLp, &rumbleLp2, &hole1, &hole2, &busHp, &sideHp,
			&clickHp, &clickLpf, &biteHp, &parHp, &parHp2, &parLp, &skinHp, &rumbleSideHp, &rumbleSideHp2, &rumbleSideHp3, &rumbleOutHp, &rumbleOutHp2, &rumbleOutHp3, &rumbleSideHole, &rumbleSideHole2, &topSideHp, &extSideHp};
		for (Svf4* f : {&topHp, &topHp2, &topLp}) f->reset();
		spreadRumble.reset();
		spreadRumbleOut.reset();
		spreadGrind.reset();
		hat.reset();
		ride.reset();
		scratch.reset();
		vocoder.reset();
		percussion.reset();
		second = false;
		fillBeat = -1;
		rollHat = rollPerc = 0.f;
		for (Svf* f : all) {
			f->reset();
		}
		outKick = outRumble = outGrind = outTops = outLeft = outRight = outRumbleSide = outGrindSide = outTopsSide = outPerc = outPercSide = 0.f;
	}

	void trigger(float velocity) {
		accent = std::max(0.f, std::min(velocity, 1.f));
		// After a break the pattern starts again. An external clock may have moved on to this beat just before the kick
		if (!active || time > 2.5 * static_cast<double>(beat)) second = false;
		else if (!(externalSteps && step == 0 && stepTime < 0.125 * static_cast<double>(beat))) nextBeat();
		oldEnv = active ? rumbleEnv : 0.f;
		late = 0.012f * std::sqrt(std::max(params.punch, 0.f));
		waiting = late > 0.0005f;
		active = true;
		time = 0.0;
		control = 0;
		clickEnv = 1.f;
		kickPhase = 0.f;
		vocodePhase = 0.f;
		scratch.phase = 1.f; // every kick scratches alike
		if (!waiting) {
			spherePhase = 0.f;
			rumbleTime = 0.0;
		}
		fall = snapEnv = 1.f;
		clickLp = 0.f;
		for (int l = 0; l < SPHERE_TONES; l++) {
			toneEnv[l] = 1.f;
		}
		// Fade out what was still sounding, no click
		for (int i = 0; i < SKIN_MODES; i++) {
			skinEnv[i] = 1.f;
		}
		skinPhase = 0.f;
		skinGlide = skinContact = 1.f;
		knockSkinPhase = knockSpherePhase = 0.f;
		knockGlide = 1.f;
		knockRest = lastKnock;
		for (int i = 0; i < KNOCK_SPHERE; i++) {
			const float l = static_cast<float>(KNOCK_FIRST + i);
			knockSphereRatio[i] = std::sqrt(1.f + params.skin * params.skin * l * (l + 1.f));
		}
		kickRest = lastKick;
		rumbleRest = waiting ? 0.f : lastRumble;
		topEnv = 0.f;
		hitStep(0);
	}

	// Starts at once. In time with a kick it lasts exactly one bar, in the middle of a beat it takes the rest of that beat as the first one
	void startFill() {
		fillBeat = 0;
		fillAge = 0.0;
	}

	void nextBeat() {
		second = !second;
		// A trigger for the fill may arrive just before its kick
		if (fillBeat >= 0 && fillAge > 0.02 && ++fillBeat >= FILL_BEATS) fillBeat = -1;
	}

	// Next 16th from an external clock
	void clockStep() {
		if (active) {
			if (step + 1 >= STEPS) nextBeat();
			hitStep((step + 1) % STEPS);
		}
	}

	static int toneOf(char c) {
		return c == '-' ? -1 : c == '+' ? 1 : 0;
	}

	void hitStep(int s) {
		step = s;
		stepTime = 0.0;
		updateControl();
		topEnv = std::max(topEnv, level[s]);
		const int t = s + (second ? STEPS : 0);
		float hatNow = hatLevel[t], rideNow = rideLevel[t], percNow = percLevel[t];
		bool openNow = hatOpen[t];
		int toneNow = percTone[t];
		rollHat = rollPerc = 0.f;
		if (fillBeat >= 0) {
			const int f = fillBeat * STEPS + s;
			if (fillHat[f] > hatNow || FILL_HAT[f] == 'R') {
				hatNow = fillHat[f];
				openNow = false;
			}
			rideNow = std::max(rideNow, fillRide[f]);
			if (fillPerc[f] > percNow || FILL_PERC[f] == 'R') {
				percNow = fillPerc[f];
				toneNow = toneOf(FILL_TONE[f]);
			}
			if (FILL_HAT[f] == 'R') rollHat = 0.8f * hatNow;
			if (FILL_PERC[f] == 'R') rollPerc = 0.8f * percNow;
			rollTone = toneNow;
		}
		if (hatsGain > 0.f && hatNow > 0.02f) hat.hit(hatNow, openNow);
		if (rideGain > 0.f && rideNow > 0.02f) ride.hit(rideNow * (0.4f + 0.6f * accent));
		if (percGain > 0.f && percNow > 0.02f) percussion.hit(percNow * (0.4f + 0.6f * accent), toneNow);
		topPhase = 0.f;
		topFall = 1.f;
	}

	static constexpr double KNOCK_END = 0.2;

	void updateKnock() {
		const float t = 0.15f * static_cast<float>(time);
		// High tones die away sooner, and none may pass the upper limit of the sample rate
		const float glide = 1.f + 0.8f * accent * knockGlide;
		const float top = 0.45f * sampleRate, slope = 1.f / (0.05f * sampleRate);
		const float skinHz = params.tune * params.tension * glide, sphereHz = params.tune * glide;
		for (int i = 0; i < KNOCK_SKIN; i++) {
			knockSkinGain[i] = knockSkinLevel[i] * fastExp(-t * KNOCK_RATIO[i]) * std::max(0.f, std::min(1.f, (top - skinHz * KNOCK_RATIO[i]) * slope));
		}
		for (int i = 0; i < KNOCK_SPHERE; i++) {
			knockSphereGain[i] = knockSphereLevel[i] * fastExp(-t * knockSphereRatio[i]) * std::max(0.f, std::min(1.f, (top - sphereHz * knockSphereRatio[i]) * slope));
		}
	}

	// What only depends on the sample rate
	void updateFixed() {
		const Voicing& v = voicing;
		snapMul = std::exp(-dt / 0.006f);
		clickMul = std::exp(-dt / (0.001f * v.clickMs));
		fadeMul = std::exp(-dt / (0.001f * v.fade));
		skinContactMul = std::exp(-dt / 0.006f);
		skinHp.set(130.f, sampleRate);
		clickHp.set(1100.f, sampleRate);
		clickLpf.set(6500.f, sampleRate);
		biteHp.set(1200.f, sampleRate);
		parHp.set(700.f, sampleRate);
		parHp2.set(700.f, sampleRate);
		parLp.set(9000.f, sampleRate);
		rumbleHp.set(34.f, sampleRate);
		hole1.set(v.holeHz, sampleRate, 0.7f);
		hole2.set(v.holeHz * 1.08f, sampleRate, 0.7f);
		busHp.set(28.f, sampleRate);
		rumbleSideHp.set(180.f, sampleRate);
		rumbleSideHp2.set(180.f, sampleRate);
		rumbleSideHp3.set(180.f, sampleRate);
		rumbleOutHp.set(180.f, sampleRate);
		rumbleOutHp2.set(180.f, sampleRate);
		rumbleOutHp3.set(180.f, sampleRate);
		rumbleSideHole.set(v.holeHz, sampleRate, 0.7f);
		rumbleSideHole2.set(v.holeHz * 1.08f, sampleRate, 0.7f);
		topSideHp.set(900.f, sampleRate);
		sideHp.set(400.f, sampleRate);
		extSideHp.set(180.f, sampleRate);
		knockGlideMul = std::exp(-dt / 0.007f);
		topFallMul = std::exp(-dt / (v.topFallMs * 0.001f));
	}

	// What follows from the sliders
	void updateSettings() {
		const Params& p = params;
		const Voicing& v = voicing;
		static const float legendre[SPHERE_TONES] = {1.f, 0.766f, 0.380f, -0.025f, -0.319f, -0.420f}; // P_l(cos 40 deg)
		float mic = 1.f;
		for (int l = 0; l < SPHERE_TONES; l++) {
			ratio[l] = std::sqrt(1.f + p.skin * p.skin * static_cast<float>(l * (l + 1)));
			micGain[l] = mic * legendre[l] * (l ? 1.1f * fastExp(-0.05f * static_cast<float>(l * (l + 1))) : 1.f);
			mic *= p.mic;
			toneMul[l] = decayStep(dt / p.decay * (1.f + 0.35f * (ratio[l] - 1.f)));
		}
		fallMul = decayStep(dt / (p.fall * 0.001f));
		topMul = decayStep(dt / (0.010f * fastPow(2.8903718f, p.smear)));
		topAttack = 1.f - decayStep(dt / (0.0008f * fastPow(3.3322045f, p.swell)));
		snap = 0.08f * fastPow(3.912023f, 0.3f * p.punch);
		clickLevel = 0.02f * fastPow(3.8066625f, 0.3f * p.punch);
		// Punch opens the gap in front of the body and ducks everything where the body starts
		const float root = std::sqrt(std::max(p.punch, 0.f));
		late = 0.012f * root;
		click = 1.1f * root;
		slam = 1.15f * p.punch; // 1.15 = 10 dB
		parallel = 0.04f + 0.25f * p.glue;
		skinGain = 1.1f * p.bessel;
		const float skinDecay = 0.03f + 0.5f * p.decay;
		for (int i = 0; i < SKIN_MODES; i++) {
			skinMul[i] = decayStep(dt / skinDecay * (1.f + 0.45f * static_cast<float>(i)));
		}
		skinGlideMul = decayStep(dt / (0.0005f * p.fall));
		kickDrive = 0.05f * fastPow(5.2983174f, p.kickDirt);
		kickNorm = 1.f / softClip(1.f + kickDrive);
		duckDepth = std::min(1.f, 1.6f * p.duck);
		duckS = 0.02f * fastPow(2.0794415f, p.duck);
		glueDrive = 0.6f + 2.6f * p.glue;
		grooveLevels(p.groove, v.step0, level);
		topDrive = 0.8f * fastPow(3.4011974f, p.dirt);
		rumbleGain = 1.6f * p.rumble * p.rumble;
		grindGain = 1.8f * p.grind * p.grind;
		hatsGain = p.hats > 0.f ? 0.9f * std::pow(p.hats, 1.7f) : 0.f;
		hat.set(p.open, p.metal, p.topsPitch, p.stick, p.bend, sampleRate);
		rideGain = 1.1f * p.ride * std::sqrt(std::max(p.ride, 0.f));
		// Both sides have their own noise. 0 = mono, 1 = the sides about as loud as the middle
		scratch.set(p.topsDirt, sampleRate);
		if (p.vocode > 0.f) vocoder.set(p.topsPitch, sampleRate);
		topsSide = 0.7f * v.width * p.topsWidth * (1.f + 2.f * p.topsWidth);
		if (rideGain > 0.f) ride.set(p.topsPitch, p.ring, p.wash, sampleRate);
		else if (ride.sounding) ride.reset();
		const TopsPattern& rhythm = TOPS_PATTERN[std::max(0, std::min(static_cast<int>(p.pattern + 0.5f), TOPS_PATTERNS - 1))];
		const float power = fastPow(1.3862944f, 1.f - 2.f * p.ghosts);
		for (int i = 0; i < TOPS_STEPS; i++) {
			hatLevel[i] = patternLevel(rhythm.hat[i], power);
			hatOpen[i] = rhythm.hat[i] == 'o' || rhythm.hat[i] == 'O';
			rideLevel[i] = patternLevel(rhythm.ride[i], power);
		}
		percGain = 0.62f * p.perc * std::sqrt(std::max(p.perc, 0.f));
		if (percGain > 0.f) percussion.set(p.percHz, p.percTones, p.percDecay, p.percSkin, p.wires, p.percRoom, p.percDirt, sampleRate);
		else if (percussion.sounding()) percussion.reset();
		const PercPattern& beats = PERC_PATTERN[std::max(0, std::min(static_cast<int>(p.percPattern + 0.5f), PERC_PATTERNS - 1))];
		const float percPower = fastPow(1.3862944f, 1.f - 2.f * p.percGhosts);
		for (int i = 0; i < TOPS_STEPS; i++) {
			percLevel[i] = patternLevel(beats.hit[i], percPower);
			percTone[i] = toneOf(beats.tone[i]);
		}
		for (int i = 0; i < FILL_STEPS; i++) {
			fillHat[i] = patternLevel(FILL_HAT[i], power);
			fillRide[i] = patternLevel(FILL_RIDE[i], power);
			fillPerc[i] = patternLevel(FILL_PERC[i], percPower);
		}
		holeGain = fastPow(2.3025851f, -p.hole * 1.5f);
		busDrive = 0.35f * fastPow(2.7725887f, p.drive);
		busNorm = 1.f / softClip(busDrive * 1.15f);
		const float lp = 85.f * fastPow(1.6094379f, p.tone);
		rumbleLp.set(lp, sampleRate);
		rumbleLp2.set(lp * 1.6f, sampleRate);
		const float top = 3600.f * fastPow(1.029619f, p.dirt);
		for (int c = 0; c < 2; c++) {
			topHp.set(c, p.cut, sampleRate);
			topHp2.set(c, p.cut * 0.8f, sampleRate);
			topLp.set(c, top, sampleRate);
		}
		holeRoot = std::sqrt(holeGain);
		const float skinLevel = v.knockSkin * 2.f * p.bessel;
		for (int i = 0; i < KNOCK_SKIN; i++) {
			knockSkinLevel[i] = skinLevel * KNOCK_WEIGHT[i] / std::sqrt(KNOCK_RATIO[i]);
		}
		// The closer the microphone is to the wall, the more of the high harmonics it hears
		const float wall = 0.9f + 0.1f * p.mic;
		float near = std::pow(wall, static_cast<float>(KNOCK_FIRST)) * v.knockSphere;
		for (int i = 0; i < KNOCK_SPHERE; i++) {
			knockSphereLevel[i] = near * knockLegendre[i];
			near *= wall;
		}
	}

	void updateControl() {
		// Most of the time no slider moves
		const bool newVoicing = stale || std::memcmp(&voicing, &usedVoicing, sizeof(Voicing)) != 0;
		if (newVoicing || std::memcmp(&params, &usedParams, sizeof(Params)) != 0) {
			if (newVoicing) updateFixed();
			updateSettings();
			usedVoicing = voicing;
			usedParams = params;
			stale = false;
		}
		if (params.knock > 0.f && time < KNOCK_END) updateKnock();
		// The rumble lasts for a beat, then it dies away if no new hit comes
		const float t = static_cast<float>(std::max(0.0, time - late)); // the time of the body
		const float duck = 1.f - duckDepth * fastExp(-(t * t) / (duckS * duckS));
		rumbleEnv = duck * (t > beat * 1.03f ? fastExp(-(t - beat * 1.03f) / 0.06f) : 1.f);
	}

	// The sound from outside, saturated like the sum. Bass stays in the middle
	inline void driveExt(float& mid, float& side) {
		const float l = 0.62f * busNorm * softClip(busDrive * extLeft), r = 0.62f * busNorm * softClip(busDrive * extRight);
		mid = 0.5f * (l + r);
		side = 1.65f * extSideHp.high(0.5f * (l - r)); // as much louder as the middle gets at the end
	}
	inline float glueRoom(float bass) const {
		const float full = softClip(glueDrive * 2.2f * bass + 0.1f);
		return 1.f + params.glue * ((1.f - full * full) * 1.5f - 1.f);
	}

	// While no drum plays only the sound from outside is there. The same way as in process()
	void processExt() {
		if (--control <= 0) {
			control = 16;
			updateControl();
		}
		float mid, side;
		driveExt(mid, side);
		const float room = glueRoom(0.f);
		const float crushed = parLp.low(parHp2.high(parHp.high(softClip(12.f * mid + 0.2f))));
		const float x = softClip(1.65f * mid * room + 1.5f * parallel * crushed), s = side * room;
		outLeft = std::max(-1.75f, std::min(x + s, 1.75f));
		outRight = std::max(-1.75f, std::min(x - s, 1.75f));
	}

	inline void process() {
		if (!active) {
			outKick = outRumble = outGrind = outTops = outLeft = outRight = outRumbleSide = outGrindSide = outTopsSide = outPerc = outPercSide = 0.f;
			for (int i = 0; i < PARTS; i++) partGain[i] = partOn[i] ? 1.f : 0.f;
			if (fillBeat >= 0) fillAge += dt;
			if (extOn) processExt();
			return;
		}
		if (!externalSteps && step < STEPS - 1 && time >= 0.25 * static_cast<double>(beat) * (step + 1)) {
			hitStep(step + 1);
		}
		if ((rollHat > 0.f || rollPerc > 0.f) && stepTime >= 0.125 * static_cast<double>(beat)) {
			if (hatsGain > 0.f && rollHat > 0.f) hat.hit(rollHat, false);
			if (percGain > 0.f && rollPerc > 0.f) percussion.hit(rollPerc * (0.4f + 0.6f * accent), rollTone);
			rollHat = rollPerc = 0.f;
		}
		if (--control <= 0) {
			control = 16;
			updateControl();
		}
		const NoiseTable& noise = noiseTable();
		const Voicing& v = voicing;
		for (int i = 0; i < PARTS; i++) {
			partGain[i] = partOn[i] ? std::min(1.f, partGain[i] + 200.f * dt) : std::max(0.f, partGain[i] - 200.f * dt);
		}
		if (waiting && time >= late) {
			waiting = false;
			rumbleRest = lastRumble;
			spherePhase = 0.f;
			rumbleTime = 0.0;
			control = 16;
			updateControl();
		}
		const float t = waiting ? 0.f : static_cast<float>(std::max(0.0, time - late)); // the time of the body

		// Kick: falling pitch of the skin sphere, a short burst of noise in its phase is the click
		const float pitch = params.tune * (1.f + ((params.drop - 1.f) * fall + snap * snapEnv) * (0.55f + 0.45f * accent));
		clickLp += clickCoef * (noise.at(time * 40000.0) - clickLp);
		const float phaseClick = !waiting && t < 0.05f ? clickLevel * accent * 1.6f * clickLp * fastExp(-t / 0.004f) : 0.f;
		float kick = 0.f;
		static_assert(SPHERE_TONES <= 8, "two groups of four");
		if (!waiting) {
			float_4 all = 0.f;
			for (int l = 0; l < 8; l += 4) {
				const float_4 env = float_4::load(toneEnv + l);
				all += float_4::load(micGain + l) * env * sin2pi(float_4::load(ratio + l) * kickPhase + phaseClick);
				(env * float_4::load(toneMul + l)).store(toneEnv + l);
			}
			kick = sum(all);
		}
		const float rise = 0.001f * v.rise;
		kick *= waiting ? 0.f : t < 9.f * rise ? 1.f - fastExp(-t / rise) : 1.f;
		kick *= (0.3f + 0.7f * accent);
		kick = softClip(kick * (1.f + kickDrive)) * kickNorm;
		if (!waiting) {
			kickPhase += pitch * dt;
			if (kickPhase >= 4096.f) kickPhase -= 4096.f;
			fall *= fallMul;
			snapEnv *= snapMul;
		}

		if (skinGain > 0.f && !waiting) {
			// Noise shakes the skin while the beater touches it. The harder it swings, the tighter it gets
			static const float weight[SKIN_MODES] = {1.f, 0.8f, 0.65f, 0.55f, 0.4f, 0.35f, 0.3f, 0.25f};
			const float contact = (0.35f * skinContact + 0.03f) * noise.at(time * 40000.0 + 21000.0);
			float_4 all = 0.f;
			for (int i = 0; i < SKIN_MODES; i += 4) {
				const float_4 env = float_4::load(skinEnv + i);
				all += float_4::load(weight + i) * env * sin2pi(float_4::load(MEMBRANE_RATIO + i) * skinPhase + contact);
				(env * float_4::load(skinMul + i)).store(skinEnv + i);
			}
			const float skin = sum(all);
			skinPhase += params.tune * params.tension * (1.f + 0.8f * accent * skinGlide) * dt;
			skinGlide *= skinGlideMul;
			skinContact *= skinContactMul;
			kick += skinGain * skinHp.high(softClip(1.2f * skin)) * std::min(1.f, t / 0.001f) * (0.3f + 0.7f * accent);
		}

		// Rumble: the sphere rings on. Noise shakes its phase and its strength
		float rum = 0.f;
		// Nothing to work out after two silent seconds. Shorter pauses run on, so chopping with a gate does not disturb the filters
		rumbleSilent = rumbleGain * partGain[RUMBLE] > 0.f ? 0.f : rumbleSilent + dt;
		grindSilent = grindGain * partGain[GRIND] > 0.f ? 0.f : grindSilent + dt;
		const bool rumbleOn = rumbleSilent < 2.f;
		if (rumbleOn) {
			const float shake = params.growl * params.growl;
			const float slow = noise.smooth(rumbleTime * params.speed + 100.0);
			const float lump = noise.smooth(rumbleTime * params.speed * 0.55 + 4000.0);
			rum = v.rum0 * sin2pi(spherePhase + 1.5f * shake * slow)
				+ v.rum1 * sin2pi(ratio[1] * spherePhase + 1.9f * shake * slow + 0.3f)
				+ v.rum2 * sin2pi(ratio[2] * spherePhase + 2.4f * shake * lump + 0.6f);
			rum *= 1.f + 0.9f * params.growl * lump;
			rum = rum * (1.f - 0.5f * params.whoosh) + 4.f * params.whoosh * noise.smooth(rumbleTime * 700.0 + 2500.0);
		}
		rumbleTime += dt;
		if (waiting) {
			oldEnv *= fadeMul;
			rumbleEnv = oldEnv;
		}
		spherePhase += params.tune * dt;
		if (spherePhase >= 4096.f) spherePhase -= 4096.f;
		if (rumbleOn) {
			rum = softClip(v.rumDrive * rum + 0.1f) - 0.0997f;
			rum = rumbleLp2.low(rumbleLp.low(rumbleHp.high(rum))) * rumbleEnv * (0.4f + 0.6f * accent);
		}

		// Grind: the membrane, hit on every 16th
		float mid = 0.f, side = 0.f;
		const bool grindOn = topEnvSmooth > 1e-5f || topEnv > 1e-5f;
		if (grindOn) {
			topEnvSmooth += topAttack * (topEnv - topEnvSmooth);
			topEnv *= topMul;
		}
		if (grindOn && grindSilent < 2.f) {
			const float fast = noise.at(time * 40000.0 + 7000.0);
			const float fast2 = noise.at(time * 40000.0 + 11000.0);
			const float fm = v.topFm * params.dirt;
			// Even orders are heard in the middle, odd ones at the sides, each with its own noise
			float_4 even = 0.f, odd = 0.f;
			const float_4 even4 = fm * fast, odd4 = fm * fast2;
			for (int i = 0; i < MEMBRANE_MODES; i += 4) {
				const float_4 isOdd = float_4::load(membraneOdd + i);
				const float_4 y = float_4::load(membraneWeight + i) * sin2pi(float_4::load(MEMBRANE_RATIO + i) * topPhase + even4 + isOdd * (odd4 - even4));
				odd += isOdd * y;
				even += (1.f - isOdd) * y;
			}
			// The lowest tone is always as loud as the others together
			mid = sin2pi(topPhase + fm * fast) + v.topSpread * sum(even);
			side = v.topSpread * sum(odd);
			// Each microphone has its own distortion
			const float left = softClip(topDrive * 0.7f * (mid + side) + 0.2f);
			const float right = softClip(topDrive * 0.7f * (mid - side) + 0.2f);
			mid = 0.5f * (left + right);
			side = 0.5f * (left - right);
			const float norm = topEnvSmooth * (0.4f + 0.6f * accent) * 0.9f;
			const float_4 both = topLp.low(topHp2.high(topHp.high(pair(mid, side))));
			mid = both[0] * norm;
			side = both[1] * norm;
		}
		if (grindOn) {
			// Runs on while it is silent, so the hit does not come late when it is turned up
			topPhase += params.topHz * dt * (1.f + v.topDrop * topFall);
			topFall *= topFallMul;
		}

		// No clicks when a new hit cuts the old one
		kick += kickRest;
		rum += rumbleRest;
		kickRest *= restMul;
		rumbleRest *= restMul;
		lastKick = kick;
		lastRumble = rum;

		outKick = std::max(-1.2f, std::min(kick, 1.2f));
		const float rumbleSum = rum * rumbleGain * 1.5f * partGain[RUMBLE];
		const float grindNow = grindGain * partGain[GRIND];
		outRumble = softClip(rumbleSum);
		// The mix plays the middle of all parts 1.65 times louder, the outputs keep the same width as in the mix
		constexpr float same = 1.f / 1.65f;
		outRumbleSide = params.rumbleWidth > 0.f
			? 2.f * same * params.rumbleWidth * spreadRumbleOut.process(rumbleOutHp3.high(rumbleOutHp2.high(rumbleOutHp.high(outRumble)))) : 0.f;
		outGrind = softClip(mid * grindNow * 2.f);

		// Sum: hole in the lower mids, saturation, limit. The sides never carry bass
		float x = busHp.high(kick + rumbleSum);
		x = hole1.bell(x, holeGain);
		x = softClip(busDrive * x) * busNorm;
		x = hole2.bell(x, holeRoot) * 0.62f;
		// Everything runs into the same distortion: where the bass wave is loud there is no room for the highs
		const float room = glueRoom(x);
		float highs = mid * grindNow;
		float s = 0.7f * softClip(sideHp.high(side * grindNow * v.width * 2.f) / 0.7f);
		// More stereo goes into the sides only, so in mono everything stays the same
		if (params.grindWidth > 0.f) {
			s += 1.14f * params.grindWidth * spreadGrind.process(topSideHp.high(highs));
		}
		outGrindSide = 2.f * same * s; // the output is twice as loud as in the mix
		outPerc = outPercSide = 0.f;
		if (percussion.sounding()) {
			// After the hole, it would cut away the body
			const double age = stepTime * 40000.0;
			float pm, ps;
			percussion.process(noise.at(age + 700.0), noise.at(time * 30000.0 + 4000.0), noise.at(time * 30000.0 + 10000.0), pm, ps);
			const float g = percGain * partGain[PERC];
			outPerc = softClip(pm * g);
			highs += outPerc;
			ps = params.percWidth * (0.5f + params.percWidth) * softClip(ps * g);
			s += ps;
			outPercSide = same * ps;
		}
		float topsS = 0.f;
		outTops = 0.f;
		float hl = 0.f, hr = 0.f, rl = 0.f, rr = 0.f;
		if (hatsGain > 0.f) {
			hat.process(noise.at(time * 40000.0 + 2000.0), noise.at(time * 40000.0 + 9000.0),
				noise.at(time * 90000.0 + 5000.0), noise.at(time * 90000.0 + 13000.0), hl, hr);
			const float g = hatsGain * partGain[TOPS] * (0.4f + 0.6f * accent);
			hl *= g;
			hr *= g;
		}
		if (ride.sounding) {
			ride.process(noise, rl, rr);
			rl *= rideGain * partGain[TOPS];
			rr *= rideGain * partGain[TOPS];
		}
		if (hatsGain > 0.f || ride.sounding) {
			if (params.vocode > 0.f) {
				// The tone: two tones of the grind, shaken by noise until only a scratch is left of their pitch
				vocodePhase += 2.f * params.topHz * dt;
				if (vocodePhase >= 4096.f) vocodePhase -= 4096.f;
				const float at = vocodePhase;
				const float shake = 0.8f * noise.at(time * 9000.0 + 6000.0), shake2 = 0.8f * noise.at(time * 9000.0 + 12000.0);
				float vl, vr;
				vocoder.process(0.5f * (hl + hr + rl + rr), softClip(5.f * sin2pi(at + shake)) + 0.6f * softClip(5.f * sin2pi(3.58f * at + shake2)),
					softClip(5.f * sin2pi(at + shake2)) + 0.6f * softClip(5.f * sin2pi(3.58f * at + shake)), vl, vr);
				hl += params.vocode * params.vocode * vl;
				hr += params.vocode * params.vocode * vr;
			}
			if (params.topsDirt > 0.f) {
				// All through one distortion, that glues them
				const float jitter = noise.at(time * 14000.0 + 3000.0);
				const float middle = 0.5f * (rl + rr), ringSide = rl - rr; // the ride is twice as wide as the hats
				hl += middle + ringSide;
				hr += middle - ringSide;
				scratch.process(hl, hr, jitter);
				rl = rr = 0.f;
			}
		}
		const float hats = softClip(0.5f * (hl + hr)), cymbal = softClip(0.5f * (rl + rr));
		outTops = softClip(hats + cymbal);
		highs += hats + cymbal;
		topsS += topsSide * (softClip(0.5f * (hl - hr)) + softClip(rl - rr));
		outTopsSide = same * topsS;
		s += topsS;
		if (extOn) {
			float em, es;
			driveExt(em, es);
			highs += em;
			s += es;
		}
		s *= room;
		if (params.rumbleWidth > 0.f) {
			// Taken from the rumble before it meets the kick, so no kick gets into the sides. Same hole as in the middle,
			// otherwise the drive fills the sides with lower mids and it sounds hollow
			float alone = 0.62f * busNorm * softClip(busDrive * rumbleSum);
			alone = rumbleSideHole2.bell(rumbleSideHole.bell(alone, holeGain), holeRoot);
			s += 2.f * params.rumbleWidth * spreadRumble.process(rumbleSideHp3.high(rumbleSideHp2.high(rumbleSideHp.high(alone))));
		}
		// A quiet copy of everything, distorted to the extreme and without bass
		const float crushed = parLp.low(parHp2.high(parHp.high(softClip(8.f * (x + 1.5f * highs) + 0.2f))));
		// The short kick leaves headroom, the clipper turns it into loudness
		x = softClip((x + highs * room) * 1.65f + 1.5f * parallel * crushed);
		if (!waiting && t < 0.04f) {
			x += v.bite * accent * fastExp(-t / 0.006f) * biteHp.high(softClip(4.f * kick) + 0.7f * clickLp);
		}
		if ((params.knock > 0.f && time < KNOCK_END) || std::fabs(knockRest) > 1e-5f) {
			// The hard "tock" between body and click, there from the first moment
			const float k = static_cast<float>(time);
			float knock = 0.f;
			if (params.knock > 0.f && time < KNOCK_END) {
				for (int i = 0; i < KNOCK_SKIN; i++) knock += knockSkinGain[i] * sin2pi(KNOCK_RATIO[i] * knockSkinPhase + knockStart[i]);
				for (int i = 0; i < KNOCK_SPHERE; i++) knock += knockSphereGain[i] * sin2pi(knockSphereRatio[i] * knockSpherePhase + knockStart[KNOCK_SKIN + i]);
				knockSkinPhase += params.tune * params.tension * (1.f + 0.8f * accent * knockGlide) * dt;
				knockSpherePhase += params.tune * (1.f + 0.8f * accent * knockGlide) * dt;
				knockGlide *= knockGlideMul;
				knock *= params.knock * accent * std::min(1.f, k / 0.0005f) * (fastExp(-k / 0.006f) + 0.35f * fastExp(-k / 0.035f));
			}
			knock = 0.5f * softClip(2.f * knock) + knockRest;
			knockRest *= restMul;
			lastKnock = knock;
			x += knock;
			outKick = std::max(-1.2f, std::min(outKick + knock, 1.2f));
		} else {
			lastKnock = 0.f;
		}
		if (clickEnv > 1e-4f) {
			const float c = click * accent * clickEnv * clickLpf.low(clickHp.high(softClip(3.f * noise.at(time * 40000.0 + 17000.0))));
			x += c;
			outKick = std::max(-1.2f, std::min(outKick + c, 1.2f));
			clickEnv *= clickMul;
		}
		const float w = (static_cast<float>(time) - late - 0.009f) / 0.013f;
		if (slam > 0.f && w < 3.f) {
			const float g = fastExp(-slam * accent * fastExp(-w * w));
			x *= g;
			s *= g;
			outKick *= g;
			outRumble *= g;
			outGrind *= g;
			outTops *= g;
			outRumbleSide *= g;
			outGrindSide *= g;
			outTopsSide *= g;
			outPerc *= g;
			outPercSide *= g;
		}
		// Only extreme settings get here
		outLeft = std::max(-1.75f, std::min(x + s, 1.75f));
		outRight = std::max(-1.75f, std::min(x - s, 1.75f));

		time += dt;
		stepTime += dt;
		if (fillBeat >= 0) fillAge += dt;
		if (time > 4.0 && !externalSteps) {
			active = false;
			fillBeat = -1;
		}
	}
};

} // namespace brutaldrums
