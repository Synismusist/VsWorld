#pragma once

#include <rack.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace vsworld {

using namespace rack;

// ---------------------------------------------------------------------------
// Seamless 3D Cylindrical Simplex fBm Nebula + Stardust Backdrop (cached once)
// Autotuner (slot 0: x in [0, 172.72]) and Monzo VCO (slot 1: x in [172.72, 314.96])
// share one continuous 360-degree cylinder so both Autotuner|Monzo and Monzo|Autotuner
// transition seamlessly across module borders with zero repetition or x-symmetry.
// ---------------------------------------------------------------------------
namespace cosmic {

static constexpr float AUTOTUNER_W_MM = 172.72f;
static constexpr float MONZO_W_MM = 142.24f;
static constexpr float TOTAL_W_MM = AUTOTUNER_W_MM + MONZO_W_MM;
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

struct CachedSlot {
	NVGcontext* vg = nullptr;
	int imageHandle = 0;
};

inline int getOrCreateTexture(NVGcontext* vg, int slot) {
	static CachedSlot cache[2];
	slot = (slot == 1) ? 1 : 0;
	if (cache[slot].vg == vg && cache[slot].imageHandle > 0) {
		return cache[slot].imageHandle;
	}

	const float xStart = (slot == 0) ? 0.f : AUTOTUNER_W_MM;
	const float wMm = (slot == 0) ? AUTOTUNER_W_MM : MONZO_W_MM;
	const int texW = (slot == 0) ? 1020 : 840;
	const int texH = 760;

	// Compute smooth domain-warped 3D Cylindrical Simplex fBm at half resolution (fast ~6 ms once!)
	const int lowW = texW / 2;
	const int lowH = texH / 2;
	const float L = 56.f;
	const float R = TOTAL_W_MM / (2.f * static_cast<float>(M_PI) * L);
	const float twoPiOverTot = 2.f * static_cast<float>(M_PI) / TOTAL_W_MM;

	std::vector<float> lowR(lowW * lowH);
	std::vector<float> lowG(lowW * lowH);
	std::vector<float> lowB(lowW * lowH);
	std::vector<float> lowNeb(lowW * lowH);

	for (int y = 0; y < lowH; y++) {
		const float yMm = (static_cast<float>(y) + 0.5f) * (PANEL_H_MM / static_cast<float>(lowH));
		const float nz = yMm / L;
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

	// Splat fine, calm cosmic stardust pinpoints directly onto retina buffer (no big LED-like blobs!)
	static const float starPalette[8][3] = {
		{226.f, 212.f, 255.f},
		{248.f, 240.f, 255.f},
		{242.f, 184.f, 106.f},
		{228.f, 134.f,  84.f},
		{232.f,  76.f, 112.f},
		{196.f,  52.f,  88.f},
		{106.f, 162.f, 234.f},
		{188.f,  94.f, 232.f}
	};

	uint32_t rng = (slot == 0) ? 0x56A1337Bu : 0x8C3D91E5u;
	const int nStars = static_cast<int>(texW * texH * 0.0032f);
	for (int s = 0; s < nStars; s++) {
		float sx = 2.f + rand01(rng) * static_cast<float>(texW - 4);
		float sy = 2.f + rand01(rng) * static_cast<float>(texH - 4);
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
		float rad = (tier < 0.84f) ? (0.50f + rand01(rng) * 0.45f) : (0.95f + rand01(rng) * 0.50f);
		float alpha = (tier < 0.84f) ? (0.14f + rand01(rng) * 0.30f) : (0.28f + rand01(rng) * 0.32f);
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
				float w = alpha * std::exp(-(dx * dx + dy * dy) * inv2Sig2);
				int idx = py * texW + px;
				bufR[idx] = bufR[idx] * (1.f - w) + cr * w;
				bufG[idx] = bufG[idx] * (1.f - w) + cg * w;
				bufB[idx] = bufB[idx] * (1.f - w) + cb * w;
			}
		}
	}

	// Quantize to RGBA8 with 1-LSB ordered dither (zero banding!)
	static const float bayer4[4][4] = {
		{ 0.f/16.f,  8.f/16.f,  2.f/16.f, 10.f/16.f},
		{12.f/16.f,  4.f/16.f, 14.f/16.f,  6.f/16.f},
		{ 3.f/16.f, 11.f/16.f,  1.f/16.f,  9.f/16.f},
		{15.f/16.f,  7.f/16.f, 13.f/16.f,  5.f/16.f}
	};

