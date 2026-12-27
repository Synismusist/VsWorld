#pragma once

#include <array>
#include <cstdint>

namespace vsworld {

static constexpr int EXPANDER_NUM_GENERATORS = 8;

struct AutotunerExpanderMessage {
	bool valid = false;
	uint64_t scaleVersion = 0;
	int tenneyMetric = 0;
	float rootVoltage = 0.f;
	std::array<int, EXPANDER_NUM_GENERATORS> h{{ 2, 3, 5, 7, 11, 13, 17, 19 }};
	std::array<int, EXPANDER_NUM_GENERATORS> s{{ 1, 1, 1, 1, 1, 1, 1, 1 }};
	std::array<int, EXPANDER_NUM_GENERATORS> lb{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
	std::array<int, EXPANDER_NUM_GENERATORS> ub{{ 0, 0, 0, 0, 0, 0, 0, 0 }};
};

} // namespace vsworld
