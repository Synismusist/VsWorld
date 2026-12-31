#pragma once

#include <rack.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace vsworld {

using namespace rack;

// ---------------------------------------------------------------------------
// Seamless 3D Cylindrical Simplex fBm Nebula + Stardust Backdrop (cached once)
// Autotuner (slot 0), Monzo VCO (slot 1), and Chord Scales (slot 2) all share one
// continuous 360-degree 3-module cylinder so any adjacent pair
// transitions seamlessly across module borders with zero repetition or x-symmetry.
// ---------------------------------------------------------------------------
namespace cosmic {

static constexpr float AUTOTUNER_W_MM = 264.16f; // 52 HP: 34 HP Monzo Table + Circle + 8 HP Mirror + 10 HP Flow & Beat
static constexpr float MONZO_W_MM = 335.28f; // 66 HP Flagship: 34 HP Monzo Core + 32 HP 13-Fader Spectral Sculpt & Space
static constexpr float CHORD_W_MM = 304.80f; // 60 HP Flagship: 34 HP Graph + 12 HP Generative + 14 HP Articulation & Performance
static constexpr float KICK_W_MM = 589.28f; // 116 HP: Sphere display + 54 faders
static constexpr float BLANK_W_MM = 243.84f; // 48 HP seamless repeating cosmic starfield for Blank Panel
static constexpr float TOTAL_W_MM = AUTOTUNER_W_MM + MONZO_W_MM + CHORD_W_MM;
static constexpr float PANEL_H_MM = 128.5f;

inline float simplex3(float x, float y, float z) {
	static const uint8_t perm[256] = {
		151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,
		8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,
		35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,
		134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,
		55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,
		18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,
		250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,
		189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,155,167,43,
		172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,
		228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,
		107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,127,4,150,254,
		138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180
	};
	static const int8_t grad3[12][3] = {
		{1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},
		{1,0,1},{-1,0,1},{1,0,-1},{-1,0,-1},
		{0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1}
	};

	auto permAt = [&](int idx) -> int {
		return perm[idx & 255];
	};

	const float F3 = 1.f / 3.f;
	const float G3 = 1.f / 6.f;
	float s = (x + y + z) * F3;
	int i = static_cast<int>(std::floor(x + s));
	int j = static_cast<int>(std::floor(y + s));
	int k = static_cast<int>(std::floor(z + s));
	float t = (i + j + k) * G3;
	float x0 = x - (i - t);
	float y0 = y - (j - t);
	float z0 = z - (k - t);

	int i1, j1, k1, i2, j2, k2;
	if (x0 >= y0) {
		if (y0 >= z0)      { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
		else if (x0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 0; k2 = 1; }
		else               { i1 = 0; j1 = 0; k1 = 1; i2 = 1; j2 = 0; k2 = 1; }
	} else {
		if (y0 < z0)       { i1 = 0; j1 = 0; k1 = 1; i2 = 0; j2 = 1; k2 = 1; }
		else if (x0 < z0)  { i1 = 0; j1 = 1; k1 = 0; i2 = 0; j2 = 1; k2 = 1; }
		else               { i1 = 0; j1 = 1; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
	}

	float x1 = x0 - i1 + G3, y1 = y0 - j1 + G3, z1 = z0 - k1 + G3;
	float x2 = x0 - i2 + 2.f * G3, y2 = y0 - j2 + 2.f * G3, z2 = z0 - k2 + 2.f * G3;
	float x3 = x0 - 1.f + 3.f * G3, y3 = y0 - 1.f + 3.f * G3, z3 = z0 - 1.f + 3.f * G3;

	int ii = i & 255, jj = j & 255, kk = k & 255;

	auto corner = [&](float xx, float yy, float zz, int di, int dj, int dk) -> float {
		float tt = 0.6f - xx * xx - yy * yy - zz * zz;
		if (tt <= 0.f) return 0.f;
		tt *= tt;
		int gi = permAt(ii + di + permAt(jj + dj + permAt(kk + dk))) % 12;
		return tt * tt * (grad3[gi][0] * xx + grad3[gi][1] * yy + grad3[gi][2] * zz);
	};

	return 32.f * (
		corner(x0, y0, z0, 0, 0, 0) +
		corner(x1, y1, z1, i1, j1, k1) +
		corner(x2, y2, z2, i2, j2, k2) +
		corner(x3, y3, z3, 1, 1, 1)
	);
}

inline float fbm3(float x, float y, float z, int octaves) {
	float val = 0.f;
	float amp = 0.5f;
	float freq = 1.f;
	float norm = 0.f;
	for (int o = 0; o < octaves; o++) {
		val += amp * simplex3(x * freq, y * freq, z * freq);
		norm += amp;
		amp *= 0.5f;
		freq *= 2.02f;
	}
	return val / norm;
}

inline uint32_t xorshift32(uint32_t& s) {
	s ^= s << 13;
	s ^= s >> 17;
	s ^= s << 5;
	return s;
}

inline float rand01(uint32_t& s) {
	return static_cast<float>(xorshift32(s) & 0x00FFFFFFu) * (1.f / 16777216.f);
}

struct MmBox {
	float x0, y0, x1, y1;
};

inline bool inAnyMmBox(float x, float y, const MmBox* boxes, int count, float margin = 0.f) {
	for (int i = 0; i < count; i++) {
		if (x >= boxes[i].x0 - margin && x <= boxes[i].x1 + margin
			&& y >= boxes[i].y0 - margin && y <= boxes[i].y1 + margin) {
			return true;
		}
	}
	return false;
}

inline void getAvoidBoxes(int slot, const MmBox*& outBoxes, int& outCount) {
	// Avoid opaque panels, OLEDs, controls, stripes, screws, and text labels so emissive stars sit cleanly in open nebula
	static const MmBox autoAvoid[] = {
		{  4.2f, 10.8f, 168.5f,  17.9f }, // Left + Circle headers
		{171.0f, 10.8f, 260.1f,  17.9f }, // Mirror + Chords headers (52 HP)
		{  4.2f, 21.1f,  94.4f,  94.0f }, // 8-row table
		{ 95.8f, 21.1f, 168.5f,  94.0f }, // Tuning Circle OLED
		{171.0f, 21.1f, 260.1f,  95.2f }, // Mirror + Flow + Beat deck
		{  4.2f, 99.6f,  48.4f, 122.9f }, // In box
		{ 50.0f, 99.6f, 113.4f, 124.2f }, // Guess / Remap / Chord / Tenney
		{115.6f, 99.6f, 159.4f, 122.9f }, // 3-jack Out box
		{162.0f, 99.6f, 229.0f, 122.9f }, // Quantize / Axis Mode / Voicing box
		{ 99.4f,  2.5f, 165.4f,   9.5f }, // Title (centered on 52 HP)
		{  5.0f, 94.0f,  90.0f,  99.2f }, // column labels
		{229.3f,107.8f, 259.0f, 115.4f }, // V's World + icon
		{  0.0f,  0.0f,  13.5f,  12.5f }, // top-left stripe & screw
		{  0.0f, 49.5f,   4.8f,  88.5f }, // 3 lower-left stripes
		{251.4f,  0.0f, 264.16f,  7.5f }, // top-right screw
		{  0.0f,121.0f,  12.0f, 128.5f }, // bottom-left screw
		{251.4f,121.0f, 264.16f,128.5f }  // bottom-right screw
	};
	static const MmBox monzoAvoid[] = {
		{  4.2f, 10.8f, 168.5f,  17.9f }, // Left + Center headers
		{171.0f, 10.8f, 331.1f,  17.9f }, // Spectral Sculpt & Space header (66 HP)
		{  4.2f, 21.1f,  70.8f,  94.0f }, // 8-row table
		{ 73.6f, 21.1f, 168.5f,  55.2f }, // Wide Spectrum OLED
		{ 73.5f, 56.5f, 168.5f,  69.0f }, // Link + Lattice dropdown + De-Rough
		{ 74.5f, 70.5f, 168.5f,  98.5f }, // 4x2 Spectrum knobs & attenuverters
		{171.0f, 21.1f, 331.1f,  95.2f }, // Spectral Sculpt & Space 14-fader control deck
		{  4.2f, 99.6f,  47.2f, 122.9f }, // In box
		{ 52.5f, 99.6f, 213.0f, 123.5f }, // Pitch / Fine / Inline FM / Timbre A-B / Supersaw
		{218.7f, 99.6f, 296.7f, 122.9f }, // 5-jack Stereo + Sub Out box
		{134.0f,  2.5f, 202.0f,   9.5f }, // Title (centered on 66 HP)
		{  5.0f, 94.0f,  68.0f,  99.2f }, // column labels
		{300.5f,107.8f, 330.1f, 115.4f }, // V's World + icon
		{  0.0f,  0.0f,  13.5f,  12.5f }, // top-left stripe & screw
		{  0.0f, 49.5f,   4.8f,  88.5f }, // 3 lower-left stripes
		{322.0f,  0.0f, 335.28f,  7.5f }, // top-right screw
		{  0.0f,121.0f,  12.0f, 128.5f }, // bottom-left screw
		{322.0f,121.0f, 335.28f,128.5f }  // bottom-right screw
	};
	static const MmBox chordAvoid[] = {
		{  4.2f, 10.8f, 168.5f,  17.9f }, // Graph header
		{171.0f, 10.8f, 229.5f,  17.9f }, // Generative header
		{232.0f, 10.8f, 300.6f,  17.9f }, // Articulation & Performance header
		{  4.2f, 21.1f, 168.5f,  93.9f }, // 72 mm panoramic Graph OLED
		{171.0f, 21.1f, 229.5f,  94.8f }, // Generative Control Center
		{232.0f, 21.1f, 300.6f,  94.8f }, // Articulation & Performance Control Center
		{  4.2f, 99.6f,  48.4f, 122.9f }, // In box
		{ 49.8f, 99.6f, 138.0f, 124.0f }, // Step/Len + Root/Chord + Tuning/Quant + Dir/Stage
		{137.5f, 99.6f, 196.2f, 122.9f }, // 4-jack Out box
		{199.5f, 99.6f, 266.2f, 123.5f }, // Scenes & Actions bank
		{120.0f,  2.5f, 185.0f,   9.5f }, // Title (centered on 60 HP)
		{270.0f,107.8f, 299.6f, 115.4f }, // V's World + icon
		{  0.0f,  0.0f,  13.5f,  12.5f }, // top-left stripe & screw
		{  0.0f, 49.5f,   4.8f,  88.5f }, // 3 lower-left stripes
		{292.0f,  0.0f, 304.80f,  7.5f }, // top-right screw
		{  0.0f,121.0f,  12.0f, 128.5f }, // bottom-left screw
		{292.0f,121.0f, 304.80f,128.5f }  // bottom-right screw
	};

	static const MmBox kickAvoid[] = {
		{  4.2f, 10.8f, 587.2f,  17.9f }, // Headers
		{  4.2f, 20.9f,  41.0f,  94.0f }, // Sphere OLED
		{ 41.5f, 20.9f, 587.2f,  94.6f }, // 54 faders
		{  4.2f, 99.6f,  87.0f, 122.9f }, // In box
		{ 90.6f, 99.6f, 232.4f, 122.9f }, // 11-jack Out box
		{236.8f, 98.6f, 258.2f, 124.4f }, // Volume knob
		{262.6f, 99.6f, 319.4f, 122.9f }, // Level OLED
		{345.8f,105.6f, 369.6f, 121.4f }, // On button and gate
		{381.8f,105.6f, 405.6f, 121.4f }, // On button and gate
		{417.8f,105.6f, 441.6f, 121.4f }, // On button and gate
		{453.8f,105.6f, 477.6f, 121.4f }, // On button and gate
		{489.8f,105.6f, 513.6f, 121.4f }, // Fill button and trigger
		{275.1f,  2.5f, 314.3f,   9.5f }, // Title (centered on 116 HP)
		{554.5f,107.8f, 584.3f, 115.4f }, // V's World + icon
		{  0.0f,  0.0f,  13.5f,  12.5f }, // top-left stripe & screw
		{  0.0f, 49.5f,   4.8f,  88.5f }, // 3 lower-left stripes
		{576.6f,  0.0f, 589.3f,  7.5f }, // top-right screw
		{  0.0f,121.0f,  12.0f, 128.5f }, // bottom-left screw
		{576.6f,121.0f, 589.3f,128.5f }  // bottom-right screw
	};

	if (slot == 0) {
		outBoxes = autoAvoid;
		outCount = static_cast<int>(sizeof(autoAvoid) / sizeof(autoAvoid[0]));
	} else if (slot == 1) {
		outBoxes = monzoAvoid;
		outCount = static_cast<int>(sizeof(monzoAvoid) / sizeof(monzoAvoid[0]));
	} else if (slot == 2) {
		outBoxes = chordAvoid;
		outCount = static_cast<int>(sizeof(chordAvoid) / sizeof(chordAvoid[0]));
	} else if (slot == 4) {
		outBoxes = kickAvoid;
		outCount = static_cast<int>(sizeof(kickAvoid) / sizeof(kickAvoid[0]));
	} else {
		outBoxes = nullptr;
		outCount = 0;
	}
}

inline void getNebulaAvoidBoxes(int slot, const MmBox*& outBoxes, int& outCount) {
	// Only mask opaque panels/OLEDs/In-Out boxes/stripes so the subtle nebula glow flows seamlessly behind open-space text & knobs
	static const MmBox autoNeb[] = {
		{  4.4f, 11.0f, 168.3f,  17.7f }, // top headers
		{171.3f, 11.0f, 209.1f,  17.7f }, // Mirror header
		{211.8f, 11.0f, 259.9f,  17.7f }, // Chords header
		{  4.4f, 21.3f,  94.2f,  93.8f }, // 8-row table
		{ 96.0f, 21.3f, 168.3f,  93.8f }, // Tuning Circle OLED
		{  4.4f, 99.8f,  48.2f, 122.7f }, // In box
		{115.8f, 99.8f, 159.2f, 122.7f }, // 3-jack Out box
		{  0.0f,  0.0f,  13.2f,  12.2f }, // top-left stripe & screw
		{  0.0f, 49.8f,   4.7f,  88.2f }  // 3 lower-left stripes
	};
	static const MmBox monzoNeb[] = {
		{  4.4f, 11.0f, 168.3f,  17.7f }, // headers
		{171.3f, 11.0f, 330.9f,  17.7f }, // Spectral Sculpt & Space header (66 HP)
		{  4.4f, 21.3f,  70.6f,  93.8f }, // 8-row table
		{ 73.8f, 21.3f, 168.3f,  55.0f }, // Wide Spectrum OLED
		{  4.4f, 99.8f,  47.0f, 122.7f }, // In box
		{219.4f, 99.8f, 296.0f, 122.7f }, // 5-jack Stereo + Sub Out box
		{  0.0f,  0.0f,  13.2f,  12.2f }, // top-left stripe & screw
		{  0.0f, 49.8f,   4.7f,  88.2f }  // 3 lower-left stripes
	};
	static const MmBox chordNeb[] = {
		{  4.4f, 11.0f, 168.3f,  17.7f }, // Graph header
		{171.3f, 11.0f, 229.3f,  17.7f }, // Generative header
		{232.3f, 11.0f, 300.4f,  17.7f }, // Articulation & Performance header
		{  4.4f, 21.3f, 168.3f,  93.7f }, // 72 mm panoramic Graph OLED
		{  4.4f, 99.8f,  48.2f, 122.7f }, // In box
		{137.8f, 99.8f, 196.0f, 122.7f }, // 4-jack Out box
		{  0.0f,  0.0f,  13.2f,  12.2f }, // top-left stripe & screw
		{  0.0f, 49.8f,   4.7f,  88.2f }  // 3 lower-left stripes
	};

	static const MmBox kickNeb[] = {
		{  4.4f, 11.0f,  40.8f,  17.7f }, // Sphere header
		{ 41.7f, 11.0f, 586.8f,  17.7f }, // Fader headers
		{  4.4f, 21.1f,  40.8f,  93.8f }, // Sphere OLED
		{  4.4f, 99.8f,  86.8f, 122.7f }, // In box
		{ 90.8f, 99.8f, 232.2f, 122.7f }, // 11-jack Out box
		{262.8f, 99.8f, 319.2f, 122.7f }, // Level OLED
		{  0.0f,  0.0f,  13.2f,  12.2f }, // top-left stripe & screw
		{  0.0f, 49.8f,   4.7f,  88.2f }  // 3 lower-left stripes
	};

	if (slot == 0) {
		outBoxes = autoNeb;
		outCount = static_cast<int>(sizeof(autoNeb) / sizeof(autoNeb[0]));
	} else if (slot == 1) {
		outBoxes = monzoNeb;
		outCount = static_cast<int>(sizeof(monzoNeb) / sizeof(monzoNeb[0]));
	} else if (slot == 2) {
		outBoxes = chordNeb;
		outCount = static_cast<int>(sizeof(chordNeb) / sizeof(chordNeb[0]));
	} else if (slot == 4) {
		outBoxes = kickNeb;
		outCount = static_cast<int>(sizeof(kickNeb) / sizeof(kickNeb[0]));
	} else {
		outBoxes = nullptr;
		outCount = 0;
	}
}

inline float openNebulaMask(float x, float y, const MmBox* boxes, int count, float fadeMm = 0.65f) {
	if (!boxes || count <= 0) {
		return 1.f;
	}
	float minDist = 1e9f;
	for (int i = 0; i < count; i++) {
		float dx = std::max(boxes[i].x0 - x, std::max(0.f, x - boxes[i].x1));
		float dy = std::max(boxes[i].y0 - y, std::max(0.f, y - boxes[i].y1));
		float d = std::sqrt(dx * dx + dy * dy);
		if (d < minDist) {
			minDist = d;
			if (minDist <= 0.f) return 0.f;
		}
	}
	float t = std::max(0.f, std::min(1.f, minDist / fadeMm));
	return t * t * (3.f - 2.f * t);
}

struct CachedSlot {
	NVGcontext* vg = nullptr;
	int imageHandle = 0;
	int nebulaGlowHandle = 0;
	int starGlowHandle = 0;
	int starBloomHandle = 0;
};

inline const CachedSlot& getOrCreateTextures(NVGcontext* vg, int slot) {
	static CachedSlot cache[5];
	slot = (slot >= 0 && slot <= 4) ? slot : 0;
	if (cache[slot].vg == vg && cache[slot].imageHandle > 0 && cache[slot].nebulaGlowHandle > 0
		&& cache[slot].starGlowHandle > 0 && cache[slot].starBloomHandle > 0) {
		return cache[slot];
	}

	const bool isBlank = (slot == 3);
	const float xStart = (slot == 0) ? 0.f : ((slot == 1) ? AUTOTUNER_W_MM : ((slot == 2) ? (AUTOTUNER_W_MM + MONZO_W_MM) : ((slot == 4) ? 0.37f * TOTAL_W_MM : 0.f)));
	const float wMm = (slot == 0) ? AUTOTUNER_W_MM : ((slot == 1) ? MONZO_W_MM : ((slot == 2) ? CHORD_W_MM : ((slot == 4) ? KICK_W_MM : BLANK_W_MM)));
	const int texW = (slot == 0) ? 1560 : ((slot == 1) ? 1980 : ((slot == 2) ? 1800 : ((slot == 4) ? 3480 : 1440)));
	const int texH = 760;

	// Compute smooth domain-warped 3D Cylindrical Simplex fBm at half resolution (fast ~6 ms once!)
	const int lowW = texW / 2;
	const int lowH = texH / 2;
	const float L = 56.f;
	const float cylCircumf = isBlank ? BLANK_W_MM : TOTAL_W_MM;
	const float R = cylCircumf / (2.f * static_cast<float>(M_PI) * L);
	const float twoPiOverTot = 2.f * static_cast<float>(M_PI) / cylCircumf;
	const float zSeedOff = isBlank ? 17.3f : 0.f;

	std::vector<float> lowR(lowW * lowH);
	std::vector<float> lowG(lowW * lowH);
	std::vector<float> lowB(lowW * lowH);
	std::vector<float> lowNeb(lowW * lowH);

	for (int y = 0; y < lowH; y++) {
		const float yMm = (static_cast<float>(y) + 0.5f) * (PANEL_H_MM / static_cast<float>(lowH));
		const float nz = yMm / L + zSeedOff;
		for (int x = 0; x < lowW; x++) {
			const float xMm = xStart + (static_cast<float>(x) + 0.5f) * (wMm / static_cast<float>(lowW));
			const float theta = twoPiOverTot * xMm;
			const float nx = R * std::cos(theta);
			const float ny = R * std::sin(theta);

			const float wx = fbm3(nx + 3.1f, ny - 1.7f, nz + 5.2f, 3);
			const float wy = fbm3(nx - 4.3f, ny + 2.9f, nz - 2.1f, 3);

			const float neb = fbm3(nx + 0.42f * wx, ny + 0.42f * wy, nz + 0.30f * wx, 4);
			const float red = fbm3(nx * 0.85f + 11.4f + 0.32f * wy, ny * 0.85f - 7.2f + 0.25f * wx, nz * 0.85f + 3.8f, 4);

			const float neb01 = std::max(0.f, std::min(1.f, neb * 0.62f + 0.50f));
			const float nebGlow = neb01 * neb01;
			const float red01 = std::max(0.f, std::min(1.f, red * 0.68f + 0.50f));

			float cr, cg, cb;
			if (red01 < 0.5f) {
				float u = red01 * 2.f;
				cr = 26.f + (56.f - 26.f) * u;
				cg = 11.f + (8.f - 11.f) * u;
				cb = 76.f + (92.f - 76.f) * u;
			} else {
				float u = (red01 - 0.5f) * 2.f;
				cr = 56.f + (94.f - 56.f) * u;
				cg = 8.f + (9.f - 8.f) * u;
				cb = 92.f + (44.f - 92.f) * u;
			}

			const float strength = 0.66f * nebGlow;
			const int idx = y * lowW + x;
			lowR[idx] = 15.f + cr * strength;
			lowG[idx] = 1.f + cg * strength;
			lowB[idx] = 23.f + cb * strength;
			lowNeb[idx] = neb01;
		}
	}

	// Bilinear upsample nebula into retina float RGB buffer
	std::vector<float> bufR(texW * texH);
	std::vector<float> bufG(texW * texH);
	std::vector<float> bufB(texW * texH);

	for (int y = 0; y < texH; y++) {
		float fy = (static_cast<float>(y) + 0.5f) * 0.5f - 0.5f;
		int y0 = std::max(0, std::min(lowH - 1, static_cast<int>(std::floor(fy))));
		int y1 = std::min(lowH - 1, y0 + 1);
		float ty = std::max(0.f, std::min(1.f, fy - static_cast<float>(y0)));
		for (int x = 0; x < texW; x++) {
			float fx = (static_cast<float>(x) + 0.5f) * 0.5f - 0.5f;
			int x0 = std::max(0, std::min(lowW - 1, static_cast<int>(std::floor(fx))));
			int x1 = std::min(lowW - 1, x0 + 1);
			float tx = std::max(0.f, std::min(1.f, fx - static_cast<float>(x0)));

			int i00 = y0 * lowW + x0;
			int i10 = y0 * lowW + x1;
			int i01 = y1 * lowW + x0;
			int i11 = y1 * lowW + x1;

			float w00 = (1.f - tx) * (1.f - ty);
			float w10 = tx * (1.f - ty);
			float w01 = (1.f - tx) * ty;
			float w11 = tx * ty;

			int outIdx = y * texW + x;
			bufR[outIdx] = lowR[i00] * w00 + lowR[i10] * w10 + lowR[i01] * w01 + lowR[i11] * w11;
			bufG[outIdx] = lowG[i00] * w00 + lowG[i10] * w10 + lowG[i01] * w01 + lowG[i11] * w11;
			bufB[outIdx] = lowB[i00] * w00 + lowB[i10] * w10 + lowB[i01] * w01 + lowB[i11] * w11;
		}
	}

	// Emissive starlight buffers (drawn on VCV Rack layer 1 with NVG_LIGHTER additive bloom!)
	// 1) Full-res crisp star cores & tight coronas
	std::vector<float> glowR(texW * texH, 0.f);
	std::vector<float> glowG(texW * texH, 0.f);
	std::vector<float> glowB(texW * texH, 0.f);
	std::vector<float> glowA(texW * texH, 0.f);
	// 2) Half-res wide optical bloom halos (silky smooth GPU-upsampled starlight bloom!)
	std::vector<float> bloomR(lowW * lowH, 0.f);
	std::vector<float> bloomG(lowW * lowH, 0.f);
	std::vector<float> bloomB(lowW * lowH, 0.f);
	std::vector<float> bloomA(lowW * lowH, 0.f);

	const MmBox* avoidBoxes = nullptr;
	int avoidCount = 0;
	getAvoidBoxes(slot, avoidBoxes, avoidCount);

	// Splat luminous cosmic stars: subtle dust in crevices + glowing cores & real optical bloom in open nebula
	static const float starPalette[8][3] = {
		{232.f, 220.f, 255.f}, // starlight white-violet
		{255.f, 248.f, 255.f}, // pure starlight white
		{255.f, 198.f, 108.f}, // warm solar gold
		{252.f, 146.f,  86.f}, // warm amber
		{255.f,  88.f, 136.f}, // redshifted rose-crimson
		{226.f,  68.f, 128.f}, // deep nebula magenta
		{110.f, 182.f, 255.f}, // luminous sapphire-cyan
		{208.f, 106.f, 255.f}  // radiant violet
	};

	uint32_t rng = (slot == 0) ? 0x56A1337Bu : ((slot == 1) ? 0x8C3D91E5u : ((slot == 2) ? 0xD24F7A19u : ((slot == 4) ? 0x2F6BD813u : 0x91B4C63Du)));
	const int nStars = static_cast<int>(texW * texH * 0.0034f);
	const float pxToMmX = wMm / static_cast<float>(texW);
	const float pxToMmY = PANEL_H_MM / static_cast<float>(texH);

	for (int s = 0; s < nStars; s++) {
		float sx = 3.f + rand01(rng) * static_cast<float>(texW - 6);
		float sy = 3.f + rand01(rng) * static_cast<float>(texH - 6);
		int lx = std::max(0, std::min(lowW - 1, static_cast<int>(sx * 0.5f)));
		int ly = std::max(0, std::min(lowH - 1, static_cast<int>(sy * 0.5f)));
		// Organic clustering with Simplex nebula density
		if (rand01(rng) > (0.35f + 0.65f * lowNeb[ly * lowW + lx])) {
			continue;
		}
		int ci = static_cast<int>(xorshift32(rng) % 8u);
		float cr = starPalette[ci][0];
		float cg = starPalette[ci][1];
		float cb = starPalette[ci][2];

		float tier = rand01(rng);
		const bool isHero = (tier >= 0.90f);
		const bool isMid  = (!isHero && tier >= 0.65f);
		float rad = isHero ? (0.95f + rand01(rng) * 0.40f)
			: (isMid ? (0.65f + rand01(rng) * 0.30f) : (0.46f + rand01(rng) * 0.32f));
		float alpha = isHero ? (0.65f + rand01(rng) * 0.27f)
			: (isMid ? (0.36f + rand01(rng) * 0.24f) : (0.16f + rand01(rng) * 0.22f));

		const float xm = sx * pxToMmX;
		const float ym = sy * pxToMmY;
		const float marginMm = isHero ? 1.65f : (isMid ? 0.95f : 0.45f);
		const bool inOpenNebula = !inAnyMmBox(xm, ym, avoidBoxes, avoidCount, marginMm);

		if (inOpenNebula) {
			// A) Crisp glowing core + tight inner corona on full-res starGlowHandle
			float coreSig = rad * 0.54f;
			float inv2Core = 1.f / (2.f * coreSig * coreSig);
			float innerSig = isHero ? (rad * 1.85f) : (rad * 1.35f);
			float inv2Inner = 1.f / (2.f * innerSig * innerSig);
			float innerAlpha = isHero ? (alpha * 0.36f) : (isMid ? (alpha * 0.22f) : (alpha * 0.12f));
			int reach = static_cast<int>(std::ceil(innerSig * 2.8f));

			int ix = static_cast<int>(sx);
			int iy = static_cast<int>(sy);
			int x0 = std::max(0, ix - reach);
			int x1 = std::min(texW - 1, ix + reach);
			int y0 = std::max(0, iy - reach);
			int y1 = std::min(texH - 1, iy + reach);

			// White-hot core transitioning smoothly into star's saturated hue
			float coreR = cr * 0.38f + 255.f * 0.62f;
			float coreG = cg * 0.38f + 252.f * 0.62f;
			float coreB = cb * 0.38f + 255.f * 0.62f;

			for (int py = y0; py <= y1; py++) {
				float dy = static_cast<float>(py) - sy;
				for (int px = x0; px <= x1; px++) {
					float dx = static_cast<float>(px) - sx;
					float d2 = dx * dx + dy * dy;
					float wc = alpha * std::exp(-d2 * inv2Core);
					float wi = innerAlpha * std::exp(-d2 * inv2Inner);
					float wt = wc + wi;
					if (wt < 1e-4f) continue;
					int idx = py * texW + px;
					glowR[idx] += coreR * wc + cr * wi;
					glowG[idx] += coreG * wc + cg * wi;
					glowB[idx] += coreB * wc + cb * wi;
					glowA[idx] += wt;
				}
			}

			// B) Refined optical starlight bloom on half-res starBloomHandle (for hero & mid stars)
			if (isHero || isMid) {
				const float bx = sx * 0.5f;
				const float by = sy * 0.5f;
				const float bSig = isHero ? (2.0f + rand01(rng) * 1.6f) : (1.2f + rand01(rng) * 0.9f);
				const float inv2B = 1.f / (2.f * bSig * bSig);
				const float bAlpha = isHero ? (0.18f + rand01(rng) * 0.14f) : (0.08f + rand01(rng) * 0.07f);
				const int bReach = static_cast<int>(std::ceil(bSig * 2.8f));

				int bix = static_cast<int>(bx);
				int biy = static_cast<int>(by);
				int bx0 = std::max(0, bix - bReach);
				int bx1 = std::min(lowW - 1, bix + bReach);
				int by0 = std::max(0, biy - bReach);
				int by1 = std::min(lowH - 1, biy + bReach);

				for (int py = by0; py <= by1; py++) {
					float dy = static_cast<float>(py) - by;
					for (int px = bx0; px <= bx1; px++) {
						float dx = static_cast<float>(px) - bx;
						float wb = bAlpha * std::exp(-(dx * dx + dy * dy) * inv2B);
						if (wb < 1e-4f) continue;
						int idx = py * lowW + px;
						bloomR[idx] += cr * wb;
						bloomG[idx] += cg * wb;
						bloomB[idx] += cb * wb;
						bloomA[idx] += wb;
					}
				}
			}
		} else {
			// Subtle layer-0 stardust inside crevices behind knobs/labels so no bald patches appear
			float bgAlpha = alpha * 0.48f;
			float inv2Sig2 = 1.f / (2.f * (rad * 0.55f) * (rad * 0.55f));
			int reach = static_cast<int>(std::ceil(rad * 2.f));

			int ix = static_cast<int>(sx);
			int iy = static_cast<int>(sy);
			int x0 = std::max(0, ix - reach);
			int x1 = std::min(texW - 1, ix + reach);
			int y0 = std::max(0, iy - reach);
			int y1 = std::min(texH - 1, iy + reach);

			for (int py = y0; py <= y1; py++) {
				float dy = static_cast<float>(py) - sy;
				for (int px = x0; px <= x1; px++) {
					float dx = static_cast<float>(px) - sx;
					float w = bgAlpha * std::exp(-(dx * dx + dy * dy) * inv2Sig2);
					int idx = py * texW + px;
					bufR[idx] = bufR[idx] * (1.f - w) + cr * w;
					bufG[idx] = bufG[idx] * (1.f - w) + cg * w;
					bufB[idx] = bufB[idx] * (1.f - w) + cb * w;
				}
			}
		}
	}

	// Quantize textures to RGBA8 with 1-LSB ordered dither (zero banding!)
	static const float bayer4[4][4] = {
		{ 0.f/16.f,  8.f/16.f,  2.f/16.f, 10.f/16.f},
		{12.f/16.f,  4.f/16.f, 14.f/16.f,  6.f/16.f},
		{ 3.f/16.f, 11.f/16.f,  1.f/16.f,  9.f/16.f},
		{15.f/16.f,  7.f/16.f, 13.f/16.f,  5.f/16.f}
	};

	std::vector<uint8_t> rgba(texW * texH * 4);
	std::vector<uint8_t> glowRgba(texW * texH * 4, 0);
	for (int y = 0; y < texH; y++) {
		const float ym = (static_cast<float>(y) + 0.5f) * pxToMmY;
		for (int x = 0; x < texW; x++) {
			int idx = y * texW + x;
			float d = bayer4[y & 3][x & 3] - 0.5f;
			rgba[idx * 4 + 0] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bufR[idx] + d)));
			rgba[idx * 4 + 1] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bufG[idx] + d)));
			rgba[idx * 4 + 2] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bufB[idx] + d)));
			rgba[idx * 4 + 3] = 255;

			float a = glowA[idx];
			if (a > 0.002f) {
				const float xm = (static_cast<float>(x) + 0.5f) * pxToMmX;
				const float mask = openNebulaMask(xm, ym, avoidBoxes, avoidCount, 0.35f);
				if (mask > 0.002f) {
					float invA = 1.f / a;
					glowRgba[idx * 4 + 0] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, glowR[idx] * invA)));
					glowRgba[idx * 4 + 1] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, glowG[idx] * invA)));
					glowRgba[idx * 4 + 2] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, glowB[idx] * invA)));
					glowRgba[idx * 4 + 3] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, a * mask * 255.f + d)));
				}
			}
		}
	}

	// Quantize half-res optical star bloom & subtle emissive cosmic nebula glow with smooth avoid-box falloff
	std::vector<uint8_t> bloomRgba(lowW * lowH * 4, 0);
	std::vector<uint8_t> nebGlowRgba(lowW * lowH * 4, 0);
	const MmBox* nebAvoidBoxes = nullptr;
	int nebAvoidCount = 0;
	getNebulaAvoidBoxes(slot, nebAvoidBoxes, nebAvoidCount);
	const float lowPxToMmX = wMm / static_cast<float>(lowW);
	const float lowPxToMmY = PANEL_H_MM / static_cast<float>(lowH);
	for (int y = 0; y < lowH; y++) {
		const float ym = (static_cast<float>(y) + 0.5f) * lowPxToMmY;
		for (int x = 0; x < lowW; x++) {
			int idx = y * lowW + x;
			const float xm = (static_cast<float>(x) + 0.5f) * lowPxToMmX;
			const float d = bayer4[y & 3][x & 3] - 0.5f;

			// 1) Gentle emissive cosmic nebula glow (flows seamlessly behind open-space text/knobs, masked only at opaque boxes)
			const float nebMask = openNebulaMask(xm, ym, nebAvoidBoxes, nebAvoidCount, 1.35f);
			if (nebMask > 0.002f) {
				const float neb01 = lowNeb[idx];
				const float nebEmit = neb01 * neb01 * neb01 * 0.28f * nebMask;
				if (nebEmit > 0.003f) {
					const float er = std::max(0.f, lowR[idx] - 15.f);
					const float eg = std::max(0.f, lowG[idx] - 1.f);
					const float eb = std::max(0.f, lowB[idx] - 23.f);
					const float peak = std::max(1.f, std::max(er, std::max(eg, eb)));
					const float scale = 220.f / peak;
					nebGlowRgba[idx * 4 + 0] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, er * scale + d)));
					nebGlowRgba[idx * 4 + 1] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, eg * scale + 14.f + d)));
					nebGlowRgba[idx * 4 + 2] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, eb * scale + d)));
					nebGlowRgba[idx * 4 + 3] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, nebEmit * 255.f + d)));
				}
			}

			// 2) Optical starlight bloom
			float a = bloomA[idx];
			if (a > 0.002f) {
				const float mask = openNebulaMask(xm, ym, avoidBoxes, avoidCount, 1.25f);
				if (mask > 0.002f) {
					float invA = 1.f / a;
					bloomRgba[idx * 4 + 0] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bloomR[idx] * invA)));
					bloomRgba[idx * 4 + 1] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bloomG[idx] * invA)));
					bloomRgba[idx * 4 + 2] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bloomB[idx] * invA)));
					bloomRgba[idx * 4 + 3] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, std::min(1.f, a) * mask * 255.f + d)));
				}
			}
		}
	}

	const int imgFlags = isBlank ? NVG_IMAGE_REPEATX : 0;
	cache[slot].vg = vg;
	cache[slot].imageHandle = nvgCreateImageRGBA(vg, texW, texH, imgFlags, rgba.data());
	cache[slot].nebulaGlowHandle = nvgCreateImageRGBA(vg, lowW, lowH, imgFlags, nebGlowRgba.data());
	cache[slot].starGlowHandle = nvgCreateImageRGBA(vg, texW, texH, imgFlags, glowRgba.data());
	cache[slot].starBloomHandle = nvgCreateImageRGBA(vg, lowW, lowH, imgFlags, bloomRgba.data());
	return cache[slot];
}

} // namespace cosmic

