#include "plugin.hpp"
#include "VsWorldUi.hpp"
#include "BrutalDrumsDsp.hpp"

#include <osdialog.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

using namespace vsworld;

namespace {

struct BrutalDrums : Module {
	static constexpr int NUM_FADERS = 54;
	static constexpr int WAVE_BINS = 120;
	static constexpr float VOLUME_DEFAULT = 0.7498942f; // -5 dB
	static constexpr int PARTS = 5; // kick, rumble, grind, perc, tops
	static constexpr int GROUPS = PARTS - 1; // the ones that can be switched off

	enum ParamId {
		// The order on the panel is in the widget
		TUNE_PARAM,
		DROP_PARAM,
		FALL_PARAM,
		DECAY_PARAM,
		MIC_PARAM,
		SKIN_PARAM,
		PUNCH_PARAM,
		KNOCK_PARAM,
		KICK_DIRT_PARAM,
		BESSEL_PARAM,
		TENSION_PARAM,
		RUMBLE_PARAM,
		GROWL_PARAM,
		SPEED_PARAM,
		WHOOSH_PARAM,
		TONE_PARAM,
		DUCK_PARAM,
		RUMBLE_WIDTH_PARAM,
		GRIND_PARAM,
		PITCH_PARAM,
		DIRT_PARAM,
		CUT_PARAM,
		GROOVE_PARAM,
		SWELL_PARAM,
		SMEAR_PARAM,
		GRIND_WIDTH_PARAM,
		PERC_PARAM,
		PERC_PATTERN_PARAM,
		PERC_GHOSTS_PARAM,
		PERC_TUNE_PARAM,
		PERC_TONES_PARAM,
		PERC_DECAY_PARAM,
		PERC_SKIN_PARAM,
		WIRES_PARAM,
		PERC_ROOM_PARAM,
		PERC_DIRT_PARAM,
		PERC_WIDTH_PARAM,
		HATS_PARAM,
		RIDE_PARAM,
		PATTERN_PARAM,
		GHOSTS_PARAM,
		OPEN_PARAM,
		TOPS_PITCH_PARAM,
		TOPS_DIRT_PARAM,
		VOCODE_PARAM,
		STICK_PARAM,
		BEND_PARAM,
		METAL_PARAM,
		RING_PARAM,
		WASH_PARAM,
		TOPS_WIDTH_PARAM,
		HOLE_PARAM,
		DRIVE_PARAM,
		GLUE_PARAM,
		ENUMS(CV_PARAM, NUM_FADERS),
		TRIG_PARAM,
		VOLUME_PARAM,
		ENUMS(ON_PARAM, GROUPS), // rumble, grind, perc, tops
		FILL_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		TRIG_INPUT,
		CLK_INPUT,
		ACCENT_INPUT,
		VOCT_INPUT,
		ENUMS(CV_INPUT, NUM_FADERS),
		ENUMS(GATE_INPUT, GROUPS),
		EXT_L_INPUT,
		EXT_R_INPUT,
		FILL_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		KICK_OUTPUT,
		RUMBLE_L_OUTPUT,
		RUMBLE_R_OUTPUT,
		GRIND_L_OUTPUT,
		GRIND_R_OUTPUT,
		PERC_L_OUTPUT,
		PERC_R_OUTPUT,
		TOPS_L_OUTPUT,
		TOPS_R_OUTPUT,
		MIX_L_OUTPUT,
		MIX_R_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		TRIG_LIGHT,
		ENUMS(ON_LIGHT, GROUPS),
		FILL_LIGHT,
		LIGHTS_LEN
	};

	struct GrooveQuantity : ParamQuantity {
		std::string getString() override {
			static const char* names[4] = {"Straight", "Rolling", "Offbeat", "Gallop"};
			const float p = clamp(getValue(), 0.f, 1.f) * 3.f;
			const int i = std::min(static_cast<int>(p), 2);
			const float f = p - i;
			std::string text = f < 0.08f ? names[i] : (f > 0.92f ? names[i + 1] : string::f("%s > %s", names[i], names[i + 1]));
			return ParamQuantity::getString() + " (" + text + ")";
		}
	};

	brutaldrums::Engine mEngine;
	dsp::SchmittTrigger mTrig, mClk, mFill;
	dsp::BooleanTrigger mButton, mFillButton;
	dsp::SchmittTrigger mGate[GROUPS];
	std::atomic<bool> mOnTrigMode{true}; // on/off inputs: every trigger switches the button, instead of a gate that is on while high
	double mSinceTrig = 1e9;
	double mSinceClk = 1e9;
	double mClkBeforeHit = 1e9;
	int mParamCountdown = 0;
	float mTrigLight = 0.f;

	// For the display. Plain values, a torn frame does not matter
	std::array<std::atomic<float>, WAVE_BINS> mWave;
	std::array<std::atomic<float>, brutaldrums::SPHERE_TONES> mToneLevel;
	std::atomic<float> mMicNow{0.3f};
	std::atomic<float> mBeatPos{0.f};
	std::atomic<uint32_t> mHits{0};
	std::array<std::atomic<float>, 2> mOutPeak; // Volts, set back by the meter
	float mVolume = 1.f;
	float mBinPeak = 0.f;
	int mBin = 0;

