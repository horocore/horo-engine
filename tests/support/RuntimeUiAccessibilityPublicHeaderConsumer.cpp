#include "Horo/Runtime/Ui/UiAccessibilityChanges.h"
#include "Horo/Runtime/Ui/UiAccessibilityReview.h"
#include "Horo/Runtime/Ui/UiCaptionRenderer.h"
#include "Horo/Runtime/Ui/UiCaptionSettings.h"
#include "Horo/Runtime/Ui/UiCaptions.h"
#include "Horo/Runtime/Ui/UiVisualAccessibility.h"

#include <type_traits>

using namespace Horo::Runtime::Ui;
static_assert(std::is_member_function_pointer_v<decltype(&UiAccessibilitySnapshot::ReadingOrder)>);
static_assert(std::is_member_function_pointer_v<decltype(&UiAccessibilitySnapshot::FocusOrder)>);
static_assert(std::is_member_function_pointer_v<decltype(&UiAccessibilitySnapshot::FocusState)>);
static_assert(std::is_member_function_pointer_v<decltype(&UiAccessibilityChangePublisher::MatchesPresentation)>);
static_assert(!std::is_copy_constructible_v<CaptionRenderer>);
static_assert(std::is_nothrow_move_constructible_v<CaptionRenderer>);

int main() {
    CaptionTimeline captions;
    if (captions.Reset(1).HasError())
        return 1;
    if (!captions.Cues().empty())
        return 1;
    const auto owner = UiOwnershipGeneration::Create(1).Value();
    SerializedUiId bytes{};
    bytes.back() = 1;
    auto result =
        UiAccessibilityChangePublisher::Create({{owner, 1, 1}, {owner, 2, 1}, UiDocumentId::Create(bytes).Value(), {1, 0, 0, 64}, 1});
    if (result.HasError())
        return 1;
    auto publisher = std::move(result).Value();
    if (!publisher.Announcements().empty() || !publisher.Acknowledge({}).HasError())
        return 1;
    publisher.Retire();
    return publisher.IsRetired() ? 0 : 1;
}
