/*
    OpenSpatialDelay as module.wasm: the original's processor, wrapped by the kit's plugin.cpp. OSD_HEADLESS leaves out the
    editor, which is ui.wasm (editor.cpp). sync.h lists what the two exchange beside parameters and states.
*/

#include "sync.h"

#include <wclap_juce/plugin.h>

#include <clap/plugin-features.h>

#include <atomic>

namespace
{
using namespace osd_sync;

/** Runs on the main thread, while the audio thread may be processing. */
struct Page final : wclap_juce::PageExtension
{
    void receive (juce::AudioProcessor& processor, std::uint8_t type, const void* payload, std::size_t size) override
    {
        auto& p = static_cast<OpenSpatialDelayProcessor&> (processor);

        if (type == kFile)
        {
            files.receive (payload, size);
        }
        else if (Config config {}; type == kConfig && read (payload, size, config))
        {
            const auto isIn = [] (int value, int end) { return value >= 0 && value < end; };
            if (! isIn (config.algorithm, 12) || ! isIn (config.hrtfProfile, OpenSpatialDelayProcessor::NUM_HRTF_PROFILES)
                || ! isIn (config.outputFormat, OpenSpatialDelayProcessor::NUM_OUTPUT_FORMATS) || ! isIn (config.inputFormat, 2)
                || config == ProcessorAccess::getConfig (p))
                return;
            ProcessorAccess::setConfig (p, config);
            pageEditedState = true;
        }
        else if (PresetReset reset {}; type == kPreset && read (payload, size, reset))
        {
            const auto* values = reinterpret_cast<const float*> (&reset);
            if (std::all_of (values, values + sizeof (reset) / sizeof (float), [] (float value) { return std::isfinite (value); }))
                ProcessorAccess::applyPresetReset (p, reset);
        }
    }

    void opened() override
    {
        files.forget();
        justOpened = true;
    }

    void update (juce::AudioProcessor& processor, const Sender& send) override
    {
        auto& p = static_cast<OpenSpatialDelayProcessor&> (processor);

        if (justOpened)
        {
            if (! files.sendChanges ([&] (const auto& frame) { send (kFile, frame.data(), frame.size()); }, 1 << 20))
                return;
            send (kReady, nullptr, 0);
        }
        const auto opening = std::exchange (justOpened, false);

        auto noise = std::make_unique<Noise>();
        std::memset (noise.get(), 0, sizeof (Noise)); // the padding, too
        ProcessorAccess::getNoise (p, *noise);
        if (opening || std::memcmp (noise.get(), sentNoise.get(), sizeof (Noise)) != 0)
        {
            send (kNoise, noise.get(), sizeof (Noise));
            sentNoise = std::move (noise);
        }

        const auto motion = ProcessorAccess::getMotion (p);
        if (opening || std::memcmp (&motion, &sentMotion, sizeof (motion)) != 0)
        {
            sentMotion = motion;
            send (kMotion, &motion, sizeof (motion));
        }
    }

    bool needsMainThread (juce::AudioProcessor& processor) const noexcept override
    {
        const auto& p = static_cast<const OpenSpatialDelayProcessor&> (processor);
        return ProcessorAccess::isLoadingHRTF (p) || p.configOutputFormat.load (std::memory_order_relaxed) != appliedFormat.load (std::memory_order_relaxed);
    }

    /** A page that isn't isolated runs this in the audio thread, so an HRTF set is loaded a millisecond at a time. */
    void runMainThread (juce::AudioProcessor& processor) override
    {
        auto& p = static_cast<OpenSpatialDelayProcessor&> (processor);

        // The original leaves this to its editor: a state loaded without one kept the speakers of the one before
        if (const auto format = p.configOutputFormat.load(); appliedFormat.exchange (format) != format)
            p.requestOutputFormatChange (format);

        if (ProcessorAccess::isLoadingHRTF (p))
            ProcessorAccess::loadHRTF (p, 1.0);
    }

private:
    wclap_juce::FileSync files { OpenSpatialDelayProcessor::getPresetDirectory() };
    Motion sentMotion {};
    std::unique_ptr<Noise> sentNoise = std::make_unique<Noise>();
    std::atomic<int> appliedFormat { -1 };
    bool justOpened = false;
};
} // namespace

std::unique_ptr<wclap_juce::PageExtension> wclap_juce::createPageExtension() { return std::make_unique<Page>(); }

const wclap_juce::PluginInfo& wclap_juce::getPluginInfo()
{
    static const char* const features[] = { CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_DELAY, CLAP_PLUGIN_FEATURE_SURROUND,
                                            CLAP_PLUGIN_FEATURE_AMBISONIC, nullptr };

    static const PluginInfo info {
        "org.spatialmedialab.openspatialdelay", // as in the builds before this one
        JucePlugin_Name,
        JucePlugin_Manufacturer,
        "https://github.com/Spatial-Media-Lab/OpenSpatialDelay",
        JucePlugin_VersionString,
        "Multitap delay whose taps are placed and moved in 3D",
        features,
        "/ui/index.html",
        820,
        580
    };

    return info;
}