	BrutalDrums() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		const brutaldrums::Params d;
		configParam(TUNE_PARAM, std::log2(30.f), std::log2(120.f), std::log2(d.tune), "Tune", " Hz", 2.f);
		configParam(DROP_PARAM, 1.f, 9.f, d.drop, "Drop (start pitch / end pitch)", "x");
		configParam(FALL_PARAM, std::log2(10.f), std::log2(120.f), std::log2(d.fall), "Fall time of the pitch", " ms", 2.f);
		configParam(DECAY_PARAM, std::log2(0.03f), std::log2(0.8f), std::log2(d.decay), "Kick decay", " ms", 2.f, 1000.f);
		configParam(MIC_PARAM, 0.f, 1.f, d.mic, "Microphone (center to wall)", "%", 0.f, 100.f);
		configParam(SKIN_PARAM, 0.2f, 2.f, d.skin, "Skin (distance of the tones)");
		configParam(PUNCH_PARAM, 0.f, 1.f, d.punch, "Punch (click, gap and slam of the body)", "%", 0.f, 100.f);
		configParam(KNOCK_PARAM, 0.f, 1.f, d.knock, "Knock (hard mids in the attack)", "%", 0.f, 100.f);
		configParam(KICK_DIRT_PARAM, 0.f, 1.f, d.kickDirt, "Kick distortion", "%", 0.f, 100.f);
		configParam(BESSEL_PARAM, 0.f, 1.f, d.bessel, "Bessel membrane layered over the kick", "%", 0.f, 100.f);
		configParam(TENSION_PARAM, 1.f, 4.f, d.tension, "Tension of the membrane (its lowest tone / Tune)", "x");
		configParam(RUMBLE_PARAM, 0.f, 1.f, d.rumble, "Rumble level", "%", 0.f, 100.f);
		configParam(GROWL_PARAM, 0.f, 1.f, d.growl, "Growl (smooth to lumpy)", "%", 0.f, 100.f);
		configParam(SPEED_PARAM, std::log2(20.f), std::log2(400.f), std::log2(d.speed), "Growl speed", " Hz", 2.f);
		configParam(WHOOSH_PARAM, 0.f, 1.f, d.whoosh, "Whoosh (noise in the rumble)", "%", 0.f, 100.f);
		configParam(TONE_PARAM, 0.f, 1.f, d.tone, "Rumble tone", "%", 0.f, 100.f);
		configParam(DUCK_PARAM, 0.f, 1.f, d.duck, "Duck (the kick pushes the rumble away)", "%", 0.f, 100.f);
		configParam(RUMBLE_WIDTH_PARAM, 0.f, 1.f, d.rumbleWidth, "Rumble width (stereo above the bass)", "%", 0.f, 100.f);
		configParam(GRIND_PARAM, 0.f, 1.f, d.grind, "Grind level", "%", 0.f, 100.f);
		configParam(PITCH_PARAM, std::log2(40.f), std::log2(400.f), std::log2(d.topHz), "Grind pitch", " Hz", 2.f);
		configParam(DIRT_PARAM, 0.f, 1.f, d.dirt, "Grind distortion", "%", 0.f, 100.f);
		configParam(CUT_PARAM, std::log2(150.f), std::log2(4000.f), std::log2(d.cut), "Grind low cut", " Hz", 2.f);
		configParam<GrooveQuantity>(GROOVE_PARAM, 0.f, 1.f, d.groove, "Grind groove", "%", 0.f, 100.f);
		configParam(SWELL_PARAM, 0.f, 1.f, d.swell, "Grind swell (hard to soft attack)", "%", 0.f, 100.f);
		configParam(SMEAR_PARAM, 0.f, 1.f, d.smear, "Grind smear (dry to washed out)", "%", 0.f, 100.f);
		configParam(GRIND_WIDTH_PARAM, 0.f, 1.f, d.grindWidth, "Grind width (stereo)", "%", 0.f, 100.f);
		configParam(PERC_PARAM, 0.f, 1.f, d.perc, "Perc level", "%", 0.f, 100.f);
		std::vector<std::string> beats;
		for (const auto& beat : brutaldrums::PERC_PATTERN) beats.push_back(beat.name);
		configSwitch(PERC_PATTERN_PARAM, 0.f, brutaldrums::PERC_PATTERNS - 1, d.percPattern, "Perc pattern", beats);
		configParam(PERC_GHOSTS_PARAM, 0.f, 1.f, d.percGhosts, "Perc ghosts (only the strong hits to all alike)", "%", 0.f, 100.f);
		configParam(PERC_TUNE_PARAM, std::log2(200.f), std::log2(1600.f), std::log2(d.percHz), "Perc tune", " Hz", 2.f);
		configParam(PERC_TONES_PARAM, 0.f, 1.f, d.percTones, "Perc tones (distance of the high and low hits)", "%", 0.f, 100.f);
		configParam(PERC_DECAY_PARAM, 0.f, 1.f, d.percDecay, "Perc decay", "%", 0.f, 100.f);
		configParam(PERC_SKIN_PARAM, 0.f, 1.f, d.percSkin, "Perc skin (dry thud to ringing membrane)", "%", 0.f, 100.f);
		configParam(WIRES_PARAM, 0.f, 1.f, d.wires, "Perc wires (snare)", "%", 0.f, 100.f);
		configParam(PERC_ROOM_PARAM, 0.f, 1.f, d.percRoom, "Perc room", "%", 0.f, 100.f);
		configParam(PERC_DIRT_PARAM, 0.f, 1.f, d.percDirt, "Perc dirt", "%", 0.f, 100.f);
		configParam(PERC_WIDTH_PARAM, 0.f, 1.f, d.percWidth, "Perc width (stereo)", "%", 0.f, 100.f);
		configParam(HATS_PARAM, 0.f, 1.f, d.hats, "Hats level", "%", 0.f, 100.f);
		configParam(RIDE_PARAM, 0.f, 1.f, d.ride, "Ride level", "%", 0.f, 100.f);
		std::vector<std::string> rhythms;
		for (const auto& rhythm : brutaldrums::TOPS_PATTERN) rhythms.push_back(rhythm.name);
		configSwitch(PATTERN_PARAM, 0.f, brutaldrums::TOPS_PATTERNS - 1, d.pattern, "Tops pattern", rhythms);
		configParam(GHOSTS_PARAM, 0.f, 1.f, d.ghosts, "Ghosts (only the strong hits to all alike)", "%", 0.f, 100.f);
		configParam(OPEN_PARAM, 0.f, 1.f, d.open, "Hats closed to open", "%", 0.f, 100.f);
		configParam(TOPS_PITCH_PARAM, 0.f, 1.f, d.topsPitch, "Tops pitch (hats and ride)", "%", 0.f, 100.f);
		configParam(TOPS_DIRT_PARAM, 0.f, 1.f, d.topsDirt, "Tops dirt (scratches)", "%", 0.f, 100.f);
		configParam(VOCODE_PARAM, 0.f, 1.f, d.vocode, "Tops vocode (hats and ride speak through a rough tone)", "%", 0.f, 100.f);
		configParam(STICK_PARAM, 0.f, 1.f, d.stick, "Hats stick (the hit before the metal)", "%", 0.f, 100.f);
		configParam(BEND_PARAM, 0.f, 1.f, d.bend, "Hats bend (harmonic to metallic overtones)", "%", 0.f, 100.f);
		configParam(METAL_PARAM, 0.f, 1.f, d.metal, "Hats metal (sizzling to ringing)", "%", 0.f, 100.f);
		configParam(RING_PARAM, 0.f, 1.f, d.ring, "Ride ring (short to long)", "%", 0.f, 100.f);
		configParam(WASH_PARAM, 0.f, 1.f, d.wash, "Ride wash (clear ping to wash)", "%", 0.f, 100.f);
		configParam(TOPS_WIDTH_PARAM, 0.f, 1.f, d.topsWidth, "Tops width (stereo of hats and ride)", "%", 0.f, 100.f);
		configParam(HOLE_PARAM, 0.f, 1.f, d.hole, "Hole in the lower mids", " dB", 0.f, -30.f);
		configParam(DRIVE_PARAM, 0.f, 1.f, d.drive, "Drive (kick, rumble and the external input)", "%", 0.f, 100.f);
		configParam(GLUE_PARAM, 0.f, 1.f, d.glue, "Glue (the bass wave squeezes the highs, parallel distortion)", "%", 0.f, 100.f);
		static const char* names[NUM_FADERS] = {
			"Tune", "Drop", "Fall", "Decay", "Mic", "Skin", "Punch", "Knock", "Kick dirt", "Bessel", "Tension",
			"Rumble level", "Growl", "Speed", "Whoosh", "Tone", "Duck", "Rumble width",
			"Grind level", "Grind pitch", "Grind dirt", "Grind low cut", "Grind groove", "Grind swell", "Grind smear", "Grind width",
			"Perc level", "Perc pattern", "Perc ghosts", "Perc tune", "Perc tones", "Perc decay", "Perc skin", "Perc wires", "Perc room", "Perc dirt", "Perc width",
			"Hats level", "Ride level", "Tops pattern", "Ghosts", "Hats open", "Tops pitch", "Tops dirt", "Tops vocode", "Hats stick", "Hats bend", "Hats metal", "Ride ring", "Ride wash", "Tops width",
			"Hole", "Drive", "Glue"
		};
		for (int i = 0; i < NUM_FADERS; i++) {
			configParam(CV_PARAM + i, -1.f, 1.f, 0.f, string::f("%s CV", names[i]), "%", 0.f, 100.f);
			configInput(CV_INPUT + i, string::f("%s CV", names[i]));
		}
		configButton(TRIG_PARAM, "Hit");
		// The gain is the square of the value. It can only turn down
		configParam(VOLUME_PARAM, 0.f, 1.f, +VOLUME_DEFAULT, "Volume of the mix", " dB", -10.f, 40.f)->randomizeEnabled = false;
		configInput(TRIG_INPUT, "Trigger (one per kick)");
		configInput(CLK_INPUT, "Clock for the patterns (16ths)")->description = "One pulse per 16th for grind, perc and tops. Without a cable the time between the last two kicks is one beat.";
		configInput(ACCENT_INPUT, "Accent (0..10 V)")->description = "Strength of the next hit. Full strength without a cable.";
		configInput(VOCT_INPUT, "Tune 1V/oct");
		configOutput(KICK_OUTPUT, "Kick");
		static const char* parts[GROUPS] = {"Rumble", "Grind", "Perc", "Tops"};
		for (int i = 0; i < GROUPS; i++) {
			configOutput(RUMBLE_L_OUTPUT + 2 * i, string::f("%s left", parts[i]))->description = "Mono without a cable in the right one";
			configOutput(RUMBLE_R_OUTPUT + 2 * i, string::f("%s right", parts[i]));
			configSwitch(ON_PARAM + i, 0.f, 1.f, 1.f, parts[i], {"Off", "On"})->randomizeEnabled = false;
			configInput(GATE_INPUT + i, string::f("%s trigger (each one switches the button)", parts[i]))->description = "Can be changed to a gate in the context menu.";
		}
		configButton(FILL_PARAM, "Fill")->description = "One bar with more and more hits of perc and tops, always the same.";
		configInput(FILL_INPUT, "Fill trigger")->description = "Starts a fill of one bar.";
		configInput(EXT_L_INPUT, "External left")->description = "Runs through drive and glue into the mix. Goes to both sides without a cable in the right one.";
		configInput(EXT_R_INPUT, "External right");
		configOutput(MIX_L_OUTPUT, "Mix left");
		configOutput(MIX_R_OUTPUT, "Mix right");
		for (auto& w : mWave) w.store(0.f, std::memory_order_relaxed);
		for (auto& t : mToneLevel) t.store(0.f, std::memory_order_relaxed);
		for (auto& p : mOutPeak) p.store(0.f, std::memory_order_relaxed);
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		mEngine.setSampleRate(e.sampleRate);
		mParamCountdown = 0;
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		mEngine.reset();
		mEngine.beat = 0.375f;
		mSinceTrig = mSinceClk = 1e9;
		mOnTrigMode.store(true, std::memory_order_relaxed);
		for (auto& w : mWave) w.store(0.f, std::memory_order_relaxed);
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "onTrig", json_boolean(mOnTrigMode.load(std::memory_order_relaxed)));
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (json_t* tJ = json_object_get(rootJ, "onTrig")) {
			mOnTrigMode.store(json_boolean_value(tJ), std::memory_order_relaxed);
		}
	}

	float faderValue(int i) {
		float v = params[i].getValue();
		if (inputs[CV_INPUT + i].isConnected()) {
			ParamQuantity* pq = paramQuantities[i];
			const float cv = inputs[CV_INPUT + i].getVoltage();
			v += (std::isfinite(cv) ? cv : 0.f) * 0.1f * params[CV_PARAM + i].getValue() * (pq->maxValue - pq->minValue);
			v = clamp(v, pq->minValue, pq->maxValue);
		}
		return v;
	}

	void updateParams() {
		readParams(mEngine.params);
	}

	void readParams(brutaldrums::Params& p) {
		const float voct = inputs[VOCT_INPUT].getVoltage();
		p.tune = clamp(std::exp2(faderValue(TUNE_PARAM) + (std::isfinite(voct) ? voct : 0.f)), 10.f, 1000.f);
		p.drop = faderValue(DROP_PARAM);
		p.fall = std::exp2(faderValue(FALL_PARAM));
		p.decay = std::exp2(faderValue(DECAY_PARAM));
		p.mic = faderValue(MIC_PARAM);
		p.skin = faderValue(SKIN_PARAM);
		p.punch = faderValue(PUNCH_PARAM);
		p.knock = faderValue(KNOCK_PARAM);
		p.kickDirt = faderValue(KICK_DIRT_PARAM);
		p.bessel = faderValue(BESSEL_PARAM);
		p.tension = faderValue(TENSION_PARAM);
		p.rumble = faderValue(RUMBLE_PARAM);
		p.growl = faderValue(GROWL_PARAM);
		p.speed = std::exp2(faderValue(SPEED_PARAM));
		p.whoosh = faderValue(WHOOSH_PARAM);
		p.tone = faderValue(TONE_PARAM);
		p.duck = faderValue(DUCK_PARAM);
		p.rumbleWidth = faderValue(RUMBLE_WIDTH_PARAM);
		p.grind = faderValue(GRIND_PARAM);
		p.topHz = std::exp2(faderValue(PITCH_PARAM));
		p.dirt = faderValue(DIRT_PARAM);
		p.cut = std::exp2(faderValue(CUT_PARAM));
		p.groove = faderValue(GROOVE_PARAM);
		p.swell = faderValue(SWELL_PARAM);
		p.smear = faderValue(SMEAR_PARAM);
		p.grindWidth = faderValue(GRIND_WIDTH_PARAM);
		p.perc = faderValue(PERC_PARAM);
		p.percPattern = faderValue(PERC_PATTERN_PARAM);
		p.percGhosts = faderValue(PERC_GHOSTS_PARAM);
		p.percHz = std::exp2(faderValue(PERC_TUNE_PARAM));
		p.percTones = faderValue(PERC_TONES_PARAM);
		p.percDecay = faderValue(PERC_DECAY_PARAM);
		p.percSkin = faderValue(PERC_SKIN_PARAM);
		p.wires = faderValue(WIRES_PARAM);
		p.percRoom = faderValue(PERC_ROOM_PARAM);
		p.percDirt = faderValue(PERC_DIRT_PARAM);
		p.percWidth = faderValue(PERC_WIDTH_PARAM);
		p.hats = faderValue(HATS_PARAM);
		p.ride = faderValue(RIDE_PARAM);
		p.pattern = faderValue(PATTERN_PARAM);
		p.ghosts = faderValue(GHOSTS_PARAM);
		p.open = faderValue(OPEN_PARAM);
		p.topsPitch = faderValue(TOPS_PITCH_PARAM);
		p.topsDirt = faderValue(TOPS_DIRT_PARAM);
		p.vocode = faderValue(VOCODE_PARAM);
		p.stick = faderValue(STICK_PARAM);
		p.bend = faderValue(BEND_PARAM);
		p.metal = faderValue(METAL_PARAM);
		p.ring = faderValue(RING_PARAM);
		p.wash = faderValue(WASH_PARAM);
		p.topsWidth = faderValue(TOPS_WIDTH_PARAM);
		p.hole = faderValue(HOLE_PARAM);
		p.drive = faderValue(DRIVE_PARAM);
		p.glue = faderValue(GLUE_PARAM);
	}

	// Renders the sound as it is set now, apart from the running engine. The first beats are played but not kept, so the
	// end of the file runs into its start. Returns false if a file could not be written
	bool exportWav(const std::string& path, int beats, bool separate) {
		std::unique_ptr<brutaldrums::Engine> engine(new brutaldrums::Engine);
		const float sr = mEngine.sampleRate;
		engine->setSampleRate(sr);
		readParams(engine->params);
		engine->beat = mEngine.beat;
		for (int i = 0; i < GROUPS; i++) {
			engine->partOn[i] = mEngine.partOn[i];
			engine->partGain[i] = engine->partOn[i] ? 1.f : 0.f;
		}
		const double beatFrames = static_cast<double>(engine->beat) * sr;
		std::array<std::vector<float>, 2 * PARTS + 1> sound; // mix, kick, rumble, grind, perc, tops, all but the kick left and right
		const int before = 8;
		const int64_t start = std::llround(before * beatFrames), end = std::llround((before + beats) * beatFrames);
		int beat = 0;
		for (int64_t i = 0; i < end; i++) {
			if (i == std::llround(beat * beatFrames)) {
				engine->trigger(1.f);
				beat++;
			}
			engine->process();
			if (i >= start) {
				const brutaldrums::Engine& e = *engine;
				const float out[2 * PARTS + 1] = {e.outLeft, e.outRight, e.outKick, e.outRumble + e.outRumbleSide, e.outRumble - e.outRumbleSide,
					e.outGrind + e.outGrindSide, e.outGrind - e.outGrindSide,
					e.outPerc + e.outPercSide, e.outPerc - e.outPercSide, e.outTops + e.outTopsSide, e.outTops - e.outTopsSide};
				for (int k = 0; k < 2 * PARTS + 1; k++) sound[k].push_back(std::isfinite(out[k]) ? out[k] : 0.f);
			}
		}
		// As loud as possible, separate files keep their balance
		float peak = 1e-6f;
		for (int k = separate ? 2 : 0; k < (separate ? 2 * PARTS + 1 : 2); k++) {
			for (float x : sound[k]) peak = std::max(peak, std::fabs(x));
		}
		const float gain = peak > 1e-5f ? 0.97f / peak : 1.f;
		const int rate = static_cast<int>(sr + 0.5f);
		if (!separate) {
			return writeWav(path, {&sound[0], &sound[1]}, gain, rate);
		}
		bool ok = true;
		for (int k = 0; k < PARTS; k++) {
			std::vector<const std::vector<float>*> channels = {&sound[k ? 1 + 2 * k : 2]};
			if (k) channels.push_back(&sound[2 + 2 * k]);
			ok = writeWav(separatePath(path, k), channels, gain, rate) && ok;
		}
		return ok;
	}

	static std::string separatePath(const std::string& path, int part) {
		static const char* parts[PARTS] = {" kick", " rumble", " grind", " perc", " tops"};
		return path.substr(0, path.size() - 4) + parts[part] + ".wav";
	}

	// 24 bit
	static bool writeWav(const std::string& path, const std::vector<const std::vector<float>*>& channels, float gain, int rate) {
		const uint32_t n = static_cast<uint32_t>(channels.size()), frames = static_cast<uint32_t>(channels[0]->size());
		const uint32_t bytes = frames * n * 3;
		std::vector<uint8_t> file;
		file.reserve(bytes + 45);
		auto text = [&](const char* t) { file.insert(file.end(), t, t + 4); };
		auto number = [&](uint32_t v, int size) {
			for (int i = 0; i < size; i++) file.push_back(static_cast<uint8_t>(v >> (8 * i)));
		};
		text("RIFF");
		number(36 + bytes + (bytes & 1), 4);
		text("WAVE");
		text("fmt ");
		number(16, 4);
		number(1, 2);
		number(n, 2);
		number(static_cast<uint32_t>(rate), 4);
		number(static_cast<uint32_t>(rate) * n * 3, 4);
		number(n * 3, 2);
		number(24, 2);
		text("data");
		number(bytes, 4);
		for (uint32_t i = 0; i < frames; i++) {
			for (const std::vector<float>* c : channels) {
				number(static_cast<uint32_t>(static_cast<int32_t>(std::lround(clamp((*c)[i] * gain, -1.f, 1.f) * 8388607.f))), 3);
			}
		}
		if (bytes & 1) file.push_back(0);
		FILE* f = std::fopen(path.c_str(), "wb");
		if (!f) return false;
		const bool written = std::fwrite(file.data(), 1, file.size(), f) == file.size();
		return std::fclose(f) == 0 && written;
	}

	float externalVoltage(int i) {
		const float v = inputs[i].getVoltageSum();
		return std::isfinite(v) ? clamp(v, -20.f, 20.f) : 0.f;
	}

	// Bypassed, only the sound from outside is left
	void processBypass(const ProcessArgs& args) override {
		for (Output& o : outputs) o.setVoltage(0.f);
		const float left = externalVoltage(EXT_L_INPUT);
		outputs[MIX_L_OUTPUT].setVoltage(left);
		outputs[MIX_R_OUTPUT].setVoltage(inputs[EXT_R_INPUT].isConnected() ? externalVoltage(EXT_R_INPUT) : left);
	}

	void process(const ProcessArgs& args) override {
		mSinceTrig += args.sampleTime;
		mSinceClk += args.sampleTime;
		if (--mParamCountdown <= 0) {
			mParamCountdown = 16;
			updateParams();
			mMicNow.store(mEngine.params.mic, std::memory_order_relaxed);
			for (int l = 0; l < brutaldrums::SPHERE_TONES; l++) {
				mToneLevel[l].store(mEngine.active ? mEngine.toneEnv[l] : 0.f, std::memory_order_relaxed);
			}
		}

		const bool onTrigMode = mOnTrigMode.load(std::memory_order_relaxed);
		for (int i = 0; i < GROUPS; i++) {
			Input& gate = inputs[GATE_INPUT + i];
			if (gate.isConnected() && mGate[i].process(gate.getVoltage(), 0.1f, 1.f) && onTrigMode) {
				params[ON_PARAM + i].setValue(params[ON_PARAM + i].getValue() > 0.5f ? 0.f : 1.f);
			}
			mEngine.partOn[i] = params[ON_PARAM + i].getValue() > 0.5f && (onTrigMode || !gate.isConnected() || mGate[i].isHigh());
			lights[ON_LIGHT + i].setBrightness(mEngine.partOn[i] ? 1.f : 0.f);
		}

		const bool fillTrig = mFill.process(inputs[FILL_INPUT].getVoltage(), 0.1f, 1.f);
		if (mFillButton.process(params[FILL_PARAM].getValue() > 0.5f) || fillTrig) {
			mEngine.startFill();
		}

		const bool clocked = inputs[CLK_INPUT].isConnected();
		mEngine.externalSteps = clocked;
		const bool clk = mClk.process(inputs[CLK_INPUT].getVoltage(), 0.1f, 1.f);
		bool hit = mTrig.process(inputs[TRIG_INPUT].getVoltage(), 0.1f, 1.f);
		const bool button = mButton.process(params[TRIG_PARAM].getValue() > 0.5f);
		if (hit || button) {
			// The distance between two kicks is a beat, as long as it can be one (60..240 BPM)
			if (hit && !clocked && mSinceTrig > 0.245 && mSinceTrig < 1.005) {
				mEngine.beat = static_cast<float>(mSinceTrig);
			}
			if (hit) mSinceTrig = 0.0;
			updateParams();
			float accent = 1.f;
			if (inputs[ACCENT_INPUT].isConnected()) {
				const float v = inputs[ACCENT_INPUT].getVoltage();
				accent = std::isfinite(v) ? clamp(v * 0.1f, 0.f, 1.f) : 0.f;
			}
			mEngine.trigger(accent);
			mClkBeforeHit = 0.0;
			mTrigLight = 1.f;
			mBin = 0;
			mBinPeak = 0.f;
			mHits.fetch_add(1, std::memory_order_relaxed);
		} else {
			mClkBeforeHit += args.sampleTime;
		}
		if (clk && clocked) {
			if (mSinceClk > 0.04 && mSinceClk < 0.26) {
				mEngine.beat = static_cast<float>(4.0 * mSinceClk);
			}
			mSinceClk = 0.0;
			// A clock pulse right after the kick is the first 16th, which the kick has already played
			if (mClkBeforeHit > 0.005) {
				mEngine.clockStep();
			}
		}

		const float ext[2] = {externalVoltage(EXT_L_INPUT), externalVoltage(EXT_R_INPUT)};
		mEngine.extOn = inputs[EXT_L_INPUT].isConnected() || inputs[EXT_R_INPUT].isConnected();
		mEngine.extLeft = 0.2f * ext[0];
		mEngine.extRight = 0.2f * (inputs[EXT_R_INPUT].isConnected() ? ext[1] : ext[0]);

		mEngine.process();
		lights[FILL_LIGHT].setBrightness(mEngine.fillBeat >= 0 ? 1.f : 0.f);

		outputs[KICK_OUTPUT].setVoltage(5.f * mEngine.outKick);
		const float parts[GROUPS][2] = {{mEngine.outRumble, mEngine.outRumbleSide}, {mEngine.outGrind, mEngine.outGrindSide}, {mEngine.outPerc, mEngine.outPercSide}, {mEngine.outTops, mEngine.outTopsSide}};
		for (int i = 0; i < GROUPS; i++) {
			Output& right = outputs[RUMBLE_R_OUTPUT + 2 * i];
			const float side = right.isConnected() ? parts[i][1] : 0.f;
			outputs[RUMBLE_L_OUTPUT + 2 * i].setVoltage(5.f * (parts[i][0] + side));
			right.setVoltage(5.f * (parts[i][0] - side));
		}
		const float knob = clamp(params[VOLUME_PARAM].getValue(), 0.f, 1.f);
		const float volume = knob * knob;
		mVolume += (mEngine.active || mEngine.extOn ? std::min(1.f, args.sampleTime * 200.f) : 1.f) * (volume - mVolume);
		const float mix[2] = {5.f * mVolume * mEngine.outLeft, 5.f * mVolume * mEngine.outRight};
		for (int c = 0; c < 2; c++) {
			outputs[MIX_L_OUTPUT + c].setVoltage(mix[c]);
			if (std::fabs(mix[c]) > mOutPeak[c].load(std::memory_order_relaxed)) {
				mOutPeak[c].store(std::fabs(mix[c]), std::memory_order_relaxed);
			}
		}

		// One beat of the sum for the display
		const float mid = 0.5f * (mEngine.outLeft + mEngine.outRight);
		mBinPeak = std::max(mBinPeak, std::fabs(mid));
		if (mEngine.active) {
			const float pos = static_cast<float>(mEngine.time) / mEngine.beat;
			mBeatPos.store(pos, std::memory_order_relaxed);
			const int bin = static_cast<int>(pos * WAVE_BINS);
			if (bin > mBin && mBin < WAVE_BINS) {
				mWave[mBin].store(mBinPeak, std::memory_order_relaxed);
				mBin++;
				mBinPeak = 0.f;
			}
		}
		mTrigLight = std::max(0.f, mTrigLight - args.sampleTime * 8.f);
		lights[TRIG_LIGHT].setBrightness(mTrigLight);
	}
};

