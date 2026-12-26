/*
    What the editor (ui.wasm) and the engine (module.wasm) exchange beside parameters and states. Both hold a complete
    OpenSpatialDelayProcessor, but the editor's never plays and has no HRTF sets.

        file        both           the user's presets, see wclap_juce/file_sync.h. To the module when the user changes them, back when
                                   a page opens
        ready       module -> UI   empty, when a page opens, after the files
        motion      module -> UI   Motion: where the taps are and how loud, when it changes
        noise       module -> UI   Noise: the curves of the trajectory "Random", when they change
        config      UI -> module   Config: the values in the state that aren't parameters
        preset      UI -> module   PresetReset: a preset was loaded, its parameters went ahead

    Everything here runs on the main thread. As in the original, the audio thread may be writing the values meanwhile.
*/

#pragma once

#include "PluginProcessor.h"

#include <wclap_juce/file_sync.h>
#include <wclap_juce/protocol.h>

#include <cstring>

namespace osd_sync
{
constexpr int numTaps = OpenSpatialDelayProcessor::MAX_OBJECTS;

enum Frame : uint8_t
{
    kFile = juce::webclap::protocol::firstPluginType,
    kReady,
    kMotion,
    kNoise,
    kConfig,
    kPreset
};

struct Motion
{
    struct Tap
    {
        float finalAzimuth, finalElevation, finalDistance, baseAzimuth, baseElevation, baseDistance, phase, randomTime, activity;
        int32_t shape, isActive;
    };
    Tap taps[numTaps];
};

struct Noise
{
    TrajectoryEngine::RandomNoiseState taps[numTaps];
};

struct Config
{
    int32_t algorithm, hrtfProfile, outputFormat, inputFormat, presetIndex, drawerOpen;

    bool operator== (const Config&) const = default;
};

/** Degrees and distances as the preset has them: its parameters are rounded. */
struct PresetReset
{
    struct Tap
    {
        float azimuth, elevation, distance;
    };
    Tap taps[numTaps];
    float lowPass, highPass, lowPassQ, highPassQ;
};

/** False if the frame is damaged. */
template <typename T>
bool read (const void* data, size_t size, T& value)
{
    static_assert (std::is_trivially_copyable_v<T>);
    if (size != sizeof (T))
        return false;
    std::memcpy (&value, data, sizeof (T));
    return true;
}
} // namespace osd_sync

/** A friend of the processor, whose members all these are. */
struct ProcessorAccess
{
    using P = OpenSpatialDelayProcessor;

    static osd_sync::Motion getMotion (const P& p)
    {
        osd_sync::Motion motion {};
        const auto& t = p.trajectory;
        for (int i = 0; i < osd_sync::numTaps; ++i)
            motion.taps[i] = { t.finalAz_[i],      t.finalEl_[i], t.finalDist_[i],  t.baseAzimuth_[i],         t.baseElevation_[i],
                               t.baseDistance_[i], t.phase_[i],   t.randomTime_[i], p.getTapActivityRMS (i), t.prevShape_[i],
                               t.isActive (i) ? 1 : 0 };
        return motion;
    }

    static void setMotion (P& p, const osd_sync::Motion& motion)
    {
        auto& t = p.trajectory;
        for (int i = 0; i < osd_sync::numTaps; ++i)
        {
            const auto& tap = motion.taps[i];
            t.finalAz_[i] = tap.finalAzimuth;
            t.finalEl_[i] = tap.finalElevation;
            t.finalDist_[i] = tap.finalDistance;
            t.baseAzimuth_[i] = tap.baseAzimuth;
            t.baseElevation_[i] = tap.baseElevation;
            t.baseDistance_[i] = tap.baseDistance;
            t.phase_[i] = tap.phase;
            t.randomTime_[i] = tap.randomTime;
            t.prevShape_[i] = tap.shape;
            t.active_[i].store (tap.isActive != 0, std::memory_order_relaxed);
            p.tapActivityRMS[i].store (tap.activity, std::memory_order_relaxed);
        }
    }

