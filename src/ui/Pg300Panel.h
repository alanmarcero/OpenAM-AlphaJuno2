// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Aj2Params.h"
#include "PluginProcessor.h"
#include "ui/Aj2Control.h"
#include "ui/Aj2Look.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <vector>

namespace aj2_ui {

// Collapsible deck housing the picture-perfect 1986 PG-300 programmer at its exact
// 267:238 aspect ratio (36 slide potentiometers + MANUAL pushbutton + POWER LED; NO WRITE
// button) alongside a separate dark Studio Side Bay (live hover readout, 7-stage ENV graph,
// oscilloscope, 6-voice silicon telemetry, and rear-panel M-64C / Protect / Audition tools).
class Pg300Panel final : public juce::Component {
public:
    static constexpr int kDeckW = 1440;
    static constexpr int kDeckH = 544;
    // Exact 267:238 hardware aspect ratio (579 / 516 = 1.12209 vs 1.12185).
    static constexpr int kPgW = 579;
    static constexpr int kPgH = 516;

    Pg300Panel(OpenAlphaJuno2Processor& proc, const Aj2Look& look);
    ~Pg300Panel() override;

    std::function<void(const juce::String& paramId, juce::Component& anchor, const juce::MouseEvent& e)> onParamContextMenu;
    std::function<void(const juce::String& paramId, const juce::String& label, const juce::String& valueText, bool entered)> onParamHover;

    void syncFromSnapshot(const Aj2UiSnapshotPod& snap);
    void setScrollWheelEnabled(bool enabled);
    void cancelAllGestures();
    void setHoverReadout(const juce::String& title, const juce::String& value, const juce::String& meta);
    const juce::String& hoverTitleText() const noexcept { return hoverTitle_; }

    const std::vector<Aj2Control*>& allParamControls() const noexcept { return allControls_; }
    juce::Rectangle<int> pg300Bounds() const noexcept { return pgRect_; }
    juce::Rectangle<int> manualButtonBounds() const noexcept { return manualBtn_.getBounds(); }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class SafeHwButton final : public juce::TextButton {
    public:
        explicit SafeHwButton(const juce::String& btnText) : juce::TextButton(btnText) {}
        std::function<void(juce::Graphics&, juce::Rectangle<float>, bool, bool)> onCustomPaint;
        std::function<void(const juce::MouseEvent&)> onMenu;
        void mouseDown(const juce::MouseEvent& e) override {
            if (isMenuTrigger(e)) {
                menuGesture_ = true;
                if (onMenu) onMenu(e);
                return;
            }
            menuGesture_ = false;
            juce::TextButton::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (menuGesture_ || isMenuTrigger(e)) return;
            juce::TextButton::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override {
            if (menuGesture_ || isMenuTrigger(e)) {
                menuGesture_ = false;
                setState(juce::Button::buttonNormal);
                return;
            }
            juce::TextButton::mouseUp(e);
        }
        bool menuGesture_ = false;
        void paintButton(juce::Graphics& g, bool over, bool down) override {
            if (onCustomPaint) {
                onCustomPaint(g, getLocalBounds().toFloat(), over, down);
                return;
            }
            juce::TextButton::paintButton(g, over, down);
        }
    };

    struct SliderSlot {
        int sysexIdx = 0;
        float cx = 0.0f;
        float topY = 0.0f;
        float botY = 0.0f;
        const char* topLabel1 = "";
        const char* topLabel2 = "";
        bool show0510 = false;
    };

    void wireToneControl(Aj2Control* ctrl, int sysexIdx);
    void wirePerfControl(Aj2Control* ctrl, const juce::String& id, int maxVal);
    void rebuildShellCacheIfNeeded(double scaleFactor);
    void paintPg300Silkscreen(juce::Graphics& g) const;
    void paintStepScale(juce::Graphics& g, const SliderSlot& s, const Aj2Control* ctrl) const;
    void paintStudioSideBay(juce::Graphics& g) const;
    void paintEnvGraph(juce::Graphics& g, juce::Rectangle<float> r) const;
    void paintScope(juce::Graphics& g, juce::Rectangle<float> r) const;
    void paintVoiceMeters(juce::Graphics& g, juce::Rectangle<float> r) const;

    OpenAlphaJuno2Processor& proc_;
    const Aj2Look& look_;

    juce::Rectangle<int> pgRect_{ 28, 14, kPgW, kPgH };
    juce::Rectangle<int> bayRect_{ 635, 14, 777, kPgH };

    juce::OwnedArray<Aj2Control> ownedControls_;
    std::array<Aj2Control*, aj2::kToneParamCount> toneControls_{};
    Aj2Control* modSensCtrl_ = nullptr;
    Aj2Control* portaTimeCtrl_ = nullptr;
    std::vector<Aj2Control*> allControls_;
    std::array<SliderSlot, aj2::kToneParamCount> slots_{};

    // Authentic PG-300 MANUAL tact button (no WRITE button on PG-300).
    SafeHwButton manualBtn_{ "" };
    // Rear-panel & studio utility controls inside the Studio Side Bay (off PG-300 silkscreen).
    SafeHwButton auditionBtn_{ "AUDITION CHORD" };
    SafeHwButton cartInsBtn_{ "M-64C: INSERTED" };
    SafeHwButton cartProtBtn_{ "CART PROT: OFF" };
    SafeHwButton memProtBtn_{ "MEM PROT: OFF" };
    SafeHwButton portaBtn_{ "PORTA: OFF" };
    SafeHwButton initBtn_{ "INIT TONE" };

    juce::Image shellCache_;
    double shellCacheScale_ = 0.0;

    Aj2UiSnapshotPod lastSnap_{};
    bool auditionHeld_ = false;
    bool wasLearningReadout_ = false;
    juce::String hoverTitle_{ "PG-300 PROGRAMMER" };
    juce::String hoverValue_{ "READY" };
    juce::String hoverMeta_{ "Hover any slider for live value | Right-click or Alt-click: Lock Param / CC Assignment / Value" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Pg300Panel)
};

} // namespace aj2_ui
