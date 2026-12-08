#include "core/dsp.h"

namespace siu {
namespace dsp {

float gSine[kSineSize + 1];

void buildSineTable() {
    static bool built = false;
    if (built) return;
    for (int i = 0; i <= kSineSize; ++i) gSine[i] = std::sin(kTwoPi * static_cast<float>(i) / kSineSize);
    built = true;
}

}  // namespace dsp
}  // namespace siu