    static void getNoise (const P& p, osd_sync::Noise& noise)
    {
        for (int i = 0; i < osd_sync::numTaps; ++i)
        {
            const auto& from = p.trajectory.noise_[i];
            auto& to = noise.taps[i];
            std::copy (std::begin (from.freqAz), std::end (from.freqAz), to.freqAz);
            std::copy (std::begin (from.phaseAz), std::end (from.phaseAz), to.phaseAz);
            std::copy (std::begin (from.ampAz), std::end (from.ampAz), to.ampAz);
            std::copy (std::begin (from.freqEl), std::end (from.freqEl), to.freqEl);
            std::copy (std::begin (from.phaseEl), std::end (from.phaseEl), to.phaseEl);
            std::copy (std::begin (from.ampEl), std::end (from.ampEl), to.ampEl);
            std::copy (std::begin (from.freqDist), std::end (from.freqDist), to.freqDist);
            std::copy (std::begin (from.phaseDist), std::end (from.phaseDist), to.phaseDist);
            std::copy (std::begin (from.ampDist), std::end (from.ampDist), to.ampDist);
            to.initialized = from.initialized;
        }
    }

    static void setNoise (P& p, const osd_sync::Noise& noise) { std::copy (std::begin (noise.taps), std::end (noise.taps), p.trajectory.noise_); }

    static osd_sync::Config getConfig (const P& p)
    {
        return { p.configAlgorithm.load(), p.configHrtfProfile.load(), p.configOutputFormat.load(),
                 p.configInputFormat.load(), p.currentPresetIndex, p.globalDrawerOpen ? 1 : 0 };
    }

    static void setConfig (P& p, const osd_sync::Config& config)
    {
        p.configAlgorithm = config.algorithm;
        p.configHrtfProfile = config.hrtfProfile;
        p.configOutputFormat = config.outputFormat;
        p.configInputFormat = config.inputFormat;
        p.currentPresetIndex = config.presetIndex;
        p.globalDrawerOpen = config.drawerOpen != 0;
    }

    /** True once after the editor's processor has loaded a preset. */
    static bool takePresetReset (P& p, osd_sync::PresetReset& reset)
    {
        if (! p.presetResetPending.exchange (false) || ! juce::isPositiveAndBelow (p.currentPresetIndex, (int) p.allPresets.size()))
            return false;

        const auto& preset = p.allPresets[(size_t) p.currentPresetIndex];
        for (int i = 0; i < osd_sync::numTaps; ++i)
            reset.taps[i] = { preset.taps[i].azimuthDeg, preset.taps[i].elevationDeg, preset.taps[i].distance };
        reset.lowPass = preset.filterLP;
        reset.highPass = preset.filterHP;
        reset.lowPassQ = preset.filterLPQ;
        reset.highPassQ = preset.filterHPQ;
        return true;
    }

    /** The end of the original's loadPreset(). */
    static void applyPresetReset (P& p, const osd_sync::PresetReset& reset)
    {
        for (int i = 0; i < osd_sync::numTaps; ++i)
        {
            const auto& tap = reset.taps[i];
            p.trajectory.reset (i, tap.azimuth, tap.elevation, tap.distance);
            p.pendingReset.prevAz[i] = juce::degreesToRadians (tap.azimuth);
            p.pendingReset.prevEl[i] = juce::degreesToRadians (tap.elevation);
            p.pendingReset.prevDist[i] = tap.distance;
        }
        p.presetResetPending.store (true, std::memory_order_release);
        p.filters.setSmoothedFrequencies (reset.lowPass, reset.highPass, reset.lowPassQ, reset.highPassQ);
        p.filters.invalidateCoefficients();
    }

    /** The user's presets may have changed on disk. The selected one stays, if it is still there. */
    static void reloadPresets (P& p) { p.loadAllPresets(); }

    /** Also true after a load that isn't wanted any more, until loadHRTF() has ended it. */
    static bool isLoadingHRTF (const P& p)
    {
        return p.hasHRTFLoader.load (std::memory_order_relaxed)
               || p.targetHRTFProfile.load (std::memory_order_relaxed) != p.loadedHRTFProfileIndex.load (std::memory_order_relaxed);
    }

    /** Nothing before the host has activated the plugin. */
    static void loadHRTF (P& p)
    {
        if (! p.monoInputBuffer.empty())
            p.continueLoadingHRTF();
    }
};
