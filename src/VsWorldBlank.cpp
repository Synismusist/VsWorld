#include "plugin.hpp"
#include "VsWorldUi.hpp"

namespace {

static constexpr int BLANK_MIN_HP = 2;
static constexpr int BLANK_MAX_HP = 60;
static constexpr int BLANK_DEFAULT_HP = 10;

struct VsWorldBlank : Module {
	int hp = BLANK_DEFAULT_HP;
	bool showLogo = true;
	bool showStripes = false;
	float starOffset = -1.f; // < 0 means assign golden-ratio staggered slice on widget creation

	VsWorldBlank() {
		config(0, 0, 0, 0);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		hp = BLANK_DEFAULT_HP;
		showLogo = true;
		showStripes = false;
	}

	json_t* dataToJson() override {
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "hp", json_integer(hp));
		json_object_set_new(rootJ, "showLogo", json_boolean(showLogo));
		json_object_set_new(rootJ, "showStripes", json_boolean(showStripes));
		if (starOffset >= 0.f) {
			json_object_set_new(rootJ, "starOffset", json_real(starOffset));
		}
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		if (json_t* hpJ = json_object_get(rootJ, "hp")) {
			hp = clamp(static_cast<int>(json_integer_value(hpJ)), BLANK_MIN_HP, BLANK_MAX_HP);
		}
		if (json_t* logoJ = json_object_get(rootJ, "showLogo")) {
			showLogo = json_boolean_value(logoJ);
		}
		if (json_t* stripesJ = json_object_get(rootJ, "showStripes")) {
			showStripes = json_boolean_value(stripesJ);
		}
		if (json_t* offJ = json_object_get(rootJ, "starOffset")) {
			starOffset = static_cast<float>(json_number_value(offJ));
			starOffset = starOffset - std::floor(starOffset);
		}
	}
};

struct CosmicBlankPanelWidget : widget::TransparentWidget {
	VsWorldBlank* module = nullptr;
	uint32_t mTwinkleSeed = 0u;
	float mFallbackOffset = 0.22f;

	CosmicBlankPanelWidget() {
		mTwinkleSeed = vsworld::nextTwinkleInstanceSeed();
		mFallbackOffset = std::fmod(static_cast<float>(mTwinkleSeed) * 0.6180339887f, 1.f);
	}

	float getStarOffsetFrac() const {
		if (module && module->starOffset >= 0.f) {
			return module->starOffset;
		}
		return mFallbackOffset;
	}

	void draw(const DrawArgs& args) override {
		const float patW = mm2px(vsworld::cosmic::BLANK_W_MM);
		const float xOff = getStarOffsetFrac() * patW;

		nvgSave(args.vg);
		nvgScissor(args.vg, 0.f, 0.f, box.size.x, box.size.y);

		// Seamless cosmic dark-mode nebula + stardust backdrop (1:1 aspect ratio at any HP width!)
		vsworld::drawCosmicBackdropOffset(args.vg, box.size.x, box.size.y, 3, patW, xOff);

		// Optional V's World signature gold-orange accent stripes on the left edge
		if (module && module->showStripes) {
			const NVGcolor gold = nvgRGB(0xff, 0xaa, 0x00);
			auto drawPoly = [&](const float pts[][2], int n) {
				nvgBeginPath(args.vg);
				nvgMoveTo(args.vg, mm2px(pts[0][0]), mm2px(pts[0][1]));
				for (int i = 1; i < n; i++) {
					nvgLineTo(args.vg, mm2px(pts[i][0]), mm2px(pts[i][1]));
				}
				nvgClosePath(args.vg);
				nvgFillColor(args.vg, gold);
				nvgFill(args.vg);
			};
			static const float topCorner[4][2] = {
				{0.f, 7.719f}, {8.460f, 0.f}, {12.960f, 0.f}, {0.f, 11.825f}
			};
			drawPoly(topCorner, 4);
			for (int k = 0; k < 3; k++) {
				const float dy = static_cast<float>(k) * 15.f;
				const float side[5][2] = {
					{3.896f, 50.187f + dy},
					{4.600f, 50.958f + dy},
					{4.600f, 53.651f + dy},
					{0.000f, 57.848f + dy},
					{0.000f, 53.742f + dy}
				};
				drawPoly(side, 5);
			}
		}

		// Subtle crisp dark panel edge border matching V's World dark modules
		nvgBeginPath(args.vg);
		nvgRect(args.vg, 0.5f, 0.5f, box.size.x - 1.f, box.size.y - 1.f);
		nvgStrokeColor(args.vg, nvgRGBA(160, 88, 255, 42));
		nvgStrokeWidth(args.vg, 1.f);
		nvgStroke(args.vg);

		nvgRestore(args.vg);
		TransparentWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			const float patW = mm2px(vsworld::cosmic::BLANK_W_MM);
			const float xOff = getStarOffsetFrac() * patW;

			nvgSave(args.vg);
			nvgScissor(args.vg, 0.f, 0.f, box.size.x, box.size.y);
			vsworld::drawCosmicStarGlowOffset(args.vg, box.size.x, box.size.y, 3, patW, xOff);
			vsworld::drawCosmicTwinkles(args.vg, box.size.x, box.size.y, 3, mTwinkleSeed);
			nvgRestore(args.vg);
		}
		TransparentWidget::drawLayer(args, layer);
	}
};

