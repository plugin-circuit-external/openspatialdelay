/*
    pack <in.sofa> <out.hrtf>: writes one HRTF set of the original's HRTF/ in the form packed_hrtf.cpp reads. Runs natively,
    pack.sh builds and calls it. The values are those libmysofa has after mysofa_load(), to the bit; the neighbours it derives
    from the positions come along, because that takes up to half a second.

    Little endian: Header, then the size of every block (uint32), then the blocks, each compressed by itself with zlib after its
    values were split into planes of bytes. The first blocks have, in one row, the positions (cartesian), the neighbours and
    the delays, perPlaceBlock values each. The others have the impulse responses of perBlock directions each.
*/

#include "mysofa.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

struct Header
{
    uint32_t magic, numDirections, length, numDelays, frontal, perBlock, perPlaceBlock, numPlaceBlocks, numBlocks;
    float sampleRate;
    float limits[6]; /* of MYSOFA_LOOKUP: radius, theta, phi */
};

static void fail (const char* what)
{
    fprintf (stderr, "pack: %s\n", what);
    exit (1);
}

static uint32_t writeBlock (FILE* out, const void* values, size_t count)
{
    const unsigned char* bytes = values;
    unsigned char* planes = malloc (count * 4);
    for (size_t i = 0; i < count; ++i)
        for (size_t b = 0; b < 4; ++b)
            planes[b * count + i] = bytes[i * 4 + b];

    uLongf size = compressBound (count * 4);
    unsigned char* packed = malloc (size);
    if (compress2 (packed, &size, planes, count * 4, 9) != Z_OK || fwrite (packed, 1, size, out) != size)
        fail ("can't write");
    free (packed);
    free (planes);
    return (uint32_t) size;
}

int main (int argc, char** argv)
{
    int error = 0;
    struct MYSOFA_HRTF* hrtf = argc == 3 ? mysofa_load (argv[1], &error) : NULL;
    if (hrtf == NULL || mysofa_check (hrtf) != MYSOFA_OK || hrtf->R != 2 || hrtf->C != 3)
        fail ("can't read the set");

    const uint32_t M = hrtf->M, N = hrtf->N;
    struct Header header = { 0x3146524f, M, N, hrtf->DataDelay.elements, 0, 65536 / (N * 8), 8192, 0, 0, hrtf->DataSamplingRate.values[0], { 0 } };
    if (header.numDelays != 2 && header.numDelays != 2 * M)
        fail ("unknown delays");
    const size_t numPlaces = (size_t) M * 9 + header.numDelays;
    header.numPlaceBlocks = (uint32_t) ((numPlaces + header.perPlaceBlock - 1) / header.perPlaceBlock);
    header.numBlocks = header.numPlaceBlocks + (M + header.perBlock - 1) / header.perBlock;

    /* mysofa_loudness() measures the frontal direction, and doesn't say which that is: find it with responses that tell */
    struct MYSOFA_HRTF probe = *hrtf;
    probe.N = 1;
    probe.DataIR.elements = M * 2;
    probe.DataIR.values = malloc (M * 2 * sizeof (float));
    for (uint32_t i = 0; i < M; ++i)
        probe.DataIR.values[i * 2] = probe.DataIR.values[i * 2 + 1] = 1.0f + (float) i;
    const float factor = mysofa_loudness (&probe); /* sqrt (2 / (2 (1 + i)^2)) */
    header.frontal = (uint32_t) (1.0f / factor + 0.5f) - 1;

    mysofa_tocartesian (hrtf);
    struct MYSOFA_LOOKUP* lookup = mysofa_lookup_init (hrtf);
    struct MYSOFA_NEIGHBORHOOD* neighbours = mysofa_neighborhood_init (hrtf, lookup);
    const float limits[6] = { lookup->radius_min, lookup->radius_max, lookup->theta_min, lookup->theta_max, lookup->phi_min, lookup->phi_max };
    memcpy (header.limits, limits, sizeof (limits));

    FILE* out = fopen (argv[2], "wb");
    uint32_t* sizes = calloc (header.numBlocks, 4);
    if (out == NULL || fwrite (&header, sizeof (header), 1, out) != 1 || fwrite (sizes, 4, header.numBlocks, out) != header.numBlocks)
        fail ("can't write");

    float* places = malloc (numPlaces * 4);
    memcpy (places, hrtf->SourcePosition.values, (size_t) M * 3 * 4);
    memcpy (places + (size_t) M * 3, neighbours->index, (size_t) M * 6 * 4);
    memcpy (places + (size_t) M * 9, hrtf->DataDelay.values, header.numDelays * 4);
    uint32_t block = 0;
    for (size_t i = 0; i < numPlaces; i += header.perPlaceBlock)
        sizes[block++] = writeBlock (out, places + i, numPlaces - i < header.perPlaceBlock ? numPlaces - i : header.perPlaceBlock);
    for (uint32_t i = 0; i < M; i += header.perBlock)
        sizes[block++] = writeBlock (out, hrtf->DataIR.values + (size_t) i * 2 * N, (size_t) (M - i < header.perBlock ? M - i : header.perBlock) * 2 * N);

    if (fseek (out, sizeof (header), SEEK_SET) != 0 || fwrite (sizes, 4, header.numBlocks, out) != header.numBlocks || fclose (out) != 0)
        fail ("can't write");
    printf ("%s: %u directions, %u samples at %.0f Hz, frontal %u, %u delays\n", argv[2], M, N, header.sampleRate, header.frontal, header.numDelays);
    return 0;
}