inline void drawCosmicBackdropOffset(NVGcontext* vg, float w, float h, int slot, float patW, float xOff) {
	int img = cosmic::getOrCreateTextures(vg, slot).imageHandle;
	if (img <= 0) {
		nvgBeginPath(vg);
		nvgRect(vg, 0.f, 0.f, w, h);
		nvgFillColor(vg, nvgRGB(17, 0, 25));
		nvgFill(vg);
		return;
	}
	NVGpaint p = nvgImagePattern(vg, -xOff, 0.f, patW, h, 0.f, img, 1.f);
	nvgBeginPath(vg);
	nvgRect(vg, 0.f, 0.f, w, h);
	nvgFillPaint(vg, p);
	nvgFill(vg);
}

inline void drawCosmicBackdrop(NVGcontext* vg, float w, float h, int slot) {
	drawCosmicBackdropOffset(vg, w, h, slot, w, 0.f);
}

inline void drawCosmicStarGlowOffset(NVGcontext* vg, float w, float h, int slot, float patW, float xOff) {
	const auto& tex = cosmic::getOrCreateTextures(vg, slot);
	if (tex.starGlowHandle <= 0) {
		return;
	}
	nvgSave(vg);
	nvgGlobalCompositeOperation(vg, NVG_LIGHTER);

	// 1. Subtle emissive cosmic nebula glow (soft luminous filaments even in dark room mode)
	if (tex.nebulaGlowHandle > 0) {
		const float nebGain = std::max(0.35f, std::min(1.f, 0.65f + 0.65f * rack::settings::haloBrightness));
		NVGpaint pn = nvgImagePattern(vg, -xOff, 0.f, patW, h, 0.f, tex.nebulaGlowHandle, nebGain);
		nvgBeginPath(vg);
		nvgRect(vg, 0.f, 0.f, w, h);
		nvgFillPaint(vg, pn);
		nvgFill(vg);
	}

	// 2. Wide optical starlight bloom halo (responds to VCV Rack's View -> Light bloom slider!)
	if (tex.starBloomHandle > 0) {
		const float bloomGain = std::max(0.25f, std::min(1.f, 0.45f + 1.45f * rack::settings::haloBrightness));
		NVGpaint pb = nvgImagePattern(vg, -xOff, 0.f, patW, h, 0.f, tex.starBloomHandle, bloomGain);
		nvgBeginPath(vg);
		nvgRect(vg, 0.f, 0.f, w, h);
		nvgFillPaint(vg, pb);
		nvgFill(vg);
	}

	// 3. Crisp self-illuminating star cores & inner coronas
	NVGpaint p = nvgImagePattern(vg, -xOff, 0.f, patW, h, 0.f, tex.starGlowHandle, 1.f);
	nvgBeginPath(vg);
	nvgRect(vg, 0.f, 0.f, w, h);
	nvgFillPaint(vg, p);
	nvgFill(vg);
	nvgRestore(vg);
}