struct CosmicBlankResizeHandle : widget::OpaqueWidget {
	bool right = false;
	Vec dragPos;
	Rect originalBox;

	CosmicBlankResizeHandle() {
		box.size = Vec(RACK_GRID_WIDTH * 0.5f, RACK_GRID_HEIGHT);
	}

	void onDragStart(const DragStartEvent& e) override {
		if (e.button != GLFW_MOUSE_BUTTON_LEFT)
			return;
		dragPos = APP->scene->rack->getMousePos();
		ModuleWidget* mw = getAncestorOfType<ModuleWidget>();
		assert(mw);
		originalBox = mw->box;
	}

	void onDragMove(const DragMoveEvent& e) override {
		ModuleWidget* mw = getAncestorOfType<ModuleWidget>();
		assert(mw);
		auto* mod = dynamic_cast<VsWorldBlank*>(mw->module);

		Vec newDragPos = APP->scene->rack->getMousePos();
		float deltaX = newDragPos.x - dragPos.x;

		Rect newBox = originalBox;
		const float minWidth = BLANK_MIN_HP * RACK_GRID_WIDTH;
		const float maxWidth = BLANK_MAX_HP * RACK_GRID_WIDTH;

		if (right) {
			newBox.size.x += deltaX;
			newBox.size.x = std::round(newBox.size.x / RACK_GRID_WIDTH) * RACK_GRID_WIDTH;
			newBox.size.x = clamp(newBox.size.x, minWidth, maxWidth);
		}
		else {
			newBox.size.x -= deltaX;
			newBox.size.x = std::round(newBox.size.x / RACK_GRID_WIDTH) * RACK_GRID_WIDTH;
			newBox.size.x = clamp(newBox.size.x, minWidth, maxWidth);
			newBox.pos.x = originalBox.pos.x + originalBox.size.x - newBox.size.x;
		}

		// Apply width and resolve rack collisions smoothly
		const float prevWidth = mw->box.size.x;
		const int newHp = clamp(static_cast<int>(std::round(newBox.size.x / RACK_GRID_WIDTH)), BLANK_MIN_HP, BLANK_MAX_HP);
		mw->box.size.x = newHp * RACK_GRID_WIDTH;
		if (!APP->scene->rack->requestModulePos(mw, newBox.pos)) {
			// Revert to previous valid width if colliding with a neighbor
			mw->box.size.x = prevWidth;
		}
		else if (mod) {
			mod->hp = newHp;
		}
	}

	void onHover(const HoverEvent& e) override {
		OpaqueWidget::onHover(e);
		e.consume(this);
	}
};

