#include "Horo/Runtime/Save/SaveOperationSnapshot.h"

namespace Horo::Runtime {
    /** @copydoc SaveOperationProgress::Fraction */
    double SaveOperationProgress::Fraction() const noexcept {
        if (totalUnits == 0)
            return 0.0;
        return static_cast<double>(completedUnits) / static_cast<double>(totalUnits);
    }

    /** @copydoc SaveOperationSnapshot::IsTerminal */
    bool SaveOperationSnapshot::IsTerminal() const noexcept {
        using enum SaveOperationState;
        return state == Completed || state == Failed || state == Cancelled;
    }
}  // namespace Horo::Runtime
