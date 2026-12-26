#include "packed_hrtf.h"

#include "kdtree.h"
#include "mysofa.h"

#include "../resampler/speex_resampler.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace
{
struct Header // as in pack.c
{
    uint32_t magic, numDirections, length, numDelays, frontal, perBlock, perPlaceBlock, numPlaceBlocks, numBlocks;
    float sampleRate;
    float limits[6];
};

Header getHeader (const void* data)
{
    Header header;
    std::memcpy (&header, data, sizeof (header));
    return header;
}

template <typename T>
T* allocate (size_t count)
{
    return static_cast<T*> (std::calloc (count, sizeof (T)));
}

bool allocate (MYSOFA_ARRAY& array, size_t count)
{
    array.values = static_cast<float*> (std::malloc (count * sizeof (float)));
    array.elements = (unsigned) count;
    return array.values != nullptr;
}
} // namespace

// The sets are no HDF5 files any more, so libmysofa's reader is left out
static MYSOFA_HRTF* refuse (int* error)
{
    *error = MYSOFA_UNSUPPORTED_FORMAT;
    return nullptr;
}
MYSOFA_HRTF* mysofa_load (const char*, int* error) { return refuse (error); }
MYSOFA_HRTF* mysofa_load_data (const char*, size_t, int* error) { return refuse (error); }

/** Of what start() allocates. There are no attributes and variables. */
void mysofa_free (MYSOFA_HRTF* hrtf)
{
    if (hrtf == nullptr)
        return;
    for (auto* array : { &hrtf->DataIR, &hrtf->SourcePosition, &hrtf->DataDelay, &hrtf->DataSamplingRate })
        std::free (array->values);
    std::free (hrtf);
}

struct PackedHRTF::Resampler
{
    Resampler (float from, float to)
    {
        auto error = 0;
        state = speex_resampler_init (1, (unsigned) from, (unsigned) to, 10, &error); // the quality of mysofa_resample()
    }

    ~Resampler()
    {
        if (state != nullptr)
            speex_resampler_destroy (state);
    }

    SpeexResamplerState* state = nullptr;
};

//==============================================================================
PackedHRTF::PackedHRTF (HRTFSet set, float rate) : data (static_cast<const uint8_t*> (set.data)), size (set.size), sampleRate (rate) {}
PackedHRTF::~PackedHRTF() { mysofa_close (easy); }

bool PackedHRTF::isSlow() const
{
    if (size < sizeof (Header))
        return false;
    const auto header = getHeader (data);
    return header.numDirections > 2000 && ! juce::exactlyEqual (header.sampleRate, sampleRate);
}

bool PackedHRTF::work (double milliseconds)
{
    const auto end = juce::Time::getMillisecondCounterHiRes() + milliseconds;
    while (stage != Stage::done && stage != Stage::failed)
    {
        step();
        if (juce::Time::getMillisecondCounterHiRes() >= end)
            break;
    }
    return stage == Stage::done || stage == Stage::failed;
}

MYSOFA_EASY* PackedHRTF::release() { return stage == Stage::done ? std::exchange (easy, nullptr) : nullptr; }

void PackedHRTF::step()
{
    switch (stage)
    {
        case Stage::start: start(); break;
        case Stage::places: readPlaces(); break;
        case Stage::tree: addToTree(); break;
        case Stage::loudness:
        case Stage::responses: processDirection(); break;
        case Stage::done:
        case Stage::failed: break;
    }
}

void PackedHRTF::start()
{
    stage = Stage::failed; // until all of this has worked
    if (size < sizeof (Header) || sampleRate < 8000.0f)
        return;

    const auto header = getHeader (data);
    if (header.magic != 0x3146524f || size < sizeof (header) + header.numBlocks * sizeof (uint32_t))
        return;

    auto offset = sizeof (header) + header.numBlocks * sizeof (uint32_t);
    blockStarts.push_back (offset);
    for (uint32_t i = 0; i < header.numBlocks; ++i)
    {
        uint32_t blockSize = 0;
        std::memcpy (&blockSize, data + sizeof (header) + i * sizeof (blockSize), sizeof (blockSize));
        offset += blockSize;
        blockStarts.push_back (offset);
    }
    if (offset != size)
        return;

    easy = allocate<MYSOFA_EASY> (1);
    if (easy == nullptr)
        return;
    easy->hrtf = allocate<MYSOFA_HRTF> (1);
    easy->lookup = allocate<MYSOFA_LOOKUP> (1);
    easy->neighborhood = allocate<MYSOFA_NEIGHBORHOOD> (1);
    if (easy->hrtf == nullptr || easy->lookup == nullptr || easy->neighborhood == nullptr)
        return;

    auto& hrtf = *easy->hrtf;
    hrtf.I = 1;
    hrtf.C = 3;
    hrtf.R = 2;
    hrtf.E = 1;
    hrtf.M = header.numDirections;
    hrtf.N = header.length;
    if (! juce::exactlyEqual (sampleRate, header.sampleRate)) // as in mysofa_resample()
    {
        const auto factor = sampleRate / header.sampleRate;
        hrtf.N = (unsigned) std::ceil ((float) header.length * factor);
        resampler = std::make_unique<Resampler> (header.sampleRate, sampleRate);
        if (resampler->state == nullptr)
            return;
    }

    easy->fir = allocate<float> (hrtf.N * hrtf.R);
    easy->neighborhood->elements = (int) hrtf.M;
    easy->neighborhood->index = allocate<int> (hrtf.M * 6);
    easy->lookup->kdtree = kd_create();
    if (easy->fir == nullptr || easy->neighborhood->index == nullptr || easy->lookup->kdtree == nullptr || ! allocate (hrtf.DataIR, hrtf.N * hrtf.R * hrtf.M)
        || ! allocate (hrtf.SourcePosition, hrtf.M * 3) || ! allocate (hrtf.DataDelay, header.numDelays) || ! allocate (hrtf.DataSamplingRate, 1))
        return;

    hrtf.DataSamplingRate.values[0] = sampleRate;
    const auto* limits = header.limits;
    easy->lookup->radius_min = limits[0];
    easy->lookup->radius_max = limits[1];
    easy->lookup->theta_min = limits[2];
    easy->lookup->theta_max = limits[3];
    easy->lookup->phi_min = limits[4];
    easy->lookup->phi_max = limits[5];

    places.reserve (hrtf.M * 9 + header.numDelays);
    stage = Stage::places;
}

