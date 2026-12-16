#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>

// This file supplies the standalone app when JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP
// is defined. The plugin formats (VST3) keep using their own wrappers, so the
// custom app exists only in a build that includes the Standalone format.
#if JucePlugin_Build_Standalone

#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

namespace
{

// The standalone opens with a low-latency buffer so a fresh install is usable
// for live playing without visiting the audio settings first. This is only a
// default: it seeds the device setup when nothing is saved, and a one-time
// migration applies it to installs that already saved a setup. After that the
// user's own buffer-size choice is stored and respected.
constexpr int kDefaultStandaloneBufferSize = 128;

class NAMBerryStandaloneApp final : public juce::JUCEApplication
{
public:
    NAMBerryStandaloneApp()
    {
        juce::PropertiesFile::Options options;

        options.applicationName     = JucePlugin_Name;
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";

       #if JUCE_LINUX || JUCE_BSD
        options.folderName = "~/.config";
       #else
        options.folderName = "";
       #endif

        appProperties.setStorageParameters (options);
    }

    const juce::String getApplicationName() override    { return JucePlugin_Name; }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override          { return true; }
    void anotherInstanceStarted (const juce::String&) override {}

    void initialise (const juce::String&) override
    {
        mainWindow.reset (createWindow());

        if (mainWindow != nullptr)
            mainWindow->setVisible (true);
        else
            pluginHolder = createPluginHolder();
    }

    void shutdown() override
    {
        pluginHolder = nullptr;
        mainWindow = nullptr;
        appProperties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (pluginHolder != nullptr)
            pluginHolder->savePluginState();

        if (mainWindow != nullptr)
            mainWindow->pluginHolder->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            juce::Timer::callAfterDelay (100, []()
            {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            });
        }
        else
        {
            quit();
        }
    }

private:
    juce::StandaloneFilterWindow* createWindow()
    {
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
        {
            // No displays are available, so no window will be created.
            jassertfalse;
            return nullptr;
        }

        return new juce::StandaloneFilterWindow (
            getApplicationName(),
            juce::LookAndFeel::getDefaultLookAndFeel()
                .findColour (juce::ResizableWindow::backgroundColourId),
            createPluginHolder());
    }

    std::unique_ptr<juce::StandalonePluginHolder> createPluginHolder()
    {
        applyDefaultBufferSizeOnce();

        juce::AudioDeviceManager::AudioDeviceSetup preferredSetup;
        preferredSetup.bufferSize = kDefaultStandaloneBufferSize;

       #ifdef JucePlugin_PreferredChannelConfigurations
        constexpr juce::StandalonePluginHolder::PluginInOuts channels[]
            { JucePlugin_PreferredChannelConfigurations };
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig
            (channels, juce::numElementsInArray (channels));
       #else
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig;
       #endif

        // A saved setup overrides preferredSetup in the holder, so the 128-sample
        // default only applies while there is no saved audio setup.
        return std::make_unique<juce::StandalonePluginHolder> (
            appProperties.getUserSettings(),
            false,
            juce::String {},
            &preferredSetup,
            channelConfig,
            false);
    }

    // Rewrites an existing saved audio setup to the default buffer size a single
    // time. The marker keeps later user changes intact. A fresh install has no
    // saved setup, so the preferred setup already covers it and only the marker
    // is written.
    void applyDefaultBufferSizeOnce()
    {
        auto* settings = appProperties.getUserSettings();

        if (settings == nullptr
            || settings->containsKey ("standaloneDefaultBufferSize"))
            return;

        if (auto xml = settings->getXmlValue ("audioSetup"))
        {
            xml->setAttribute ("audioDeviceBufferSize", kDefaultStandaloneBufferSize);
            settings->setValue ("audioSetup", xml.get());
        }

        settings->setValue ("standaloneDefaultBufferSize", kDefaultStandaloneBufferSize);
    }

    juce::ApplicationProperties appProperties;
    std::unique_ptr<juce::StandaloneFilterWindow> mainWindow;
    std::unique_ptr<juce::StandalonePluginHolder> pluginHolder;
};

} // namespace

START_JUCE_APPLICATION (NAMBerryStandaloneApp)

#endif // JucePlugin_Build_Standalone
