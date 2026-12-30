#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include <array>

class JulLookAndFeel : public juce::LookAndFeel_V4
{
public:
    JulLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end,
                           juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh,
                       juce::ComboBox&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

private:
    juce::Image knobImage; // rotates with the knob value
};

// Note readout, pitch trace (input / output) and correction bar. Pro mode adds a one-octave scale keyboard.
class PitchDisplay : public juce::Component
{
public:
    PitchDisplay();
    void update (float hz, float shiftSemis, float levelDb, uint16_t mask, int root);
    void setCompact (bool c) { compact = c; repaint(); }
    void paint (juce::Graphics&) override;

private:
    void paintTrace (juce::Graphics&, juce::Rectangle<float> area) const;
    void paintKeys (juce::Graphics&, juce::Rectangle<float> area, bool voiced, int detNote, int tgtNote) const;

    static constexpr int kHistory = 90; // 3 s at 30 fps
    std::array<float, kHistory> inHist {}, outHist {}; // MIDI note numbers, NaN = no voice
    int head = 0;
    float viewCentre = 60.0f; // vertical centre of the trace, follows the voice smoothly
    float shownShift = 0.0f; // smoothed correction for the bar

    float hz = 0.0f, shift = 0.0f, level = -100.0f;
    uint16_t mask = 0xFFF;
    int root = 0;
    bool compact = false;
};

class JulengineEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit JulengineEditor (JulengineProcessor&);
    ~JulengineEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void setProMode (bool pro);
    juce::Rectangle<int> controlsArea() const;

    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };
    struct Choice
    {
        juce::ComboBox box;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> att;
    };

    void setupKnob (Knob&, const juce::String& paramId, const juce::String& name);
    void watchForMax (juce::Slider&);
    void setupLabel (juce::Label&, const juce::String& name);
    void setupChoice (Choice&, const juce::String& paramId, const juce::String& name);

    JulengineProcessor& proc;
    JulLookAndFeel lnf;
    juce::Image background, logo;
    PitchDisplay display;

    juce::TextButton simpleButton { "SIMPLE" }, proButton { "PRO" };
    bool proMode = false;

    // Simple mode: intensity is the retune time inverted (100 % = instant)
    Knob intensity;
    std::unique_ptr<juce::ParameterAttachment> intensityAtt;
    bool intensityDragging = false;

    // Pro mode
    Knob retune, transpose, mix;
    Choice key, scale, voice;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JulengineEditor)
};