/** The impulse responses of one block, or a part of the places. */
bool PackedHRTF::readBlock (uint32_t index, size_t numValues)
{
    const auto numBytes = numValues * sizeof (float);
    planes.resize (numBytes);
    block.resize (numValues);

    juce::MemoryInputStream packed (data + blockStarts[index], blockStarts[index + 1] - blockStarts[index], false);
    juce::GZIPDecompressorInputStream stream (&packed, false, juce::GZIPDecompressorInputStream::zlibFormat, (juce::int64) numBytes);
    if (stream.read (planes.data(), (int) numBytes) != (int) numBytes)
        return false;

    const auto *p0 = planes.data(), *p1 = p0 + numValues, *p2 = p1 + numValues, *p3 = p2 + numValues;
    auto* out = reinterpret_cast<uint8_t*> (block.data());
    for (size_t i = 0; i < numValues; ++i)
    {
        out[i * 4] = p0[i];
        out[i * 4 + 1] = p1[i];
        out[i * 4 + 2] = p2[i];
        out[i * 4 + 3] = p3[i];
    }
    return true;
}

void PackedHRTF::readPlaces()
{
    const auto header = getHeader (data);
    auto& hrtf = *easy->hrtf;
    const auto total = (size_t) hrtf.M * 9 + header.numDelays;

    if (! readBlock (position, juce::jmin ((size_t) header.perPlaceBlock, total - places.size())))
    {
        stage = Stage::failed;
        return;
    }
    places.insert (places.end(), block.begin(), block.end());
    if (++position < header.numPlaceBlocks)
        return;

    const auto numPositions = (size_t) hrtf.M * 3, numNeighbours = (size_t) hrtf.M * 6;
    std::memcpy (hrtf.SourcePosition.values, places.data(), numPositions * sizeof (float));
    std::memcpy (easy->neighborhood->index, places.data() + numPositions, numNeighbours * sizeof (int));
    std::memcpy (hrtf.DataDelay.values, places.data() + numPositions + numNeighbours, header.numDelays * sizeof (float));
    if (resampler != nullptr)
        for (uint32_t i = 0; i < header.numDelays; ++i)
            hrtf.DataDelay.values[i] *= sampleRate / header.sampleRate;
    places = {};
    position = 0;
    stage = Stage::tree;
}

void PackedHRTF::addToTree()
{
    const auto& hrtf = *easy->hrtf;
    for (const auto end = juce::jmin (position + 64, hrtf.M); position < end; ++position)
        kd_insert (static_cast<kdtree*> (easy->lookup->kdtree), hrtf.SourcePosition.values + position * 3, reinterpret_cast<void*> ((intptr_t) position));
    if (position == hrtf.M)
    {
        position = getHeader (data).frontal;
        stage = Stage::loudness;
    }
}

/** One response, as in mysofa_resample(). */
void PackedHRTF::resample (const float* in, float* out)
{
    const float zero[10] {};
    const auto length = getHeader (data).length;
    auto numIn = length, numOut = easy->hrtf->N;
    speex_resampler_reset_mem (resampler->state);
    speex_resampler_skip_zeros (resampler->state);
    speex_resampler_process_float (resampler->state, 0, in, &numIn, out, &numOut);
    while (numOut < easy->hrtf->N)
    {
        auto numLeft = easy->hrtf->N - numOut;
        numIn = 10;
        speex_resampler_process_float (resampler->state, 0, zero, &numIn, out + numOut, &numLeft);
        numOut += numLeft;
    }
}

/** First the frontal direction, whose energy sets the gain as in mysofa_loudness(), then all of them. */
void PackedHRTF::processDirection()
{
    const auto header = getHeader (data);
    auto& hrtf = *easy->hrtf;
    const auto first = position / header.perBlock * header.perBlock;
    const auto index = header.numPlaceBlocks + position / header.perBlock;
    const auto numIn = (size_t) header.length * 2, numOut = (size_t) hrtf.N * 2;

    if (blockInMemory != index)
    {
        blockInMemory = index;
        if (! readBlock (index, juce::jmin (header.perBlock, hrtf.M - first) * numIn))
            stage = Stage::failed;
        return;
    }

    const auto* in = block.data() + (position - first) * numIn;
    auto* out = hrtf.DataIR.values + position * numOut;
    if (resampler == nullptr)
    {
        std::memcpy (out, in, numIn * sizeof (float));
    }
    else
    {
        resample (in, out);
        resample (in + header.length, out + hrtf.N);
    }

    if (stage == Stage::loudness)
    {
        MYSOFA_HRTF one = hrtf;
        one.M = 1;
        one.SourcePosition.elements = 3;
        one.DataIR.values = out;
        one.DataIR.elements = (unsigned) numOut;
        gain = mysofa_loudness (&one);
        position = 0;
        stage = Stage::responses;
        return;
    }

    if (! juce::exactlyEqual (gain, 1.0f))
        for (size_t i = 0; i < numOut; ++i)
            out[i] *= gain;
    if (++position == hrtf.M)
        stage = Stage::done;
}
