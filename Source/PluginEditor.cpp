#include "PluginEditor.h"
#include "BinaryData.h"

namespace colours
{
    // Main colours: white and #009EDA blue
    const juce::Colour white   { 0xffffffff }; // controls background, text over the photo
    const juce::Colour ink     { 0xff0b1620 }; // text on white
    const juce::Colour dim     { 0xff6b7a88 }; // secondary text
    const juce::Colour soft    { 0xfff1f5f8 }; // panels and lists on white
    const juce::Colour outline { 0xffd6dee5 };
    const juce::Colour accent  { 0xff009eda }; // target note, correction, knobs
}

namespace layout
{
    // Same size in both modes (some hosts handle editor resizing poorly)
    constexpr int width = 540;
    constexpr int banner = 360; // full photo: 540 x 360 keeps the image's 3:2 ratio
    constexpr int controls = 250;
}

namespace
{
    constexpr float kMaxRetuneMs = 400.0f;

    // Intensity 100 % = retune 0 ms (instant), 0 % = 400 ms. The squared curve gives finer control near 100 %.
    float intensityToMs (float pct) { const float u = 1.0f - pct * 0.01f; return kMaxRetuneMs * u * u; }
    float msToIntensity (float ms) { return 100.0f * (1.0f - std::sqrt (juce::jlimit (0.0f, 1.0f, ms / kMaxRetuneMs))); }

    juce::String noteName (int midi)
    {
        const int pc = ((midi % 12) + 12) % 12;
        return JulengineProcessor::keyNames()[pc] + juce::String (midi / 12 - 1);
    }
}

// ---------------------------------------------------------------------------
JulLookAndFeel::JulLookAndFeel()
{
    knobImage = juce::ImageCache::getFromMemory (BinaryData::knob_png, BinaryData::knob_pngSize);

    setColour (juce::Slider::textBoxTextColourId, colours::ink);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, colours::accent.withAlpha (0.3f));
    setColour (juce::TextEditor::textColourId, colours::ink);
    setColour (juce::Label::textColourId, colours::ink);
    setColour (juce::ComboBox::backgroundColourId, colours::soft);
    setColour (juce::ComboBox::textColourId, colours::ink);
    setColour (juce::ComboBox::outlineColourId, colours::outline);
    setColour (juce::ComboBox::arrowColourId, colours::accent);
    setColour (juce::PopupMenu::backgroundColourId, colours::white);
    setColour (juce::PopupMenu::textColourId, colours::ink);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, colours::accent);
    setColour (juce::PopupMenu::highlightedTextColourId, colours::white);
    setColour (juce::TextButton::textColourOffId, colours::white);
    setColour (juce::TextButton::textColourOnId, colours::white);
    setColour (juce::ResizableWindow::backgroundColourId, colours::white);
}

void JulLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start,
                                       float end, juce::Slider&)
{
    using juce::Colour;
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float outer = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const float glow = pos * pos; // faint at the bottom of the range, strongest at the top

    const float arcR = outer * 0.80f;
    const float thick = juce::jmax (3.5f, outer * 0.075f);
    const float discR = outer * 0.64f;
    const auto ring = [&] (float r) { return juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c); };

    // ticks, lit up to the current value
    constexpr int ticks = 25;
    for (int i = 0; i < ticks; ++i)
    {
        const float t = (float) i / (float) (ticks - 1);
        const float a = start + t * (end - start);
        const bool major = i % 6 == 0;
        const auto p0 = c.getPointOnCircumference (outer * (major ? 0.885f : 0.905f), a);
        const auto p1 = c.getPointOnCircumference (outer * 0.975f, a);
        g.setColour (t <= pos + 1e-4f ? colours::accent.withAlpha (0.55f + 0.45f * t) : colours::outline);
        g.drawLine ({ p0, p1 }, major ? 1.8f : 1.1f);
    }

    juce::Path track;
    track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, start, end, true);
    g.setColour (Colour (0xffe6ecf1));
    g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // value arc, light blue to #009EDA gradient
    const auto startPt = c.getPointOnCircumference (arcR, start);
    const auto endPt = c.getPointOnCircumference (arcR, angle);
    if (pos > 0.002f)
    {
        juce::Path value;
        value.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, start, angle, true);
        // blurred glow under the arc, wider and denser as the value rises
        juce::Path stroked;
        juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
            .createStrokedPath (stroked, value);
        juce::DropShadow (colours::accent.withAlpha (0.25f + 0.65f * glow), (int) (4.0f + 12.0f * glow), {})
            .drawForPath (g, stroked);
        g.setGradientFill (juce::ColourGradient (Colour (0xff8ad8f7), startPt, colours::accent, endPt, false));
        g.strokePath (value, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.setColour (colours::ink.withAlpha (0.06f));
    g.fillEllipse (ring (discR + 3.0f).translated (0.0f, 4.0f));
    g.setColour (colours::ink.withAlpha (0.10f));
    g.fillEllipse (ring (discR + 0.5f).translated (0.0f, 2.5f));

    g.setGradientFill (juce::ColourGradient (colours::white, c.x, c.y - discR, Colour (0xffc7d1da), c.x, c.y + discR, false));
    g.fillEllipse (ring (discR));
    const float faceR = discR * 0.92f;
    juce::ColourGradient face (colours::white, c.x - faceR * 0.35f, c.y - faceR * 0.45f,
                               Colour (0xffe4eaef), c.x + faceR * 0.4f, c.y + faceR, true);
    g.setGradientFill (face);
    g.fillEllipse (ring (faceR));
    g.setGradientFill (juce::ColourGradient (Colour (0xffcfd8e0), c.x, c.y - faceR, colours::white, c.x, c.y + faceR, false));
    g.drawEllipse (ring (faceR), 1.0f);

    // Jul's sign with a small drop shadow; rotates with the value (upright at mid-travel)
    if (knobImage.isValid())
    {
        juce::Graphics::ScopedSaveState save (g);
        juce::Path clip;
        clip.addEllipse (ring (faceR - 1.0f));
        g.reduceClipRegion (clip);
        const float scale = faceR * 1.62f / (float) knobImage.getWidth();
        const auto t = juce::AffineTransform::translation (-knobImage.getWidth() * 0.5f, -knobImage.getHeight() * 0.5f)
                           .scaled (scale)
                           .rotated (angle - (start + end) * 0.5f)
                           .translated (c.x, c.y);
        g.setColour (colours::ink.withAlpha (0.22f));
        g.drawImageTransformed (knobImage, t.translated (0.0f, faceR * 0.05f), true);
        g.setOpacity (1.0f);
        g.drawImageTransformed (knobImage, t);
    }

    {
        const auto p0 = c.getPointOnCircumference (discR * 0.80f, angle);
        const auto p1 = c.getPointOnCircumference (discR * 0.95f, angle);
        g.setColour (colours::accent);
        g.drawLine ({ p0, p1 }, juce::jmax (2.5f, outer * 0.035f));
    }

    {
        const float dotR = thick * 0.95f;
        g.setColour (colours::white);
        g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (endPt));
        g.setColour (colours::accent);
        g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (endPt), juce::jmax (1.5f, thick * 0.35f));
    }
}

void JulLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool down, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<int> (0, 0, w, h).toFloat().reduced (0.5f);
    const bool hot = box.isMouseOver (true) || down || box.isPopupActive();
    g.setColour (hot ? colours::white : colours::soft);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (hot ? colours::accent : colours::outline);
    g.drawRoundedRectangle (r, 8.0f, hot ? 1.5f : 1.0f);

    const float ax = (float) w - 16.0f, ay = (float) h * 0.5f;
    juce::Path chevron;
    chevron.startNewSubPath (ax - 4.0f, ay - 2.0f);
    chevron.lineTo (ax, ay + 2.0f);
    chevron.lineTo (ax + 4.0f, ay - 2.0f);
    g.setColour (colours::accent);
    g.strokePath (chevron, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::Font JulLookAndFeel::getComboBoxFont (juce::ComboBox&) { return juce::FontOptions (13.0f, juce::Font::bold); }
juce::Font JulLookAndFeel::getPopupMenuFont() { return juce::FontOptions (14.0f); }
juce::Font JulLookAndFeel::getTextButtonFont (juce::TextButton&, int) { return juce::FontOptions (11.5f, juce::Font::bold); }

void JulLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (4, 1, box.getWidth() - 28, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void JulLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (colours::white);
    g.setColour (colours::outline);
    g.drawRect (0, 0, w, h, 1);
}

void JulLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool)
{
    // SIMPLE / PRO switch: the editor draws the shared background, this draws only the active segment
    const auto r = b.getLocalBounds().toFloat().reduced (2.0f);
    if (b.getToggleState())
    {
        g.setColour (colours::accent);
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }
    else if (over)
    {
        g.setColour (colours::white.withAlpha (0.12f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }
}

// ---------------------------------------------------------------------------
PitchDisplay::PitchDisplay()
{
    inHist.fill (std::numeric_limits<float>::quiet_NaN());
    outHist.fill (std::numeric_limits<float>::quiet_NaN());
}

void PitchDisplay::update (float newHz, float newShift, float newLevel, uint16_t newMask, int newRoot)
{
    hz = newHz;
    shift = newShift;
    level = newLevel;
    mask = newMask;
    root = newRoot;

    const bool voiced = hz > 0.0f;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float midi = voiced ? 69.0f + 12.0f * std::log2 (hz / 440.0f) : nan;
    inHist[(size_t) head] = midi;
    outHist[(size_t) head] = voiced ? midi + shift : nan;
    head = (head + 1) % kHistory;

    if (voiced) viewCentre += 0.08f * ((midi + shift) - viewCentre);
    shownShift += 0.35f * ((voiced ? shift : 0.0f) - shownShift);
    repaint();
}

void PitchDisplay::paintTrace (juce::Graphics& g, juce::Rectangle<float> a) const
{
    constexpr float span = 5.0f; // +- 5 semitones around the centre
    auto yOf = [&] (float m) { return a.getCentreY() - (m - viewCentre) / span * a.getHeight() * 0.5f; };

    g.setColour (colours::white);
    g.fillRoundedRectangle (a, 6.0f);

    // scale note lines
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (a.toNearestInt());
        for (int n = (int) std::floor (viewCentre - span); n <= (int) std::ceil (viewCentre + span); ++n)
        {
            const int rel = ((n - root) % 12 + 12) % 12;
            if (! ((mask >> rel) & 1)) continue;
            const float y = yOf ((float) n);
            g.setColour (rel == 0 ? colours::accent.withAlpha (0.35f) : colours::outline.withAlpha (0.8f));
            g.fillRect (a.getX(), y - 0.5f, a.getWidth(), 1.0f);
        }

        // input trace (grey) and corrected output (blue)
        auto makePath = [&] (const std::array<float, kHistory>& hist)
        {
            juce::Path p;
            bool open = false;
            for (int i = 0; i < kHistory; ++i)
            {
                const float v = hist[(size_t) ((head + i) % kHistory)];
                const float x = a.getX() + a.getWidth() * (float) i / (float) (kHistory - 1);
                if (std::isnan (v)) { open = false; continue; }
                const float y = juce::jlimit (a.getY() + 1.0f, a.getBottom() - 1.0f, yOf (v));
                if (open) p.lineTo (x, y); else { p.startNewSubPath (x, y); open = true; }
            }
            return p;
        };
        g.setColour (colours::dim.withAlpha (0.55f));
        g.strokePath (makePath (inHist), juce::PathStrokeType (1.2f, juce::PathStrokeType::curved));
        g.setColour (colours::accent);
        g.strokePath (makePath (outHist), juce::PathStrokeType (2.2f, juce::PathStrokeType::curved,
                                                                juce::PathStrokeType::rounded));

        // older points fade out to the left
        g.setGradientFill (juce::ColourGradient (colours::white, a.getX(), 0.0f,
                                                 colours::white.withAlpha (0.0f), a.getX() + a.getWidth() * 0.3f, 0.0f, false));
        g.fillRect (a);
    }
    g.setColour (colours::outline);
    g.drawRoundedRectangle (a, 6.0f, 1.0f);
}

void PitchDisplay::paintKeys (juce::Graphics& g, juce::Rectangle<float> keys, bool voiced, int detNote, int tgtNote) const
{
    const float kw = keys.getWidth() / 12.0f;
    for (int pc = 0; pc < 12; ++pc)
    {
        const int rel = ((pc - root) % 12 + 12) % 12;
        const bool inScale = (mask >> rel) & 1;
        const bool isBlack = juce::MidiMessage::isMidiNoteBlack (pc);
        const bool isTarget = voiced && ((tgtNote % 12) + 12) % 12 == pc;
        auto k = juce::Rectangle<float> (keys.getX() + pc * kw, keys.getY(), kw, keys.getHeight()).reduced (1.5f);

        juce::Colour fill = isBlack ? juce::Colour (0xffc3ccd4) : juce::Colour (0xffe4e9ee); // out of scale
        if (inScale) fill = isBlack ? colours::ink : colours::white;
        if (isTarget) fill = colours::accent;
        g.setColour (fill);
        g.fillRoundedRectangle (k, 4.0f);
        g.setColour (colours::outline);
        g.drawRoundedRectangle (k, 4.0f, 1.0f);

        if (voiced && ((detNote % 12) + 12) % 12 == pc)
        {
            g.setColour (colours::ink);
            g.drawRoundedRectangle (k.reduced (1.0f), 4.0f, 2.0f);
        }
        if (pc == root)
        {
            g.setColour (isTarget ? colours::white : colours::accent);
            g.fillEllipse (k.getCentreX() - 2.0f, k.getY() + 5.0f, 4.0f, 4.0f);
        }
        const bool darkKey = (inScale && isBlack) || isTarget;
        g.setColour (darkKey ? colours::white : inScale ? colours::ink : colours::dim);
        g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
        g.drawText (JulengineProcessor::keyNames()[pc], k.removeFromBottom (14.0f), juce::Justification::centred);
    }
}

void PitchDisplay::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (colours::soft);
    g.fillRoundedRectangle (area, 10.0f);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);

    auto r = getLocalBounds().reduced (12, 10);
    const bool voiced = hz > 0.0f;
    const double midi = voiced ? 69.0 + 12.0 * std::log2 (hz / 440.0) : 0.0;
    const int detNote = voiced ? (int) std::lround (midi) : -1;
    const int tgtNote = voiced ? (int) std::lround (midi + shift) : -1;

    // correction bar (-200 .. +200 cents), smoothed
    auto bar = r.removeFromBottom (6).toFloat();
    r.removeFromBottom (8);
    g.setColour (colours::outline);
    g.fillRoundedRectangle (bar, 3.0f);
    const float cx = bar.getCentreX();
    const float frac = juce::jlimit (-1.0f, 1.0f, shownShift / 2.0f);
    const float bx = frac >= 0.0f ? cx : cx + frac * bar.getWidth() * 0.5f;
    const float bw = std::abs (frac) * bar.getWidth() * 0.5f;
    g.setColour (colours::accent);
    g.fillRoundedRectangle (bx, bar.getY(), juce::jmax (3.0f, bw), bar.getHeight(), 3.0f);
    g.setColour (colours::ink.withAlpha (0.45f));
    g.fillRect (cx - 0.5f, bar.getY() - 2.0f, 1.0f, bar.getHeight() + 4.0f);

    if (! compact)
    {
        paintKeys (g, r.removeFromRight ((int) (r.getWidth() * 0.46f)).toFloat(), voiced, detNote, tgtNote);
        r.removeFromRight (10);
    }

    const int colW = compact ? 66 : 58;
    auto left = r.removeFromLeft (colW);
    auto right = r.removeFromRight (colW);
    paintTrace (g, r.reduced (6, 0).toFloat());

    const float big = compact ? 24.0f : 22.0f;
    g.setColour (colours::dim);
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    g.drawText ("ENTREE", left.removeFromTop (13), juce::Justification::left);
    g.drawText ("SORTIE", right.removeFromTop (13), juce::Justification::right);

    g.setFont (juce::FontOptions (big, juce::Font::bold));
    g.setColour (voiced ? colours::ink : colours::outline);
    g.drawText (voiced ? noteName (detNote) : "--", left.removeFromTop ((int) big + 4), juce::Justification::left);
    g.setColour (voiced ? colours::accent : colours::outline);
    g.drawText (voiced ? noteName (tgtNote) : "--", right.removeFromTop ((int) big + 4), juce::Justification::right);

    g.setFont (juce::FontOptions (9.5f));
    g.setColour (colours::dim);
    g.drawText (voiced ? juce::String (hz, 0) + " Hz" : "silence", left.removeFromTop (13), juce::Justification::left);
    const int cents = (int) std::lround (shift * 100.0f);
    g.drawText (voiced ? (cents > 0 ? "+" : "") + juce::String (cents) + " ct" : "", right.removeFromTop (13),
                juce::Justification::right);
}

