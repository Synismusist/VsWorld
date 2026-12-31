#include "plugin.hpp"
#include <atomic>
#include <cstdio>


Plugin* pluginInstance;

namespace {
std::atomic<int> gPanelTheme{1}; // 0 = Follow Rack, 1 = Dark (default), 2 = Light
}

int getGlobalPanelTheme() {
	return clamp(gPanelTheme.load(std::memory_order_relaxed), 0, 2);
}

void saveGlobalSettings() {
	std::string path = asset::user("VsWorld.json");
	json_t* rootJ = json_object();
	json_object_set_new(rootJ, "panelTheme", json_integer(getGlobalPanelTheme()));
	FILE* file = std::fopen(path.c_str(), "w");
	if (file) {
		json_dumpf(rootJ, file, JSON_INDENT(2) | JSON_REAL_PRECISION(9));
		std::fclose(file);
	}
	json_decref(rootJ);
}

void loadGlobalSettings() {
	std::string path = asset::user("VsWorld.json");
	FILE* file = std::fopen(path.c_str(), "r");
	if (!file) {
		return;
	}
	json_error_t error;
	json_t* rootJ = json_loadf(file, 0, &error);
	std::fclose(file);
	if (!rootJ) {
		return;
	}
	json_t* themeJ = json_object_get(rootJ, "panelTheme");
	if (themeJ) {
		gPanelTheme.store(clamp(static_cast<int>(json_integer_value(themeJ)), 0, 2), std::memory_order_relaxed);
	}
	json_decref(rootJ);
}

void setGlobalPanelTheme(int theme) {
	gPanelTheme.store(clamp(theme, 0, 2), std::memory_order_relaxed);
	saveGlobalSettings();
}


void init(Plugin* p) {
	pluginInstance = p;
	loadGlobalSettings();

	// Add modules here
	p->addModel(modelXLimitJIAutotuner);
	p->addModel(modelXLimitMonzoVCO);
	p->addModel(modelXLimitChordScales);
	p->addModel(modelBrutalDrums);
	p->addModel(modelVsWorldBlank);
	p->addModel(modelXLimitJIAutotunerLegacy);
	p->addModel(modelXLimitJIVCO);

	// Any other plugin initialization may go here.
	// As an alternative, consider lazy-loading assets and lookup tables when your module is created to reduce startup times of Rack.
}
