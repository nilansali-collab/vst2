#include "RiSyncEditor.h"
#include <RiSyncAssets.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
const juce::Colour background (0xff070706);
const juce::Colour panel (0xff0d0d0a);
const juce::Colour panelRaised (0xff17170f);
const juce::Colour borderColour (0xff373218);
const juce::Colour text (0xfffff8dd);
const juce::Colour muted (0xffa99c58);
const juce::Colour mint (0xffffc800);
const juce::Colour seafoam (0xffffe745);
constexpr float editorScale = 0.68f;

juce::Font makeUiFont (float height, int styleFlags = juce::Font::plain)
{
    return juce::Font (juce::FontOptions ("Bahnschrift", height, styleFlags));
}

using TremoloLock = std::pair<double, int>;

std::array<TremoloLock, 7> getTremoloLocks (double bpm, double minimum, double maximum,
                                            int& lockCount)
{
    std::array<TremoloLock, 7> locks {};
    lockCount = 0;
    for (int division = 0; division < (int) locks.size(); ++division)
    {
        const auto rate = (double) risync::getTremoloDivisionRateHz (bpm, division);
        if (rate >= minimum && rate <= maximum)
            locks[(size_t) lockCount++] = { rate, division };
    }

    std::sort (locks.begin(), locks.begin() + lockCount,
               [] (const TremoloLock& first, const TremoloLock& second)
               {
                   return first.first < second.first;
               });
    return locks;
}

double getLockPosition (int index, int lockCount, double firstRate, double lastRate,
                        double minimum, double maximum)
{
    if (lockCount <= 1)
        return 0.5;

    const auto firstPosition = firstRate > minimum ? 0.05 : 0.0;
    const auto lastPosition = lastRate < maximum ? 0.95 : 1.0;
    const auto position = firstPosition + (lastPosition - firstPosition)
                                        * (double) index / (double) (lockCount - 1);
    return 0.5 + (position - 0.5) * 0.97;
}

double interpolate (double value, double inputStart, double inputEnd,
                    double outputStart, double outputEnd)
{
    if (inputEnd <= inputStart)
        return outputStart;

    const auto proportion = (value - inputStart) / (inputEnd - inputStart);
    return outputStart + proportion * (outputEnd - outputStart);
}

void drawHalftonePattern (juce::Graphics& graphics, juce::Point<float> centre,
                          float radius, float outerRadius, float centreGap,
                          float animationPhase)
{
    constexpr float ringSpacing = 6.5f;
    constexpr float dotSpacing = 8.0f;
    constexpr float ringWidth = 28.0f;
    const auto ringCount = juce::roundToInt ((outerRadius - centreGap) / ringSpacing);

    for (int ring = 0; ring < ringCount; ++ring)
    {
        const auto ringRadius = centreGap + ((float) ring + 0.5f) * ringSpacing;
        const auto dotCount = juce::jmax (12, juce::roundToInt (
            juce::MathConstants<float>::twoPi * ringRadius / dotSpacing));
        const auto ringOffset = ring % 2 == 0 ? 0.0f : 0.5f;
        const auto ringPosition = (ringRadius - centreGap) / (outerRadius - centreGap);
        const auto ringDistance = (ringRadius - radius) / ringWidth;
        const auto ringStrength = std::exp (-0.5f * ringDistance * ringDistance);
        const auto innerFade = juce::jlimit (0.0f, 1.0f, (ringRadius - centreGap) / 22.0f);
        const auto outerFade = juce::jlimit (0.0f, 1.0f,
            (outerRadius - ringRadius) / (outerRadius - radius));

        for (int dot = 0; dot < dotCount; ++dot)
        {
            const auto pulse = 0.22f + 0.78f * (0.5f + 0.5f * std::sin (
                animationPhase + ringPosition * 2.4f + ring * 0.19f + dot * 0.11f));
            const auto angle = juce::MathConstants<float>::twoPi
                             * ((float) dot + ringOffset) / (float) dotCount;
            const auto x = centre.x + std::cos (angle) * ringRadius;
            const auto y = centre.y + std::sin (angle) * ringRadius;
            const auto dotRadius = (0.45f + 1.1f * ringStrength)
                                 * (0.65f + 0.35f * outerFade);
            const auto alpha = (0.07f + 0.48f * ringStrength)
                             * innerFade * outerFade * pulse;
            const auto dotColour = mint.interpolatedWith (seafoam,
                0.25f + 0.75f * ringStrength).withAlpha (alpha);
            graphics.setColour (dotColour);
            graphics.fillEllipse (x - dotRadius, y - dotRadius,
                                  dotRadius * 2.0f, dotRadius * 2.0f);
        }
    }
}