// ---------------------------------------------------------------------------
JulengineEditor::JulengineEditor (JulengineProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lnf);
    background = juce::ImageCache::getFromMemory (BinaryData::background_jpg, BinaryData::background_jpgSize);
    logo = juce::ImageCache::getFromMemory (BinaryData::knob_png, BinaryData::knob_pngSize);
    addAndMakeVisible (display);

    for (auto* b : { &simpleButton, &proButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        addAndMakeVisible (*b);
    }
    simpleButton.onClick = [this] { if (simpleButton.getToggleState()) setProMode (false); };
    proButton.onClick = [this] { if (proButton.getToggleState()) setProMode (true); };

    setupChoice (key, "key", "TONALITE");
    setupChoice (scale, "scale", "GAMME");
    setupChoice (voice, "voice", "VOIX");
    setupKnob (retune, "retune", "RETUNE");
    setupKnob (transpose, "transpose", "TRANSPOSE");
    setupKnob (mix, "mix", "MIX");

    // The intensity knob drives the same parameter as Retune, inverted.
    intensity.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    intensity.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 18);
    intensity.slider.setRange (0.0, 100.0, 1.0);
    intensity.slider.setTextValueSuffix (" %");
    intensity.slider.setDoubleClickReturnValue (true, 100.0);
    addAndMakeVisible (intensity.slider);
    setupLabel (intensity.label, "INTENSITE AUTOTUNE");

    auto* retuneParam = proc.apvts.getParameter ("retune");
    intensityAtt = std::make_unique<juce::ParameterAttachment> (
        *retuneParam, [this] (float ms) { intensity.slider.setValue (msToIntensity (ms), juce::dontSendNotification); });
    intensity.slider.onDragStart = [this] { intensityDragging = true; intensityAtt->beginGesture(); };
    intensity.slider.onDragEnd = [this] { intensityAtt->endGesture(); intensityDragging = false; };
    intensity.slider.onValueChange = [this]
    {
        const float ms = intensityToMs ((float) intensity.slider.getValue());
        if (intensityDragging) intensityAtt->setValueAsPartOfGesture (ms);
        else intensityAtt->setValueAsCompleteGesture (ms);
    };
    intensityAtt->sendInitialUpdate();
    watchForMax (intensity.slider);

    // The knobs created their text boxes before being attached to the editor;
    // resend the LookAndFeel so they pick up our colours.
    sendLookAndFeelChange();

    const bool pro = (bool) proc.apvts.state.getProperty ("proMode", false);
    (pro ? proButton : simpleButton).setToggleState (true, juce::dontSendNotification);

    setSize (layout::width, layout::banner + layout::controls);
    setProMode (pro);
    startTimerHz (30);
}

