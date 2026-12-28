#pragma once

#include <array>
#include <cstdint>

namespace vsworld {

static constexpr int EXPANDER_NUM_GENERATORS = 8;

struct AutotunerExpanderMessage {
	bool valid = false;
	uint8_t sourceType = 0; // 0 = X-Limit JI Autotuner, 1 = X-Limit Chord Scales
	uint64_t scaleVersion = 0;
	int tenneyMetric = 0;
	float rootVoltage = 0.f;
	bool gateConnected = false;
	uint16_t activeMask = 0xFFFFu;
	int voutChannels = 1;
	std::array<float, 16> vout{};
	bool hasVoutD = false;
	std::array<double, 16> voutD{};
	bool hasMelody = false;
	int melodyChannels = 1;
	std::array<float, 16> melodyVout{};
	std::array<double, 16> melodyVoutD{};
	bool melodyGateConnected = false;
	uint16_t melodyActiveMask = 0xFFFFu;
	std::array<int, EXPANDER_NUM_GENERATORS> h{{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	std::array<int, EXPANDER_NUM_GENERATORS> s{{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	std::array<int, EXPANDER_NUM_GENERATORS> lb{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
	std::array<int, EXPANDER_NUM_GENERATORS> ub{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
};

// Shared prime-equivalence mapping for Tenney metric (indices 0..2 preserved for patch compatibility)
inline int ignoredPrimeForTenneyMetric(int metric) {
	switch (metric) {
		case 0: return 2;  // 2:1 Octave-equivalent (default)
		case 1: return 0;  // Full Tenney (all primes)
		case 2: return 3;  // 3:1 Tritave-equivalent (Bohlen-Pierce)
		case 3: return 5;  // 5:1-equivalent
		case 4: return 7;  // 7:1-equivalent
		case 5: return 11; // 11:1-equivalent
		case 6: return 13; // 13:1-equivalent
		case 7: return 17; // 17:1-equivalent
		case 8: return 19; // 19:1-equivalent
		default: return 2;
	}
}

} // namespace vsworld