inline void drawCosmicStarGlow(NVGcontext* vg, float w, float h, int slot) {
	drawCosmicStarGlowOffset(vg, w, h, slot, w, 0.f);
}

namespace cosmic {

struct TwinkleStar {
	float xFrac;
	float yFrac;
	float period;
	float phase;
	float duration;
	float sizeMm;
	uint8_t r, g, b;
};

inline const std::vector<TwinkleStar>& getTwinkleStars(int slot) {
	static std::vector<TwinkleStar> stars[5];
	slot = (slot >= 0 && slot <= 4) ? slot : 0;
	if (!stars[slot].empty()) {
		return stars[slot];
	}

	static const uint8_t palette[6][3] = {
		{245, 238, 255}, // crisp starlight white-violet
		{255, 214, 138}, // warm gold glint
		{255, 130, 162}, // redshifted rose-crimson glint
		{142, 206, 255}, // soft ice-sapphire glint
		{222, 148, 255}, // soft lavender-magenta glint
		{255, 182, 124}  // warm amber starlight
	};

	const float wMm = (slot == 0) ? AUTOTUNER_W_MM : ((slot == 1) ? MONZO_W_MM : ((slot == 2) ? CHORD_W_MM : ((slot == 4) ? KICK_W_MM : BLANK_W_MM)));
	const MmBox* avoid = nullptr;
	int avoidCount = 0;
	getAvoidBoxes(slot, avoid, avoidCount);

	uint32_t rng = (slot == 0) ? 0x71E4A93Du : ((slot == 1) ? 0x3B9F2C61u : ((slot == 2) ? 0xA47E51C3u : ((slot == 4) ? 0x63D1A70Fu : 0x5D82E94Bu)));
	const int target = (slot == 0) ? 24 : ((slot == 3) ? 44 : 26);
	int tries = 0;

	while (static_cast<int>(stars[slot].size()) < target && tries < 4000) {
		tries++;
		float xm = 2.0f + rand01(rng) * (wMm - 4.0f);
		float ym = 2.0f + rand01(rng) * (PANEL_H_MM - 4.0f);
		if (inAnyMmBox(xm, ym, avoid, avoidCount, 0.8f)) {
			continue;
		}
		bool tooClose = false;
		for (const auto& existing : stars[slot]) {
			float dx = xm - existing.xFrac * wMm;
			float dy = ym - existing.yFrac * PANEL_H_MM;
			if (dx * dx + dy * dy < 36.f) { // at least 6 mm apart
				tooClose = true;
				break;
			}
		}
		if (tooClose) {
			continue;
		}
		TwinkleStar st;
		st.xFrac = xm / wMm;
		st.yFrac = ym / PANEL_H_MM;
		st.period = 11.5f + rand01(rng) * 15.5f;
		st.phase = rand01(rng) * st.period;
		st.duration = 0.85f + rand01(rng) * 0.65f;
		st.sizeMm = 0.68f + rand01(rng) * 0.48f;
		int ci = static_cast<int>(xorshift32(rng) % 6u);
		st.r = palette[ci][0];
		st.g = palette[ci][1];
		st.b = palette[ci][2];
		stars[slot].push_back(st);
	}

	return stars[slot];
}

} // namespace cosmic