JulengineEditor::~JulengineEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void JulengineEditor::setupLabel (juce::Label& l, const juce::String& name)
{
    l.setText (name, juce::dontSendNotification);
    l.setJustificationType (juce::Justification::centred);
    l.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    l.setColour (juce::Label::textColourId, colours::dim);
    l.setBorderSize ({ 0, 2, 0, 2 });
    addAndMakeVisible (l);
}

void JulengineEditor::setupKnob (Knob& k, const juce::String& paramId, const juce::String& name)
{
    k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 18);
    addAndMakeVisible (k.slider);
    setupLabel (k.label, name);
    k.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, paramId, k.slider);
    watchForMax (k.slider);

    // readable value text; double-click resets to the default
    if (auto* param = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (paramId)))
        k.slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
    if (paramId == "retune")
        k.slider.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v)) + " ms"; };
    else if (paramId == "transpose")
        k.slider.textFromValueFunction = [] (double v)
        { const int st = juce::roundToInt (v); return (st > 0 ? "+" : "") + juce::String (st) + " st"; };
    else if (paramId == "mix")
        k.slider.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v)) + " %"; };
    k.slider.updateText();
}

void JulengineEditor::watchForMax (juce::Slider& s)
{
    // Plays the clip when the user pushes the knob to its maximum (not on automation or project load).
    auto wasAtMax = std::make_shared<bool> (s.getValue() >= s.getMaximum());
    auto previous = std::move (s.onValueChange);
    s.onValueChange = [this, &s, wasAtMax, previous]
    {
        if (previous) previous();
        const bool atMax = s.getValue() >= s.getMaximum();
        if (atMax && ! *wasAtMax && s.isMouseOverOrDragging())
            proc.triggerOvenis();
        *wasAtMax = atMax;
    };
}

