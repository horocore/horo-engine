#include "Horo/Editor/SourceEditingPlan.h"

int main() {
    const Horo::Editor::SourceDocumentSnapshot detached;
    const auto plan = Horo::Editor::PlanSourceReplacement(detached, {}, "value");
    const Horo::Editor::SourceEditingPlan explicitPlan{.revision = 7, .insert = "value"};
    return plan.HasError() && explicitPlan.Edit().expectedRevision == 7 ? 0 : 1;
}