inline uint32_t nextTwinkleInstanceSeed() {
	static std::atomic<uint32_t> counter{1u};
	return counter.fetch_add(1u, std::memory_order_relaxed);
}

inline void drawCosmicTwinkles(NVGcontext* vg, float w, float h, int slot, uint32_t instanceSeed = 0u) {
	const auto& stars = cosmic::getTwinkleStars(slot);
	if (stars.empty()) {
		return;
	}

	// Strictly at most one glint per >= 5 seconds per module instance (epoch = 7.5 s, jitter <= 1.2 s -> min gap 6.3 s).
	// Golden-ratio phase staggering per widget instance ensures even multiple identical modules (e.g. two Monzo VCOs)
	// never flash at the same time or on the same star.
	const double epochLen = 7.5;
	const uint32_t inst = (instanceSeed != 0u) ? instanceSeed : static_cast<uint32_t>(slot + 1);
	const double phaseFrac = std::fmod(static_cast<double>(inst) * 0.6180339887498949, 1.0);
	const double instOffset = phaseFrac * epochLen;
	const double shifted = rack::system::getTime() + instOffset;
	const int64_t epoch = static_cast<int64_t>(std::floor(shifted / epochLen));
	const double epochT = shifted - static_cast<double>(epoch) * epochLen;

	const uint32_t slotSalt = (slot == 1) ? 0x9E3779B9u : ((slot == 2) ? 0xC2B2AE35u : 0x517CC1B7u);
	uint32_t instSalt = (inst * 2246822519u) ^ 0x85EBCA6Bu;
	cosmic::xorshift32(instSalt);
	uint32_t hVal = static_cast<uint32_t>(epoch * 2654435761LL) ^ slotSalt ^ instSalt;
	cosmic::xorshift32(hVal);
	// ~25% of epochs stay completely calm for organic, unhurried spacing
	if ((hVal & 3u) == 0u) {
		return;
	}

	const float delay = cosmic::rand01(hVal) * 1.2f;
	const size_t starIdx = static_cast<size_t>(cosmic::xorshift32(hVal) % stars.size());
	const auto& st = stars[starIdx];

	const double localT = epochT - static_cast<double>(delay);
	if (localT < 0.0 || localT >= static_cast<double>(st.duration)) {
		return;
	}

	float u = std::sin(static_cast<float>(M_PI) * static_cast<float>(localT) / st.duration);
	float intensity = u * u * u;
	if (intensity < 0.015f) {
		return;
	}

	const float cx = st.xFrac * w;
	const float cy = st.yFrac * h;
	const float rad = mm2px(st.sizeMm);
	const float bloomGain = std::max(0.35f, std::min(1.f, 0.45f + 1.45f * rack::settings::haloBrightness));

	nvgSave(vg);
	nvgGlobalCompositeOperation(vg, NVG_LIGHTER);

	// 1. Wide optical outer bloom halo
	const float outerR = rad * (3.2f + 1.4f * intensity);
	NVGpaint outerHalo = nvgRadialGradient(
		vg, cx, cy, 0.f, outerR,
		nvgRGBA(st.r, st.g, st.b, static_cast<unsigned char>(115.f * intensity * bloomGain)),
		nvgRGBA(st.r, st.g, st.b, 0)
	);
	nvgBeginPath(vg);
	nvgCircle(vg, cx, cy, outerR);
	nvgFillPaint(vg, outerHalo);
	nvgFill(vg);

	// 2. Inner pinpoint radial halo
	const float haloR = rad * (1.35f + 0.55f * intensity);
	NVGpaint halo = nvgRadialGradient(
		vg, cx, cy, 0.f, haloR,
		nvgRGBA(st.r, st.g, st.b, static_cast<unsigned char>(145.f * intensity)),
		nvgRGBA(st.r, st.g, st.b, 0)
	);
	nvgBeginPath(vg);
	nvgCircle(vg, cx, cy, haloR);
	nvgFillPaint(vg, halo);
	nvgFill(vg);

	// 3. Delicate 4-point celestial sparkle cross
	const float arm = rad * (0.85f + 0.65f * intensity);
	const float diag = arm * 0.38f;
	nvgBeginPath(vg);
	nvgMoveTo(vg, cx - arm, cy);
	nvgLineTo(vg, cx + arm, cy);
	nvgMoveTo(vg, cx, cy - arm);
	nvgLineTo(vg, cx, cy + arm);
	nvgMoveTo(vg, cx - diag, cy - diag);
	nvgLineTo(vg, cx + diag, cy + diag);
	nvgMoveTo(vg, cx - diag, cy + diag);
	nvgLineTo(vg, cx + diag, cy - diag);
	nvgStrokeColor(vg, nvgRGBA(st.r, st.g, st.b, static_cast<unsigned char>(195.f * intensity)));
	nvgStrokeWidth(vg, 0.65f);
	nvgStroke(vg);

	// 4. Crisp tiny starlight core
	const float coreR = mm2px(0.18f + 0.09f * intensity);
	nvgBeginPath(vg);
	nvgCircle(vg, cx, cy, coreR);
	nvgFillColor(vg, nvgRGBA(255, 250, 255, static_cast<unsigned char>(245.f * intensity)));
	nvgFill(vg);
	nvgRestore(vg);
}

