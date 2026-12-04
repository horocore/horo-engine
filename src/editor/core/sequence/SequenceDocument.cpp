#include "Horo/Editor/SequenceDocument.h"

#include "editor/core/source_document/SourceDocumentInternal.h"

#include <span>
#include <utility>

namespace Horo::Editor {
    /** @copydoc SequenceDocument::Open */
    Result<SequenceDocument> SequenceDocument::Open(const DocumentIdentity &identity, const std::filesystem::path &absolutePath) {
        if (identity.key.kind != DocumentKind::Sequence || !identity.IsValid())
            return Result<SequenceDocument>::Failure(MakeError(EditorSurfaceErrors::InvalidDocumentKind));
        auto source = Detail::LoadSourceText(absolutePath, Cinematic::SequenceSchemaHardLimits::SourceBytes, {});
        if (source.HasError())
            return Result<SequenceDocument>::Failure(source.ErrorValue());
        const std::string &bytes = source.Value()->bytes;
        auto asset = Cinematic::ParseSequenceAsset(bytes);
        if (asset.HasError())
            return Result<SequenceDocument>::Failure(asset.ErrorValue());
        const auto revision = ComputeSha256(std::as_bytes(std::span(bytes.data(), bytes.size())));
        return Result<SequenceDocument>::Success({identity, std::move(asset).Value(), revision});
    }
}  // namespace Horo::Editor