// Cross-section of the sphere with its microphone, below it one beat of the sum
struct SphereDisplay : OpaqueWidget {
	BrutalDrums* mModule = nullptr;
	uint32_t mLastHits = 0;
	double mHitTime = -10.0;
	bool mDragging = false;
	Vec mDragPos;
	float mOldMic = 0.f;

	Vec center() const {
		return Vec(box.size.x * 0.5f, mm2px(21.5f));
	}
	static float radius() {
		return mm2px(13.6f);
	}
	static Vec micDirection() { // 40 degrees away from the hit at the top
		return Vec(0.643f, -0.766f);
	}
	bool isDark() const {
		return resolveModuleDark(mModule);
	}

	void step() override {
		if (mModule) {
			const uint32_t hits = mModule->mHits.load(std::memory_order_relaxed);
			if (hits != mLastHits) {
				mLastHits = hits;
				mHitTime = system::getTime();
			}
		}
		OpaqueWidget::step();
	}

	void draw(const DrawArgs& args) override {
		drawOledBezel(args.vg, box.size.x, box.size.y, isDark());
		OpaqueWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			drawSphere(args.vg);
			drawWave(args.vg);
		}
		OpaqueWidget::drawLayer(args, layer);
	}

	void drawSphere(NVGcontext* vg) {
		static const float shape[brutaldrums::SPHERE_TONES] = {0.05f, 0.05f, 0.055f, 0.045f, 0.035f, 0.028f};
		const Vec c = center();
		const float r = radius();
		const float skin = mModule ? mModule->mEngine.params.skin : brutaldrums::Params().skin;
		const float mic = mModule ? mModule->mMicNow.load(std::memory_order_relaxed) : brutaldrums::Params().mic;
		const double since = system::getTime() - mHitTime;
		float amp[brutaldrums::SPHERE_TONES];
		for (int l = 0; l < brutaldrums::SPHERE_TONES; l++) {
			// Slow motion: the real tones are far too fast to see
			const float level = (mModule && since < 2.0) ? std::exp(-static_cast<float>(since) * (5.f + 1.5f * l)) : 0.f;
			amp[l] = shape[l] * level * std::cos(6.2832f * static_cast<float>(since) * 5.f * std::sqrt(1.f + skin * skin * l * (l + 1)));
		}
		const float glow = mModule ? clamp(std::exp(-static_cast<float>(since) * 6.f), 0.f, 1.f) : 0.35f;

		// Pressure inside, brightest right after the hit
		nvgBeginPath(vg);
		nvgCircle(vg, c.x, c.y, r);
		nvgFillPaint(vg, nvgRadialGradient(vg, c.x, c.y, 0.f, r, nvgRGBA(255, 170, 60, 20 + 90 * glow), nvgRGBA(170, 0, 255, 10 + 30 * glow)));
		nvgFill(vg);

		// The skin: r = R (1 + sum of P_l(cos angle)), the hit comes from the top
		nvgBeginPath(vg);
		for (int i = 0; i <= 96; i++) {
			const float a = 6.28319f * i / 96.f;
			const float x = std::cos(a);
			float p0 = 1.f, p1 = x, d = amp[0] + amp[1] * x;
			for (int l = 2; l < brutaldrums::SPHERE_TONES; l++) {
				const float p2 = ((2 * l - 1) * x * p1 - (l - 1) * p0) / l;
				d += amp[l] * p2;
				p0 = p1;
				p1 = p2;
			}
			const float rr = r * (1.f - d);
			const Vec p(c.x + rr * std::sin(a), c.y - rr * x);
			if (i == 0) nvgMoveTo(vg, p.x, p.y);
			else nvgLineTo(vg, p.x, p.y);
		}
		nvgClosePath(vg);
		nvgStrokeColor(vg, nvgRGBA(255, 178, 64, 235));
		nvgStrokeWidth(vg, 1.6f);
		nvgStroke(vg);

		// Where it is hit
		const float ty = c.y - r - mm2px(1.3f);
		nvgBeginPath(vg);
		nvgMoveTo(vg, c.x, ty);
		nvgLineTo(vg, c.x - mm2px(1.1f), ty - mm2px(1.8f));
		nvgLineTo(vg, c.x + mm2px(1.1f), ty - mm2px(1.8f));
		nvgClosePath(vg);
		nvgFillColor(vg, nvgRGBA(255, 255, 255, 90 + 165 * glow));
		nvgFill(vg);

		// Path of the microphone and the microphone
		const Vec dir = micDirection();
		const Vec m = c.plus(dir.mult(r * 0.95f * mic));
		nvgBeginPath(vg);
		nvgMoveTo(vg, c.x, c.y);
		nvgLineTo(vg, c.x + dir.x * r * 0.95f, c.y + dir.y * r * 0.95f);
		nvgStrokeColor(vg, nvgRGBA(200, 150, 255, 80));
		nvgStrokeWidth(vg, 0.8f);
		nvgStroke(vg);
		nvgBeginPath(vg);
		nvgCircle(vg, c.x, c.y, 1.3f);
		nvgFillColor(vg, nvgRGBA(200, 150, 255, 130));
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgCircle(vg, m.x, m.y, mm2px(2.6f));
		nvgFillPaint(vg, nvgRadialGradient(vg, m.x, m.y, 0.f, mm2px(2.6f), nvgRGBA(200, 110, 255, 150), nvgRGBA(200, 110, 255, 0)));
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgCircle(vg, m.x, m.y, mm2px(1.15f));
		nvgFillColor(vg, nvgRGB(236, 215, 255));
		nvgFill(vg);

		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (font) {
			const float hz = mModule ? mModule->mEngine.params.tune : brutaldrums::Params().tune;
			const float bpm = mModule ? 60.f / mModule->mEngine.beat : 160.f;
			drawOledCenteredText(vg, font->handle, box.size.x * 0.27f, mm2px(41.3f), string::f("%.1f Hz", hz).c_str(), 10.5f, nvgRGBA(255, 204, 130, 240));
			drawOledCenteredText(vg, font->handle, box.size.x * 0.73f, mm2px(41.3f), string::f("%.0f BPM", bpm).c_str(), 10.5f, nvgRGBA(212, 184, 255, 240));
		}
	}

	void drawWave(NVGcontext* vg) {
		const float x0 = mm2px(2.6f), x1 = box.size.x - mm2px(2.6f);
		const float cy = mm2px(57.8f), h = mm2px(11.f);
		// The four 16ths
		for (int s = 0; s <= 4; s++) {
			const float x = x0 + (x1 - x0) * s / 4.f;
			nvgBeginPath(vg);
			nvgMoveTo(vg, x, cy - h);
			nvgLineTo(vg, x, cy + h);
			nvgStrokeColor(vg, nvgRGBA(190, 110, 255, s % 4 == 0 ? 95 : 48));
			nvgStrokeWidth(vg, 0.7f);
			nvgStroke(vg);
		}
		if (!mModule) {
			return;
		}
		nvgBeginPath(vg);
		nvgMoveTo(vg, x0, cy);
		for (int side = 0; side < 2; side++) {
			for (int i = 0; i < BrutalDrums::WAVE_BINS; i++) {
				const int b = side ? BrutalDrums::WAVE_BINS - 1 - i : i;
				const float v = clamp(mModule->mWave[b].load(std::memory_order_relaxed), 0.f, 1.f);
				nvgLineTo(vg, x0 + (x1 - x0) * (b + 0.5f) / BrutalDrums::WAVE_BINS, cy + (side ? h : -h) * v);
			}
		}
		nvgClosePath(vg);
		nvgFillPaint(vg, nvgLinearGradient(vg, x0, 0.f, x1, 0.f, nvgRGBA(255, 170, 60, 215), nvgRGBA(185, 70, 255, 215)));
		nvgFill(vg);
		const float pos = mModule->mBeatPos.load(std::memory_order_relaxed);
		if (pos < 1.f && system::getTime() - mHitTime < 1.5) {
			nvgBeginPath(vg);
			nvgRect(vg, x0 + (x1 - x0) * pos - 0.5f, cy - h, 1.f, 2.f * h);
			nvgFillColor(vg, nvgRGBA(255, 255, 255, 150));
			nvgFill(vg);
		}
	}

	// Drag the microphone
	void onButton(const ButtonEvent& e) override {
		if (mModule && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && (e.mods & RACK_MOD_MASK) == 0
			&& e.pos.minus(center()).norm() <= radius() * 1.15f) {
			mDragPos = e.pos;
			e.consume(this);
			return;
		}
		if (e.button == GLFW_MOUSE_BUTTON_LEFT) {
			Widget::onButton(e); // the rest of the display moves the module
			return;
		}
		OpaqueWidget::onButton(e);
	}

	void onDragStart(const DragStartEvent& e) override {
		if (mModule && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			mDragging = true;
			mOldMic = mModule->params[BrutalDrums::MIC_PARAM].getValue();
			moveMic();
		}
	}

	void onDragMove(const DragMoveEvent& e) override {
		if (mDragging && mModule) {
			mDragPos = mDragPos.plus(e.mouseDelta.div(getAbsoluteZoom()));
			moveMic();
		}
	}

	void onDragEnd(const DragEndEvent& e) override {
		if (!mDragging || !mModule) {
			return;
		}
		mDragging = false;
		const float now = mModule->params[BrutalDrums::MIC_PARAM].getValue();
		if (now != mOldMic) {
			history::ParamChange* h = new history::ParamChange;
			h->name = "move microphone";
			h->moduleId = mModule->id;
			h->paramId = BrutalDrums::MIC_PARAM;
			h->oldValue = mOldMic;
			h->newValue = now;
			APP->history->push(h);
		}
	}

	void moveMic() {
		const float along = mDragPos.minus(center()).dot(micDirection()) / (radius() * 0.95f);
		APP->engine->setParamValue(mModule, BrutalDrums::MIC_PARAM, clamp(along, 0.f, 1.f));
	}
};

