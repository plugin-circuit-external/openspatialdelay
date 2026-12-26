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

/** Resamples as mysofa_resample() does. That treats all responses alike and is linear, so what it makes of each single input sample
    says it all: with thousands of responses a product with that matrix takes a fraction of the time. */
struct PackedHRTF::Resampler
{
    Resampler (float from, float to, size_t lengthIn, size_t lengthOut)
        : numIn (lengthIn), numOut (lengthOut), matrix (lengthIn * lengthOut), sums (lengthOut)
    {
        auto error = 0;
        state = speex_resampler_init (1, (unsigned) from, (unsigned) to, 10, &error); // the quality of mysofa_resample()
    }

    ~Resampler()
    {
        if (state != nullptr)
            speex_resampler_destroy (state);
    }

    /** Has to be called for each input sample. */
    void addToMatrix (size_t sample)
    {
        std::vector<float> in (numIn);
        in[sample] = 1.0f;
        auto* out = matrix.data() + sample * numOut;

        const float zero[10] {};
        auto used = (unsigned) numIn, made = (unsigned) numOut;
        speex_resampler_reset_mem (state);
        speex_resampler_skip_zeros (state);
        speex_resampler_process_float (state, 0, in.data(), &used, out, &made);
        while (made < numOut)
        {
            auto left = (unsigned) numOut - made;
            used = 10;
            speex_resampler_process_float (state, 0, zero, &used, out + made, &left);
            made += left;
        }
    }

    /** A part of the responses for all ears, one after the other. To be called until it returns true. */
    bool process (const float* in, float* out, size_t numEars)
    {
        const auto ear = next / numIn, first = next % numIn;
        const auto end = juce::jmin (numIn, first + 1 + 32768 / numOut);
        auto* const sum = sums.data();
        if (first == 0)
            std::fill (sums.begin(), sums.end(), 0.0);
        for (size_t i = first; i < end; ++i)
        {
            const auto value = in[ear * numIn + i];
            const auto* const column = matrix.data() + i * numOut;
            for (size_t j = 0; j < numOut; ++j)
                sum[j] += value * column[j];
        }
        next += end - first;
        if (end < numIn)
            return false;

        for (size_t j = 0; j < numOut; ++j)
            out[ear * numOut + j] = (float) sum[j];
        if (ear + 1 < numEars)
            return false;
        next = 0;
        return true;
    }

    size_t numIn, numOut, next = 0;
    std::vector<float> matrix;
    std::vector<double> sums;
    SpeexResamplerState* state = nullptr;
};

//==============================================================================
PackedHRTF::PackedHRTF (HRTFSet set, float rate) : data (static_cast<const uint8_t*> (set.data)), size (set.size), sampleRate (rate) {}
PackedHRTF::~PackedHRTF() { mysofa_close (easy); }

double PackedHRTF::work (double milliseconds)
{
    const auto start = juce::Time::getMillisecondCounterHiRes();
    const auto most = juce::jmax (1, (int) (milliseconds * numPieces / timeSpent));
    const auto stageBefore = stage;
    auto passed = 0.0;
    int done = 0;
    while (done < most && stage == stageBefore && passed < milliseconds + 1.0 && ! isFinished())
    {
        step();
        ++done;
        passed = juce::Time::getMillisecondCounterHiRes() - start;
    }

    const auto probably = done * timeSpent / numPieces;
    numPieces += done;
    timeSpent += juce::jlimit (0.0, 100.0, passed);
    if (stage != stageBefore)
    {
        numPieces = 40;
        timeSpent = 3.0;
    }
    if (numPieces > 1000)
    {
        numPieces /= 2;
        timeSpent *= 0.5;
    }
    return probably;
}

void PackedHRTF::finish()
{
    while (! isFinished())
        step();
}

MYSOFA_EASY* PackedHRTF::release() { return stage == Stage::done ? std::exchange (easy, nullptr) : nullptr; }

void PackedHRTF::step()
{
    switch (stage)
    {
        case Stage::start: start(); break;
        case Stage::places: readPlaces(); break;
        case Stage::tree: addToTree(); break;
        case Stage::filter:
            if (resampler != nullptr && position < resampler->numIn)
            {
                resampler->addToMatrix (position++);
                break;
            }
            position = getHeader (data).frontal;
            stage = Stage::loudness;
            break;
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
        resampler = std::make_unique<Resampler> (header.sampleRate, sampleRate, header.length, hrtf.N);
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

/** The impulse responses of one block, or a part of the places. To be called until it isn't busy any more. */
PackedHRTF::Progress PackedHRTF::readBlock (uint32_t index, size_t numValues)
{
    const auto numBytes = numValues * sizeof (float);
    if (stream == nullptr)
    {
        planes.resize (numBytes);
        block.resize (numValues);
        numRead = 0;
        stream = std::make_unique<juce::GZIPDecompressorInputStream> (
            new juce::MemoryInputStream (data + blockStarts[index], blockStarts[index + 1] - blockStarts[index], false), true,
            juce::GZIPDecompressorInputStream::zlibFormat, (juce::int64) numBytes);
        return Progress::busy;
    }

    if (numRead < numBytes)
    {
        const auto wanted = juce::jmin (numBytes - numRead, (size_t) 4096);
        const auto got = stream->read (planes.data() + numRead, (int) wanted);
        numRead += wanted;
        return got == (int) wanted ? Progress::busy : Progress::failed;
    }
    stream.reset();

    const auto *p0 = planes.data(), *p1 = p0 + numValues, *p2 = p1 + numValues, *p3 = p2 + numValues;
    auto* out = reinterpret_cast<uint8_t*> (block.data());
    for (size_t i = 0; i < numValues; ++i)
    {
        out[i * 4] = p0[i];
        out[i * 4 + 1] = p1[i];
        out[i * 4 + 2] = p2[i];
        out[i * 4 + 3] = p3[i];
    }
    return Progress::done;
}

void PackedHRTF::readPlaces()
{
    const auto header = getHeader (data);
    auto& hrtf = *easy->hrtf;
    const auto total = (size_t) hrtf.M * 9 + header.numDelays;

    const auto progress = readBlock (position, juce::jmin ((size_t) header.perPlaceBlock, total - places.size()));
    if (progress == Progress::failed)
        stage = Stage::failed;
    if (progress != Progress::done)
        return;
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
    for (const auto end = juce::jmin (position + 16, hrtf.M); position < end; ++position)
        kd_insert (static_cast<kdtree*> (easy->lookup->kdtree), hrtf.SourcePosition.values + position * 3, reinterpret_cast<void*> ((intptr_t) position));
    if (position == hrtf.M)
    {
        position = 0;
        stage = Stage::filter;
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
        const auto progress = readBlock (index, juce::jmin (header.perBlock, hrtf.M - first) * numIn);
        if (progress == Progress::failed)
            stage = Stage::failed;
        if (progress == Progress::done)
            blockInMemory = index;
        return;
    }

    const auto* in = block.data() + (position - first) * numIn;
    auto* out = hrtf.DataIR.values + position * numOut;
    if (resampler == nullptr)
    {
        std::memcpy (out, in, numIn * sizeof (float));
    }
    else if (! resampler->process (in, out, 2))
    {
        return;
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