	std::vector<uint8_t> rgba(texW * texH * 4);
	for (int y = 0; y < texH; y++) {
		for (int x = 0; x < texW; x++) {
			int idx = y * texW + x;
			float d = bayer4[y & 3][x & 3] - 0.5f;
			rgba[idx * 4 + 0] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bufR[idx] + d)));
			rgba[idx * 4 + 1] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bufG[idx] + d)));
			rgba[idx * 4 + 2] = static_cast<uint8_t>(std::max(0.f, std::min(255.f, bufB[idx] + d)));
			rgba[idx * 4 + 3] = 255;
		}
	}

	int handle = nvgCreateImageRGBA(vg, texW, texH, 0, rgba.data());
	cache[slot].vg = vg;
	cache[slot].imageHandle = handle;
	return handle;
}

} // namespace cosmic

inline void drawCosmicBackdrop(NVGcontext* vg, float w, float h, int slot) {
	int img = cosmic::getOrCreateTexture(vg, slot);
	if (img <= 0) {
		nvgBeginPath(vg);
		nvgRect(vg, 0.f, 0.f, w, h);
		nvgFillColor(vg, nvgRGB(17, 0, 25));
		nvgFill(vg);
		return;
	}
	NVGpaint p = nvgImagePattern(vg, 0.f, 0.f, w, h, 0.f, img, 1.f);
	nvgBeginPath(vg);
	nvgRect(vg, 0.f, 0.f, w, h);
	nvgFillPaint(vg, p);
	nvgFill(vg);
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

struct MmBox {
	float x0, y0, x1, y1;
};

inline bool inAnyMmBox(float x, float y, const MmBox* boxes, int count) {
	for (int i = 0; i < count; i++) {
		if (x >= boxes[i].x0 && x <= boxes[i].x1 && y >= boxes[i].y0 && y <= boxes[i].y1) {
			return true;
		}
	}
	return false;
}

inline const std::vector<TwinkleStar>& getTwinkleStars(int slot) {
	static std::vector<TwinkleStar> stars[2];
	slot = (slot == 1) ? 1 : 0;
	if (!stars[slot].empty()) {
		return stars[slot];
	}

	// Avoid opaque panels, controls, and text labels so every glint sits cleanly in open nebula backdrop
	static const MmBox autoAvoid[] = {
		{  3.8f, 10.5f, 169.0f, 94.2f }, // headers, 8-row table, tuning circle
		{  3.8f, 99.2f,  48.2f, 123.2f }, // In box
		{ 50.0f, 99.8f, 113.0f, 124.5f }, // Guess / Remap / Chord / Tenney controls & labels
		{115.2f, 99.2f, 134.8f, 123.2f }, // Out box
		{ 60.0f,  2.5f, 113.0f,  9.5f }, // Title
		{  5.0f, 94.0f,  68.0f,  99.2f }, // column labels
		{137.0f, 107.5f, 167.0f, 115.5f }, // V's World + icon
		{  0.0f,  0.0f,  13.0f,  13.0f }, // top-left stripes & screw
		{160.0f,  0.0f, 172.72f,  8.0f }, // top-right screw
		{  0.0f,121.0f,  12.0f, 128.5f }, // bottom-left screw
		{160.0f,121.0f, 172.72f,128.5f }  // bottom-right screw
	};
	static const MmBox monzoAvoid[] = {
		{  3.8f, 10.5f, 138.4f, 18.2f }, // headers
		{  3.8f, 20.8f,  70.8f, 94.2f }, // 8-row table
		{ 73.2f, 20.8f, 138.4f, 65.2f }, // Spectrum OLED
		{ 73.5f, 65.0f, 138.2f, 78.2f }, // Link + Lattice dropdown
		{ 75.0f, 80.0f, 136.5f, 95.0f }, // Partials / Spread / Tilt / Tenney knobs & labels
		{  3.8f, 99.2f,  48.8f, 123.2f }, // In box
		{ 50.5f,102.5f,  73.5f, 119.5f }, // Pitch & Fine knobs & labels
		{ 76.4f, 99.2f, 104.6f, 123.2f }, // Out box
		{ 46.0f,  2.5f,  96.5f,  9.5f }, // Title
		{  5.0f, 94.0f,  65.0f,  99.2f }, // column labels
		{107.0f,107.5f, 137.0f, 115.5f }, // V's World + icon
		{  0.0f,  0.0f,  13.0f,  13.0f }, // top-left stripes & screw
		{130.0f,  0.0f, 142.24f,  8.0f }, // top-right screw
		{  0.0f,121.0f,  12.0f, 128.5f }, // bottom-left screw
		{130.0f,121.0f, 142.24f,128.5f }  // bottom-right screw
	};

	static const uint8_t palette[6][3] = {
		{245, 238, 255}, // crisp starlight white-violet
		{255, 214, 138}, // warm gold glint
		{255, 130, 162}, // redshifted rose-crimson glint
		{142, 206, 255}, // soft ice-sapphire glint
		{222, 148, 255}, // soft lavender-magenta glint
		{255, 182, 124}  // warm amber starlight
	};

	const float wMm = (slot == 0) ? AUTOTUNER_W_MM : MONZO_W_MM;
	const MmBox* avoid = (slot == 0) ? autoAvoid : monzoAvoid;
	const int avoidCount = (slot == 0)
		? static_cast<int>(sizeof(autoAvoid) / sizeof(autoAvoid[0]))
		: static_cast<int>(sizeof(monzoAvoid) / sizeof(monzoAvoid[0]));

	uint32_t rng = (slot == 0) ? 0x71E4A93Du : 0x3B9F2C61u;
	const int target = (slot == 0) ? 30 : 26;
	int tries = 0;

	while (static_cast<int>(stars[slot].size()) < target && tries < 4000) {
		tries++;
		float xm = 2.0f + rand01(rng) * (wMm - 4.0f);
		float ym = 2.0f + rand01(rng) * (PANEL_H_MM - 4.0f);
		if (inAnyMmBox(xm, ym, avoid, avoidCount)) {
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

inline void drawCosmicTwinkles(NVGcontext* vg, float w, float h, int slot) {
	const auto& stars = cosmic::getTwinkleStars(slot);
	if (stars.empty()) {
		return;
	}

	// Strictly at most one glint per >= 5 seconds (epoch = 7.5 s, jitter <= 1.2 s -> min gap 6.3 s).
	// Offset slot 1 by half an epoch so Autotuner & Monzo VCO never flash in lockstep.
	const double epochLen = 7.5;
	const double shifted = rack::system::getTime() + (slot == 1 ? 3.75 : 0.0);
	const int64_t epoch = static_cast<int64_t>(std::floor(shifted / epochLen));
	const double epochT = shifted - static_cast<double>(epoch) * epochLen;

	uint32_t hVal = static_cast<uint32_t>(epoch * 2654435761LL) ^ (slot == 1 ? 0x9E3779B9u : 0x517CC1B7u);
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

	// 1. Soft pinpoint radial halo
	const float haloR = rad * (1.25f + 0.55f * intensity);
	NVGpaint halo = nvgRadialGradient(
		vg, cx, cy, 0.f, haloR,
		nvgRGBA(st.r, st.g, st.b, static_cast<unsigned char>(105.f * intensity)),
		nvgRGBA(st.r, st.g, st.b, 0)
	);
	nvgBeginPath(vg);
	nvgCircle(vg, cx, cy, haloR);
	nvgFillPaint(vg, halo);
	nvgFill(vg);

	// 2. Delicate 4-point celestial sparkle cross
	const float arm = rad * (0.75f + 0.55f * intensity);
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
	nvgStrokeColor(vg, nvgRGBA(st.r, st.g, st.b, static_cast<unsigned char>(175.f * intensity)));
	nvgStrokeWidth(vg, 0.65f);
	nvgStroke(vg);

	// 3. Crisp tiny starlight core
	const float coreR = mm2px(0.16f + 0.08f * intensity);
	nvgBeginPath(vg);
	nvgCircle(vg, cx, cy, coreR);
	nvgFillColor(vg, nvgRGBA(255, 250, 255, static_cast<unsigned char>(235.f * intensity)));
	nvgFill(vg);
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
		"Follow Rack (default)",
		"Dark",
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

template <typename TModule>
struct VsPanel : SvgPanel {
	TModule* mModule = nullptr;
	std::shared_ptr<Svg> mLightSvg;
	std::shared_ptr<Svg> mDarkSvg;
	int mCosmicSlot = 1;

	VsPanel(TModule* module, Plugin* plugin, const std::string& lightPath, const std::string& darkPath, int cosmicSlot = 1)
		: mModule(module), mCosmicSlot(cosmicSlot) {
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
			drawCosmicTwinkles(args.vg, box.size.x, box.size.y, mCosmicSlot);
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

} // namespace vsworld