// Peak of the mix outputs in volts, red above 5 V
struct LevelDisplay : OpaqueWidget {
	static constexpr float FULL = 10.f; // Volts at the right end

	BrutalDrums* mModule = nullptr;
	float mBar[2] = {4.3f, 3.9f}, mHold[2] = {4.8f, 4.6f}; // For the module browser
	double mHoldTime[2] = {};
	double mLastTime = 0.0;

	void setModule(BrutalDrums* module) {
		mModule = module;
		if (module) mBar[0] = mBar[1] = mHold[0] = mHold[1] = 0.f;
	}

	void step() override {
		if (mModule) {
			const double now = system::getTime();
			const float fall = std::exp(-clamp(static_cast<float>(now - mLastTime), 0.f, 1.f) / 0.12f);
			mLastTime = now;
			for (int c = 0; c < 2; c++) {
				const float peak = mModule->mOutPeak[c].exchange(0.f, std::memory_order_relaxed);
				mBar[c] = std::max(peak, mBar[c] * fall);
				if (peak >= mHold[c] || now - mHoldTime[c] > 1.5) {
					mHold[c] = mBar[c] < 0.005f ? 0.f : mBar[c];
					mHoldTime[c] = now;
				}
			}
		}
		OpaqueWidget::step();
	}

	void draw(const DrawArgs& args) override {
		drawOledBezel(args.vg, box.size.x, box.size.y, resolveModuleDark(mModule));
		OpaqueWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) drawLevel(args.vg);
		OpaqueWidget::drawLayer(args, layer);
	}

	void drawLevel(NVGcontext* vg) {
		const NVGcolor red = nvgRGB(255, 70, 80);
		const float x0 = mm2px(7.f), x1 = box.size.x - mm2px(3.4f), w = x1 - x0, h = mm2px(2.5f);
		const float xLimit = x0 + w * 5.f / FULL;
		const float ys[2] = {mm2px(10.f), mm2px(13.8f)};
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		const bool hasFont = font && font->handle >= 0;

		for (int c = 0; c < 2; c++) {
			nvgBeginPath(vg);
			nvgRect(vg, x0, ys[c], w, h);
			nvgFillColor(vg, nvgRGBA(190, 110, 255, 38));
			nvgFill(vg);
			const float x = x0 + w * clamp(mBar[c] / FULL, 0.f, 1.f);
			if (x > x0) {
				nvgBeginPath(vg);
				nvgRect(vg, x0, ys[c], std::min(x, xLimit) - x0, h);
				nvgFillPaint(vg, nvgLinearGradient(vg, x0, 0.f, xLimit, 0.f, nvgRGB(185, 70, 255), nvgRGB(255, 170, 60)));
				nvgFill(vg);
			}
			if (x > xLimit) {
				nvgBeginPath(vg);
				nvgRect(vg, xLimit, ys[c], x - xLimit, h);
				nvgFillColor(vg, red);
				nvgFill(vg);
			}
			if (mHold[c] > 0.f) {
				nvgBeginPath(vg);
				nvgRect(vg, x0 + w * clamp(mHold[c] / FULL, 0.f, 1.f) - 0.6f, ys[c], 1.2f, h);
				nvgFillColor(vg, mHold[c] > 5.f ? red : nvgRGB(255, 255, 255));
				nvgFill(vg);
			}
		}
		nvgBeginPath(vg);
		nvgRect(vg, xLimit - 0.5f, ys[0] - mm2px(0.9f), 1.f, ys[1] + h - ys[0] + mm2px(1.8f));
		nvgFillColor(vg, nvgRGBA(255, 255, 255, 190));
		nvgFill(vg);

		if (!hasFont) return;
		nvgFontFaceId(vg, font->handle);
		nvgTextLetterSpacing(vg, 0.f);
		nvgFontSize(vg, 10.f);
		nvgFillColor(vg, nvgRGB(200, 170, 240));
		nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(vg, mm2px(4.6f), ys[0] + 0.5f * h, "L", nullptr);
		nvgText(vg, mm2px(4.6f), ys[1] + 0.5f * h, "R", nullptr);
		nvgText(vg, xLimit, mm2px(19.3f), "5 V", nullptr);

		const float volume = mModule ? mModule->params[BrutalDrums::VOLUME_PARAM].getValue() : +BrutalDrums::VOLUME_DEFAULT;
		const float db = 40.f * std::log10(clamp(volume, 1e-4f, 1.f));
		const std::string gain = db < -80.f ? "-inf dB" : string::f("%.1f dB", db > -0.05f ? 0.f : db);
		const float peak = std::max(mHold[0], mHold[1]);
		nvgFontSize(vg, 14.f);
		nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
		nvgText(vg, mm2px(3.6f), mm2px(5.4f), gain.c_str(), nullptr);
		nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
		nvgFillColor(vg, peak > 5.f ? red : nvgRGB(255, 178, 70));
		nvgText(vg, x1, mm2px(5.4f), string::f("%.2f V", peak).c_str(), nullptr);
	}
};

