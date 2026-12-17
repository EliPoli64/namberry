// Renders each editor tab to a PNG so the UI can be reviewed headlessly.
//
// Usage:
//   NAMBerryUiSnapshot [output-dir]

#include "PluginEditor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {

juce::Component* findChildByName (juce::Component& parent, const juce::String& name)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i)
    {
        auto* child = parent.getChildComponent (i);

        if (child->getName() == name)
            return child;

        if (auto* found = findChildByName (*child, name))
            return found;
    }

    return nullptr;
}

juce::TextButton* findButton (juce::Component& parent, const juce::String& text)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i)
    {
        auto* child = parent.getChildComponent (i);

        if (auto* button = dynamic_cast<juce::TextButton*> (child))
            if (button->getButtonText() == text)
                return button;

        if (auto* found = findButton (*child, text))
            return found;
    }

    return nullptr;
}

juce::Viewport* findViewport (juce::Component& parent)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i)
    {
        auto* child = parent.getChildComponent (i);

        if (auto* viewport = dynamic_cast<juce::Viewport*> (child))
            return viewport;

        if (auto* found = findViewport (*child))
            return found;
    }

    return nullptr;
}

juce::MouseEvent makeMouseEvent (juce::Component& target,
                                 juce::Point<float> position,
                                 juce::ModifierKeys modifiers,
                                 int numberOfClicks = 1)
{
    const auto now = juce::Time::getCurrentTime();

    if (juce::Desktop::getInstance().getNumMouseSources() == 0)
    {
        std::cerr << "FAIL: no mouse source available (headless display?)\n";
        std::exit (1);
    }

    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                             position,
                             modifiers,
                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &target, &target, now, position, now, numberOfClicks, false);
}

void leftClick (juce::Component& target, float x, float y)
{
    target.mouseDown (makeMouseEvent (target, { x, y },
                                      juce::ModifierKeys::leftButtonModifier));
}

void click (juce::Component& target, float x, float y)
{
    leftClick (target, x, y);
    target.mouseUp (makeMouseEvent (target, { x, y }, juce::ModifierKeys()));
}

void rightClick (juce::Component& target, juce::Point<float> position)
{
    // The editor handles right-clicks through its MouseListener registration;
    // call the base interface so the private override still runs.
    static_cast<juce::MouseListener&> (target).mouseDown (
        makeMouseEvent (target, position, juce::ModifierKeys::rightButtonModifier));
}

void dragLeft (juce::Component& target, juce::Point<float> from, juce::Point<float> to)
{
    target.mouseDown (makeMouseEvent (target, from, juce::ModifierKeys::leftButtonModifier));
    target.mouseDrag (makeMouseEvent (target, to, juce::ModifierKeys::leftButtonModifier));
    target.mouseUp (makeMouseEvent (target, to, juce::ModifierKeys()));
}

void wheelOver (juce::Component& target, juce::Point<float> position, float deltaY)
{
    juce::MouseWheelDetails wheel;
    wheel.deltaY = deltaY;
    target.mouseWheelMove (makeMouseEvent (target, position, juce::ModifierKeys(), 0), wheel);
}

void doubleClick (juce::Component& target, juce::Point<float> position)
{
    target.mouseDown (makeMouseEvent (target, position, juce::ModifierKeys::leftButtonModifier));
    target.mouseUp (makeMouseEvent (target, position, juce::ModifierKeys()));
    target.mouseDoubleClick (makeMouseEvent (target, position,
                                             juce::ModifierKeys::leftButtonModifier, 2));
}

// Taps outside the popup panel, which is how the menu is dismissed on screen.
void dismissPopup (juce::Component& editor)
{
    if (auto* popup = findChildByName (editor, "FilePopup"))
        leftClick (*popup, 1.0f, 1.0f);
}

