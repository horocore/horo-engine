#include "Horo/Foundation/Platform.h"

namespace Horo {
    /** @copydoc SteadyClock::MonotonicNow */
    Duration SteadyClock::MonotonicNow() const {
        return Duration::FromNanoseconds(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
}  // namespace Horo