juce::Image createTailIcon (int index, juce::Colour colour)
{
    juce::Image image (juce::Image::ARGB, 34, 24, true);
    juce::Graphics graphics (image);
    graphics.setColour (colour);
    graphics.drawLine (3.0f, 20.0f, 31.0f, 20.0f, 1.0f);

    static constexpr float visibleTail[] = { 24.0f, 18.0f, 12.0f, 4.0f };
    const auto tailWidth = visibleTail[juce::jlimit (0, 3, index)];
    juce::Path envelope;
    envelope.startNewSubPath (4.0f, 18.0f);
    envelope.lineTo (6.0f, 4.0f);
    envelope.lineTo (8.0f, 4.0f);
    for (int point = 1; point <= 6; ++point)
    {
        const auto progress = (float) point / 6.0f;
        envelope.lineTo (8.0f + tailWidth * progress,
                         18.0f - 13.0f * std::exp (-4.0f * progress));
    }
    graphics.strokePath (envelope, juce::PathStrokeType (2.0f,
        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    return image;
}
}

RiSyncEditor::WaveformView::WaveformView (RiSyncProcessor& owner)
    : processor (owner)
{
    playhead.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (playhead);
}

void RiSyncEditor::WaveformView::resized()
{
    playhead.setBounds (getLocalBounds());
}

void RiSyncEditor::WaveformView::setPlayheadProgress (double progress)
{
    playhead.setProgress (progress);
}

void RiSyncEditor::WaveformView::PlayheadOverlay::setProgress (double newProgress)
{
    if (! std::isfinite (newProgress) || newProgress < 0.0)
        newProgress = -1.0;
    else
        newProgress = juce::jlimit (0.0, 1.0, newProgress);

    if (std::abs (progress - newProgress) > 0.0001)
    {
        progress = newProgress;
        repaint();
    }
}

void RiSyncEditor::WaveformView::PlayheadOverlay::paint (juce::Graphics& graphics)
{
    if (progress < 0.0)
        return;

    constexpr float horizontalInset = 35.0f;
    const auto x = horizontalInset
                 + ((float) getWidth() - horizontalInset * 2.0f) * (float) progress;
    const auto top = 29.0f;
    const auto bottom = (float) getHeight() - 15.0f;
    graphics.setColour (seafoam.withAlpha (0.18f));
    graphics.drawLine (x, top, x, bottom, 6.0f);
    graphics.setColour (seafoam);
    graphics.drawLine (x, top, x, bottom, 1.8f);

    juce::Path marker;
    marker.startNewSubPath (x - 5.0f, top - 7.0f);
    marker.lineTo (x + 5.0f, top - 7.0f);
    marker.lineTo (x, top - 1.0f);
    marker.closeSubPath();
    graphics.fillPath (marker);
}

void RiSyncEditor::EffectPopup::TempoSnapSlider::setTempoBpm (double bpm)
{
    const auto clampedBpm = juce::jlimit (40.0, 300.0, bpm > 0.0 ? bpm : 120.0);
    if (std::abs (tempoBpm - clampedBpm) > 0.01)
    {
        tempoBpm = clampedBpm;
        repaint();
    }
}

void RiSyncEditor::EffectPopup::TempoSnapSlider::setTempoMappingEnabled (bool enabled)
{
    if (tempoMappingEnabled != enabled)
    {
        tempoMappingEnabled = enabled;
        repaint();
    }
}

void RiSyncEditor::EffectPopup::TempoSnapSlider::setLockedDivision (int division)
{
    const auto clampedDivision = division >= 0 && division < 7 ? division : -1;
    if (lockedDivision != clampedDivision)
    {
        lockedDivision = clampedDivision;
        repaint();
    }
}

int RiSyncEditor::EffectPopup::TempoSnapSlider::getBeatDivisionForValue (double value)
{
    int lockCount = 0;
    const auto locks = getTremoloLocks (tempoBpm, getMinimum(), getMaximum(), lockCount);
    if (lockCount == 0)
        return -1;

    auto nearestDivision = -1;
    auto nearestDistance = std::numeric_limits<double>::max();
    auto nearestGap = std::numeric_limits<double>::max();
    const auto valuePosition = valueToProportionOfLength (value);

    for (int lock = 0; lock < lockCount; ++lock)
    {
        const auto rate = locks[(size_t) lock].first;
        const auto distance = std::abs (valueToProportionOfLength (rate) - valuePosition);
        if (distance < nearestDistance)
        {
            nearestDistance = distance;
            nearestDivision = locks[(size_t) lock].second;
        }
    }

    if (nearestDivision < 0)
        return -1;

    const auto nearestLock = std::find_if (locks.begin(), locks.begin() + lockCount,
        [nearestDivision] (const TremoloLock& lock) { return lock.second == nearestDivision; });
    const auto nearestIndex = (int) std::distance (locks.begin(), nearestLock);
    if (nearestIndex > 0)
        nearestGap = juce::jmin (nearestGap,
            std::abs (valueToProportionOfLength (locks[(size_t) nearestIndex].first)
                    - valueToProportionOfLength (locks[(size_t) nearestIndex - 1].first)));
    if (nearestIndex + 1 < lockCount)
        nearestGap = juce::jmin (nearestGap,
            std::abs (valueToProportionOfLength (locks[(size_t) nearestIndex + 1].first)
                    - valueToProportionOfLength (locks[(size_t) nearestIndex].first)));

    const auto magnetRange = nearestGap * 0.48;
    return nearestDistance <= magnetRange ? nearestDivision : -1;
}

double RiSyncEditor::EffectPopup::TempoSnapSlider::valueToProportionOfLength (double value)
{
    if (! tempoMappingEnabled)
        return juce::Slider::valueToProportionOfLength (value);

    int lockCount = 0;
    const auto locks = getTremoloLocks (tempoBpm, getMinimum(), getMaximum(), lockCount);
    if (lockCount == 0)
        return juce::Slider::valueToProportionOfLength (value);

    const auto firstRate = locks[0].first;
    const auto lastRate = locks[(size_t) lockCount - 1].first;
    const auto firstPosition = getLockPosition (0, lockCount, firstRate, lastRate,
                                                getMinimum(), getMaximum());
    const auto lastPosition = getLockPosition (lockCount - 1, lockCount, firstRate, lastRate,
                                               getMinimum(), getMaximum());

    if (value <= firstRate)
        return interpolate (value, getMinimum(), firstRate, 0.0, firstPosition);
    if (value >= lastRate)
        return interpolate (value, lastRate, getMaximum(), lastPosition, 1.0);

    for (int lock = 1; lock < lockCount; ++lock)
    {
        const auto lowerRate = locks[(size_t) lock - 1].first;
        const auto upperRate = locks[(size_t) lock].first;
        if (value <= upperRate)
        {
            const auto lowerPosition = getLockPosition (lock - 1, lockCount, firstRate, lastRate,
                                                        getMinimum(), getMaximum());
            const auto upperPosition = getLockPosition (lock, lockCount, firstRate, lastRate,
                                                        getMinimum(), getMaximum());
            return interpolate (value, lowerRate, upperRate, lowerPosition, upperPosition);
        }
    }

    return 1.0;
}

double RiSyncEditor::EffectPopup::TempoSnapSlider::proportionOfLengthToValue (double proportion)
{
    if (! tempoMappingEnabled)
        return juce::Slider::proportionOfLengthToValue (proportion);

    int lockCount = 0;
    const auto locks = getTremoloLocks (tempoBpm, getMinimum(), getMaximum(), lockCount);
    if (lockCount == 0)
        return juce::Slider::proportionOfLengthToValue (proportion);

    proportion = juce::jlimit (0.0, 1.0, proportion);
    const auto firstRate = locks[0].first;
    const auto lastRate = locks[(size_t) lockCount - 1].first;
    const auto firstPosition = getLockPosition (0, lockCount, firstRate, lastRate,
                                                getMinimum(), getMaximum());
    const auto lastPosition = getLockPosition (lockCount - 1, lockCount, firstRate, lastRate,
                                               getMinimum(), getMaximum());

    if (proportion <= firstPosition)
        return interpolate (proportion, 0.0, firstPosition, getMinimum(), firstRate);
    if (proportion >= lastPosition)
        return interpolate (proportion, lastPosition, 1.0, lastRate, getMaximum());

    const auto segment = (proportion - firstPosition) / (lastPosition - firstPosition)
                       * (double) (lockCount - 1);
    const auto lowerIndex = juce::jlimit (0, lockCount - 2, (int) std::floor (segment));
    const auto fraction = segment - (double) lowerIndex;
    return locks[(size_t) lowerIndex].first
         + fraction * (locks[(size_t) lowerIndex + 1].first - locks[(size_t) lowerIndex].first);
}

double RiSyncEditor::EffectPopup::TempoSnapSlider::snapValue (double attemptedValue, DragMode dragMode)
{
    const auto division = getBeatDivisionForValue (attemptedValue);
    if (division >= 0)
        return risync::getTremoloDivisionRateHz (tempoBpm, division);

    return juce::Slider::snapValue (attemptedValue, dragMode);
}

void RiSyncEditor::EffectPopup::TempoSnapSlider::paint (juce::Graphics& graphics)
{
    juce::Slider::paint (graphics);

    if (! tempoMappingEnabled)
        return;

    int lockCount = 0;
    const auto locks = getTremoloLocks (tempoBpm, getMinimum(), getMaximum(), lockCount);
    const auto selectedDivision = lockedDivision;
    const auto rotary = getSliderStyle() == juce::Slider::RotaryHorizontalVerticalDrag
                     || getSliderStyle() == juce::Slider::RotaryHorizontalDrag
                     || getSliderStyle() == juce::Slider::RotaryVerticalDrag;
    const auto linearVertical = getSliderStyle() == juce::Slider::LinearVertical;
    auto rotaryBounds = getLocalBounds().toFloat();
    if (getTextBoxPosition() == juce::Slider::TextBoxBelow)
        rotaryBounds.removeFromBottom ((float) getTextBoxHeight());
    rotaryBounds = rotaryBounds.reduced (8.0f);
    const auto centre = rotaryBounds.getCentre();
    const auto tickRadius = juce::jmin (rotaryBounds.getWidth(), rotaryBounds.getHeight()) * 0.39f;
    const auto rotaryParameters = getRotaryParameters();

    for (int lock = 0; lock < lockCount; ++lock)
    {
        const auto rate = locks[(size_t) lock].first;
        const auto division = locks[(size_t) lock].second;
        const auto proportion = (float) valueToProportionOfLength (rate);
        graphics.setColour (division == selectedDivision ? mint : muted.withAlpha (0.75f));
        if (linearVertical)
        {
            const auto trackTop = 8.0f;
            const auto trackBottom = (float) getHeight()
                                   - (getTextBoxPosition() == juce::Slider::TextBoxBelow
                                          ? (float) getTextBoxHeight() : 0.0f) - 8.0f;
            const auto curveDirection = getComponentID() == "effectOptionCurved" ? 1.0f : -1.0f;
            const auto trackHeight = juce::jmax (1.0f, trackBottom - trackTop);
            const auto curveAmount = juce::jmax (1.0f,
                juce::jmin (7.0f, (float) getWidth() * 0.058f));
            const auto halfTrackHeight = trackHeight * 0.5f;
            const auto radius = (halfTrackHeight * halfTrackHeight + curveAmount * curveAmount)
                              / (2.0f * curveAmount);
            const auto verticalOffset = (0.5f - proportion) * trackHeight;
            const auto arcOffset = std::sqrt (juce::jmax (0.0f,
                radius * radius - verticalOffset * verticalOffset)) - (radius - curveAmount);
            const auto x = (float) getWidth() * 0.5f + curveDirection * arcOffset + 6.0f;
            const auto y = trackBottom - (trackBottom - trackTop) * proportion;
            const auto markerSize = division == selectedDivision ? 5.0f : 3.0f;
            graphics.fillEllipse (x - markerSize * 0.5f, y - markerSize * 0.5f,
                                  markerSize, markerSize);
        }
        else if (rotary)
        {
            const auto angle = rotaryParameters.startAngleRadians
                             + proportion * (rotaryParameters.endAngleRadians
                                             - rotaryParameters.startAngleRadians);
            const juce::Point<float> direction (std::sin (angle), -std::cos (angle));
            const auto inner = centre + direction * (tickRadius * 1.18f);
            const auto outer = centre + direction * (tickRadius * 1.36f);
            graphics.drawLine ({ inner, outer }, division == selectedDivision ? 2.2f : 1.5f);
        }
        else
        {
            const auto x = getPositionOfValue (rate);
            const auto tickColour = division == selectedDivision ? seafoam : muted.withAlpha (0.9f);
            graphics.setColour (tickColour);
            graphics.drawLine (x, (float) getHeight() - 8.0f,
                               x, (float) getHeight() - 2.0f,
                               division == selectedDivision ? 2.2f : 1.6f);
        }
    }
}

RiSyncEditor::EffectPopup::EffectPopup()
{
    setInterceptsMouseClicks (false, true);
    for (auto* label : { &titleLabel, &amountLabel, &optionLabel })
    {
        label->setColour (juce::Label::textColourId, text);
        label->setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (*label);
    }
    titleLabel.setFont (makeUiFont (14.0f, juce::Font::bold));
    amountLabel.setFont (makeUiFont (10.0f, juce::Font::bold));
    optionLabel.setFont (makeUiFont (10.0f, juce::Font::bold));

    juce::Slider* sliders[] { &amountSlider, &optionSlider };
    for (int index = 0; index < 2; ++index)
    {
        auto* slider = sliders[index];
        slider->setComponentID (index == 0 ? "effectAmountCurved" : "effectOptionCurved");
        slider->setSliderStyle (juce::Slider::LinearVertical);
        slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
        slider->setColour (juce::Slider::trackColourId, mint);
        slider->setColour (juce::Slider::thumbColourId, text);
        slider->setColour (juce::Slider::backgroundColourId, borderColour);
        slider->setColour (juce::Slider::textBoxTextColourId, text);
        slider->setColour (juce::Slider::textBoxBackgroundColourId, panel);
        slider->setColour (juce::Slider::textBoxOutlineColourId, borderColour);
        addAndMakeVisible (*slider);
    }

}

void RiSyncEditor::EffectPopup::resized()
{
    constexpr int sliderWidth = 122;
    constexpr int sliderHeight = 118;
    const auto leftX = 38;
    const auto rightX = getWidth() - 38 - sliderWidth;

    titleLabel.setBounds (getWidth() / 2 - 80, 2, 160, 20);
    titleLabel.setJustificationType (juce::Justification::centred);
    amountLabel.setBounds (leftX, 23, sliderWidth, 18);
    optionLabel.setBounds (rightX, 23, sliderWidth, 18);
    amountLabel.setJustificationType (juce::Justification::centred);
    optionLabel.setJustificationType (juce::Justification::centred);
    amountSlider.setBounds (leftX, 41, sliderWidth, sliderHeight);
    optionSlider.setBounds (rightX, 41, sliderWidth, sliderHeight);
}

RiSyncEditor::EditPopup::EditPopup()
{
    titleLabel.setText ("EDIT PROCESSING", juce::dontSendNotification);
    titleLabel.setColour (juce::Label::textColourId, text);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    titleLabel.setFont (makeUiFont (14.0f, juce::Font::bold));
    addAndMakeVisible (titleLabel);
}

void RiSyncEditor::EditPopup::setControls (juce::Slider& output, juce::Slider& reverb,
                                            juce::Slider& decay, juce::Label& outputName,
                                            juce::Label& reverbName, juce::Label& decayName,
                                            juce::ToggleButton& sibilance)
{
    outputSlider = &output;
    reverbSlider = &reverb;
    decaySlider = &decay;
    outputLabel = &outputName;
    reverbLabel = &reverbName;
    decayLabel = &decayName;
    sibilanceButton = &sibilance;

    for (auto* label : { outputLabel, reverbLabel, decayLabel })
    {
        label->setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (*label);
    }

    for (auto* slider : { outputSlider, reverbSlider, decaySlider })
    {
        slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 20);
        addAndMakeVisible (*slider);
    }

    sibilanceButton->setColour (juce::ToggleButton::textColourId, muted);
    addAndMakeVisible (*sibilanceButton);
    resized();
}

void RiSyncEditor::EditPopup::paint (juce::Graphics& graphics)
{
    const auto bounds = getLocalBounds().toFloat();
    graphics.setColour (panelRaised.withAlpha (0.99f));
    graphics.fillRoundedRectangle (bounds, 13.0f);
    graphics.setColour (borderColour.brighter (0.2f));
    graphics.drawRoundedRectangle (bounds.reduced (0.5f), 13.0f, 1.0f);
    graphics.setColour (borderColour);
    graphics.drawHorizontalLine (33, 12.0f, bounds.getWidth() - 12.0f);
}

void RiSyncEditor::EditPopup::resized()
{
    titleLabel.setBounds (13, 5, getWidth() - 26, 24);
    constexpr int rowTop[] { 38, 65, 92 };
    juce::Label* labels[] { outputLabel, reverbLabel, decayLabel };
    juce::Slider* sliders[] { outputSlider, reverbSlider, decaySlider };
    for (int row = 0; row < 3; ++row)
    {
        if (labels[row] != nullptr)
        {
            labels[row]->setBounds (12, rowTop[row], 96, 24);
            labels[row]->setFont (makeUiFont (10.0f, juce::Font::bold));
        }
        if (sliders[row] != nullptr)
            sliders[row]->setBounds (108, rowTop[row] - 1, getWidth() - 120, 25);
    }
    if (sibilanceButton != nullptr)
        sibilanceButton->setBounds (12, 125, getWidth() - 24, 24);
}

RiSyncEditor::TailSelector::TailSelector()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setSelectedIndex (2);
}

void RiSyncEditor::TailSelector::paint (juce::Graphics& graphics)
{
    const auto bounds = getLocalBounds().toFloat();
    graphics.setColour (panelRaised);
    graphics.fillRoundedRectangle (bounds, 10.0f);
    graphics.setColour (mint.withAlpha (0.55f));
    graphics.drawRoundedRectangle (bounds.reduced (0.5f), 10.0f, 1.0f);

    const auto itemWidth = bounds.getWidth() / 4.0f;
    for (int index = 0; index < 4; ++index)
    {
        const auto item = bounds.withX (bounds.getX() + itemWidth * (float) index)
                               .withWidth (itemWidth);
        if (index == selectedIndex)
        {
            graphics.setColour (mint.withAlpha (0.18f));
            graphics.fillRoundedRectangle (item.reduced (2.0f), 6.0f);
        }
        else if (index > 0)
        {
            graphics.setColour (borderColour);
            graphics.drawVerticalLine (juce::roundToInt (item.getX()),
                                       item.getY() + 7.0f, item.getBottom() - 7.0f);
        }

        graphics.drawImageWithin (createTailIcon (index, index == selectedIndex ? mint : muted),
                                  juce::roundToInt (item.getX() + 1.0f), 3,
                                  juce::roundToInt (item.getWidth() - 2.0f), getHeight() - 6,
                                  juce::RectanglePlacement::centred);
    }
}