void JulengineEditor::setupChoice (Choice& c, const juce::String& paramId, const juce::String& name)
{
    if (auto* param = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (paramId)))
        c.box.addItemList (param->choices, 1);
    c.box.setRepaintsOnMouseActivity (true);
    addAndMakeVisible (c.box);
    setupLabel (c.label, name);
    c.label.setJustificationType (juce::Justification::left);
    c.att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, paramId, c.box);
}

void JulengineEditor::setProMode (bool pro)
{
    proMode = pro;
    proc.apvts.state.setProperty ("proMode", pro, nullptr); // saved with the host project

    intensity.slider.setVisible (! pro);
    intensity.label.setVisible (! pro);
    for (juce::Component* c : { (juce::Component*) &retune.slider, (juce::Component*) &retune.label,
                                (juce::Component*) &transpose.slider, (juce::Component*) &transpose.label,
                                (juce::Component*) &mix.slider, (juce::Component*) &mix.label,
                                (juce::Component*) &voice.box, (juce::Component*) &voice.label })
        c->setVisible (pro);

    display.setCompact (! pro);
    resized();
    repaint();
}

juce::Rectangle<int> JulengineEditor::controlsArea() const
{
    return getLocalBounds().withTrimmedTop (layout::banner);
}

void JulengineEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::white);

    const auto banner = getLocalBounds().removeFromTop (layout::banner).toFloat();
    if (background.isValid())
        g.drawImage (background, banner, juce::RectanglePlacement::stretchToFit);

    // dark gradient at the top so the logo, title and buttons stand out
    g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.6f), 0.0f, 0.0f,
                                             juce::Colours::transparentBlack, 0.0f, 80.0f, false));
    g.fillRect (banner.withHeight (80.0f));

    float textX = 16.0f;
    if (logo.isValid())
    {
        const float h = 34.0f;
        const float w = h * (float) logo.getWidth() / (float) logo.getHeight();
        g.drawImage (logo, { 12.0f, 9.0f, w, h }, juce::RectanglePlacement::centred);
        textX = 12.0f + w + 6.0f;
    }
    g.setFont (juce::Font (juce::FontOptions (21.0f, juce::Font::bold)).withExtraKerningFactor (0.14f));
    g.setColour (colours::white);
    g.drawText ("JUL", (int) textX, 10, 60, 32, juce::Justification::centredLeft);
    const int julW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), "JUL"));
    g.setColour (colours::accent);
    g.drawText ("ENGINE", (int) textX + julW + 2, 10, 120, 32, juce::Justification::centredLeft);

    {
        const auto sw = simpleButton.getBounds().getUnion (proButton.getBounds()).toFloat().expanded (2.0f);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (sw, sw.getHeight() * 0.5f);
        g.setColour (colours::white.withAlpha (0.25f));
        g.drawRoundedRectangle (sw, sw.getHeight() * 0.5f, 1.0f);
    }

    // soft shadow under the photo, then a blue separator line
    g.setGradientFill (juce::ColourGradient (colours::ink.withAlpha (0.10f), 0.0f, banner.getBottom(),
                                             colours::ink.withAlpha (0.0f), 0.0f, banner.getBottom() + 10.0f, false));
    g.fillRect (0.0f, banner.getBottom(), (float) getWidth(), 10.0f);

    g.setColour (colours::accent);
    g.fillRect (0.0f, banner.getBottom() - 3.0f, (float) getWidth(), 3.0f);
}