struct VsWorldBlankWidget : ModuleWidget {
	CosmicBlankPanelWidget* mPanel = nullptr;
	widget::SvgWidget* mWordmark = nullptr;
	widget::SvgWidget* mIcon = nullptr;
	CosmicBlankResizeHandle* mLeftHandle = nullptr;
	CosmicBlankResizeHandle* mRightHandle = nullptr;
	Widget* mTopLeftScrew = nullptr;
	Widget* mTopRightScrew = nullptr;
	Widget* mBottomLeftScrew = nullptr;
	Widget* mBottomRightScrew = nullptr;
	int mLayoutHp = -1;
	bool mLayoutLogo = true;

	VsWorldBlankWidget(VsWorldBlank* module) {
		setModule(module);
		const int initHp = module ? clamp(module->hp, BLANK_MIN_HP, BLANK_MAX_HP) : BLANK_DEFAULT_HP;
		box.size = Vec(initHp * RACK_GRID_WIDTH, RACK_GRID_HEIGHT);

		mPanel = new CosmicBlankPanelWidget();
		mPanel->module = module;
		mPanel->box.size = box.size;
		addChild(mPanel);

		if (module && module->starOffset < 0.f) {
			module->starOffset = mPanel->mFallbackOffset;
		}

		// Brand SVG wordmark ("V's World" + Wolf) and standalone Wolf icon for narrow panels
		mWordmark = new widget::SvgWidget();
		mWordmark->setSvg(Svg::load(asset::plugin(pluginInstance, "res/VsWorldLogo-dark.svg")));
		addChild(mWordmark);

		mIcon = new widget::SvgWidget();
		mIcon->setSvg(Svg::load(asset::plugin(pluginInstance, "res/VsWorldIcon-dark.svg")));
		addChild(mIcon);

		// Dark hardware screws (repositioned dynamically as HP changes)
		mTopLeftScrew = createWidget<ScrewBlack>(Vec(0.f, 0.f));
		mTopRightScrew = createWidget<ScrewBlack>(Vec(0.f, 0.f));
		mBottomLeftScrew = createWidget<ScrewBlack>(Vec(0.f, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));
		mBottomRightScrew = createWidget<ScrewBlack>(Vec(0.f, RACK_GRID_HEIGHT - RACK_GRID_WIDTH));
		addChild(mTopLeftScrew);
		addChild(mTopRightScrew);
		addChild(mBottomLeftScrew);
		addChild(mBottomRightScrew);

		// Left & right edge drag handles for live HP resizing
		mLeftHandle = new CosmicBlankResizeHandle();
		mLeftHandle->right = false;
		addChild(mLeftHandle);

		mRightHandle = new CosmicBlankResizeHandle();
		mRightHandle->right = true;
		addChild(mRightHandle);

		applyLayout(initHp, module ? module->showLogo : true);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		ModuleWidget::drawLayer(args, layer);
		if (layer != 1) return;
		// Middle of the wolf within the two SVGs
		if (mWordmark->isVisible()) vsworld::drawLogoEyes(args.vg, mWordmark->box.pos.plus(mm2px(Vec(23.04f, 3.7f))));
		else if (mIcon->isVisible()) vsworld::drawLogoEyes(args.vg, mIcon->box.pos.plus(mm2px(Vec(3.6f, 3.6f))));
	}

	void applyLayout(int hp, bool showLogo) {
		hp = clamp(hp, BLANK_MIN_HP, BLANK_MAX_HP);
		box.size.x = hp * RACK_GRID_WIDTH;
		mPanel->box.size = box.size;

		// Resize handles flush to outer left & right panel edges
		mLeftHandle->box.pos = Vec(0.f, 0.f);
		mRightHandle->box.pos = Vec(box.size.x - mRightHandle->box.size.x, 0.f);

		// Screws: 4 corner screws at >= 6 HP, 2 centered screws at < 6 HP
		if (hp >= 6) {
			mTopLeftScrew->setVisible(true);
			mTopRightScrew->setVisible(true);
			mBottomLeftScrew->setVisible(true);
			mBottomRightScrew->setVisible(true);
			mTopLeftScrew->box.pos = Vec(RACK_GRID_WIDTH, 0.f);
			mTopRightScrew->box.pos = Vec(box.size.x - 2.f * RACK_GRID_WIDTH, 0.f);
			mBottomLeftScrew->box.pos = Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH);
			mBottomRightScrew->box.pos = Vec(box.size.x - 2.f * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH);
		}
		else {
			const float cx = (box.size.x - RACK_GRID_WIDTH) * 0.5f;
			mTopLeftScrew->setVisible(true);
			mBottomLeftScrew->setVisible(true);
			mTopRightScrew->setVisible(false);
			mBottomRightScrew->setVisible(false);
			mTopLeftScrew->box.pos = Vec(cx, 0.f);
			mBottomLeftScrew->box.pos = Vec(cx, RACK_GRID_HEIGHT - RACK_GRID_WIDTH);
		}