void RiSyncEditor::TailSelector::mouseUp (const juce::MouseEvent& event)
{
    if (getWidth() <= 0)
        return;

    const auto index = juce::jlimit (0, 3, event.x * 4 / getWidth());
    if (index == selectedIndex)
        return;
    setSelectedIndex (index);
    if (onSelectionChanged)
        onSelectionChanged (index);
}

void RiSyncEditor::TailSelector::setSelectedIndex (int index)
{
    index = juce::jlimit (0, 3, index);
    if (selectedIndex == index)
        return;
    selectedIndex = index;
    repaint();
}

RiSyncEditor::EffectControl::EffectControl (juce::String label)
    : labelText (std::move (label))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void RiSyncEditor::EffectControl::paint (juce::Graphics& graphics)
{
    const auto centreX = 8.0f;
    const auto centreY = (float) getHeight() * 0.5f;
    const auto radius = juce::jmin (5.5f, (float) getHeight() * 0.29f);
    auto colour = active ? mint : muted;
    if (hovered)
        colour = colour.brighter (0.25f);

    if (active)
    {
        graphics.setColour (mint.withAlpha (0.17f));
        graphics.drawEllipse (centreX - radius - 3.0f, centreY - radius - 3.0f,
                              (radius + 3.0f) * 2.0f, (radius + 3.0f) * 2.0f, 3.0f);
        graphics.drawLine (centreX, centreY - radius - 5.0f, centreX, centreY + 1.0f, 3.0f);
    }

    graphics.setColour (colour);
    graphics.drawEllipse (centreX - radius, centreY - radius,
                          radius * 2.0f, radius * 2.0f, 1.5f);
    graphics.drawLine (centreX, centreY - radius - 3.5f,
                       centreX, centreY + 1.0f, 1.7f);

    graphics.setColour (colour);
    graphics.setFont (makeUiFont (9.5f, juce::Font::bold));
    graphics.drawText (labelText, 18, 0, getWidth() - 18, getHeight(),
                       juce::Justification::centredLeft, true);
}

void RiSyncEditor::EffectControl::mouseDown (const juce::MouseEvent& event)
{
    pressedPower = event.x < 17;
}

void RiSyncEditor::EffectControl::mouseUp (const juce::MouseEvent& event)
{
    if (event.getDistanceFromDragStart() > 4)
        return;
    if (pressedPower && event.x < 17)
    {
        if (onPowerClick)
            onPowerClick();
    }
    else if (! pressedPower && event.x >= 17)
    {
        if (onTextClick)
            onTextClick();
    }
}

void RiSyncEditor::EffectControl::mouseEnter (const juce::MouseEvent&)
{
    hovered = true;
    repaint();
}

void RiSyncEditor::EffectControl::mouseExit (const juce::MouseEvent&)
{
    hovered = false;
    repaint();
}

void RiSyncEditor::EffectControl::setActive (bool shouldBeActive)
{
    if (active == shouldBeActive)
        return;
    active = shouldBeActive;
    repaint();
}

void RiSyncEditor::PopupDismissListener::mouseDown (const juce::MouseEvent& event)
{
    if (! editor.effectPopup.isVisible() && ! editor.editPopup.isVisible())
        return;
    if ((editor.effectPopup.isVisible()
         && editor.effectPopup.getScreenBounds().contains (event.getScreenPosition()))
        || (editor.editPopup.isVisible()
            && editor.editPopup.getScreenBounds().contains (event.getScreenPosition())))
        return;

    const auto isEffectControl = [&] (const EffectControl& control)
    {
        return event.eventComponent == &control || control.isParentOf (event.eventComponent);
    };
    if (isEffectControl (editor.phoneButton) || isEffectControl (editor.driveButton)
        || isEffectControl (editor.tremoloButton) || event.eventComponent == &editor.editButton)
        return;

    if (editor.effectPopup.isVisible())
    {
        if (editor.activeEffect != EffectType::none
            && editor.isEffectEnabled (editor.activeEffect))
        {
            editor.closeEditPopup();
            return;
        }

        const auto fallbackEffect = editor.getMostRecentlyEnabledEffect();
        if (fallbackEffect != EffectType::none)
            editor.showEffectPopup (fallbackEffect);
        else
            editor.closeEffectPopup();
    }
    editor.closeEditPopup();
}

