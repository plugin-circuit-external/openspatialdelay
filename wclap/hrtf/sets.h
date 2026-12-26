#pragma once

#include "packed_hrtf.h"

namespace hrtf_sets
{
/** By the original's number of the profile. Empty for Simple (0), which has none, for unknown ones, and in the editor. */
HRTFSet get (int profile);
}