enum PanelTheme {
	THEME_RACK = 0,
	THEME_DARK = 1,
	THEME_LIGHT = 2
};

inline bool resolveDark(int panelTheme) {
	if (panelTheme == THEME_DARK)
		return true;
	if (panelTheme == THEME_LIGHT)
		return false;
	return settings::preferDarkPanels;
}

template <typename TModule>
inline bool resolveModuleDark(const TModule*) {
	return resolveDark(getGlobalPanelTheme());
}

inline void appendGlobalPanelThemeMenu(Menu* menu) {
	static const char* labels[3] = {
		"Follow Rack",
		"Dark (default)",
		"Light"
	};
	int cur = getGlobalPanelTheme();
	menu->addChild(createSubmenuItem("Panel theme (global)", labels[cur],
		[=](Menu* subMenu) {
			int curTheme = getGlobalPanelTheme();
			for (int i = 0; i < 3; i++) {
				subMenu->addChild(createCheckMenuItem(labels[i], "",
					[=]() { return curTheme == i; },
					[=]() { setGlobalPanelTheme(i); }
				));
			}
		}
	));
}

// Self-illuminating FramebufferWidget that glows on layer 1 (bright even when Room brightness is dimmed).
struct OledLightFramebuffer : FramebufferWidget {
	void draw(const DrawArgs& args) override {
		// Drawn on layer 1
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			FramebufferWidget::draw(args);
		}
		Widget::drawLayer(args, layer);
	}
};