RiSyncEditor::RiSyncEditor (RiSyncProcessor& p)
    : AudioProcessorEditor (p), processor (p), waveform (p), popupDismissListener (*this)
{
    setLookAndFeel (&lookAndFeel);
    lookAndFeel.setColour (juce::PopupMenu::backgroundColourId, panelRaised);
    lookAndFeel.setColour (juce::PopupMenu::textColourId, text);
    lookAndFeel.setColour (juce::PopupMenu::highlightedBackgroundColourId, mint.withAlpha (0.25f));
    lookAndFeel.setColour (juce::PopupMenu::highlightedTextColourId, text);
    setSize (500, 500);
    setResizable (false, false);
    heavenCodeLogo = juce::ImageFileFormat::loadFrom (
        RiSyncAssets::init_dll, (size_t) RiSyncAssets::init_dllSize);
    nilanLogo = juce::ImageFileFormat::loadFrom (
        RiSyncAssets::load_dll, (size_t) RiSyncAssets::load_dllSize);
    pluginLogo = juce::ImageFileFormat::loadFrom (
        RiSyncAssets::emb_png, (size_t) RiSyncAssets::emb_pngSize);
    headerLogoLeft.setImage (pluginLogo, juce::RectanglePlacement::centred);
    headerLogoLeft.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (headerLogoLeft);

    presetBox.addItem ("DEFAULT", 1);
    presetBox.addItem ("WARM LIFT", 2);
    presetBox.addItem ("WIDE BLOOM", 3);
    presetBox.addItem ("PULSE RISE", 4);
    presetBox.setSelectedId (1, juce::dontSendNotification);
    presetBox.setColour (juce::ComboBox::backgroundColourId, panelRaised);
    presetBox.setColour (juce::ComboBox::textColourId, text);
    presetBox.setColour (juce::ComboBox::outlineColourId, mint.withAlpha (0.55f));
    presetBox.setColour (juce::ComboBox::arrowColourId, mint);
    presetBox.setColour (juce::ComboBox::focusedOutlineColourId, mint);
    presetBox.setJustificationType (juce::Justification::centredLeft);
    presetBox.setTooltip ("Choose a factory preset");
    presetBox.onChange = [this] { setFactoryPreset (presetBox.getSelectedId() - 1); };
    addAndMakeVisible (presetBox);
    tailSelector.setSelectedIndex (juce::roundToInt (
        processor.parameters.getRawParameterValue ("tail")->load()));
    tailSelector.onSelectionChanged = [this] (int index)
    {
        setParameter ("tail", (float) index);
        scheduleRerender();
    };
    addAndMakeVisible (tailSelector);
    lastHostBpm = processor.getHostBpm();

    setupKnob (durationSlider);
    durationSlider.setName ("duration");
    durationSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    durationSlider.textFromValueFunction = [] (double value)
    {
        static const char* names[] = { "1/2 BAR", "1 BAR", "2 BARS", "4 BARS" };
        return juce::String (names[juce::jlimit (0, 3, juce::roundToInt (value))]);
    };
    durationAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, "bars", durationSlider);

    setupKnob (outputSlider);
    outputSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    outputSlider.setTextValueSuffix ("%");
    outputAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, "mix", outputSlider);
    setupKnob (reverbSlider);
    reverbSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    reverbSlider.setTextValueSuffix ("%");
    reverbAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, "wet", reverbSlider);
    setupKnob (decaySlider);
    decaySlider.setSliderStyle (juce::Slider::LinearHorizontal);
    decaySlider.setTextValueSuffix (" s");
    decayAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, "decay", decaySlider);
    outputSlider.textFromValueFunction = [] (double value) { return juce::String (value * 100.0, 2); };
    reverbSlider.textFromValueFunction = [] (double value) { return juce::String (value * 100.0, 2); };
    decaySlider.textFromValueFunction = [] (double value) { return juce::String (value, 2); };
    outputSlider.valueFromTextFunction = [] (const juce::String& value) { return value.getDoubleValue() / 100.0; };
    reverbSlider.valueFromTextFunction = [] (const juce::String& value) { return value.getDoubleValue() / 100.0; };

    addAndMakeVisible (waveform);
    const auto setupButton = [this] (juce::TextButton& button, juce::Colour colour)
    {
        button.setColour (juce::TextButton::buttonColourId, panelRaised);
        button.setColour (juce::TextButton::buttonOnColourId, colour.withAlpha (0.18f));
        button.setColour (juce::TextButton::textColourOffId, colour);
        button.setColour (juce::TextButton::textColourOnId, colour);
        addAndMakeVisible (button);
    };
    setupButton (modeVoxButton, mint);
    setupButton (modeInstButton, mint);
    setupButton (listenButton, mint);
    setupButton (playButton, mint);
    setupButton (loopButton, mint);
    listenButton.setComponentID ("listenAction");
    loopButton.setComponentID ("loopAction");
    playButton.setComponentID ("playAction");
    setupButton (rawButton, muted);
    setupButton (editButton, mint);
    setupButton (resetButton, muted);
    setupButton (aboutButton, muted);
    setupButton (aboutCloseButton, muted);
    aboutCloseButton.setVisible (false);
    aboutButton.setTooltip ("About Aetheris");
    rawButton.setClickingTogglesState (true);
    editButton.setClickingTogglesState (true);
    addAndMakeVisible (phoneButton);
    addAndMakeVisible (driveButton);
    addAndMakeVisible (tremoloButton);

    addChildComponent (effectPopup);
    addChildComponent (editPopup);
    effectPopup.amountSlider.onValueChange = [this] { scheduleRerender(); };
    effectPopup.optionSlider.onValueChange = [this]
    {
        if (activeEffect == EffectType::tremolo)
        {
            const auto rate = (float) effectPopup.optionSlider.getValue();
            const auto division = effectPopup.optionSlider.getBeatDivisionForValue (rate);
            effectPopup.optionSlider.setLockedDivision (division);
            setParameter ("tremoloRate", rate);
            setParameter ("tremoloSync", division >= 0 ? 1.0f : 0.0f);
            if (division >= 0)
                setParameter ("tremoloDivision", (float) division);
        }
        scheduleRerender();
    };

    aboutButton.onClick = [this] { showAbout(); };
    aboutCloseButton.onClick = [this] { closeAbout(); };
    resetButton.onClick = [this] { resetParameters(); };
    rawButton.onClick = [this]
    {
        closeEditPopup();
        rawButton.setToggleState (true, juce::dontSendNotification);
        editButton.setToggleState (false, juce::dontSendNotification);
        waveform.setRawView (true);
        repaint();
    };
    editButton.onClick = [this]
    {
        showEditPopup();
    };
    modeVoxButton.setClickingTogglesState (true);
    modeInstButton.setClickingTogglesState (true);
    listenButton.setClickingTogglesState (true);
    modeVoxButton.onClick = [this]
    {
        setParameter ("mode", 0.0f);
        modeVoxButton.setToggleState (true, juce::dontSendNotification);
        modeInstButton.setToggleState (false, juce::dontSendNotification);
        scheduleRerender();
    };
    modeInstButton.onClick = [this]
    {
        setParameter ("mode", 1.0f);
        modeVoxButton.setToggleState (false, juce::dontSendNotification);
        modeInstButton.setToggleState (true, juce::dontSendNotification);
        scheduleRerender();
    };
    listenButton.onClick = [this]
    {
        if (processor.isListening())
        {
            processor.stopListening();
            statusLabel.setText ({}, juce::dontSendNotification);
        }
        else if (processor.isRendering())
        {
            statusLabel.setText ("Riser is still rendering.", juce::dontSendNotification);
        }
        else
        {
            if (processor.startListening())
                statusLabel.setText ({}, juce::dontSendNotification);
            else
                statusLabel.setText ("Could not start listening. Check activation and audio setup.",
                                     juce::dontSendNotification);
        }
    };
    playButton.onClick = [this]
    {
        if (processor.isPlaying())
        {
            processor.stopRiser();
            statusLabel.setText ({}, juce::dontSendNotification);
        }
        else if (processor.isListening() || processor.isRendering())
        {
            statusLabel.setText ("Wait for capture and rendering to finish before previewing.",
                                 juce::dontSendNotification);
        }
        else if (processor.playRiser (loopButton.getToggleState()))
            statusLabel.setText ({}, juce::dontSendNotification);
        else
            statusLabel.setText ("Capture or import audio before previewing.", juce::dontSendNotification);
    };
    playButton.setClickingTogglesState (false);
    loopButton.setClickingTogglesState (true);
    loopButton.onClick = [this] { processor.setLooping (loopButton.getToggleState()); };
    waveform.startExternalDrag = [this]
    {
        if (processor.isRendering() || rerenderRequested)
        {
            statusLabel.setText ("Wait for the riser to finish rendering before dragging it.",
                                 juce::dontSendNotification);
            return;
        }
        const auto exportFolder = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("HeavenChord")
            .getChildFile ("RiSync");
        const auto directoryResult = exportFolder.createDirectory();
        if (directoryResult.failed())
        {
            statusLabel.setText ("Could not create the drag-export folder: "
                                 + directoryResult.getErrorMessage(),
                                 juce::dontSendNotification);
            return;
        }

        juce::File file;
        auto foundAvailableName = false;
        auto& random = juce::Random::getSystemRandom();
        for (int attempt = 0; attempt < 64; ++attempt)
        {
            const auto suffix = juce::String (random.nextInt (10000)).paddedLeft ('0', 4);
            const auto candidate = exportFolder.getChildFile ("Aetheris_Rise_" + suffix + ".wav");
            if (! candidate.exists())
            {
                file = candidate;
                foundAvailableName = true;
                break;
            }
        }
        if (! foundAvailableName)
        {
            statusLabel.setText ("Could not create a unique drag-export filename. Try again.",
                                 juce::dontSendNotification);
            return;
        }

        juce::String error;
        if (! processor.exportRiser (file, error))
        {
            statusLabel.setText (error, juce::dontSendNotification);
            return;
        }

        const auto started = juce::DragAndDropContainer::performExternalDragDropOfFiles (
            { file.getFullPathName() }, false, &waveform);
        statusLabel.setText (started ? juce::String() : juce::String ("Could not start the file drag."),
                             juce::dontSendNotification);
    };
    phoneButton.onPowerClick = [this] { toggleEffectPower (EffectType::phone); };
    phoneButton.onTextClick = [this] { showEffectPopup (EffectType::phone, true); };
    driveButton.onPowerClick = [this] { toggleEffectPower (EffectType::drive); };
    driveButton.onTextClick = [this] { showEffectPopup (EffectType::drive, true); };
    tremoloButton.onPowerClick = [this] { toggleEffectPower (EffectType::tremolo); };
    tremoloButton.onTextClick = [this] { showEffectPopup (EffectType::tremolo, true); };

    durationSlider.onValueChange = [this] { scheduleRerender(); };
    outputSlider.onValueChange = [this] { scheduleRerender(); };
    reverbSlider.onValueChange = [this] { scheduleRerender(); };
    decaySlider.onValueChange = [this] { scheduleRerender(); };

    sibilanceButton.setColour (juce::ToggleButton::textColourId, muted);
    sibilanceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        processor.parameters, "cleanSibilance", sibilanceButton);
    sibilanceButton.onClick = [this] { scheduleRerender(); };

    const auto setupLabel = [this] (juce::Label& label, const juce::String& value)
    {
        label.setText (value, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, muted);
        label.setJustificationType (juce::Justification::centred);
        label.setFont (makeUiFont (9.0f, juce::Font::bold));
        addAndMakeVisible (label);
    };
    setupLabel (durationLabel, "REVERSE 1/2 BAR");
    setupLabel (outputLabel, "RISER LEVEL");
    setupLabel (reverbLabel, "REVERB AMOUNT");
    setupLabel (decayLabel, "DECAY TIME");
    editPopup.setControls (outputSlider, reverbSlider, decaySlider,
                           outputLabel, reverbLabel, decayLabel, sibilanceButton);

    statusLabel.setColour (juce::Label::textColourId, text);
    statusLabel.setColour (juce::Label::backgroundColourId, panelRaised.withAlpha (0.96f));
    statusLabel.setColour (juce::Label::outlineColourId, borderColour);
    statusLabel.setJustificationType (juce::Justification::centred);
    statusLabel.setFont (makeUiFont (10.0f, juce::Font::bold));
    statusLabel.setInterceptsMouseClicks (false, false);
    waveform.addAndMakeVisible (statusLabel);
    statusLabel.setVisible (false);

    activationCopyId.setText (processor.getCopyId(), juce::dontSendNotification);
    activationCopyId.setReadOnly (true);
    activationCopyId.setSelectAllWhenFocused (true);
    activationCopyId.setFont (makeUiFont (8.5f));
    activationCodeInput.setFont (makeUiFont (11.0f));
    activationCodeInput.setSelectAllWhenFocused (true);
    activationCodeInput.setTextToShowWhenEmpty ("Paste activation code", muted);
    activationCopyId.setColour (juce::TextEditor::backgroundColourId, panelRaised);
    activationCopyId.setColour (juce::TextEditor::textColourId, text);
    activationCopyId.setColour (juce::TextEditor::outlineColourId, borderColour);
    activationCopyId.setColour (juce::TextEditor::focusedOutlineColourId, mint);
    activationCodeInput.setColour (juce::TextEditor::backgroundColourId, panelRaised);
    activationCodeInput.setColour (juce::TextEditor::textColourId, text);
    activationCodeInput.setColour (juce::TextEditor::outlineColourId, borderColour);
    activationCodeInput.setColour (juce::TextEditor::focusedOutlineColourId, mint);
    activationStatus.setColour (juce::Label::textColourId, muted);
    activationStatus.setJustificationType (juce::Justification::centred);
    activationStatus.setFont (makeUiFont (9.5f));
    const auto activationError = processor.getActivationError();
    activationStatus.setText (activationError.isNotEmpty()
        ? activationError
        : "Copy the Plugin Copy ID and request an activation code on the official website.",
        juce::dontSendNotification);
    setupButton (activationCopyButton, mint);
    setupButton (activationPasteButton, muted);
    setupButton (activationSubmitButton, mint);
    activationCopyButton.onClick = [this]
    {
        juce::SystemClipboard::copyTextToClipboard (processor.getCopyId());
        activationStatus.setColour (juce::Label::textColourId, mint);
        activationStatus.setText ("Plugin Copy ID copied. Paste it into the official HeavenChord activation request form.",
                                  juce::dontSendNotification);
    };
    activationPasteButton.onClick = [this]
    {
        const auto clipboardText = juce::SystemClipboard::getTextFromClipboard().trim();
        if (clipboardText.isEmpty())
        {
            activationStatus.setColour (juce::Label::textColourId, muted);
            activationStatus.setText ("Clipboard is empty. Copy the activation code first.",
                                      juce::dontSendNotification);
            return;
        }

        activationCodeInput.setText (clipboardText, juce::sendNotification);
        activationCodeInput.grabKeyboardFocus();
        activationStatus.setColour (juce::Label::textColourId, mint);
        activationStatus.setText ("Activation code pasted. Click ACTIVATE to continue.",
                                  juce::dontSendNotification);
    };
    activationSubmitButton.onClick = [this] { submitActivation(); };
    addAndMakeVisible (activationCopyId);
    addAndMakeVisible (activationCodeInput);
    addAndMakeVisible (activationPasteButton);
    addAndMakeVisible (activationStatus);
    waveform.toBack();

    activationOpen = ! processor.isActivated();
    setMainControlsVisible (! activationOpen);
    setActivationControlsVisible (activationOpen);
    startTimerHz (30);
}

RiSyncEditor::~RiSyncEditor()
{
    stopTimer();
    if (popupMouseListenerRegistered)
        juce::Desktop::getInstance().removeGlobalMouseListener (&popupDismissListener);
    popupAnimator.cancelAnimation (&effectPopup, false);
    setLookAndFeel (nullptr);
}

void RiSyncEditor::setupKnob (juce::Slider& slider, const juce::String& suffix)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 18);
    slider.setColour (juce::Slider::textBoxTextColourId, muted);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    if (suffix.isNotEmpty())
        slider.setTextValueSuffix (suffix);
    addAndMakeVisible (slider);
}

void RiSyncEditor::paint (juce::Graphics& graphics)
{
    graphics.addTransform (juce::AffineTransform::scale (editorScale));
    graphics.fillAll (background);
    const auto width = (float) getWidth() / editorScale;
    const auto height = (float) getHeight() / editorScale;
    graphics.setColour (panel);
    graphics.fillRoundedRectangle (18.0f, 12.0f, width - 36.0f, height - 24.0f, 17.0f);
    graphics.setColour (borderColour);
    graphics.drawRoundedRectangle (18.0f, 12.0f, width - 36.0f, height - 24.0f, 17.0f, 1.0f);

    const juce::Rectangle<float> face (32.0f, 36.0f, width - 64.0f, height - 56.0f);
    graphics.setColour (background.brighter (0.015f));
    graphics.fillRoundedRectangle (face, 17.0f);
    graphics.setColour (borderColour);
    graphics.drawRoundedRectangle (face, 17.0f, 1.0f);

    const juce::Point<float> halftoneCentre (width * 0.5f, height * 0.6f);
    constexpr float halftoneRadius = 145.0f;
    const auto animationPhase = (float) juce::Time::getMillisecondCounterHiRes() * 0.00075f;
    drawHalftonePattern (graphics, halftoneCentre, halftoneRadius, 245.0f,
                         68.0f, animationPhase);

    graphics.setColour (muted.withAlpha (0.24f));
    if (heavenCodeLogo.isValid())
        graphics.drawImageWithin (heavenCodeLogo, juce::roundToInt (width - 77.0f),
                                  juce::roundToInt (height - 62.0f), 28, 28,
                                  juce::RectanglePlacement::centred);

    if (aboutOpen)
        drawAbout (graphics);
    if (activationOpen)
        drawActivation (graphics);
}

void RiSyncEditor::drawAbout (juce::Graphics& graphics)
{
    const auto width = (float) getWidth() / editorScale;
    const auto height = (float) getHeight() / editorScale;
    const juce::Rectangle<float> card (width * 0.5f - 220.0f,
                                       height * 0.5f - 180.0f, 440.0f, 360.0f);
    graphics.fillAll (background.withAlpha (0.84f));
    graphics.setColour (panelRaised);
    graphics.fillRoundedRectangle (card, 14.0f);
    graphics.setColour (borderColour.brighter (0.2f));
    graphics.drawRoundedRectangle (card, 14.0f, 1.0f);
    if (heavenCodeLogo.isValid())
        graphics.drawImageWithin (heavenCodeLogo,
                                  juce::roundToInt (card.getCentreX() - 88.0f),
                                  juce::roundToInt (card.getY() + 20.0f), 76, 76,
                                  juce::RectanglePlacement::centred);
    if (nilanLogo.isValid())
        graphics.drawImageWithin (nilanLogo,
                                  juce::roundToInt (card.getCentreX() + 16.0f),
                                  juce::roundToInt (card.getY() + 20.0f), 76, 76,
                                  juce::RectanglePlacement::centred);
    graphics.setColour (borderColour);
    graphics.drawHorizontalLine (juce::roundToInt (card.getY() + 108.0f),
                                 card.getX() + 28.0f, card.getRight() - 28.0f);

    graphics.setColour (text);
    graphics.setFont (juce::Font (juce::FontOptions ("Segoe UI", 18.0f, juce::Font::plain)));
    graphics.drawFittedText ("A reverse-reverb riser that creates a wet-only rise and reverb tail, "
                             "with tempo-synced effects and direct DAW preview and drag-and-drop.",
                             card.withY (card.getY() + 119.0f).withHeight (68.0f)
                                 .reduced (28.0f, 0.0f).toNearestInt(),
                             juce::Justification::centred, 3);
    graphics.setColour (text);
    graphics.setFont (juce::Font (juce::FontOptions ("Segoe UI", 18.0f, juce::Font::plain)));
    graphics.drawFittedText ("Developed by Nilan Fernando |\nHeavenChord",
                       card.withY (card.getY() + 197.0f).withHeight (44.0f)
                           .toNearestInt(),
                       juce::Justification::centred, 2);
    if (pluginLogo.isValid())
        graphics.drawImageWithin (pluginLogo,
                                  juce::roundToInt (card.getCentreX() - 110.0f),
                                  juce::roundToInt (card.getY() + 244.0f), 220, 62,
                                  juce::RectanglePlacement::centred);
    graphics.setColour (mint);
    graphics.setFont (juce::Font (juce::FontOptions ("Segoe UI", 18.0f, juce::Font::plain)));
    graphics.drawText ("Version 1.2.0",
                       card.withY (card.getY() + 317.0f).withHeight (22.0f),
                       juce::Justification::centred);
}