// Lit in the colour of its group while the group is on, the last one is the fill
template <int GROUP>
struct GroupLight : GrayModuleLightWidget {
	GroupLight() {
		static const NVGcolor colors[5] = {nvgRGB(255, 85, 100), nvgRGB(85, 205, 255), nvgRGB(245, 225, 70), nvgRGB(105, 235, 125), nvgRGB(190, 110, 255)};
		addBaseColor(colors[GROUP]);
	}
};

template <int GROUP>
struct GroupButton : LightButton<PB61303, PB61303Light<GroupLight<GROUP>>> {
	GroupButton() {
		this->momentary = false;
		this->latch = true;
	}
};

struct FillButton : LightButton<PB61303, PB61303Light<GroupLight<4>>> {
	FillButton() {
		this->momentary = true;
		this->latch = false;
	}
};

// Name of the on/off jacks, "Trig" while they take triggers
struct OnJackLabel : Widget {
	BrutalDrums* mModule = nullptr;
	std::shared_ptr<Svg> mSvgs[2][2]; // [dark][trigger]

	OnJackLabel() {
		box.size = mm2px(Vec(12.f, 4.f));
		// Same outlines (Arial Bold) as the labels in the panel SVG
		static const char* paths[2] = {
			"M4.4472 2.6210V2.3557H5.1326V2.9830Q5.0327 3.0797 4.8431 3.1533Q4.6535 3.2269 4.4590 3.2269Q4.2120 3.2269 4.0283 3.1232Q3.8446 3.0195 3.7522 2.8267Q3.6598 2.6339 3.6598 2.4072Q3.6598 2.1612 3.7629 1.9700Q3.8661 1.7788 4.0648 1.6768Q4.2163 1.5983 4.4418 1.5983Q4.7351 1.5983 4.9000 1.7213Q5.0649 1.8443 5.1122 2.0613L4.7963 2.1204Q4.7630 2.0044 4.6712 1.9373Q4.5793 1.8701 4.4418 1.8701Q4.2334 1.8701 4.1104 2.0022Q3.9875 2.1344 3.9875 2.3943Q3.9875 2.6747 4.1121 2.8149Q4.2367 2.9551 4.4386 2.9551Q4.5385 2.9551 4.6390 2.9159Q4.7394 2.8767 4.8114 2.8208V2.6210ZM5.6493 2.4072 5.3753 2.3578Q5.4215 2.1924 5.5343 2.1129Q5.6471 2.0334 5.8695 2.0334Q6.0714 2.0334 6.1703 2.0812Q6.2691 2.1290 6.3094 2.2026Q6.3497 2.2762 6.3497 2.4728L6.3464 2.8251Q6.3464 2.9755 6.3609 3.0469Q6.3754 3.1184 6.4152 3.2000H6.1166Q6.1047 3.1699 6.0875 3.1108Q6.0800 3.0840 6.0768 3.0754Q5.9995 3.1506 5.9114 3.1882Q5.8233 3.2258 5.7234 3.2258Q5.5472 3.2258 5.4457 3.1302Q5.3442 3.0346 5.3442 2.8885Q5.3442 2.7918 5.3904 2.7161Q5.4366 2.6403 5.5198 2.6000Q5.6031 2.5598 5.7599 2.5297Q5.9715 2.4899 6.0532 2.4556V2.4255Q6.0532 2.3385 6.0102 2.3014Q5.9672 2.2644 5.8480 2.2644Q5.7674 2.2644 5.7223 2.2960Q5.6772 2.3277 5.6493 2.4072ZM6.0532 2.6521Q5.9952 2.6715 5.8695 2.6983Q5.7438 2.7252 5.7051 2.7510Q5.6460 2.7929 5.6460 2.8573Q5.6460 2.9207 5.6933 2.9669Q5.7406 3.0131 5.8136 3.0131Q5.8953 3.0131 5.9694 2.9594Q6.0242 2.9186 6.0414 2.8595Q6.0532 2.8208 6.0532 2.7123ZM7.1704 2.0592V2.2998H6.9641V2.7596Q6.9641 2.8992 6.9700 2.9223Q6.9759 2.9454 6.9969 2.9604Q7.0178 2.9755 7.0479 2.9755Q7.0898 2.9755 7.1693 2.9465L7.1951 3.1807Q7.0898 3.2258 6.9566 3.2258Q6.8750 3.2258 6.8094 3.1984Q6.7439 3.1710 6.7133 3.1275Q6.6827 3.0840 6.6708 3.0099Q6.6612 2.9572 6.6612 2.7972V2.2998H6.5226V2.0592H6.6612V1.8325L6.9641 1.6563V2.0592ZM8.0405 2.8369 8.3413 2.8874Q8.2833 3.0528 8.1581 3.1393Q8.0330 3.2258 7.8450 3.2258Q7.5474 3.2258 7.4045 3.0313Q7.2917 2.8756 7.2917 2.6382Q7.2917 2.3546 7.4400 2.1940Q7.5882 2.0334 7.8149 2.0334Q8.0695 2.0334 8.2167 2.2015Q8.3638 2.3696 8.3574 2.7166H7.6011Q7.6043 2.8509 7.6742 2.9255Q7.7440 3.0002 7.8482 3.0002Q7.9191 3.0002 7.9674 2.9615Q8.0158 2.9229 8.0405 2.8369ZM8.0577 2.5318Q8.0544 2.4008 7.9900 2.3326Q7.9255 2.2644 7.8332 2.2644Q7.7343 2.2644 7.6699 2.3363Q7.6054 2.4083 7.6065 2.5318Z",
			"M4.4370 3.2000V1.8916H3.9697V1.6252H5.2212V1.8916H4.7550V3.2000ZM5.7132 3.2000H5.4113V2.0592H5.6917V2.2214Q5.7637 2.1064 5.8211 2.0699Q5.8786 2.0334 5.9517 2.0334Q6.0548 2.0334 6.1504 2.0903L6.0569 2.3535Q5.9807 2.3041 5.9151 2.3041Q5.8518 2.3041 5.8077 2.3390Q5.7637 2.3739 5.7384 2.4652Q5.7132 2.5565 5.7132 2.8477ZM6.2804 1.9045V1.6252H6.5822V1.9045ZM6.2804 3.2000V2.0592H6.5822V3.2000ZM6.8637 3.2752 7.2085 3.3171Q7.2171 3.3772 7.2482 3.3998Q7.2912 3.4320 7.3836 3.4320Q7.5018 3.4320 7.5608 3.3966Q7.6006 3.3729 7.6210 3.3203Q7.6350 3.2827 7.6350 3.1817V3.0152Q7.4996 3.2000 7.2934 3.2000Q7.0635 3.2000 6.9292 3.0056Q6.8239 2.8520 6.8239 2.6231Q6.8239 2.3363 6.9620 2.1849Q7.1000 2.0334 7.3052 2.0334Q7.5168 2.0334 7.6543 2.2192V2.0592H7.9368V3.0829Q7.9368 3.2849 7.9035 3.3848Q7.8702 3.4847 7.8101 3.5416Q7.7499 3.5985 7.6495 3.6308Q7.5490 3.6630 7.3954 3.6630Q7.1054 3.6630 6.9840 3.5636Q6.8626 3.4643 6.8626 3.3117Q6.8626 3.2967 6.8637 3.2752ZM7.1333 2.6060Q7.1333 2.7875 7.2037 2.8718Q7.2740 2.9562 7.3771 2.9562Q7.4878 2.9562 7.5641 2.8697Q7.6403 2.7832 7.6403 2.6135Q7.6403 2.4362 7.5673 2.3503Q7.4942 2.2644 7.3825 2.2644Q7.2740 2.2644 7.2037 2.3487Q7.1333 2.4330 7.1333 2.6060Z"
		};
		for (int dark = 0; dark < 2; dark++) {
			for (int trig = 0; trig < 2; trig++) {
				mSvgs[dark][trig] = std::make_shared<Svg>();
				mSvgs[dark][trig]->loadString(std::string("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"12mm\" height=\"4mm\" viewBox=\"0 0 12 4\"><path d=\"")
					+ paths[trig] + "\" fill=\"" + (dark ? "#ffffff" : "#000000") + "\" /></svg>");
			}
		}
	}

