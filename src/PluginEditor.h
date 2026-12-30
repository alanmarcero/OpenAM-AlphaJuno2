// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "PluginProcessor.h"
#include "suite/AnalogUnisonStrip.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "ui/Aj2AlphaDial.h"
#include "ui/Aj2Bloom.h"
#include "ui/Aj2Control.h"
#include "ui/Aj2LcdDisplay.h"
#include "ui/Aj2Look.h"
#include "ui/BenderPaddle.h"
#include "ui/KeyboardView.h"
#include "ui/Pg300Panel.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

struct DroppedFilePlan {
    std::vector<juce::File> romFiles;
    std::vector<juce::File> patchFiles;
    int ignoredCount = 0;
};

// Pure file-drop classifier: prioritizes ROMs ahead of SysEx/patch files and ignores unrelated files.
DroppedFilePlan classifyDroppedFiles(const juce::StringArray& paths);

class OpenAlphaJuno2Editor final : public juce::AudioProcessorEditor,
                                   public juce::FileDragAndDropTarget,
                                   private juce::Timer {
public:
    static constexpr int kLogicalW = 1440;
    static constexpr int kTopBarH = 34;
    static constexpr int kFooterH = 20;
    static constexpr int kSynthH = 470;
    static constexpr int kExpandedStageH = 1014;
    static constexpr int kCollapsedH = kSynthH + kFooterH;
    static constexpr int kExpandedH = kExpandedStageH + kFooterH;

    struct HardwareButtonDef {
        aj2::Button button = aj2::Button::Bank1;
        juce::Rectangle<float> rect;
        juce::Colour fill;
        const char* line1 = "";
        const char* line2 = "";
        bool isCheekBtn = false;
        bool isVerticalGroup = false;
        bool leftDigit = false;
    };

    explicit OpenAlphaJuno2Editor(OpenAlphaJuno2Processor& processor);
    ~OpenAlphaJuno2Editor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void focusLost(FocusChangeType cause) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    // Public control & test inspection surface
    void setPg300Expanded(bool expanded);
    bool isPg300Expanded() const noexcept { return pg300Expanded_; }
    void setClassicBenderMode(bool classic);
    void toggleSettingsOverlay(bool show);
    void toggleBrowserOverlay(bool show);
    void refreshFromProcessorNow();
    void releaseAllPerformanceInputs();

    // Pure QWERTY test seam (25-key 1:1 Z..M / Q..I, guarded against modifiers and TextEditor focus).
    void syncQwertyKeys(const std::function<bool(int)>& isKeyDownFn,
                        juce::ModifierKeys mods,
                        bool forceEnable = false);

    juce::Rectangle<int> logicalToScreenRect(juce::Component& target) const;
    aj2_ui::Aj2LcdDisplay& lcdDisplay() noexcept { return lcd_; }
    aj2_ui::Aj2AlphaDial& alphaDial() noexcept { return dial_; }
    aj2_ui::PerformanceWheelBay& wheelBay() noexcept { return wheelBay_; }
    aj2_ui::KeyboardView& keyboardView() noexcept { return keyboard_; }
    aj2_ui::Pg300Panel& pg300Panel() noexcept { return pg300_; }
    suite::AnalogUnisonStrip& unisonStrip() noexcept { return unisonStrip_; }
    aj2_ui::Aj2Control* volumeSlider() noexcept { return volSlider_; }
    const std::vector<HardwareButtonDef>& panelButtons() const noexcept { return buttons_; }
    int openMenuCount() const noexcept { return openMenuCount_; }
    bool isSettingsOverlayOpen() const noexcept { return settingsDialog_ != nullptr && settingsDialog_->isVisible(); }
    bool isBrowserOverlayOpen() const noexcept { return patchBrowser_ != nullptr && patchBrowser_->isVisible(); }

private:
    class SafeTopButton final : public juce::TextButton {
    public:
        enum class Chevron : uint8_t { None = 0, Down, Up, Left, Right };
        explicit SafeTopButton(const juce::String& btnText) : juce::TextButton(btnText) {}
        Chevron chevron = Chevron::None;
        std::function<void(const juce::MouseWheelDetails&)> onWheel;
        void mouseDown(const juce::MouseEvent& e) override {
            menuGesture_ = aj2_ui::isMenuTrigger(e);
            if (menuGesture_) return;
            juce::TextButton::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (menuGesture_ || aj2_ui::isMenuTrigger(e)) return;
            juce::TextButton::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override {
            if (menuGesture_ || aj2_ui::isMenuTrigger(e)) {
                menuGesture_ = false;
                setState(juce::Button::buttonNormal);
                return;
            }
            juce::TextButton::mouseUp(e);
        }
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override {
            if (onWheel && w.deltaY != 0.0f) { onWheel(w); return; }
            juce::TextButton::mouseWheelMove(e, w);
        }
        void paintButton(juce::Graphics& g, bool highlighted, bool down) override;
        bool menuGesture_ = false;
    };

    class Stage final : public juce::Component,
                        public juce::SettableTooltipClient {
    public:
        explicit Stage(OpenAlphaJuno2Editor& owner) : owner_(owner) { setOpaque(true); }
        void paint(juce::Graphics& g) override { owner_.paintStage(g); }
        void mouseDown(const juce::MouseEvent& e) override { owner_.stageMouseDown(e); }
        void mouseUp(const juce::MouseEvent& e) override { owner_.stageMouseUp(e); }
        void mouseMove(const juce::MouseEvent& e) override { owner_.stageMouseMove(e); }
        void mouseExit(const juce::MouseEvent& e) override { owner_.stageMouseExit(e); }
    private:
        OpenAlphaJuno2Editor& owner_;
    };

    void timerCallback() override;
    void buildHardwareButtonGeometry();
    void rebuildStaticBgIfNeeded(double scaleFactor);
    void rebuildLitBackdropIfNeeded(const aj2::PanelLeds& leds);
    void paintStage(juce::Graphics& g);
    void paintTopBar(juce::Graphics& g) const;
    void paintFaceplateSilkscreen(juce::Graphics& g) const;
    void paintHardwareButtonsAndLeds(juce::Graphics& g) const;
    void stageMouseDown(const juce::MouseEvent& e);
    void stageMouseUp(const juce::MouseEvent& e);
    void stageMouseMove(const juce::MouseEvent& e);
    void stageMouseExit(const juce::MouseEvent& e);
    void layoutStageChildren();
    void syncUiFromSnapshot(const Aj2UiSnapshotPod& snap);
    void showParamMenu(std::vector<juce::String> paramIds, juce::Component& anchor,
                       juce::Rectangle<int> screenTarget = {});
    void populateBankSelector();
    int computeFittedWidth(int targetLogicalH) const;
    void openRomChooser();
    void openSysexImportChooser();
    void openSysexExportChooser();
    void openNvramBackupChooser();
    void openNvramRestoreChooser();
    void openPatchZipExportChooser();

    OpenAlphaJuno2Processor& proc_;
    aj2_ui::Aj2Look look_;
    Stage stage_{ *this };

    // Unified 34 px top studio utility bar
    juce::ComboBox bankBox_;
    SafeTopButton prevPatchBtn_{ "<" };
    SafeTopButton patchBannerBtn_{ "P-11  PolySynth1" };
    SafeTopButton nextPatchBtn_{ ">" };
    SafeTopButton loadRomBtn_{ "LOAD ROM" };
    SafeTopButton importSyxBtn_{ "IMPORT" };
    SafeTopButton saveSyxBtn_{ "SAVE" };
    SafeTopButton abABtn_{ "A" };
    SafeTopButton abBBtn_{ "B" };
    SafeTopButton abCopyBtn_{ "A>B" };
    SafeTopButton undoBtn_{ "UNDO" };
    SafeTopButton redoBtn_{ "REDO" };
    SafeTopButton pg300ToggleBtn_{ "PG-300" };
    SafeTopButton settingsBtn_{ "SETTINGS" };
    SafeTopButton panicBtn_{ "PANIC" };
    juce::Rectangle<int> topMeterRect_;
    juce::Rectangle<int> statusPillRect_;

    // Hardware faceplate widgets
    aj2_ui::Aj2AlphaDial dial_;
    aj2_ui::Aj2LcdDisplay lcd_;
    aj2_ui::PerformanceWheelBay wheelBay_{ look_ };
    aj2_ui::KeyboardView keyboard_{ look_ };
    aj2_ui::Pg300Panel pg300_{ proc_, look_ };
    suite::AnalogUnisonStrip unisonStrip_;
    std::unique_ptr<aj2_ui::Aj2Control> ownedVolSlider_;
    aj2_ui::Aj2Control* volSlider_ = nullptr;

    std::vector<HardwareButtonDef> buttons_;
    std::array<juce::Rectangle<float>, 5> ledRects_{}; // octDown, octNormal, porta, chord, keyTrans
    juce::Rectangle<float> lcdGlassRect_{ 538.0f, 150.0f, 144.0f, 28.0f };

    // Overlays (created lazily and cleanly destroyed)
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;

    // Cached SoftwareImageType chassis bake + dual-Kawase emissive lit backdrop
    juce::Image staticBg_;
    juce::Image litBackdrop_;
    aj2_ui::DualKawaseBloom bloom_;
    double staticBgScale_ = 0.0;
    bool staticBgExpanded_ = false;
    aj2::PanelLeds lastBloomLeds_{};
    bool bloomValid_ = false;

    Aj2UiSnapshotPod lastSnap_{};
    bool pg300Expanded_ = false;
    bool auditionActive_ = false;
    uint64_t auditionGen_ = 0;
    bool dragHover_ = false;
    int pressedBtnIdx_ = -1;
    int hoveredBtnIdx_ = -1;
    int openMenuCount_ = 0;
    uint32_t blinkTick_ = 0;
    std::array<bool, 128> qwertyHeldNotes_{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAlphaJuno2Editor)
};