// The eyes of the V's World wolf glow in orange and violet. For layer 1, so they stay lit in a dark room.
// center: middle of the logo in the SVG. The shapes are the parts of the two faces that its outlines leave open.
static constexpr float LOGO_FROM_RIGHT_MM = 9.74f; // Same place on every panel

inline void drawLogoEyes(NVGcontext* vg, Vec center) {
	static const float eyes[2][4][2] = { // mm from the center
		{{-0.977f, -0.399f}, {-0.580f, -0.267f}, {-0.580f, 0.356f}, {-0.977f, 0.144f}},
		{{0.372f, -0.261f}, {0.875f, -0.419f}, {0.875f, 0.126f}, {0.372f, 0.379f}}
	};
	static const NVGcolor glow[2] = {nvgRGB(255, 160, 0), nvgRGB(180, 30, 255)};
	static const NVGcolor core[2] = {nvgRGB(255, 196, 64), nvgRGB(208, 96, 255)};
	auto withAlpha = [](NVGcolor c, float a) {
		c.a = a;
		return c;
	};
	nvgSave(vg);
	nvgTranslate(vg, center.x, center.y);
	for (int e = 0; e < 2; e++) {
		const float cx = mm2px(0.5f * (eyes[e][0][0] + eyes[e][1][0]));
		const float cy = mm2px(0.25f * (eyes[e][0][1] + eyes[e][1][1] + eyes[e][2][1] + eyes[e][3][1]));
		// Wide soft halo, then a tight one
		for (int pass = 0; pass < 2; pass++) {
			const float radius = mm2px(pass ? 0.85f : 1.9f);
			nvgBeginPath(vg);
			nvgCircle(vg, cx, cy, radius);
			nvgFillPaint(vg, nvgRadialGradient(vg, cx, cy, 0.f, radius, withAlpha(glow[e], pass ? 0.6f : 0.16f), withAlpha(glow[e], 0.f)));
			nvgFill(vg);
		}
	}
	for (int e = 0; e < 2; e++) {
		nvgBeginPath(vg);
		for (int i = 0; i < 4; i++) {
			if (i == 0) nvgMoveTo(vg, mm2px(eyes[e][i][0]), mm2px(eyes[e][i][1]));
			else nvgLineTo(vg, mm2px(eyes[e][i][0]), mm2px(eyes[e][i][1]));
		}
		nvgClosePath(vg);
		nvgFillColor(vg, core[e]);
		nvgFill(vg);
	}
	nvgRestore(vg);
}

