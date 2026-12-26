/*
    Loads an HRTF set packed by pack.c, a small piece at a time. The original reads its SOFA files on the message thread, which
    takes up to 1.5 seconds. A page that isn't isolated runs the module's main thread in the audio thread, so there it must
    never take long.

    The result is what mysofa_open_data() makes of the SOFA file, to the bit.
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

    /** If it has thousands of directions and all of them need another sample rate. */
    bool isSlow() const;

    /** Works until about this much time has passed. A single piece takes less than a millisecond. Returns true when finished. */
    bool work (double milliseconds);

    /** The set, for mysofa_close() to free. Null if it isn't finished or the data is damaged. */
    MYSOFA_EASY* release();

private:
    struct Resampler;

    void step();
    void start();
    void readPlaces();
    void addToTree();
    void processDirection();
    bool readBlock (uint32_t index, size_t numValues);
    void resample (const float* in, float* out);

    const uint8_t* data;
    size_t size;
    float sampleRate;

    enum class Stage { start, places, tree, loudness, responses, done, failed } stage = Stage::start;
    MYSOFA_EASY* easy = nullptr;
    std::unique_ptr<Resampler> resampler;
    std::vector<float> places, block;
    std::vector<uint8_t> planes;
    std::vector<size_t> blockStarts;
    uint32_t position = 0, blockInMemory = 0xffffffff;
    float gain = 1.0f;
};