void RiSyncEditor::resized()
{
    const auto width = (float) getWidth() / editorScale;
    const auto height = (float) getHeight() / editorScale;
    constexpr float headerBottom = 112.0f;
    constexpr float bottomMargin = 67.0f;
    const auto referenceHeight = 530.0f / editorScale;
    const auto verticalScale = juce::jmax (1.0f,
        (height - headerBottom - bottomMargin)
        / (referenceHeight - headerBottom - bottomMargin));
    const auto yPosition = [verticalScale, headerBottom] (float y)
    {
        return y <= headerBottom ? y : headerBottom + (y - headerBottom) * verticalScale;
    };
    const auto ySize = [verticalScale] (float size) { return size * verticalScale; };
    const auto place = [] (juce::Component& component, float x, float y, float w, float h)
    {
        component.setBounds (juce::roundToInt (x * editorScale),
                             juce::roundToInt (y * editorScale),
                             juce::roundToInt (w * editorScale),
                             juce::roundToInt (h * editorScale));
    };

    const auto presetX = width / 2;
    const auto aboutX = width - 78;
    place (presetBox, presetX, 52, 200, 36);
    place (aboutButton, aboutX, 52, 36, 36);

    place (modeVoxButton, width / 2 - 153, 52, 68, 36);
    place (modeInstButton, width / 2 - 81, 52, 68, 36);
    place (resetButton, width - 148, 52, 62, 36);
    place (headerLogoLeft, width * 0.5f - 322.0f, 52, 166, 36);
    const auto graphY = yPosition (112);
    const auto graphHeight = ySize (150);
    place (waveform, 48, graphY, width - 96, graphHeight);
    const auto graphActionY = graphY + graphHeight + 8.0f;
    place (listenButton, 48, graphActionY, 76, ySize (24));
    place (loopButton, 128, graphActionY, 68, ySize (24));
    place (playButton, 200, graphActionY, 72, ySize (24));
    place (rawButton, width - 159, graphActionY, 52, ySize (24));
    place (editButton, width - 103, graphActionY, 55, ySize (24));

    place (durationSlider, width / 2 - 155, yPosition (320), 310, ySize (255));
    place (durationLabel, width / 2 - 138, yPosition (572), 276, ySize (26));
    place (tailSelector, width / 2 - 72, yPosition (602), 144, ySize (30));

    place (phoneButton, width / 2 - 170, yPosition (664), 108, ySize (28));
    place (driveButton, width / 2 - 54, yPosition (664), 108, ySize (28));
    place (tremoloButton, width / 2 + 62, yPosition (664), 108, ySize (28));
    statusLabel.setBounds (18, waveform.getHeight() / 2 - 15,
                           waveform.getWidth() - 36, 30);

    const juce::Rectangle<float> card (width / 2 - 250, height / 2 - 195, 500, 390);
    const auto controlX = card.getX() + 22;
    constexpr float buttonWidth = 92.0f;
    constexpr float controlGap = 8.0f;
    const auto fieldWidth = card.getWidth() - 44.0f - buttonWidth - controlGap;
    const auto buttonX = controlX + fieldWidth + controlGap;
    place (activationCopyId, controlX, card.getY() + 134, fieldWidth, 40);
    place (activationCopyButton, buttonX, card.getY() + 134, buttonWidth, 40);
    place (activationCodeInput, controlX, card.getY() + 214, fieldWidth, 40);
    place (activationPasteButton, buttonX, card.getY() + 214, buttonWidth, 40);
    place (activationStatus, card.getX() + 22, card.getY() + 262, card.getWidth() - 44, 38);
    place (activationSubmitButton, card.getCentreX() - 92, card.getY() + 326, 184, 42);
    const juce::Rectangle<float> aboutCard (width / 2 - 220, height / 2 - 180, 440, 360);
    place (aboutCloseButton, aboutCard.getRight() - 58, aboutCard.getY() + 12, 42, 28);
    constexpr int effectPopupHeight = 170;
    const auto knobCentreY = durationSlider.getBounds().getCentreY();
    const auto effectPopupY = juce::jlimit (0, juce::jmax (0, getHeight() - effectPopupHeight),
                                            knobCentreY - effectPopupHeight / 2);
    effectPopup.setBounds (0, effectPopupY, getWidth(), effectPopupHeight);
    if (editPopupOpen)
    {
        constexpr int popupWidth = 270;
        constexpr int popupHeight = 176;
        const auto popupX = juce::jlimit (8, juce::jmax (8, getWidth() - popupWidth - 8),
                                          editButton.getX() + editButton.getWidth() / 2
                                              - popupWidth / 2);
        auto popupY = editButton.getY() - popupHeight - 8;
        if (popupY < 8)
            popupY = editButton.getY() + editButton.getHeight() + 8;
        editPopup.setBounds (popupX, popupY, popupWidth, popupHeight);
    }
}

bool RiSyncEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1;
}

void RiSyncEditor::filesDropped (const juce::StringArray& files, int, int)
{
    if (files.isEmpty())
        return;
    juce::String error;
    if (! processor.loadVocalFile (juce::File (files[0]), error))
    {
        statusLabel.setText (error, juce::dontSendNotification);
        return;
    }
    setParameter ("mode", 0.0f);
    rawButton.setToggleState (true, juce::dontSendNotification);
    editButton.setToggleState (false, juce::dontSendNotification);
    closeEditPopup();
    waveform.setRawView (true);
    scheduleRerender();
    statusLabel.setText ({}, juce::dontSendNotification);
    waveform.repaint();
}

void RiSyncEditor::WaveformView::mouseDown (const juce::MouseEvent&)
{
    dragStarted = false;
}

void RiSyncEditor::WaveformView::mouseDrag (const juce::MouseEvent& event)
{
    if (! dragStarted && event.getDistanceFromDragStart() >= 5)
    {
        dragStarted = true;
        if (startExternalDrag)
            startExternalDrag();
    }
}

void RiSyncEditor::RiLookAndFeel::drawButtonText (juce::Graphics& graphics,
                                                   juce::TextButton& button,
                                                   bool, bool)
{
    auto colour = button.getToggleState()
        ? button.findColour (juce::TextButton::textColourOnId)
        : button.findColour (juce::TextButton::textColourOffId);
    if (! button.isEnabled())
        colour = colour.withAlpha (0.45f);
    graphics.setColour (colour);
    graphics.setFont (makeUiFont (
        juce::jlimit (8.0f, 11.0f, button.getHeight() * 0.46f), juce::Font::bold));

    const auto componentId = button.getComponentID();
    if (componentId == "listenAction" || componentId == "loopAction" || componentId == "playAction")
    {
        const auto bounds = button.getLocalBounds().toFloat();
        const auto centreX = bounds.getX() + 8.0f;
        const auto centreY = bounds.getCentreY();
        constexpr float iconSize = 8.0f;

        if (componentId == "listenAction")
        {
            juce::Path headphones;
            headphones.startNewSubPath (centreX - 3.5f, centreY + 1.0f);
            headphones.cubicTo (centreX - 3.5f, centreY - 4.0f,
                                centreX + 3.5f, centreY - 4.0f,
                                centreX + 3.5f, centreY + 1.0f);
            graphics.strokePath (headphones, juce::PathStrokeType (1.2f,
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            graphics.fillRoundedRectangle (centreX - 4.2f, centreY,
                                           2.0f, 3.4f, 0.8f);
            graphics.fillRoundedRectangle (centreX + 2.2f, centreY,
                                           2.0f, 3.4f, 0.8f);
        }
        else if (componentId == "loopAction")
        {
            graphics.drawLine (centreX - 3.5f, centreY - 1.7f,
                               centreX + 2.4f, centreY - 1.7f, 1.1f);
            graphics.drawLine (centreX + 2.4f, centreY - 1.7f,
                               centreX + 0.8f, centreY - 3.1f, 1.1f);
            graphics.drawLine (centreX + 2.4f, centreY - 1.7f,
                               centreX + 0.8f, centreY - 0.3f, 1.1f);
            graphics.drawLine (centreX + 3.5f, centreY + 1.7f,
                               centreX - 2.4f, centreY + 1.7f, 1.1f);
            graphics.drawLine (centreX - 2.4f, centreY + 1.7f,
                               centreX - 0.8f, centreY + 0.3f, 1.1f);
            graphics.drawLine (centreX - 2.4f, centreY + 1.7f,
                               centreX - 0.8f, centreY + 3.1f, 1.1f);
        }
        else if (button.getButtonText() == "STOP")
        {
            graphics.fillRoundedRectangle (centreX - 3.0f, centreY - 3.0f,
                                           6.0f, 6.0f, 1.0f);
        }
        else
        {
            juce::Path play;
            play.startNewSubPath (centreX - 2.5f, centreY - 3.5f);
            play.lineTo (centreX + 3.5f, centreY);
            play.lineTo (centreX - 2.5f, centreY + 3.5f);
            play.closeSubPath();
            graphics.fillPath (play);
        }

        const auto textBounds = button.getLocalBounds().reduced (3, 1).withTrimmedLeft (
            juce::roundToInt (iconSize + 4.0f));
        graphics.drawFittedText (button.getButtonText(), textBounds,
                                 juce::Justification::centred, 1);
        return;
    }

    graphics.drawText (button.getButtonText(), button.getLocalBounds().reduced (3, 1),
                       juce::Justification::centred, true);
}

juce::Font RiSyncEditor::RiLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return makeUiFont (juce::jlimit (8.0f, 11.0f, buttonHeight * 0.46f), juce::Font::bold);
}

juce::Font RiSyncEditor::RiLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return makeUiFont (12.0f);
}

juce::Font RiSyncEditor::RiLookAndFeel::getLabelFont (juce::Label&)
{
    return makeUiFont (11.0f);
}

juce::Font RiSyncEditor::RiLookAndFeel::getSliderPopupFont (juce::Slider&)
{
    return makeUiFont (12.0f);
}