bool writePng (const juce::File& file, const juce::Image& image)
{
    // FileOutputStream appends to an existing file, so truncate first or every
    // run would leave the previous PNG at the start of the file.
    file.deleteFile();

    juce::FileOutputStream stream (file);

    if (! stream.openedOk())
        return false;

    juce::PNGImageFormat png;
    return png.writeImageToStream (image, stream);
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const auto outputDir = argc > 1
        ? juce::File (juce::String (argv[1]))
        : juce::File::getCurrentWorkingDirectory().getChildFile ("ui-snapshots");

    outputDir.createDirectory();

    namberry::NAMBerryProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000, 512);
    processor.prepareToPlay (48000, 512);

    // Prime the tuner so the snapshot shows a live note/cents reading.
    {
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        double phase = 0.0;

        for (int block = 0; block < 200; ++block)
        {
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.2f * static_cast<float> (
                    std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * 223.0 / 48000.0;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            processor.processBlock (buffer, midi);
        }
    }

    namberry::NAMBerryEditor editor (processor);
    editor.setSize (1280, 720);

    juce::TabbedButtonBar* tabBar = nullptr;
    for (int i = 0; i < editor.getNumChildComponents(); ++i)
        if (auto* bar = dynamic_cast<juce::TabbedButtonBar*> (editor.getChildComponent (i)))
            tabBar = bar;

    if (tabBar == nullptr)
    {
        std::cerr << "FAIL: tab bar not found\n";
        return 1;
    }

    if (tabBar->getCurrentTabIndex() != 3)
    {
        std::cerr << "FAIL: editor does not open on the Amp tab\n";
        return 1;
    }

    static const char* names[] = { "pre-fx", "envelope-phase", "boost", "amp",
                                   "ir", "post-eq", "post-fx" };

    for (int tab = 0; tab < 7; ++tab)
    {
        // No change message here: layoutContent() reads the tab bar's index,
        // so a resize is enough and the tool stays message-loop free.
        tabBar->setCurrentTabIndex (tab, false);
        editor.resized();

        auto* viewport = findViewport (editor);
        auto* content = viewport != nullptr ? viewport->getViewedComponent() : nullptr;

        if (viewport == nullptr || content == nullptr)
        {
            std::cerr << "FAIL: tab content viewport not found\n";
            return 1;
        }

        if (content->getWidth() > viewport->getWidth()
            || content->getHeight() > viewport->getHeight())
        {
            std::cerr << "FAIL: " << names[tab] << " overflows the default viewport "
                      << content->getWidth() << "x" << content->getHeight()
                      << " vs " << viewport->getWidth() << "x"
                      << viewport->getHeight() << "\n";
            return 1;
        }

        if (tab == 3)
        {
            auto* screen = findChildByName (editor, "AmpScreen");
            auto* header = screen != nullptr ? screen->getParentComponent() : nullptr;

            if (header == nullptr)
            {
                std::cerr << "FAIL: amp model screen not found\n";
                return 1;
            }

            // The amp screen is centred inside the header row, with the
            // previous/next arrows flanking it on either side.
            const int expectedCentre = header->getLocalBounds().getCentreX();
            const int actualCentre = screen->getBounds().getCentreX();

            if (std::abs (actualCentre - expectedCentre) > 2)
            {
                std::cerr << "FAIL: amp model screen not centred in header "
                          << actualCentre << " vs " << expectedCentre << "\n";
                return 1;
            }

            bool foundPrev = false, foundNext = false;

            for (int i = 0; i < header->getNumChildComponents(); ++i)
            {
                if (auto* button = dynamic_cast<juce::Button*> (header->getChildComponent (i)))
                {
                    if (button->getButtonText() == "<" && button->getRight() <= screen->getX())
                        foundPrev = true;
                    else if (button->getButtonText() == ">"
                             && button->getX() >= screen->getRight())
                        foundNext = true;
                }
            }

            if (! foundPrev || ! foundNext)
            {
                std::cerr << "FAIL: amp seek arrows not flanking the screen\n";
                return 1;
            }
        }

        const auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
        const auto file = outputDir.getChildFile (juce::String (names[tab]) + ".png");

        // Truncate: FileOutputStream appends when the file already exists.
        file.deleteFile();

        juce::FileOutputStream stream (file);
        if (! stream.openedOk())
        {
            std::cerr << "FAIL: could not write " << file.getFullPathName() << "\n";
            return 1;
        }

        juce::PNGImageFormat png;
        if (! png.writeImageToStream (image, stream))
        {
            std::cerr << "FAIL: could not encode " << file.getFullPathName() << "\n";
            return 1;
        }

        std::cout << "Wrote " << file.getFullPathName() << "\n";
    }

    // Amp tab: tapping the grille screen lists the model folder.
    tabBar->setCurrentTabIndex (3, false);
    editor.resized();

    if (auto* screen = findChildByName (editor, "AmpScreen"))
    {
        leftClick (*screen, 4.0f, 4.0f);

        if (writePng (outputDir.getChildFile ("browser.png"),
                      editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f)))
            std::cout << "Wrote " << outputDir.getChildFile ("browser.png").getFullPathName() << "\n";
        else
            std::cerr << "FAIL: could not write browser snapshot\n";

        dismissPopup (editor);
    }
    else
    {
        std::cerr << "FAIL: amp model screen not found\n";
    }

    if (findButton (editor, "LOAD") == nullptr)
        std::cerr << "FAIL: amp LOAD button not found\n";

    // IR tab: tapping the IR screen lists the IR folder.
    tabBar->setCurrentTabIndex (4, false);
    editor.resized();

    if (auto* screen = findChildByName (editor, "IrScreen0"))
    {
        leftClick (*screen, 4.0f, 4.0f);

        if (writePng (outputDir.getChildFile ("browser-ir.png"),
                      editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f)))
            std::cout << "Wrote " << outputDir.getChildFile ("browser-ir.png").getFullPathName() << "\n";
        else
            std::cerr << "FAIL: could not write IR browser snapshot\n";

        dismissPopup (editor);
    }
    else
    {
        std::cerr << "FAIL: IR screen not found\n";
    }

    if (findButton (editor, "LOAD") == nullptr)
        std::cerr << "FAIL: IR LOAD button not found\n";

    // The polarity toggle must flip the IR slot parameter.
    if (auto* polarity = findChildByName (editor, "irInvert0"))
    {
        auto* parameter = processor.getValueTreeState().getRawParameterValue ("irInvert0");
        const float before = parameter != nullptr ? parameter->load() : -1.0f;

        click (*polarity, polarity->getWidth() * 0.5f,
               polarity->getHeight() * 0.5f);

        const float after = parameter != nullptr ? parameter->load() : -1.0f;

        if (before == after)
            std::cerr << "FAIL: IR polarity toggle did not change irInvert0\n";
    }
    else
    {
        std::cerr << "FAIL: IR polarity toggle not found\n";
    }

    // Post FX tab: the shimmer toggle is host-attached and both convolution
    // reverb IR slots keep the same file-picker behavior as the cabinet loader.
    tabBar->setCurrentTabIndex (6, false);
    editor.resized();

    if (auto* shimmer = findChildByName (editor, "ReverbShimmerToggle"))
    {
        auto* parameter = processor.getValueTreeState().getRawParameterValue ("reverbShimmer");
        const float before = parameter != nullptr ? parameter->load() : -1.0f;

        click (*shimmer, shimmer->getWidth() * 0.5f, shimmer->getHeight() * 0.5f);

        const float after = parameter != nullptr ? parameter->load() : -1.0f;

        if ((before > 0.5f) == (after > 0.5f))
        {
            std::cerr << "FAIL: Reverb Shimmer toggle did not change reverbShimmer\n";
            return 1;
        }

        click (*shimmer, shimmer->getWidth() * 0.5f, shimmer->getHeight() * 0.5f);
    }
    else
    {
        std::cerr << "FAIL: Reverb Shimmer toggle not found\n";
        return 1;
    }

    for (int slot = 0; slot < 2; ++slot)
    {
        const auto screenName = "ReverbIrScreen" + juce::String (slot);
        auto* screen = findChildByName (editor, screenName);

        if (screen == nullptr)
        {
            std::cerr << "FAIL: " << screenName << " not found\n";
            return 1;
        }

        if (! screen->isVisible() || screen->getWidth() < 40
            || screen->getHeight() < 12)
        {
            std::cerr << "FAIL: " << screenName << " not laid out\n";
            return 1;
        }

        leftClick (*screen, 4.0f, 4.0f);

        if (findChildByName (editor, "FilePopup") == nullptr)
        {
            std::cerr << "FAIL: " << screenName
                      << " did not open the file popup\n";
            return 1;
        }

        dismissPopup (editor);
    }

    if (findButton (editor, "LOAD") == nullptr)
    {
        std::cerr << "FAIL: reverb IR LOAD button not found\n";
        return 1;
    }

    // Post EQ tab: drag band 1, change its Q with the wheel, then double-click
    // it off and on. The node must keep its vertical position and gain.
    tabBar->setCurrentTabIndex (5, false);
    editor.resized();

    bool interactionOk = true;

    if (auto* graph = findChildByName (editor, "PostEqGraph"))
    {
        const float width = (float) graph->getWidth();
        const float height = (float) graph->getHeight();
        const float plotX = 52.0f;
        const float plotY = 46.0f;
        const float plotWidth = width - 192.0f;
        const float plotHeight = height - 94.0f;

        auto xForFrequency = [plotX, plotWidth] (float frequency)
        {
            const auto normalised = std::log (frequency / 20.0f) / std::log (1000.0f);
            return plotX + normalised * plotWidth;
        };

        auto yForGain = [plotY, plotHeight] (float gainDb)
        {
            return plotY + (24.0f - gainDb) / 48.0f * plotHeight;
        };

        auto value = [&processor] (const char* id)
        {
            auto* parameter = processor.getValueTreeState().getRawParameterValue (id);
            return parameter != nullptr ? parameter->load() : -9999.0f;
        };

        dragLeft (*graph,
                  { xForFrequency (63.0f), yForGain (0.0f) },
                  { xForFrequency (850.0f), yForGain (6.0f) });

        const auto draggedFrequency = value ("postEqBand0Freq");
        const auto draggedGain = value ("postEqBand0Gain");

        if (std::abs (draggedFrequency - 850.0f) > 2.0f
            || std::abs (draggedGain - 6.0f) > 0.15f)
        {
            std::cerr << "FAIL: post EQ drag freq=" << draggedFrequency
                      << " gain=" << draggedGain << "\n";
            interactionOk = false;
        }

        const juce::Point<float> node { xForFrequency (draggedFrequency),
                                        yForGain (draggedGain) };
        wheelOver (*graph, node, 1.0f);
        const auto wheelQ = value ("postEqBand0Q");

        if (wheelQ <= 0.75f)
        {
            std::cerr << "FAIL: post EQ wheel did not change Q: " << wheelQ << "\n";
            interactionOk = false;
        }

        doubleClick (*graph, node);
        const auto disabledGain = value ("postEqBand0Gain");
        const auto disabledState = value ("postEqBand0On");

        if (disabledState > 0.5f || std::abs (disabledGain - draggedGain) > 0.15f)
        {
            std::cerr << "FAIL: post EQ double-click did not disable the band "
                      << "without moving it: on=" << disabledState
                      << " gain=" << disabledGain << "\n";
            interactionOk = false;
        }

        // The node keeps its vertical position while disabled. A second
        // double-click re-enables the band without restoring a different gain.
        doubleClick (*graph, node);
        const auto reEnabledGain = value ("postEqBand0Gain");
        const auto reEnabledState = value ("postEqBand0On");

        if (reEnabledState < 0.5f
            || std::abs (reEnabledGain - draggedGain) > 0.15f)
        {
            std::cerr << "FAIL: post EQ double-click did not re-enable the band: "
                      << "on=" << reEnabledState << " gain=" << reEnabledGain << "\n";
            interactionOk = false;
        }

        // HPF: dragging the handle enables the filter; double-click toggles it
        // off and on without moving the cutoff.
        const float passHandleY = plotY + plotHeight - 9.5f;
        dragLeft (*graph,
                  { xForFrequency (20.0f), passHandleY },
                  { xForFrequency (120.0f), passHandleY });

        const auto hpfOnAfterDrag = value ("postEqHpfOn");
        const auto hpfFrequencyAfterDrag = value ("postEqHpfFreq");

        if (hpfOnAfterDrag < 0.5f
            || std::abs (hpfFrequencyAfterDrag - 120.0f) > 2.0f)
        {
            std::cerr << "FAIL: post EQ HPF drag did not enable/set the filter: on="
                      << hpfOnAfterDrag << " freq=" << hpfFrequencyAfterDrag << "\n";
            interactionOk = false;
        }

        const juce::Point<float> hpfHandle { xForFrequency (120.0f), passHandleY };
        doubleClick (*graph, hpfHandle);

        if (value ("postEqHpfOn") > 0.5f
            || std::abs (value ("postEqHpfFreq") - 120.0f) > 2.0f)
        {
            std::cerr << "FAIL: post EQ HPF double-click did not disable without moving: on="
                      << value ("postEqHpfOn") << " freq=" << value ("postEqHpfFreq") << "\n";
            interactionOk = false;
        }

        doubleClick (*graph, hpfHandle);

        if (value ("postEqHpfOn") < 0.5f
            || std::abs (value ("postEqHpfFreq") - 120.0f) > 2.0f)
        {
            std::cerr << "FAIL: post EQ HPF double-click did not re-enable: on="
                      << value ("postEqHpfOn") << " freq=" << value ("postEqHpfFreq") << "\n";
            interactionOk = false;
        }

        // The slope switch retargets to the focused pass filter.
        if (auto* slopeSelector = findChildByName (editor, "PostEqSlopeSelector"))
        {
            if (! slopeSelector->isVisible() || slopeSelector->getWidth() < 40
                || slopeSelector->getHeight() < 20)
            {
                std::cerr << "FAIL: post EQ slope selector has no usable bounds\n";
                interactionOk = false;
            }

            auto checkSlopeButton = [&] (const char* name, float expected)
            {
                auto* button = dynamic_cast<juce::TextButton*> (
                    findChildByName (editor, name));

                if (button == nullptr)
                {
                    std::cerr << "FAIL: post EQ slope button not found: " << name << "\n";
                    interactionOk = false;
                    return;
                }

                if (! button->isVisible() || button->getWidth() < 8)
                {
                    std::cerr << "FAIL: post EQ slope button not laid out: " << name << "\n";
                    interactionOk = false;
                    return;
                }

                button->setToggleState (true, juce::sendNotification);

                if (std::abs (value ("postEqHpfSlope") - expected) > 0.01f)
                {
                    std::cerr << "FAIL: post EQ slope " << name << " wrote "
                              << value ("postEqHpfSlope") << "\n";
                    interactionOk = false;
                }
            };

            checkSlopeButton ("PostEqSlope12", 0.0f);
            checkSlopeButton ("PostEqSlope24", 1.0f);
            checkSlopeButton ("PostEqSlope48", 2.0f);
        }
        else
        {
            std::cerr << "FAIL: post EQ slope selector not found\n";
            interactionOk = false;
        }

        // Re-focus band 1 after the HPF interaction for the knob checks.
        dragLeft (*graph, node, node);

        // The focus knobs retarget to the selected band. Drive them through
        // their sliders to confirm they write the matching parameters.
        if (auto* boost = dynamic_cast<juce::Slider*> (
                findChildByName (editor, "PostEqBoostSlider")))
        {
            boost->setValue (3.0, juce::sendNotificationSync);
            const auto knobGain = value ("postEqBand0Gain");

            if (std::abs (knobGain - 3.0f) > 0.15f)
            {
                std::cerr << "FAIL: post EQ boost knob wrote gain "
                          << knobGain << "\n";
                interactionOk = false;
            }
        }
        else
        {
            std::cerr << "FAIL: post EQ boost knob not found\n";
            interactionOk = false;
        }

        if (auto* q = dynamic_cast<juce::Slider*> (
                findChildByName (editor, "PostEqQSlider")))
        {
            q->setValue (2.0, juce::sendNotificationSync);
            const auto knobQ = value ("postEqBand0Q");

            if (std::abs (knobQ - 2.0f) > 0.02f)
            {
                std::cerr << "FAIL: post EQ Q knob wrote Q " << knobQ << "\n";
                interactionOk = false;
            }
        }
        else
        {
            std::cerr << "FAIL: post EQ Q knob not found\n";
            interactionOk = false;
        }

        // The curve-type switch retargets to the focused band as well.
        if (auto* selector = findChildByName (editor, "PostEqTypeSelector"))
        {
            if (! selector->isVisible() || selector->getWidth() < 40
                || selector->getHeight() < 20)
            {
                std::cerr << "FAIL: post EQ type selector has no usable bounds\n";
                interactionOk = false;
            }
        }
        else
        {
            std::cerr << "FAIL: post EQ type selector not found\n";
            interactionOk = false;
        }

        auto checkTypeButton = [&] (const char* name, float expected)
        {
            auto* button = dynamic_cast<juce::TextButton*> (
                findChildByName (editor, name));

            if (button == nullptr)
            {
                std::cerr << "FAIL: post EQ type button not found: " << name << "\n";
                interactionOk = false;
                return;
            }

            if (! button->isVisible() || button->getWidth() < 8)
            {
                std::cerr << "FAIL: post EQ type button not laid out: " << name << "\n";
                interactionOk = false;
                return;
            }

            button->setToggleState (true, juce::sendNotification);

            if (std::abs (value ("postEqBand0Type") - expected) > 0.01f)
            {
                std::cerr << "FAIL: post EQ type " << name << " wrote "
                          << value ("postEqBand0Type") << "\n";
                interactionOk = false;
            }
        };

        checkTypeButton ("PostEqTypeHigh", 1.0f);
        checkTypeButton ("PostEqTypeBand", 2.0f);
        checkTypeButton ("PostEqTypeLow", 0.0f);
    }
    else
    {
        std::cerr << "FAIL: post EQ graph not found\n";
        interactionOk = false;
    }

    // Right-clicking a grouped tab must toggle only that tab's section bypass;
    // the individual pedal bypasses must keep their current states.
    if (tabBar == nullptr || tabBar->getNumTabs() < 3)
    {
        std::cerr << "FAIL: tab bar missing grouped tabs\n";
        interactionOk = false;
    }
    else
    {
        auto& state = processor.getValueTreeState();

        auto setParameter = [&state] (const char* id, float normalised)
        {
            if (auto* parameter = state.getParameter (id))
                parameter->setValueNotifyingHost (normalised);
        };

        auto getParameter = [&state] (const char* id)
        {
            auto* parameter = state.getRawParameterValue (id);
            return parameter != nullptr ? parameter->load() : -1.0f;
        };

        setParameter ("envelopePhaseBypass", 0.0f);
        setParameter ("wahBypass", 0.0f);
        setParameter ("autoWahBypass", 1.0f);
        setParameter ("envFilterBypass", 0.0f);
        setParameter ("phaserBypass", 1.0f);

        setParameter ("boostTabBypass", 0.0f);
        setParameter ("pedalBypass", 0.0f);
        setParameter ("preEqBypass", 1.0f);
        setParameter ("boostBypass", 0.0f);

        auto clickTab = [&] (int index)
        {
            auto* button = tabBar->getTabButton (index);

            if (button == nullptr)
            {
                std::cerr << "FAIL: tab button " << index << " not found\n";
                interactionOk = false;
                return;
            }

            const auto centre = button->getLocalBounds().toFloat().getCentre();
            rightClick (editor, editor.getLocalPoint (button, centre));
        };

        auto checkTab = [&] (int index, const char* tabId,
                             const std::vector<const char*>& childIds)
        {
            std::vector<float> before;

            for (const auto* id : childIds)
                before.push_back (getParameter (id));

            clickTab (index);

            if (getParameter (tabId) < 0.5f)
            {
                std::cerr << "FAIL: right-click did not bypass " << tabId << "\n";
                interactionOk = false;
            }

            for (size_t i = 0; i < childIds.size(); ++i)
                if (std::abs (getParameter (childIds[i]) - before[i]) > 0.01f)
                {
                    std::cerr << "FAIL: right-click changed child bypass "
                              << childIds[i] << "\n";
                    interactionOk = false;
                }

            clickTab (index);

            if (getParameter (tabId) > 0.5f)
            {
                std::cerr << "FAIL: second right-click did not restore " << tabId << "\n";
                interactionOk = false;
            }

            for (size_t i = 0; i < childIds.size(); ++i)
                if (std::abs (getParameter (childIds[i]) - before[i]) > 0.01f)
                {
                    std::cerr << "FAIL: second right-click changed child bypass "
                              << childIds[i] << "\n";
                    interactionOk = false;
                }
        };

        checkTab (1, "envelopePhaseBypass",
                  { "wahBypass", "autoWahBypass", "envFilterBypass", "phaserBypass" });
        checkTab (2, "boostTabBypass",
                  { "pedalBypass", "preEqBypass", "boostBypass" });
    }

    if (! interactionOk)
        return 1;

    std::cout << "PASS\n";
    return 0;
}