void JulengineEditor::resized()
{
    proButton.setBounds (getWidth() - 16 - 50, 14, 50, 24);
    simpleButton.setBounds (proButton.getX() - 64, 14, 64, 24);

    auto r = controlsArea().reduced (18, 12);

    if (! proMode)
    {
        // simple mode: intensity knob on the left; notes, key and scale on the right
        auto knobCol = r.removeFromLeft (170);
        knobCol = knobCol.withSizeKeepingCentre (knobCol.getWidth(), juce::jmin (knobCol.getHeight(), 16 + 4 + 168));
        intensity.label.setBounds (knobCol.removeFromTop (16));
        knobCol.removeFromTop (4);
        intensity.slider.setBounds (knobCol);

        r.removeFromLeft (16);
        r = r.withSizeKeepingCentre (r.getWidth(), 148);
        display.setBounds (r.removeFromTop (84));
        r.removeFromTop (14);
        const int half = (r.getWidth() - 12) / 2;
        auto keyCol = r.removeFromLeft (half);
        r.removeFromLeft (12);
        auto scaleCol = r;
        key.label.setBounds (keyCol.removeFromTop (16));
        key.box.setBounds (keyCol.removeFromTop (30));
        scale.label.setBounds (scaleCol.removeFromTop (16));
        scale.box.setBounds (scaleCol.removeFromTop (30));
        return;
    }

    // pro mode: notes and keyboard on top, lists and knobs below
    display.setBounds (r.removeFromTop (86));
    r.removeFromTop (10);

    auto choices = r.removeFromLeft (150);
    const int rowH = choices.getHeight() / 3;
    for (auto* c : { &key, &scale, &voice })
    {
        auto row = choices.removeFromTop (rowH);
        c->label.setBounds (row.removeFromTop (14));
        c->box.setBounds (row.removeFromTop (24));
    }

    r.removeFromLeft (12);
    const int kw = r.getWidth() / 3;
    for (auto* k : { &retune, &transpose, &mix })
    {
        auto col = r.removeFromLeft (kw);
        k->label.setBounds (col.removeFromTop (14));
        k->slider.setBounds (col);
    }
}

void JulengineEditor::timerCallback()
{
    const int sc = (int) proc.apvts.getRawParameterValue ("scale")->load();
    const int root = (int) proc.apvts.getRawParameterValue ("key")->load();
    display.update (proc.detectedHz.load(), proc.currentShift.load(), proc.inputLevelDb.load(),
                    JulengineProcessor::scaleMask (sc), root);
}
