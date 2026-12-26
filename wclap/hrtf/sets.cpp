#include "sets.h"

#if OSD_HEADLESS
extern "C" // hrtf_sets.S, which CMakeLists.txt writes
{
extern const unsigned char sadie_d2_ku100[], sadie_d2_ku100_end[], cipic_subject_003[], cipic_subject_003_end[], hutubs_pp2[], hutubs_pp2_end[],
    bernschuetz_ku100[], bernschuetz_ku100_end[], mit_kemar_large_pinna[], mit_kemar_large_pinna_end[];
}

HRTFSet hrtf_sets::get (int profile)
{
    const auto set = [] (const unsigned char* start, const unsigned char* end) { return HRTFSet { start, (size_t) (end - start) }; };
    switch (profile)
    {
        case 1: return set (sadie_d2_ku100, sadie_d2_ku100_end); // Immersive
        case 2: return set (cipic_subject_003, cipic_subject_003_end); // Natural
        case 3: return set (hutubs_pp2, hutubs_pp2_end); // Precise
        case 4: return set (bernschuetz_ku100, bernschuetz_ku100_end); // Spatial
        case 5: return set (mit_kemar_large_pinna, mit_kemar_large_pinna_end); // Studio Reference
        default: return {};
    }
}
#else
HRTFSet hrtf_sets::get (int) { return {}; }
#endif
