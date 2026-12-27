#pragma once

#include <rack.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vsworld {

using namespace rack;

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
inline bool resolveModuleDark(const TModule* mod) {
	return mod ? resolveDark(mod->mPanelTheme) : settings::preferDarkPanels;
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

	VsPanel(TModule* module, Plugin* plugin, const std::string& lightPath, const std::string& darkPath)
		: mModule(module) {
		mLightSvg = Svg::load(asset::plugin(plugin, lightPath));
		mDarkSvg = Svg::load(asset::plugin(plugin, darkPath));
		SvgPanel::setBackground(resolveModuleDark(mModule) ? mDarkSvg : mLightSvg);
	}

	void step() override {
		SvgPanel::setBackground(resolveModuleDark(mModule) ? mDarkSvg : mLightSvg);
		SvgPanel::step();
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
		SvgScrew::setSvg(settings::preferDarkPanels ? mDarkSvg : mLightSvg);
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
		SvgPort::setSvg(settings::preferDarkPanels ? mDarkSvg : mLightSvg);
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