		// Brand wordmark / icon aligned to the same vertical baseline (111.5 mm) as all V's World modules
		const float logoCenterY = mm2px(111.53f);
		if (showLogo && hp >= 8) {
			mWordmark->setVisible(true);
			mIcon->setVisible(false);
			mWordmark->box.pos = Vec(
				(box.size.x - mWordmark->box.size.x) * 0.5f,
				logoCenterY - mWordmark->box.size.y * 0.5f
			);
		}
		else if (showLogo && hp >= 4) {
			mWordmark->setVisible(false);
			mIcon->setVisible(true);
			mIcon->box.pos = Vec(
				(box.size.x - mIcon->box.size.x) * 0.5f,
				logoCenterY - mIcon->box.size.y * 0.5f
			);
		}
		else {
			mWordmark->setVisible(false);
			mIcon->setVisible(false);
		}

		mLayoutHp = hp;
		mLayoutLogo = showLogo;
	}

	void setBlankHp(int newHp) {
		auto* mod = getModule<VsWorldBlank>();
		newHp = clamp(newHp, BLANK_MIN_HP, BLANK_MAX_HP);
		const float oldW = box.size.x;
		box.size.x = newHp * RACK_GRID_WIDTH;
		if (APP && APP->scene && APP->scene->rack) {
			if (!APP->scene->rack->requestModulePos(this, box.pos)) {
				APP->scene->rack->setModulePosForce(this, box.pos);
			}
		}
		if (mod) {
			mod->hp = newHp;
		}
		applyLayout(newHp, mod ? mod->showLogo : true);
		(void)oldW;
	}

	void step() override {
		if (auto* mod = getModule<VsWorldBlank>()) {
			const int targetHp = clamp(mod->hp, BLANK_MIN_HP, BLANK_MAX_HP);
			if (targetHp != mLayoutHp || mod->showLogo != mLayoutLogo) {
				applyLayout(targetHp, mod->showLogo);
			}
		}
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		auto* mod = getModule<VsWorldBlank>();
		if (!mod)
			return;

		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("Width", string::f("%d HP", mod->hp), [this, mod](Menu* sub) {
			static const int presets[] = {2, 3, 4, 6, 8, 10, 12, 16, 20, 24, 34, 46};
			for (int hpOpt : presets) {
				sub->addChild(createCheckMenuItem(
					string::f("%d HP", hpOpt),
					hpOpt == BLANK_DEFAULT_HP ? "Default" : "",
					[mod, hpOpt]() { return mod->hp == hpOpt; },
					[this, hpOpt]() { setBlankHp(hpOpt); }
				));
			}
		}));

		menu->addChild(createBoolPtrMenuItem("Show V's World logo", "", &mod->showLogo));
		menu->addChild(createBoolPtrMenuItem("Show corner accent stripes", "", &mod->showStripes));
		menu->addChild(createMenuItem("Shift starfield", "", [mod]() {
			float off = (mod->starOffset >= 0.f) ? mod->starOffset : 0.f;
			off = std::fmod(off + 0.17f, 1.f);
			mod->starOffset = off;
		}));
	}
};

} // namespace

Model* modelVsWorldBlank = createModel<VsWorldBlank, VsWorldBlankWidget>("VsWorldBlank");
