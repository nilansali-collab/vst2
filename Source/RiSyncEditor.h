#pragma once

#include "RiSyncProcessor.h"
#include <juce_gui_extra/juce_gui_extra.h>

class RiSyncEditor : public juce::AudioProcessorEditor,
                     public juce::DragAndDropContainer,
                     public juce::FileDragAndDropTarget,
                     private juce::Timer
{
public:
    explicit RiSyncEditor (RiSyncProcessor& processor);
    ~RiSyncEditor() override;

    void paint (juce::Graphics& graphics) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    class WaveformView : public juce::Component
    {
    public:
        explicit WaveformView (RiSyncProcessor& owner);
        void paint (juce::Graphics& graphics) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent& event) override;
        void mouseDrag (const juce::MouseEvent& event) override;
        void setPlayheadProgress (double progress);
        std::function<void()> startExternalDrag;
        void setRawView (bool shouldShowRaw)
        {
            rawView = shouldShowRaw;
            repaint();
        }
    private:
        class PlayheadOverlay : public juce::Component
        {
        public:
            void setProgress (double newProgress);
            void paint (juce::Graphics& graphics) override;
        private:
            double progress = -1.0;
        };

        RiSyncProcessor& processor;
        PlayheadOverlay playhead;
        bool rawView = false;
        bool dragStarted = false;
    };

    class RiLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        juce::Font getTextButtonFont (juce::TextButton& button, int buttonHeight) override;
        juce::Font getComboBoxFont (juce::ComboBox& comboBox) override;
        juce::Font getLabelFont (juce::Label& label) override;
        juce::Font getSliderPopupFont (juce::Slider& slider) override;
        void drawLinearSlider (juce::Graphics& graphics, int x, int y, int width, int height,
                               float sliderPos, float minSliderPos, float maxSliderPos,
                               juce::Slider::SliderStyle style, juce::Slider& slider) override;
        void drawRotarySlider (juce::Graphics& graphics, int x, int y, int width, int height,
                               float position, float startAngle, float endAngle,
                               juce::Slider& slider) override;
        void drawButtonText (juce::Graphics& graphics, juce::TextButton& button,
                             bool isMouseOverButton, bool isButtonDown) override;
        void drawButtonBackground (juce::Graphics& graphics, juce::Button& button,
                                   const juce::Colour& backgroundColour, bool isMouseOverButton,
                                   bool isButtonDown) override;
        void drawComboBox (juce::Graphics& graphics, int width, int height, bool isButtonDown,
                           int buttonX, int buttonY, int buttonW, int buttonH,
                           juce::ComboBox& comboBox) override;
    };

    class TailSelector : public juce::Component
    {
    public:
        TailSelector();
        void paint (juce::Graphics& graphics) override;
        void mouseUp (const juce::MouseEvent& event) override;
        void setSelectedIndex (int index);
        std::function<void (int)> onSelectionChanged;
    private:
        int selectedIndex = -1;
    };

    class EffectPopup : public juce::Component
    {
    public:
        class TempoSnapSlider : public juce::Slider
        {
        public:
            void setTempoBpm (double bpm);
            void setTempoMappingEnabled (bool enabled);
            void setLockedDivision (int division);
            int getBeatDivisionForValue (double value);
            double valueToProportionOfLength (double value) override;
            double proportionOfLengthToValue (double proportion) override;
            double snapValue (double attemptedValue, DragMode dragMode) override;
            void paint (juce::Graphics& graphics) override;
        private:
            double tempoBpm = 120.0;
            int lockedDivision = -1;
            bool tempoMappingEnabled = false;
        };

        EffectPopup();
        void resized() override;
        juce::Label titleLabel, amountLabel, optionLabel;
        juce::Slider amountSlider;
        TempoSnapSlider optionSlider;
    };

    class EditPopup : public juce::Component
    {
    public:
        EditPopup();
        void setControls (juce::Slider& output, juce::Slider& reverb, juce::Slider& decay,
                          juce::Label& outputName, juce::Label& reverbName,
                          juce::Label& decayName, juce::ToggleButton& sibilance);
        void paint (juce::Graphics& graphics) override;
        void resized() override;
    private:
        juce::Label titleLabel;
        juce::Slider* outputSlider = nullptr;
        juce::Slider* reverbSlider = nullptr;
        juce::Slider* decaySlider = nullptr;
        juce::Label* outputLabel = nullptr;
        juce::Label* reverbLabel = nullptr;
        juce::Label* decayLabel = nullptr;
        juce::ToggleButton* sibilanceButton = nullptr;
    };

    class EffectControl : public juce::Component
    {
    public:
        explicit EffectControl (juce::String label);
        void paint (juce::Graphics& graphics) override;
        void mouseDown (const juce::MouseEvent& event) override;
        void mouseUp (const juce::MouseEvent& event) override;
        void mouseEnter (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        std::function<void()> onPowerClick, onTextClick;
        void setActive (bool shouldBeActive);
    private:
        juce::String labelText;
        bool active = false;
        bool hovered = false;
        bool pressedPower = false;
    };

    enum class EffectType { none, phone, drive, tremolo };

    class PopupDismissListener : public juce::MouseListener
    {
    public:
        explicit PopupDismissListener (RiSyncEditor& owner) : editor (owner) {}
        void mouseDown (const juce::MouseEvent& event) override;
    private:
        RiSyncEditor& editor;
    };

    void timerCallback() override;
    void scheduleRerender();
    void showEffectPopup (EffectType effect, bool manuallySelected = false);
    void showEditPopup();
    void toggleEffectPower (EffectType effect);
    void closeEffectPopup();
    bool isEffectEnabled (EffectType effect) const;
    bool observeEffectEnabledState (EffectType effect, bool enabled);
    EffectType getMostRecentlyEnabledEffect() const;
    void closeEditPopup();
    void showAbout();
    void closeAbout();
    void setMainControlsVisible (bool visible);
    void setActivationControlsVisible (bool visible);
    void setupKnob (juce::Slider& slider, const juce::String& suffix = {});
    void setParameter (const char* id, float value);
    void setFactoryPreset (int preset);
    void resetParameters();
    void drawAbout (juce::Graphics& graphics);
    void submitActivation();
    void drawActivation (juce::Graphics& graphics);

    RiSyncProcessor& processor;
    RiLookAndFeel lookAndFeel;
    juce::Image heavenCodeLogo, nilanLogo, pluginLogo;
    juce::ImageComponent headerLogoLeft;
    WaveformView waveform;
    EffectPopup effectPopup;
    PopupDismissListener popupDismissListener;
    juce::ComponentAnimator popupAnimator;
    juce::ComboBox presetBox;
    TailSelector tailSelector;
    juce::Slider durationSlider, outputSlider, reverbSlider, decaySlider;
    juce::TextButton modeVoxButton { "VOX" }, modeInstButton { "INST" },
                     listenButton { "LISTEN" }, playButton { "PLAY" }, loopButton { "LOOP" },
                     rawButton { "RAW" }, editButton { "EDIT" },
                     resetButton { "RESET" }, aboutButton { "!" },
                     aboutCloseButton { "X" };
    EffectControl phoneButton { "PHONE" }, driveButton { "DRIVE" },
                  tremoloButton { "TREMOLO" };
    juce::ToggleButton sibilanceButton { "SIBILANCE CLEANUP" };
    juce::Label statusLabel, durationLabel, outputLabel, reverbLabel, decayLabel,
                 activationStatus;
    EditPopup editPopup;
    juce::TextEditor activationCopyId, activationCodeInput;
    juce::TextButton activationCopyButton { "COPY ID" }, activationPasteButton { "PASTE" },
                      activationSubmitButton { "ACTIVATE" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> durationAttachment,
        outputAttachment, reverbAttachment, decayAttachment,
        effectAmountAttachment, effectOptionAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> sibilanceAttachment;
    bool activationOpen = false;
    bool aboutOpen = false;
    bool editPopupOpen = false;
    bool captureReadyWasShown = false;
    bool rerenderRequested = false;
    bool autoPreviewWhenRenderCompletes = false;
    EffectType activeEffect = EffectType::none;
    bool effectPopupManuallySelected = false;
    int effectEnableSequence = 0;
    int phoneEnableOrder = 0, driveEnableOrder = 0, tremoloEnableOrder = 0;
    bool phoneWasEnabled = false, driveWasEnabled = false, tremoloWasEnabled = false;
    bool popupMouseListenerRegistered = false;
    double rerenderDeadlineMs = 0.0;
    double lastHostBpm = 0.0;
};
