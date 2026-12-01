#include "UiInspectorCommand.h"

#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/UiInspectorResources.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "UiInspectorDraft.h"

#include <algorithm>

namespace Horo::Editor {
    /** @copydoc ExecuteUiInspectorPresentation */
    Result<void> ExecuteUiInspectorPresentation(UiCanvasDocument &owner, const UiInspectorContext &expected,
                                                const std::uint64_t selectionRevision, const UiCanvasSetPresentation &command,
                                                const UiInspectorResourceSnapshot *resources) {
        if (owner.IsClosed())
            return Result<void>::Failure(MakeError(UiCanvasDocumentErrors::Closed));
        if (!expected.IsValid() || owner.Identity().instance != expected.document || owner.CurrentState() != expected.state ||
            owner.Document().Revision() != expected.revision || owner.Selection() != expected.element ||
            selectionRevision != expected.selectionRevision || command.element != expected.element)
            return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::RevisionStale));
        if (resources) {
            if (resources->publication != expected.resourcePublication)
                return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::AssetRegistryStale));
            if (resources->assets.Revision() != expected.assets)
                return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::AssetRegistryStale));
            if (resources->StyleGeneration() != expected.styles)
                return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::StyleSourceStale));
        } else if (expected.assets.value != 0 || expected.styles.IsValid() || expected.resourcePublication != 0) {
            return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::StyleLifecycleUnavailable));
        }
        const auto found = std::ranges::find(owner.Document().Elements(), command.element, &Runtime::Ui::UiDocumentElement::id);
        if (found == owner.Document().Elements().end())
            return Result<void>::Failure(MakeError(UiCanvasDocumentErrors::InvalidDocument));
        const Runtime::Ui::UiElementPresentation empty;
        const auto &before = found->presentation ? *found->presentation : empty;
        const auto &after = command.presentation ? *command.presentation : empty;
        const bool changedResources = before.styleAsset != after.styleAsset || before.typeClass != after.typeClass ||
                                      before.classes != after.classes || before.inlineStyle != after.inlineStyle;
        const bool usesResources =
            after.styleAsset.IsValid() || after.typeClass.IsValid() || !after.classes.empty() || !after.inlineStyle.empty();
        const bool changedCascadeState = before.state.InitialVisualState() != after.state.InitialVisualState();
        if ((changedResources || changedCascadeState) && usesResources) {
            if (!resources)
                return Result<void>::Failure(MakeError(Runtime::Ui::UiErrors::StyleLifecycleUnavailable));
            if (const auto valid = resources->Validate(owner.Document(), after); valid.HasError())
                return valid;
        }
        return owner.Execute(expected.state, command);
    }
}  // namespace Horo::Editor
