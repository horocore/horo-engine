#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/DocumentRecoveryService.h"
#include "Horo/Editor/PCGDocumentSessionId.h"
#include "Horo/Editor/PCGDocumentTypes.h"
#include "Horo/Editor/PCGGraphDocument.h"
#include "Horo/Editor/PCGGraphDocumentService.h"
#include "Horo/Editor/PCGPreviewOverlay.h"
#include "Horo/Editor/PCGPreviewSession.h"
#include "Horo/Editor/PCGPreviewSnapshot.h"
#include "Horo/Editor/SemanticDocumentHistory.h"
#include "Horo/PCG/PCGCpuEvaluationLimits.h"

#include <type_traits>

static_assert(!std::is_copy_constructible_v<Horo::Editor::PCGGraphDocument>);
static_assert(!std::is_copy_constructible_v<Horo::Editor::PCGGraphDocumentService>);
static_assert(std::is_nothrow_move_constructible_v<Horo::Editor::PCGGraphDocument>);

static_assert(std::is_copy_constructible_v<Horo::Editor::PCGGraphAuthoringDraft>);
static_assert(std::is_copy_constructible_v<Horo::Editor::PCGPreviewSnapshot>);
static_assert(std::is_copy_constructible_v<Horo::Editor::PCGPreviewOverlay>);
static_assert(Horo::PCG::PCGCpuEvaluationLimits{}.workers == 1);
static_assert(std::is_same_v<decltype(std::declval<const Horo::Editor::PCGGraphAuthoringDraft &>().Command(
                                 std::declval<const Horo::Editor::PCGDocumentSnapshot &>(),
                                 std::declval<const Horo::PCG::PCGNodeCatalogSnapshot &>(), true)),
                             Horo::Result<Horo::Editor::PCGDocumentCommand>>);

int main() {
    const auto parsed = Horo::Editor::ParseDocumentKind("pcg_graph");
    return parsed.HasValue() && parsed.Value() == Horo::Editor::DocumentKind::PCGGraph ? 0 : 1;
}