template <typename TModule>
struct VsPanel : SvgPanel {
	TModule* mModule = nullptr;
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;
	int mCosmicSlot = 1;
	uint32_t mTwinkleSeed = 1u;

	VsPanel(TModule* module, Plugin* plugin, const std::string& lightPath, const std::string& darkPath, int cosmicSlot = 1)
		: mModule(module), mCosmicSlot(cosmicSlot), mTwinkleSeed(nextTwinkleInstanceSeed()) {
		mLightSvg = Svg::load(asset::plugin(plugin, lightPath));
		mDarkSvg = Svg::load(asset::plugin(plugin, darkPath));
		SvgPanel::setBackground(resolveModuleDark(mModule) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		SvgPanel::setBackground(resolveModuleDark(mModule) ? mDarkSvg : mLightSvg);
		SvgPanel::step();
	}

	void draw(const DrawArgs& args) override {
		if (resolveModuleDark(mModule)) {
			drawCosmicBackdrop(args.vg, box.size.x, box.size.y, mCosmicSlot);
		}
		SvgPanel::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1 && resolveModuleDark(mModule)) {
			drawCosmicStarGlow(args.vg, box.size.x, box.size.y, mCosmicSlot);
			drawCosmicTwinkles(args.vg, box.size.x, box.size.y, mCosmicSlot, mTwinkleSeed);
			drawLogoEyes(args.vg, Vec(box.size.x - mm2px(LOGO_FROM_RIGHT_MM), mm2px(111.5f)));
		}
		SvgPanel::drawLayer(args, layer);
	}
};

template <typename TModule>
struct VsScrew : SvgScrew {
	TModule* mModule = nullptr;
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;

	VsScrew() {
		mLightSvg = Svg::load(asset::system("res/ComponentLibrary/ScrewSilver.svg"));
		mDarkSvg = Svg::load(asset::system("res/ComponentLibrary/ScrewBlack.svg"));
		SvgScrew::setSvg(resolveDark(getGlobalPanelTheme()) ? mDarkSvg : mLightSvg);
	}

	void setModule(TModule* module) {
		mModule = module;
		SvgScrew::setSvg(resolveModuleDark(mModule) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		SvgScrew::setSvg(resolveModuleDark(mModule) ? mDarkSvg : mLightSvg);
		SvgScrew::step();
	}
};

template <typename TModule>
struct VsPort : SvgPort {
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;

	VsPort() {
		mLightSvg = Svg::load(asset::system("res/ComponentLibrary/PJ301M.svg"));
		mDarkSvg = Svg::load(asset::system("res/ComponentLibrary/PJ301M-dark.svg"));
		SvgPort::setSvg(resolveDark(getGlobalPanelTheme()) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		auto* mod = dynamic_cast<TModule*>(module);
		SvgPort::setSvg(resolveModuleDark(mod) ? mDarkSvg : mLightSvg);
		SvgPort::step();
	}
};

inline void drawOledPillSlot(NVGcontext* vg, float x, float y, float w, float h, bool isDark) {
	const float r = mm2px(0.85f);

	nvgBeginPath(vg);
	nvgRoundedRect(vg, x, y, w, h, r);
	nvgFillColor(vg, isDark ? nvgRGB(10, 3, 19) : nvgRGB(16, 18, 25));
	nvgFill(vg);

	nvgBeginPath(vg);
	nvgRoundedRect(vg, x + 0.35f, y + 0.35f, w - 0.7f, h - 0.7f, r);
	nvgStrokeColor(vg, isDark ? nvgRGBA(170, 0, 255, 115) : nvgRGBA(20, 22, 30, 210));
	nvgStrokeWidth(vg, 0.7f);
	nvgStroke(vg);

	nvgSave(vg);
	nvgIntersectScissor(vg, x + 0.5f, y + 0.5f, w - 1.f, h - 1.f);
	NVGpaint sheen = nvgLinearGradient(vg, x, y, x, y + h * 0.45f,
		nvgRGBA(255, 255, 255, isDark ? 16 : 22), nvgRGBA(255, 255, 255, 0));
	nvgBeginPath(vg);
	nvgRoundedRect(vg, x, y, w, h * 0.45f, r);
	nvgFillPaint(vg, sheen);
	nvgFill(vg);
	nvgRestore(vg);
}

inline void drawOledBezel(NVGcontext* vg, float w, float h, bool isDark) {
	const float outerR = mm2px(2.2f);
	const float inset = mm2px(0.9f);
	const float innerR = mm2px(1.5f);

	nvgBeginPath(vg);
	nvgRoundedRect(vg, 0.5f, 0.5f, w - 1.f, h - 1.f, outerR);
	NVGpaint bezelGrad = isDark
		? nvgLinearGradient(vg, 0.f, 0.f, 0.f, h, nvgRGB(32, 16, 46), nvgRGB(14, 6, 22))
		: nvgLinearGradient(vg, 0.f, 0.f, 0.f, h, nvgRGB(42, 44, 52), nvgRGB(18, 20, 26));
	nvgFillPaint(vg, bezelGrad);
	nvgFill(vg);

	nvgBeginPath(vg);
	nvgRoundedRect(vg, 0.5f, 0.5f, w - 1.f, h - 1.f, outerR);
	nvgStrokeColor(vg, isDark ? nvgRGBA(170, 0, 255, 165) : nvgRGBA(0, 0, 0, 220));
	nvgStrokeWidth(vg, 1.0f);
	nvgStroke(vg);

	const float gx = inset;
	const float gy = inset;
	const float gw = w - 2.f * inset;
	const float gh = h - 2.f * inset;

	nvgBeginPath(vg);
	nvgRoundedRect(vg, gx, gy, gw, gh, innerR);
	NVGpaint screenGrad = isDark
		? nvgRadialGradient(vg, w * 0.5f, h * 0.48f, mm2px(2.f), w * 0.65f,
			nvgRGB(22, 9, 36), nvgRGB(6, 0, 11))
		: nvgRadialGradient(vg, w * 0.5f, h * 0.48f, mm2px(2.f), w * 0.65f,
			nvgRGB(26, 29, 38), nvgRGB(10, 11, 16));
	nvgFillPaint(vg, screenGrad);
	nvgFill(vg);

	nvgSave(vg);
	nvgIntersectScissor(vg, gx, gy, gw, gh);
	NVGpaint innerShadow = nvgBoxGradient(vg, gx, gy, gw, gh, innerR, mm2px(2.2f),
		nvgRGBA(0, 0, 0, 0), nvgRGBA(0, 0, 0, 170));
	nvgBeginPath(vg);
	nvgRoundedRect(vg, gx, gy, gw, gh, innerR);
	nvgFillPaint(vg, innerShadow);
	nvgFill(vg);

	NVGpaint sheen = nvgLinearGradient(vg, gx, gy, gx, gy + gh * 0.35f,
		nvgRGBA(255, 255, 255, isDark ? 16 : 20), nvgRGBA(255, 255, 255, 0));
	nvgBeginPath(vg);
	nvgRoundedRect(vg, gx, gy, gw, gh * 0.35f, innerR);
	nvgFillPaint(vg, sheen);
	nvgFill(vg);
	nvgRestore(vg);

	nvgBeginPath(vg);
	nvgRoundedRect(vg, gx + 0.5f, gy + 0.5f, gw - 1.f, gh - 1.f, innerR);
	nvgStrokeColor(vg, isDark ? nvgRGBA(185, 110, 255, 45) : nvgRGBA(255, 255, 255, 28));
	nvgStrokeWidth(vg, 0.75f);
	nvgStroke(vg);
}

inline void drawOledCenteredText(NVGcontext* vg, int fontHandle, float cx, float cy, const char* text, float fontSize, NVGcolor col) {
	nvgFontFaceId(vg, fontHandle);
	nvgFontSize(vg, fontSize);
	nvgTextLetterSpacing(vg, -0.35f);
	nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
	nvgFillColor(vg, col);
	nvgText(vg, cx, cy + 0.3f, text, nullptr);
}

// Reusable compact OLED dropdown widget bound to a discrete switch ParamId.
template <typename TModule>
struct OledDropdownParam : ParamWidget {
	int mParamId = 0;
	int mNumItems = 2;
	int mPreviewDefault = 0;
	const char* mMenuTitle = "Mode";
	const char* const* mShortLabels = nullptr;
	const char* const* mMenuLabels = nullptr;

