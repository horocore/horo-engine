#include "Horo/Editor/SourceDocumentTypes.h"
#include "Horo/Editor/SourceFileOpenRequest.h"
#include "Horo/Editor/SourceLanguageRequest.h"

int main() {
    const Horo::Editor::SourceLanguageReply reply{.kind = Horo::Editor::SourceLanguageRequestKind::Completion};
    const Horo::Editor::SourceOpenRequest request{};
    return reply.source.Revision() == 0 && reply.source.Text().empty() && request.path.empty() &&
                   !Horo::Editor::SourceDocumentErrors::Stale.code.Value().empty()
               ? 0
               : 1;
}
