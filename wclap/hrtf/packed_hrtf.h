/*
    Loads an HRTF set packed by pack.c, a small piece at a time. The original reads its SOFA files on the message thread, which
    takes up to 1.5 seconds. A page that isn't isolated runs the module's main thread in the audio thread, so there it must
    never take long.

    The result is what mysofa_open_data() makes of the SOFA file: to the bit at the set's own sample rate, and within the last bits
    at others.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <vector>

struct MYSOFA_EASY;

/** A set as pack.c writes it. It has to stay. */
struct HRTFSet
{
    const void* data = nullptr;
    size_t size = 0;
};

class PackedHRTF
{
public:
    /** An empty set is finished at once. */
    PackedHRTF (HRTFSet set, float sampleRate);
    ~PackedHRTF();

    /** Works for about this long, one piece of much less than a millisecond at least. Returns how long that has probably taken. */
    double work (double milliseconds);
    bool isFinished() const { return stage == Stage::done || stage == Stage::failed; }

    /** Does all that is left. */
    void finish();

    /** The set, for mysofa_close() to free. Null if it isn't finished or the data is damaged. */
    MYSOFA_EASY* release();

private:
    struct Resampler;

    void step();
    void start();
    void readPlaces();
    void addToTree();
    void processDirection();
    enum class Progress { busy, done, failed };
    Progress readBlock (uint32_t index, size_t numValues);

    const uint8_t* data;
    size_t size;
    float sampleRate;

    enum class Stage { start, places, tree, filter, loudness, responses, done, failed } stage = Stage::start;
    MYSOFA_EASY* easy = nullptr;
    std::unique_ptr<Resampler> resampler;
    std::vector<float> places, block;
    std::vector<uint8_t> planes;
    std::vector<size_t> blockStarts;
    std::unique_ptr<juce::InputStream> stream; // while a block is being read
    size_t numRead = 0;
    uint32_t position = 0, blockInMemory = 0xffffffff;
    float gain = 1.0f;

    // The clock of an AudioWorklet only ticks every millisecond, so it can't time a single piece: these are of the last thousand
    // of the same stage, and at first a careful guess
    double timeSpent = 3.0;
    int numPieces = 40;
};