	void draw(const DrawArgs& args) override {
		const bool trig = !mModule || mModule->mOnTrigMode.load(std::memory_order_relaxed);
		const auto& svg = mSvgs[resolveModuleDark(mModule)][trig];
		if (svg->handle) window::svgDraw(args.vg, svg->handle);
	}
};

struct BrutalDrumsWidget : ModuleWidget {
	using Screw = VsScrew<BrutalDrums>;
	using Port = VsPort<BrutalDrums>;
	using Slider = VsSlider<BrutalDrums>;
	bool mShownTrigMode = true;

	BrutalDrumsWidget(BrutalDrums* module) {
		setModule(module);
		setPanel(new VsPanel<BrutalDrums>(module, pluginInstance, "res/BrutalDrums.svg", "res/BrutalDrums-dark.svg", 4));

		for (int i = 0; i < 4; i++) {
			Screw* s = createWidget<Screw>(Vec(i & 1 ? box.size.x - 2 * RACK_GRID_WIDTH : RACK_GRID_WIDTH, i & 2 ? RACK_GRID_HEIGHT - RACK_GRID_WIDTH : 0));
			s->setModule(module);
			addChild(s);
		}

		SphereDisplay* display = createWidget<SphereDisplay>(mm2px(Vec(4.6f, 21.3f)));
		display->box.size = mm2px(Vec(36.f, 72.3f));
		display->mModule = module;
		addChild(display);

		static const NVGcolor dark[6] = {nvgRGB(255, 178, 70), nvgRGB(255, 105, 118), nvgRGB(105, 220, 255), nvgRGB(245, 230, 95), nvgRGB(125, 235, 140), nvgRGB(196, 120, 255)};
		static const NVGcolor light[6] = {nvgRGB(230, 135, 20), nvgRGB(225, 58, 72), nvgRGB(30, 155, 225), nvgRGB(205, 180, 0), nvgRGB(35, 165, 75), nvgRGB(145, 70, 235)};
		// Width and level are at the right end of a group. LINE is a gap with a line inside a group, GROUP the one between groups
		enum { LINE = -1, GROUP = -2 };
		using B = BrutalDrums;
		static const int order[] = {
			B::TUNE_PARAM, B::DROP_PARAM, B::FALL_PARAM, B::DECAY_PARAM, B::MIC_PARAM, B::SKIN_PARAM, B::PUNCH_PARAM, B::KNOCK_PARAM,
			B::KICK_DIRT_PARAM, B::BESSEL_PARAM, B::TENSION_PARAM, GROUP,
			B::GROWL_PARAM, B::SPEED_PARAM, B::WHOOSH_PARAM, B::TONE_PARAM, B::DUCK_PARAM, LINE, B::RUMBLE_WIDTH_PARAM, B::RUMBLE_PARAM, GROUP,
			B::PITCH_PARAM, B::DIRT_PARAM, B::CUT_PARAM, B::GROOVE_PARAM, B::SWELL_PARAM, B::SMEAR_PARAM, LINE, B::GRIND_WIDTH_PARAM, B::GRIND_PARAM, GROUP,
			B::PERC_PATTERN_PARAM, B::PERC_GHOSTS_PARAM, LINE, B::PERC_TUNE_PARAM, B::PERC_TONES_PARAM, B::PERC_DECAY_PARAM, B::PERC_SKIN_PARAM,
			B::WIRES_PARAM, B::PERC_ROOM_PARAM, B::PERC_DIRT_PARAM, LINE, B::PERC_WIDTH_PARAM, B::PERC_PARAM, GROUP,
			// Both, hats, ride, mix
			B::PATTERN_PARAM, B::GHOSTS_PARAM, B::TOPS_PITCH_PARAM, B::TOPS_DIRT_PARAM, B::VOCODE_PARAM, LINE, B::OPEN_PARAM, B::STICK_PARAM, B::BEND_PARAM, B::METAL_PARAM, LINE,
			B::RING_PARAM, B::WASH_PARAM, LINE, B::TOPS_WIDTH_PARAM, B::HATS_PARAM, B::RIDE_PARAM, GROUP,
			B::HOLE_PARAM, B::DRIVE_PARAM, B::GLUE_PARAM
		};
		float x = 46.6f;
		int group = 0;
		for (int i : order) {
			if (i < 0) {
				x += i == LINE ? 1.3f : 2.43f;
				group += i == GROUP;
				continue;
			}
			Slider* s = createParamCentered<Slider>(mm2px(Vec(x, 42.f)), module, i);
			s->configure(Vec(7.2f, 40.f), dark[group], light[group], 0.5f, 9);
			addParam(s);
			addParam(createParamCentered<Trimpot>(mm2px(Vec(x, 74.2f)), module, BrutalDrums::CV_PARAM + i));
			addInput(createInputCentered<Port>(mm2px(Vec(x, 85.8f)), module, BrutalDrums::CV_INPUT + i));
			x += 9.7f;
		}

		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<YellowLight>>>(
			mm2px(Vec(11.7f, 111.5f)), module, BrutalDrums::TRIG_PARAM, BrutalDrums::TRIG_LIGHT));
		for (int i = 0; i < 4; i++) {
			addInput(createInputCentered<Port>(mm2px(Vec(22.3f + 11.5f * i, 111.5f)), module, BrutalDrums::TRIG_INPUT + i));
		}
		for (int i = 0; i < BrutalDrums::OUTPUTS_LEN; i++) {
			addOutput(createOutputCentered<Port>(mm2px(Vec(99.f + 12.5f * i, 111.5f)), module, i));
		}
		addInput(createInputCentered<Port>(mm2px(Vec(68.3f, 111.5f)), module, BrutalDrums::EXT_L_INPUT));
		addInput(createInputCentered<Port>(mm2px(Vec(79.8f, 111.5f)), module, BrutalDrums::EXT_R_INPUT));