	OledDropdownParam() {
		box.size = mm2px(Vec(24.0f, 6.2f));
	}

	void configure(
		Vec sizeMm,
		int paramId,
		int numItems,
		int previewDefault,
		const char* menuTitle,
		const char* const* shortLabels,
		const char* const* menuLabels
	) {
		Vec center = box.getCenter();
		box.size = mm2px(sizeMm);
		box.pos = center.minus(box.size.div(2.f));
		mParamId = paramId;
		mNumItems = numItems;
		mPreviewDefault = previewDefault;
		mMenuTitle = menuTitle;
		mShortLabels = shortLabels;
		mMenuLabels = menuLabels;
	}

	void draw(const DrawArgs& args) override {
		auto* mod = static_cast<TModule*>(module);
		bool isDark = resolveModuleDark(mod);
		drawOledPillSlot(args.vg, 0.f, 0.f, box.size.x, box.size.y, isDark);
		ParamWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1 && mShortLabels) {
			std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
			if (font) {
				auto* mod = static_cast<TModule*>(module);
				bool isDark = resolveModuleDark(mod);
				int val = mPreviewDefault;
				if (mod) {
					val = clamp(static_cast<int>(std::round(mod->params[mParamId].getValue())), 0, mNumItems - 1);
				}

				const NVGcolor col = isDark ? nvgRGBA(242, 230, 255, 245) : nvgRGBA(232, 242, 255, 245);
				const float caretMargin = mm2px(3.2f);
				const float textCx = (box.size.x - caretMargin) * 0.5f + mm2px(0.4f);
				const float cy = box.size.y * 0.5f;
				drawOledCenteredText(args.vg, font->handle, textCx, cy, mShortLabels[val], 9.2f, col);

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
			if (pq && mMenuLabels) {
				ui::Menu* menu = createMenu();
				menu->addChild(createMenuLabel(mMenuTitle));
				int cur = clamp(static_cast<int>(std::round(pq->getValue())), 0, mNumItems - 1);
				for (int i = 0; i < mNumItems; i++) {
					menu->addChild(createCheckMenuItem(mMenuLabels[i], "",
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

// Sleek vertical cosmic fader with glowing accent fill on layer 1 and tactile hardware cap.
template <typename TModule>
struct VsSlider : app::SliderKnob {
	NVGcolor mAccentDark = nvgRGB(190, 95, 255);
	NVGcolor mAccentLight = nvgRGB(90, 175, 255);
	float mPreviewNorm = 0.5f;
	int mTicks = 5;

	VsSlider() {
		box.size = mm2px(Vec(7.6f, 27.5f));
		speed = 0.85f;
	}

	void configure(Vec sizeMm, NVGcolor accentDark, NVGcolor accentLight, float previewNorm = 0.5f, int ticks = 5) {
		Vec center = box.getCenter();
		box.size = mm2px(sizeMm);
		box.pos = center.minus(box.size.div(2.f));
		mAccentDark = accentDark;
		mAccentLight = accentLight;
		mPreviewNorm = previewNorm;
		mTicks = ticks;
	}

	float getNormValue() {
		if (engine::ParamQuantity* pq = getParamQuantity()) {
			const float span = pq->getMaxValue() - pq->getMinValue();
			if (span > 1e-6f) {
				return clamp((pq->getValue() - pq->getMinValue()) / span, 0.f, 1.f);
			}
		}
		return mPreviewNorm;
	}

	void draw(const DrawArgs& args) override {
		auto* mod = static_cast<TModule*>(module);
		const bool isDark = resolveModuleDark(mod);
		const float w = box.size.x;
		const float h = box.size.y;
		const float cx = w * 0.5f;
		const float padY = mm2px(2.4f);
		const float trackTop = padY;
		const float trackBot = h - padY;
		const float trackH = trackBot - trackTop;
		const float trackW = mm2px(1.7f);

		// Subtle horizontal scale ticks along both sides of the slot
		if (mTicks >= 2) {
			nvgBeginPath(args.vg);
			for (int i = 0; i < mTicks; i++) {
				const float frac = static_cast<float>(i) / static_cast<float>(mTicks - 1);
				const float ty = trackBot - frac * trackH;
				nvgMoveTo(args.vg, cx - mm2px(2.6f), ty);
				nvgLineTo(args.vg, cx - mm2px(1.5f), ty);
				nvgMoveTo(args.vg, cx + mm2px(1.5f), ty);
				nvgLineTo(args.vg, cx + mm2px(2.6f), ty);
			}
			nvgStrokeColor(args.vg, isDark ? nvgRGBA(205, 165, 255, 72) : nvgRGBA(40, 48, 62, 85));
			nvgStrokeWidth(args.vg, 0.7f);
			nvgStroke(args.vg);
		}

		// Recessed slot groove
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, cx - trackW * 0.5f, trackTop - mm2px(0.6f), trackW, trackH + mm2px(1.2f), trackW * 0.5f);
		nvgFillColor(args.vg, isDark ? nvgRGB(7, 2, 14) : nvgRGB(24, 28, 36));
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, isDark ? nvgRGBA(170, 0, 255, 115) : nvgRGBA(0, 0, 0, 185));
		nvgStrokeWidth(args.vg, 0.75f);
		nvgStroke(args.vg);

		// Hardware fader cap
		const float norm = getNormValue();
		const float cy = trackBot - norm * trackH;
		const float capW = mm2px(6.0f);
		const float capH = mm2px(3.2f);
		const float capX = cx - capW * 0.5f;
		const float capY = cy - capH * 0.5f;

		// Soft drop shadow
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, capX, capY + mm2px(0.45f), capW, capH, mm2px(0.65f));
		nvgFillColor(args.vg, nvgRGBA(0, 0, 0, 120));
		nvgFill(args.vg);

		// Metallic dark cap body
		NVGpaint capGrad = nvgLinearGradient(args.vg, capX, capY, capX, capY + capH,
			isDark ? nvgRGB(54, 46, 68) : nvgRGB(58, 62, 70),
			isDark ? nvgRGB(22, 16, 30) : nvgRGB(22, 24, 30));
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, capX, capY, capW, capH, mm2px(0.65f));
		nvgFillPaint(args.vg, capGrad);
		nvgFill(args.vg);
		nvgStrokeColor(args.vg, isDark ? nvgRGBA(215, 180, 255, 140) : nvgRGBA(255, 255, 255, 90));
		nvgStrokeWidth(args.vg, 0.7f);
		nvgStroke(args.vg);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			auto* mod = static_cast<TModule*>(module);
			const bool isDark = resolveModuleDark(mod);
			const float w = box.size.x;
			const float h = box.size.y;
			const float cx = w * 0.5f;
			const float padY = mm2px(2.4f);
			const float trackTop = padY;
			const float trackBot = h - padY;
			const float trackH = trackBot - trackTop;
			const float norm = getNormValue();
			const float cy = trackBot - norm * trackH;
			const NVGcolor acc = isDark ? mAccentDark : mAccentLight;

			// Glowing fill bar below the cap
			if (norm > 0.01f) {
				const float fillH = std::max(0.f, trackBot - cy - mm2px(1.5f));
				if (fillH > 0.5f) {
					const float fillW = mm2px(1.05f);
					nvgBeginPath(args.vg);
					nvgRoundedRect(args.vg, cx - fillW * 0.5f, trackBot - fillH, fillW, fillH, fillW * 0.5f);
					nvgFillColor(args.vg, nvgRGBA(acc.r * 255, acc.g * 255, acc.b * 255, 225));
					nvgFill(args.vg);
				}
			}

			// Glowing indicator hairline across center of fader cap
			const float capLineW = mm2px(4.2f);
			nvgBeginPath(args.vg);
			nvgMoveTo(args.vg, cx - capLineW * 0.5f, cy);
			nvgLineTo(args.vg, cx + capLineW * 0.5f, cy);
			nvgStrokeColor(args.vg, nvgRGBA(acc.r * 255, acc.g * 255, acc.b * 255, 250));
			nvgStrokeWidth(args.vg, 1.35f);
			nvgStroke(args.vg);
		}
		app::SliderKnob::drawLayer(args, layer);
	}
};

} // namespace vsworld
