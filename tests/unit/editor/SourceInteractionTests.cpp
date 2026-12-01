#include "Horo/Editor/SourceDocumentErrors.h"
#include "Horo/Editor/SourceEditingPlan.h"
#include "editor/language/LanguageResult.h"
#include "editor/source_editor/SourceSyntax.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    TEST_CASE("Detached source planning retains exact edit offsets and view state", "[unit][editor][source]") {
        const SourceEditingPlan plan{.revision = 7,
                                     .offset = 4,
                                     .eraseBytes = 2,
                                     .insert = "value",
                                     .before = {.anchor = 4, .caret = 6},
                                     .after = {.anchor = 9, .caret = 9}};
        const auto edit = plan.Edit();
        CHECK(edit.expectedRevision == 7);
        CHECK(edit.offset == 4);
        CHECK(edit.eraseBytes == 2);
        CHECK(edit.insert == "value");
        CHECK(edit.beforeView == plan.before);
        CHECK(edit.afterView == plan.after);
    }

    TEST_CASE("Detached source tools tokenize text and reject completion without a live snapshot", "[unit][editor][source]") {
        const auto syntax = TokenizeSource(SourceLanguage::Cpp, "return 1;");
        CHECK(syntax.fallback == SourceSyntaxFallback::None);
        CHECK(syntax.RoleAt(0) == SourceSyntaxRole::Keyword);

        const SourceDocumentSnapshot snapshot;
        const auto completion = Language::PlanLanguageCompletion(snapshot, {}, {.insertText = "value"});
        REQUIRE(completion.HasError());
        CHECK(completion.ErrorValue().code.Value() == SourceDocumentErrors::Stale.code.Value());
        CHECK(snapshot.Revision() == 0);
    }
}  // namespace Horo::Editor