		addParam(createParamCentered<RoundHugeBlackKnob>(mm2px(Vec(247.5f, 109.3f)), module, BrutalDrums::VOLUME_PARAM));
		LevelDisplay* level = createWidget<LevelDisplay>(mm2px(Vec(263.f, 100.f)));
		level->box.size = mm2px(Vec(56.f, 22.5f));
		level->setModule(module);
		addChild(level);

		addOnButton<0>(module, 352.f);
		addOnButton<1>(module, 388.f);
		addOnButton<2>(module, 424.f);
		addOnButton<3>(module, 460.f);
		addParam(createLightParamCentered<FillButton>(mm2px(Vec(496.f, 111.5f)), module, BrutalDrums::FILL_PARAM, BrutalDrums::FILL_LIGHT));
		addInput(createInputCentered<Port>(mm2px(Vec(508.5f, 111.5f)), module, BrutalDrums::FILL_INPUT));
	}

	template <int GROUP>
	void addOnButton(BrutalDrums* module, float x) {
		addParam(createLightParamCentered<GroupButton<GROUP>>(mm2px(Vec(x, 111.5f)), module, BrutalDrums::ON_PARAM + GROUP, BrutalDrums::ON_LIGHT + GROUP));
		addInput(createInputCentered<Port>(mm2px(Vec(x + 12.5f, 111.5f)), module, BrutalDrums::GATE_INPUT + GROUP));
		OnJackLabel* label = createWidget<OnJackLabel>(mm2px(Vec(x + 6.5f, 116.9f)));
		label->mModule = module;
		addChild(label);
	}

	void step() override {
		if (BrutalDrums* module = getModule<BrutalDrums>()) {
			const bool trig = module->mOnTrigMode.load(std::memory_order_relaxed);
			if (trig != mShownTrigMode) {
				mShownTrigMode = trig;
				static const char* parts[BrutalDrums::GROUPS] = {"Rumble", "Grind", "Perc", "Tops"};
				for (int i = 0; i < BrutalDrums::GROUPS; i++) {
					PortInfo* info = module->inputInfos[BrutalDrums::GATE_INPUT + i];
					info->name = string::f(trig ? "%s trigger (each one switches the button)" : "%s gate (on while high)", parts[i]);
					info->description = trig ? "Can be changed to a gate in the context menu." : "Can be changed to a trigger in the context menu.";
				}
			}
		}
		ModuleWidget::step();
	}

	static void exportDialog(BrutalDrums* module, int beats, bool separate) {
		const std::string name = string::f("BrutalDrums %.0f BPM.wav", 60.f / module->mEngine.beat);
		osdialog_filters* filters = osdialog_filters_parse("WAV:wav");
		char* chosen = osdialog_file(OSDIALOG_SAVE, nullptr, name.c_str(), filters);
		osdialog_filters_free(filters);
		if (!chosen) return;
		std::string path = chosen;
		std::free(chosen);
		if (string::lowercase(system::getExtension(path)) != ".wav") {
			path += ".wav";
			if (!separate && system::exists(path) && !osdialog_message(OSDIALOG_WARNING, OSDIALOG_OK_CANCEL, "This file already exists. Replace it?")) return;
		}
		if (separate) {
			// The dialog has only asked about the name without the parts
			for (int k = 0; k < BrutalDrums::PARTS; k++) {
				if (!system::exists(BrutalDrums::separatePath(path, k))) continue;
				if (!osdialog_message(OSDIALOG_WARNING, OSDIALOG_OK_CANCEL, "Files with these names already exist. Replace them?")) return;
				break;
			}
		}
		if (!module->exportWav(path, beats, separate)) {
			osdialog_message(OSDIALOG_ERROR, OSDIALOG_OK, "The WAV file could not be written.");
		}
	}

	void appendContextMenu(Menu* menu) override {
		BrutalDrums* module = getModule<BrutalDrums>();
		if (!module) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("On/off inputs", module->mOnTrigMode.load(std::memory_order_relaxed) ? "Trigger" : "Gate", [=](Menu* sub) {
			static const char* labels[2] = {"Trigger (each one switches the button)", "Gate (on while high)"};
			for (int i = 0; i < 2; i++) {
				sub->addChild(createCheckMenuItem(labels[i], "",
					[=]() { return module->mOnTrigMode.load(std::memory_order_relaxed) == (i == 0); },
					[=]() { module->mOnTrigMode.store(i == 0, std::memory_order_relaxed); }
				));
			}
		}));
		menu->addChild(createSubmenuItem("Export WAV loop", "", [=](Menu* sub) {
			sub->addChild(createMenuLabel(string::f("Current sound at %.0f BPM", 60.f / module->mEngine.beat)));
			sub->addChild(createMenuItem("Mix, 2 beats", "", [=]() { exportDialog(module, 2, false); }));
			sub->addChild(createMenuItem("Mix, 1 bar", "", [=]() { exportDialog(module, 4, false); }));
			sub->addChild(createMenuItem("Mix, 4 bars", "", [=]() { exportDialog(module, 16, false); }));
			sub->addChild(createMenuItem("Kick, rumble, grind, perc and tops in separate files, 1 bar", "", [=]() { exportDialog(module, 4, true); }));
		}));
		appendGlobalPanelThemeMenu(menu);
	}
};

} // namespace

Model* modelBrutalDrums = createModel<BrutalDrums, BrutalDrumsWidget>("BrutalDrums");