void RiSyncEditor::RiLookAndFeel::drawLinearSlider (juce::Graphics& graphics,
                                                     int x, int y, int width, int height,
                                                     float sliderPos, float minSliderPos,
                                                     float maxSliderPos,
                                                     juce::Slider::SliderStyle style,
                                                     juce::Slider& slider)
{
    const auto componentId = slider.getComponentID();
    if (style != juce::Slider::LinearVertical
        || (componentId != "effectAmountCurved" && componentId != "effectOptionCurved"))
    {
        juce::LookAndFeel_V4::drawLinearSlider (graphics, x, y, width, height,
                                                sliderPos, minSliderPos, maxSliderPos,
                                                style, slider);
        return;
    }

    const auto trackTop = (float) y + 8.0f;
    const auto trackBottom = (float) y + (float) height - 8.0f;
    const auto trackHeight = juce::jmax (1.0f, trackBottom - trackTop);
    const auto curveDirection = componentId == "effectAmountCurved" ? -1.0f : 1.0f;
    const auto curveAmount = juce::jmax (1.0f, juce::jmin (7.0f, (float) width * 0.058f));
    const auto halfTrackHeight = trackHeight * 0.5f;
    const auto radius = (halfTrackHeight * halfTrackHeight + curveAmount * curveAmount)
                      / (2.0f * curveAmount);
    const auto centreX = (float) x + (float) width * 0.5f;
    const auto pointAt = [=] (float proportion)
    {
        const auto p = juce::jlimit (0.0f, 1.0f, proportion);
        const auto verticalOffset = (0.5f - p) * trackHeight;
        const auto arcOffset = std::sqrt (juce::jmax (0.0f,
            radius * radius - verticalOffset * verticalOffset)) - (radius - curveAmount);
        return juce::Point<float> (
            centreX + curveDirection * arcOffset,
            trackBottom - trackHeight * p);
    };

    juce::Path rail;
    constexpr int curveSteps = 32;
    for (int step = 0; step <= curveSteps; ++step)
    {
        const auto point = pointAt ((float) step / (float) curveSteps);
        if (step == 0)
            rail.startNewSubPath (point);
        else
            rail.lineTo (point);
    }

    graphics.setColour (borderColour.brighter (0.25f));
    graphics.strokePath (rail, juce::PathStrokeType (4.0f,
        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const auto progress = juce::jlimit (0.0f, 1.0f,
        (trackBottom - sliderPos) / trackHeight);
    juce::Path activeRail;
    for (int step = 0; step <= curveSteps; ++step)
    {
        const auto point = pointAt (progress * (float) step / (float) curveSteps);
        if (step == 0)
            activeRail.startNewSubPath (point);
        else
            activeRail.lineTo (point);
    }
    graphics.setColour (mint.withAlpha (0.82f));
    graphics.strokePath (activeRail, juce::PathStrokeType (2.4f,
        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const auto thumb = pointAt (progress);
    graphics.setColour (panelRaised);
    graphics.fillEllipse (thumb.x - 6.0f, thumb.y - 6.0f, 12.0f, 12.0f);
    graphics.setColour (text);
    graphics.drawEllipse (thumb.x - 6.0f, thumb.y - 6.0f, 12.0f, 12.0f, 1.2f);
    graphics.setColour (mint);
    graphics.fillEllipse (thumb.x - 2.2f, thumb.y - 2.2f, 4.4f, 4.4f);
}

void RiSyncEditor::RiLookAndFeel::drawButtonBackground (juce::Graphics& graphics,
                                                         juce::Button& button,
                                                         const juce::Colour& backgroundColour,
                                                         bool isMouseOverButton,
                                                         bool isButtonDown)
{
    const auto isStop = button.getButtonText() == "STOP";
    const auto isActive = button.getToggleState() && ! isStop;
    auto fill = isActive ? button.findColour (juce::TextButton::buttonOnColourId)
                         : backgroundColour;
    if (! button.isEnabled())
        fill = fill.withAlpha (0.45f);
    else if (isButtonDown)
        fill = fill.darker (0.18f);
    else if (isMouseOverButton && ! isActive)
        fill = fill.brighter (0.12f);

    const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
    if (isActive)
    {
        juce::ColourGradient activeGradient (mint.withAlpha (0.24f),
                                             bounds.getX(), bounds.getY(),
                                             seafoam.withAlpha (0.12f),
                                             bounds.getRight(), bounds.getBottom(), false);
        graphics.setGradientFill (activeGradient);
    }
    else
    {
        graphics.setColour (fill);
    }
    graphics.fillRoundedRectangle (bounds, bounds.getHeight() * 0.42f);
    graphics.setColour (isActive ? button.findColour (juce::TextButton::textColourOnId).withAlpha (0.8f)
                                 : borderColour);
    graphics.drawRoundedRectangle (bounds, bounds.getHeight() * 0.42f, isActive ? 1.2f : 0.8f);
}

void RiSyncEditor::RiLookAndFeel::drawComboBox (juce::Graphics& graphics, int width, int height,
                                                 bool isButtonDown, int buttonX, int buttonY,
                                                 int buttonW, int buttonH,
                                                 juce::ComboBox& comboBox)
{
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height)
                            .reduced (0.5f);
    auto fill = comboBox.findColour (juce::ComboBox::backgroundColourId);
    if (! comboBox.isEnabled())
        fill = fill.withAlpha (0.45f);
    else if (isButtonDown)
        fill = fill.brighter (0.12f);
    graphics.setColour (fill);
    graphics.fillRoundedRectangle (bounds, bounds.getHeight() * 0.25f);
    graphics.setColour (isButtonDown ? mint : borderColour.brighter (0.15f));
    graphics.drawRoundedRectangle (bounds, bounds.getHeight() * 0.25f, 1.0f);

    const auto arrowArea = juce::Rectangle<float> ((float) buttonX, (float) buttonY,
                                                    (float) buttonW, (float) buttonH)
                               .reduced (2.0f, 4.0f);
    const auto centre = arrowArea.getCentre();
    graphics.setColour (mint.withAlpha (0.14f));
    graphics.fillRoundedRectangle (arrowArea, arrowArea.getHeight() * 0.35f);
    juce::Path chevron;
    chevron.startNewSubPath (centre.x - 4.0f, centre.y - 2.0f);
    chevron.lineTo (centre.x, centre.y + 2.0f);
    chevron.lineTo (centre.x + 4.0f, centre.y - 2.0f);
    graphics.setColour (comboBox.findColour (juce::ComboBox::arrowColourId));
    graphics.strokePath (chevron, juce::PathStrokeType (1.7f,
        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void RiSyncEditor::WaveformView::paint (juce::Graphics& graphics)
{
    const auto area = getLocalBounds().toFloat();
    graphics.setColour (background.brighter (0.045f));
    graphics.fillRoundedRectangle (area, 12.0f);
    graphics.setColour (borderColour);
    graphics.drawRoundedRectangle (area, 12.0f, 1.0f);
    const auto centreY = area.getCentreY();
    const auto audio = rawView ? processor.getSourceAudio() : processor.getRenderedRiser();
    const auto sampleCount = audio == nullptr ? 0 : audio->getNumSamples();
    const auto columns = juce::jlimit (48, 150, getWidth() / 5);
    const auto halfHeight = area.getHeight() * 0.31f;
    const auto left = 12.0f;
    const auto right = area.getWidth() - 12.0f;
    const auto step = (right - left) / (float) columns;

    graphics.setColour (muted.withAlpha (0.20f));
    graphics.drawHorizontalLine ((int) centreY, left, right);

    for (int column = 0; column < columns; ++column)
    {
        if (sampleCount == 0)
            break;
        const auto first = (int) ((juce::int64) column * sampleCount / columns);
        const auto last = juce::jmax (first + 1,
            (int) ((juce::int64) (column + 1) * sampleCount / columns));
        float peak = 0.0f;
        for (int sample = first; sample < juce::jmin (last, sampleCount); ++sample)
            for (int channel = 0; channel < audio->getNumChannels(); ++channel)
                peak = juce::jmax (peak, std::abs (audio->getSample (channel, sample)));
        const auto amount = juce::jlimit (0.018f, 1.0f, peak * 1.8f);

        const auto x = left + step * ((float) column + 0.5f);
        const auto progress = (float) column / (float) columns;
        const auto barColour = mint.interpolatedWith (seafoam, progress)
                                   .withAlpha (0.35f + 0.65f * progress);
        const auto top = centreY - halfHeight * amount;
        const auto bottom = centreY + halfHeight * amount;
        const auto strokeWidth = juce::jmax (1.0f, step * 0.34f);
        graphics.setColour (mint.withAlpha (0.12f));
        graphics.drawLine (x, top, x, bottom, strokeWidth * 4.0f);
        graphics.setColour (mint.withAlpha (0.24f));
        graphics.drawLine (x, top, x, bottom, strokeWidth * 2.0f);
        graphics.setColour (barColour);
        graphics.drawLine (x, centreY - halfHeight * amount,
                           x, centreY + halfHeight * amount,
                           strokeWidth);
    }

    if (! rawView && sampleCount > 0)
    {
        const auto riseSamples = processor.getRenderedRiserSamples();
        if (riseSamples > 0 && riseSamples < sampleCount)
        {
            const auto riseEndX = left + (right - left) * (float) riseSamples / (float) sampleCount;
            graphics.setColour (seafoam.withAlpha (0.8f));
            graphics.drawVerticalLine (juce::roundToInt (riseEndX),
                                       centreY - halfHeight * 0.95f,
                                       centreY + halfHeight * 0.95f);
        }
    }

    graphics.setColour (muted);
    graphics.setFont (makeUiFont (8.5f, juce::Font::bold));
    graphics.drawText (rawView ? "RAW SOURCE" : "TRANSITION CLIP",
                       20, 12, 150, 16, juce::Justification::centredLeft);
    if (rawView && sampleCount == 0)
    {
        graphics.setColour (muted);
        graphics.setFont (makeUiFont (10.0f));
        graphics.drawText ("IMPORT AUDIO OR USE LISTEN TO CAPTURE A PASSAGE",
                           getLocalBounds().reduced (20), juce::Justification::centred);
    }
}

void RiSyncEditor::RiLookAndFeel::drawRotarySlider (juce::Graphics& graphics,
                                                     int x, int y, int width, int height,
                                                     float position, float startAngle, float endAngle,
                                                     juce::Slider&)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (8.0f);
    const auto centre = bounds.getCentre();
    const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.39f;
    const auto angle = startAngle + position * (endAngle - startAngle);
    const auto dialBounds = juce::Rectangle<float> (radius * 1.72f, radius * 1.72f).withCentre (centre);
    graphics.setColour (borderColour.withAlpha (0.55f));
    graphics.fillEllipse (dialBounds.expanded (radius * 0.12f));
    graphics.setColour (panelRaised);
    graphics.fillEllipse (dialBounds);
    graphics.setColour (borderColour.brighter (0.2f));
    graphics.drawEllipse (dialBounds, 1.4f);

    constexpr int tickCount = 31;
    for (int tick = 0; tick < tickCount; ++tick)
    {
        const auto tickAngle = startAngle + (endAngle - startAngle) * (float) tick / (float) (tickCount - 1);
        const juce::Point<float> direction (std::sin (tickAngle), -std::cos (tickAngle));
        const auto dot = centre + direction * (radius * 1.12f);
        graphics.setColour (tick == juce::roundToInt (position * (tickCount - 1))
                                ? mint : muted.withAlpha (0.52f));
        graphics.fillEllipse (juce::Rectangle<float> (tick < 3 || tick > tickCount - 4 ? 3.0f : 2.3f,
                                                        tick < 3 || tick > tickCount - 4 ? 3.0f : 2.3f)
                                  .withCentre (dot));
    }

    graphics.setColour (text);
    const juce::Point<float> direction (std::sin (angle), -std::cos (angle));
    graphics.drawLine ({ centre + direction * (radius * 0.20f),
                         centre + direction * (radius * 0.75f) }, 3.0f);
}

void RiSyncEditor::timerCallback()
{
    repaint();
    statusLabel.setVisible (statusLabel.getText().isNotEmpty() && ! activationOpen && ! aboutOpen);

    if (popupMouseListenerRegistered && ! effectPopup.isVisible() && ! editPopup.isVisible())
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&popupDismissListener);
        popupMouseListenerRegistered = false;
    }

    const auto hostBpm = processor.getHostBpm();
    if (std::abs (hostBpm - lastHostBpm) > 0.01)
    {
        lastHostBpm = hostBpm;
        scheduleRerender();
    }

    const auto phoneEnabled = isEffectEnabled (EffectType::phone);
    const auto driveEnabled = isEffectEnabled (EffectType::drive);
    const auto tremoloEnabled = isEffectEnabled (EffectType::tremolo);
    const auto phoneBecameEnabled = observeEffectEnabledState (EffectType::phone, phoneEnabled);
    const auto driveBecameEnabled = observeEffectEnabledState (EffectType::drive, driveEnabled);
    const auto tremoloBecameEnabled = observeEffectEnabledState (EffectType::tremolo, tremoloEnabled);
    const auto effectBecameEnabled =
        phoneBecameEnabled || driveBecameEnabled || tremoloBecameEnabled;

    phoneButton.setActive (phoneEnabled);
    driveButton.setActive (driveEnabled);
    tremoloButton.setActive (tremoloEnabled);
    if (! aboutOpen && ! activationOpen && ! editPopupOpen)
    {
        const auto latestEffect = getMostRecentlyEnabledEffect();
        if (effectBecameEnabled && latestEffect != EffectType::none)
            showEffectPopup (latestEffect);
        else if (activeEffect == EffectType::none && latestEffect != EffectType::none)
            showEffectPopup (latestEffect);
        else if (activeEffect != EffectType::none
                 && ! effectPopupManuallySelected && ! isEffectEnabled (activeEffect))
        {
            if (latestEffect != EffectType::none)
                showEffectPopup (latestEffect);
            else
                closeEffectPopup();
        }
    }
    tailSelector.setSelectedIndex (juce::roundToInt (
        processor.parameters.getRawParameterValue ("tail")->load()));
    if (activeEffect == EffectType::tremolo)
    {
        effectPopup.optionSlider.setTempoBpm (hostBpm);
        const auto isSynced = processor.parameters.getRawParameterValue ("tremoloSync")->load() > 0.5f;
        const auto division = juce::roundToInt (
            processor.parameters.getRawParameterValue ("tremoloDivision")->load());
        effectPopup.optionSlider.setLockedDivision (isSynced ? division : -1);
        if (isSynced)
        {
            const auto syncedRate = risync::getTremoloDivisionRateHz (hostBpm, division);
            if (std::abs (effectPopup.optionSlider.getValue() - syncedRate) > 0.01)
                effectPopup.optionSlider.setValue (syncedRate, juce::dontSendNotification);
        }
    }
    const auto mode = juce::roundToInt (processor.parameters.getRawParameterValue ("mode")->load());
    modeVoxButton.setToggleState (mode == 0, juce::dontSendNotification);
    modeInstButton.setToggleState (mode == 1, juce::dontSendNotification);

    static const char* barNames[] = { "1/2 BAR", "1 BAR", "2 BARS", "4 BARS" };
    const auto bars = juce::jlimit (0, 3,
        juce::roundToInt (processor.parameters.getRawParameterValue ("bars")->load()));
    durationLabel.setText ("REVERSE  " + juce::String (barNames[bars]), juce::dontSendNotification);
    outputLabel.setText ("RISER LEVEL", juce::dontSendNotification);
    reverbLabel.setText ("REVERB AMOUNT", juce::dontSendNotification);
    decayLabel.setText ("DECAY TIME", juce::dontSendNotification);

    const auto listening = processor.isListening();
    const auto playing = processor.isPlaying();
    const auto rendering = processor.isRendering();
    const auto renderedAudio = processor.getRenderedRiser();
    const auto renderedSamples = renderedAudio == nullptr ? 0 : renderedAudio->getNumSamples();
    const auto hasRenderedRiser = renderedSamples > 0;
    waveform.setPlayheadProgress (playing && hasRenderedRiser
        ? processor.getPlaybackPositionSamples() / renderedSamples
        : -1.0);
    listenButton.setButtonText (listening ? "LISTENING..." : "LISTEN");
    listenButton.setToggleState (listening, juce::dontSendNotification);
    listenButton.setEnabled (! rendering && processor.isActivated());
    playButton.setButtonText (playing ? "STOP" : "PLAY");
    playButton.setToggleState (false, juce::dontSendNotification);
    playButton.setColour (juce::TextButton::textColourOffId, playing ? muted : mint);
    playButton.setEnabled (playing || (hasRenderedRiser && ! rendering && ! listening
                                       && ! processor.isTransportPlaying()));
    if (processor.hasCaptureReady() && ! captureReadyWasShown)
    {
        captureReadyWasShown = true;
        rerenderRequested = false;
        waveform.setRawView (false);
        rawButton.setToggleState (false, juce::dontSendNotification);
        juce::String error;
        if (processor.generateCapturedRiser (error))
        {
            autoPreviewWhenRenderCompletes = true;
            statusLabel.setText ({}, juce::dontSendNotification);
        }
        else
            statusLabel.setText (error, juce::dontSendNotification);
    }
    if (! processor.hasCaptureReady())
        captureReadyWasShown = false;

    if (rerenderRequested && juce::Time::getMillisecondCounterHiRes() >= rerenderDeadlineMs
        && ! processor.isRendering())
    {
        rerenderRequested = false;
        waveform.setRawView (false);
        rawButton.setToggleState (false, juce::dontSendNotification);
        juce::String error;
        if (! processor.generateRiser (error))
            statusLabel.setText (error, juce::dontSendNotification);
        else
            statusLabel.setText ({}, juce::dontSendNotification);
    }

    juce::String renderMessage;
    if (processor.takeRenderCompletion (renderMessage))
    {
        if (autoPreviewWhenRenderCompletes)
        {
            autoPreviewWhenRenderCompletes = false;
            if (renderMessage.isEmpty()
                && processor.playRiser (loopButton.getToggleState()))
                statusLabel.setText ({}, juce::dontSendNotification);
            else if (renderMessage.isEmpty())
                statusLabel.setText ("Could not start the riser preview.",
                                     juce::dontSendNotification);
            else
                statusLabel.setText (renderMessage, juce::dontSendNotification);
        }
        else
        {
            statusLabel.setText (renderMessage, juce::dontSendNotification);
        }
        waveform.repaint();
    }
}

void RiSyncEditor::scheduleRerender()
{
    if (processor.getSourceAudio() == nullptr)
        return;
    rerenderRequested = true;
    rerenderDeadlineMs = juce::Time::getMillisecondCounterHiRes() + 250.0;
}

void RiSyncEditor::showEffectPopup (EffectType effect, bool manuallySelected)
{
    closeEditPopup();
    const char* amountParameter = nullptr;
    const char* optionParameter = nullptr;
    juce::String title, optionName, optionSuffix;
    float optionMinimum = 0.0f, optionMaximum = 1.0f, optionInterval = 0.01f;
    switch (effect)
    {
        case EffectType::phone:
            title = "PHONE FILTER";
            amountParameter = "phone";
            optionParameter = "phoneCutoff";
            optionName = "TONE";
            optionSuffix = " Hz";
            optionMinimum = 600.0f; optionMaximum = 5000.0f; optionInterval = 10.0f;
            break;
        case EffectType::drive:
            title = "DRIVE";
            amountParameter = "drive";
            optionParameter = "driveTone";
            optionName = "TONE";
            optionSuffix = " Hz";
            optionMinimum = 800.0f; optionMaximum = 12000.0f; optionInterval = 100.0f;
            break;
        case EffectType::tremolo:
            title = "TREMOLO";
            amountParameter = "tremolo";
            optionParameter = "tremoloRate";
            optionName = "RATE";
            optionSuffix = " Hz";
            optionMinimum = 0.5f; optionMaximum = 30.0f; optionInterval = 0.1f;
            break;
        case EffectType::none:
            closeEffectPopup();
            return;
    }

    const auto shouldFadeIn = ! effectPopup.isVisible() || activeEffect == EffectType::none;
    activeEffect = effect;
    effectPopupManuallySelected = manuallySelected;
    effectAmountAttachment.reset();
    effectOptionAttachment.reset();

    effectPopup.titleLabel.setText (title, juce::dontSendNotification);
    effectPopup.amountLabel.setText ("AMOUNT", juce::dontSendNotification);
    effectPopup.optionLabel.setText (optionName, juce::dontSendNotification);
    effectPopup.amountSlider.setRange (0.0, 1.0, 0.01);
    effectPopup.amountSlider.setTextValueSuffix ({});
    effectPopup.optionSlider.setRange (optionMinimum, optionMaximum, optionInterval);
    effectPopup.optionSlider.setTempoMappingEnabled (effect == EffectType::tremolo);
    effectPopup.optionSlider.setTextValueSuffix (optionSuffix);
    effectPopup.amountSlider.setSliderStyle (juce::Slider::LinearVertical);
    effectPopup.optionSlider.setSliderStyle (juce::Slider::LinearVertical);
    effectPopup.amountSlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
    effectPopup.optionSlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
    effectPopup.optionSlider.setVisible (true);
    effectPopup.optionSlider.setTempoBpm (processor.getHostBpm());
    effectAmountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, amountParameter, effectPopup.amountSlider);
    effectOptionAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, optionParameter, effectPopup.optionSlider);
    effectPopup.amountSlider.textFromValueFunction = [] (double value)
    {
        return juce::String (value * 100.0, 2) + "%";
    };
    effectPopup.optionSlider.textFromValueFunction = [] (double value)
    {
        return juce::String (value, 2);
    };
    effectPopup.amountSlider.valueFromTextFunction = [] (const juce::String& value)
    {
        return value.getDoubleValue() / 100.0;
    };
    if (effect == EffectType::tremolo
        && processor.parameters.getRawParameterValue ("tremoloSync")->load() > 0.5f)
    {
        const auto division = juce::roundToInt (
            processor.parameters.getRawParameterValue ("tremoloDivision")->load());
        effectPopup.optionSlider.setLockedDivision (division);
        effectPopup.optionSlider.setValue (
            risync::getTremoloDivisionRateHz (processor.getHostBpm(), division),
            juce::dontSendNotification);
    }
    else
    {
        effectPopup.optionSlider.setLockedDivision (-1);
    }
    popupAnimator.cancelAnimation (&effectPopup, false);
    effectPopup.setVisible (true);
    effectPopup.toFront (true);
    resized();
    if (shouldFadeIn)
    {
        effectPopup.setAlpha (0.0f);
        popupAnimator.fadeIn (&effectPopup, 150);
    }
    else
    {
        effectPopup.setAlpha (1.0f);
    }
    if (! popupMouseListenerRegistered)
    {
        juce::Desktop::getInstance().addGlobalMouseListener (&popupDismissListener);
        popupMouseListenerRegistered = true;
    }
    repaint();
}

void RiSyncEditor::showEditPopup()
{
    if (editPopupOpen)
    {
        closeEditPopup();
        return;
    }

    closeEffectPopup();
    rawButton.setToggleState (false, juce::dontSendNotification);
    waveform.setRawView (false);
    editPopupOpen = true;
    editButton.setToggleState (true, juce::dontSendNotification);
    resized();
    editPopup.setVisible (true);
    editPopup.toFront (true);
    editPopup.setAlpha (0.0f);
    popupAnimator.fadeIn (&editPopup, 150);
    if (! popupMouseListenerRegistered)
    {
        juce::Desktop::getInstance().addGlobalMouseListener (&popupDismissListener);
        popupMouseListenerRegistered = true;
    }
    repaint();
}

void RiSyncEditor::toggleEffectPower (EffectType effect)
{
    const char* parameterId = nullptr;
    float enableAmount = 0.5f;
    switch (effect)
    {
        case EffectType::phone:   parameterId = "phone";   enableAmount = 0.75f; break;
        case EffectType::drive:   parameterId = "drive";   enableAmount = 0.55f; break;
        case EffectType::tremolo: parameterId = "tremolo"; enableAmount = 0.45f; break;
        case EffectType::none: return;
    }

    const auto currentlyActive = processor.parameters.getRawParameterValue (parameterId)->load() > 0.001f;
    setParameter (parameterId, currentlyActive ? 0.0f : enableAmount);
    observeEffectEnabledState (effect, ! currentlyActive);
    scheduleRerender();
    if (currentlyActive)
    {
        if (activeEffect == effect)
        {
            const auto fallbackEffect = getMostRecentlyEnabledEffect();
            if (fallbackEffect != EffectType::none)
                showEffectPopup (fallbackEffect);
            else
                closeEffectPopup();
        }
        return;
    }

    showEffectPopup (effect);
}

bool RiSyncEditor::isEffectEnabled (EffectType effect) const
{
    const char* parameterId = nullptr;
    switch (effect)
    {
        case EffectType::phone:   parameterId = "phone"; break;
        case EffectType::drive:   parameterId = "drive"; break;
        case EffectType::tremolo: parameterId = "tremolo"; break;
        case EffectType::none: return false;
    }

    return processor.parameters.getRawParameterValue (parameterId)->load() > 0.001f;
}

bool RiSyncEditor::observeEffectEnabledState (EffectType effect, bool enabled)
{
    bool* wasEnabled = nullptr;
    int* enableOrder = nullptr;
    switch (effect)
    {
        case EffectType::phone:   wasEnabled = &phoneWasEnabled;   enableOrder = &phoneEnableOrder; break;
        case EffectType::drive:   wasEnabled = &driveWasEnabled;   enableOrder = &driveEnableOrder; break;
        case EffectType::tremolo: wasEnabled = &tremoloWasEnabled; enableOrder = &tremoloEnableOrder; break;
        case EffectType::none: return false;
    }

    const auto becameEnabled = enabled && ! *wasEnabled;
    if (becameEnabled)
        *enableOrder = ++effectEnableSequence;
    *wasEnabled = enabled;
    return becameEnabled;
}

RiSyncEditor::EffectType RiSyncEditor::getMostRecentlyEnabledEffect() const
{
    auto latestEffect = EffectType::none;
    auto latestOrder = 0;
    const auto consider = [&] (EffectType effect, int enableOrder)
    {
        if (isEffectEnabled (effect) && enableOrder >= latestOrder)
        {
            latestEffect = effect;
            latestOrder = enableOrder;
        }
    };

    consider (EffectType::phone, phoneEnableOrder);
    consider (EffectType::drive, driveEnableOrder);
    consider (EffectType::tremolo, tremoloEnableOrder);
    return latestEffect;
}

void RiSyncEditor::closeEffectPopup()
{
    if (activeEffect == EffectType::none && ! effectPopup.isVisible())
        return;
    activeEffect = EffectType::none;
    effectPopupManuallySelected = false;
    effectAmountAttachment.reset();
    effectOptionAttachment.reset();
    popupAnimator.fadeOut (&effectPopup, 130);
    repaint();
}

void RiSyncEditor::closeEditPopup()
{
    if (! editPopupOpen && ! editPopup.isVisible())
        return;
    editPopupOpen = false;
    editButton.setToggleState (false, juce::dontSendNotification);
    popupAnimator.fadeOut (&editPopup, 130);
    repaint();
}

void RiSyncEditor::setMainControlsVisible (bool visible)
{
    if (! visible)
    {
        closeEffectPopup();
        closeEditPopup();
    }
    const std::array<juce::Component*, 19> components {
        &presetBox, &modeVoxButton, &modeInstButton, &waveform, &durationSlider, &tailSelector,
        &listenButton, &playButton, &loopButton, &phoneButton,
        &driveButton, &tremoloButton, &statusLabel, &durationLabel, &rawButton, &editButton,
        &resetButton, &aboutButton, &headerLogoLeft
    };
    for (auto* component : components)
        component->setVisible (visible);
    editPopup.setVisible (visible && editPopupOpen);
}

void RiSyncEditor::setActivationControlsVisible (bool visible)
{
    activationCopyId.setVisible (visible);
    activationCopyButton.setVisible (visible);
    activationPasteButton.setVisible (visible);
    activationCodeInput.setVisible (visible);
    activationStatus.setVisible (visible);
    activationSubmitButton.setVisible (visible);
}

void RiSyncEditor::setParameter (const char* id, float value)
{
    if (auto* parameter = processor.parameters.getParameter (id))
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
}

void RiSyncEditor::setFactoryPreset (int preset)
{
    switch (preset)
    {
        case 0:
            setParameter ("mode", 0.0f); setParameter ("bars", 0.0f);
            setParameter ("mix", 0.9f); setParameter ("wet", 0.9f);
            setParameter ("decay", 4.0f); setParameter ("phone", 0.0f);
            setParameter ("drive", 0.0f);
            setParameter ("tremolo", 0.0f); setParameter ("cleanSibilance", 1.0f);
            setParameter ("tail", 2.0f); setParameter ("driveTone", 7000.0f);
            setParameter ("phoneCutoff", 1800.0f); setParameter ("tremoloRate", 4.0f);
            setParameter ("tremoloSync", 1.0f); setParameter ("tremoloDivision", 3.0f);
            break;
        case 1:
            setParameter ("mode", 0.0f); setParameter ("bars", 0.0f);
            setParameter ("mix", 0.9f); setParameter ("wet", 0.9f);
            setParameter ("phone", 0.0f); setParameter ("drive", 0.0f);
            setParameter ("tremolo", 0.0f); setParameter ("tail", 2.0f);
            setParameter ("tremoloSync", 1.0f); setParameter ("tremoloDivision", 3.0f);
            break;
        case 2:
            setParameter ("mode", 1.0f); setParameter ("bars", 2.0f);
            setParameter ("mix", 0.9f); setParameter ("wet", 0.85f);
            setParameter ("phone", 0.0f); setParameter ("drive", 0.6f);
            setParameter ("tremolo", 0.0f); setParameter ("tail", 2.0f);
            setParameter ("tremoloSync", 1.0f); setParameter ("tremoloDivision", 3.0f);
            break;
        case 3:
            setParameter ("mode", 1.0f); setParameter ("bars", 3.0f);
            setParameter ("mix", 0.9f); setParameter ("wet", 0.9f);
            setParameter ("phone", 0.0f); setParameter ("drive", 0.2f);
            setParameter ("tremolo", 0.45f); setParameter ("tail", 2.0f);
            setParameter ("tremoloSync", 1.0f); setParameter ("tremoloDivision", 3.0f);
            break;
        default:
            setParameter ("mode", 1.0f); setParameter ("bars", 0.0f);
            setParameter ("mix", 0.9f); setParameter ("wet", 0.9f);
            setParameter ("phone", 0.0f); setParameter ("drive", 0.0f);
            setParameter ("tremolo", 0.0f); setParameter ("tail", 2.0f);
            setParameter ("tremoloSync", 1.0f); setParameter ("tremoloDivision", 3.0f);
            break;
    }
    scheduleRerender();
}

void RiSyncEditor::showAbout()
{
    closeEffectPopup();
    popupAnimator.cancelAnimation (&effectPopup, false);
    effectPopup.setVisible (false);
    aboutOpen = true;
    setMainControlsVisible (false);
    aboutCloseButton.setVisible (true);
    aboutCloseButton.toFront (false);
    repaint();
}

void RiSyncEditor::closeAbout()
{
    aboutOpen = false;
    aboutCloseButton.setVisible (false);
    setMainControlsVisible (true);
    repaint();
}

void RiSyncEditor::resetParameters()
{
    closeEffectPopup();
    processor.clearAudio();
    rerenderRequested = false;
    autoPreviewWhenRenderCompletes = false;
    captureReadyWasShown = false;
    processor.setLooping (false);
    loopButton.setToggleState (false, juce::dontSendNotification);
    presetBox.setSelectedId (1, juce::dontSendNotification);
    setFactoryPreset (0);
    rawButton.setToggleState (false, juce::dontSendNotification);
    editButton.setToggleState (false, juce::dontSendNotification);
    closeEditPopup();
    waveform.setRawView (false);
    statusLabel.setText ({}, juce::dontSendNotification);
    repaint();
}

void RiSyncEditor::submitActivation()
{
    juce::String error;
    if (! processor.activateWithCode (activationCodeInput.getText(), error))
    {
        activationStatus.setColour (juce::Label::textColourId, juce::Colour (0xffff8c78));
        activationStatus.setText (error, juce::dontSendNotification);
        return;
    }
    activationOpen = false;
    setActivationControlsVisible (false);
    setMainControlsVisible (true);
    statusLabel.setText ("Activation complete. Click LISTEN and play audio on the track.",
                         juce::dontSendNotification);
    repaint();
}

void RiSyncEditor::drawActivation (juce::Graphics& graphics)
{
    const auto width = (float) getWidth() / editorScale;
    const auto height = (float) getHeight() / editorScale;
    graphics.setColour (background.withAlpha (0.94f));
    graphics.fillRect (0.0f, 0.0f, width, height);

    const juce::Rectangle<float> card (width * 0.5f - 250.0f,
                                       height * 0.5f - 195.0f, 500.0f, 390.0f);
    graphics.setColour (panelRaised);
    graphics.fillRoundedRectangle (card, 18.0f);
    graphics.setColour (borderColour.brighter (0.28f));
    graphics.drawRoundedRectangle (card.reduced (0.5f), 18.0f, 1.2f);

    juce::ColourGradient headerGlow (mint.withAlpha (0.16f), card.getX(), card.getY(),
                                     seafoam.withAlpha (0.015f), card.getRight(),
                                     card.getY() + 84.0f, false);
    graphics.setGradientFill (headerGlow);
    graphics.fillRoundedRectangle (card.reduced (1.0f).withHeight (88.0f), 17.0f);
    graphics.setColour (mint);
    graphics.fillRoundedRectangle (card.getX() + 22.0f, card.getY() + 25.0f, 3.0f, 31.0f, 1.5f);

    graphics.setColour (text);
    graphics.setFont (makeUiFont (17.0f, juce::Font::bold));
    graphics.drawText ("ACTIVATE AETHERIS",
                       card.withX (card.getX() + 35.0f).withY (card.getY() + 21.0f)
                           .withWidth (card.getWidth() - 70.0f).withHeight (27.0f),
                       juce::Justification::centredLeft);
    graphics.setColour (muted);
    graphics.setFont (makeUiFont (10.5f));
    graphics.drawFittedText ("Request a code from the official HeavenChord activation page using "
                             "Product ID " + juce::String (RiSyncProcessor::activationProductId)
                             + " and your Plugin Copy ID, then paste the code below.",
                             card.withX (card.getX() + 22.0f).withY (card.getY() + 58.0f)
                                 .withWidth (card.getWidth() - 44.0f).withHeight (38.0f)
                                 .toNearestInt(),
                             juce::Justification::centredLeft, 2);

    graphics.setColour (text);
    graphics.setFont (makeUiFont (9.5f, juce::Font::bold));
    graphics.drawText ("PLUGIN COPY ID",
                       card.withX (card.getX() + 22.0f).withY (card.getY() + 113.0f)
                           .withWidth (220.0f).withHeight (16.0f),
                       juce::Justification::centredLeft);
    graphics.setColour (muted);
    graphics.setFont (makeUiFont (8.0f));
    graphics.drawText ("64-CHARACTER MACHINE ID",
                       card.withX (card.getRight() - 220.0f).withY (card.getY() + 113.0f)
                           .withWidth (198.0f).withHeight (16.0f),
                       juce::Justification::centredRight);

    graphics.setColour (text);
    graphics.setFont (makeUiFont (9.5f, juce::Font::bold));
    graphics.drawText ("ACTIVATION CODE",
                       card.withX (card.getX() + 22.0f).withY (card.getY() + 193.0f)
                           .withWidth (220.0f).withHeight (16.0f),
                       juce::Justification::centredLeft);
    graphics.setColour (muted);
    graphics.setFont (makeUiFont (8.0f));
    graphics.drawText ("PASTE YOUR LICENSE CODE",
                       card.withX (card.getRight() - 220.0f).withY (card.getY() + 193.0f)
                           .withWidth (198.0f).withHeight (16.0f),
                       juce::Justification::centredRight);

    graphics.setColour (borderColour);
    graphics.drawHorizontalLine (juce::roundToInt (card.getY() + 310.0f),
                                 card.getX() + 22.0f, card.getRight() - 22.0f);
}
