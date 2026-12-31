#pragma once
#include <rack.hpp>


using namespace rack;

// Declare the Plugin, defined in plugin.cpp
extern Plugin* pluginInstance;

// Global plugin-wide panel theme (0 = Follow Rack, 1 = Dark, 2 = Light), persisted in asset::user("VsWorld.json")
int getGlobalPanelTheme();
void setGlobalPanelTheme(int theme);
void loadGlobalSettings();
void saveGlobalSettings();

// Declare each Model, defined in each module source file
extern Model* modelXLimitJIAutotuner;
extern Model* modelXLimitMonzoVCO;
extern Model* modelXLimitChordScales;
extern Model* modelBrutalDrums;
extern Model* modelVsWorldBlank;
extern Model* modelXLimitJIAutotunerLegacy;
extern Model* modelXLimitJIVCO;
