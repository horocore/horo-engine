#include "PhysicsMaterialEditSession.h"

namespace Horo::Editor {
    namespace Errors = Physics::PhysicsErrors;

    /** @copydoc PhysicsMaterialEditSession::Admit */
    Result<void> PhysicsMaterialEditSession::Admit() const {
        if (owner_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(Errors::ThreadAffinityViolation));
        if (closed_ || !source_.IsValid())
            return Result<void>::Failure(MakeError(Errors::InvalidState, "Open a live Physics material edit session first."));
        return Result<void>::Success();
    }

    /** @copydoc PhysicsMaterialEditSession::Open */
    Result<void> PhysicsMaterialEditSession::Open(const Physics::PhysicsMaterialAsset &source) {
        if (owner_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(Errors::ThreadAffinityViolation));
        if (closed_ || source_.IsValid())
            return Result<void>::Failure(MakeError(Errors::InvalidState, "Use a new edit session to open another material."));
        if (!source.IsValid())
            return Result<void>::Failure(MakeError(Errors::MaterialDescriptorInvalid));
        source_ = source;
        draft_ = source;
        return Result<void>::Success();
    }

    /** @copydoc PhysicsMaterialEditSession::Edit */
    Result<void> PhysicsMaterialEditSession::Edit(const Physics::PhysicsMaterialAssetDescriptor &draft) {
        if (const auto admitted = Admit(); admitted.HasError())
            return admitted;
        if (draft.id != source_.Id() || draft.sourceRevision != source_.SourceRevision())
            return Result<void>::Failure(
                MakeError(Errors::MaterialDescriptorInvalid, "The edit must retain its source identity and revision."));
        const auto candidate = Physics::PhysicsMaterialAsset::Create(draft);
        if (candidate.HasError())
            return Result<void>::Failure(candidate.ErrorValue());
        draft_ = candidate.Value();
        return Result<void>::Success();
    }

    /** @copydoc PhysicsMaterialEditSession::Preview */
    Result<PhysicsMaterialPreview> PhysicsMaterialEditSession::Preview(const Physics::PhysicsMaterialAsset &counterpart) const {
        using Output = Result<PhysicsMaterialPreview>;
        if (const auto admitted = Admit(); admitted.HasError())
            return Output::Failure(admitted.ErrorValue());
        const auto before = Physics::CombinePhysicsMaterialAssets(source_, counterpart);
        if (before.HasError())
            return Output::Failure(before.ErrorValue());
        const bool shared = source_.Id() == counterpart.Id();
        if (shared && source_ != counterpart)
            return Output::Failure(MakeError(Errors::InvalidState, "Reload the conflicting revision of this Physics material."));
        const auto after = Physics::CombinePhysicsMaterialAssets(draft_, shared ? draft_ : counterpart);
        if (after.HasError())
            return Output::Failure(after.ErrorValue());
        return Output::Success({source_, counterpart, draft_.Descriptor(), before.Value(), after.Value()});
    }

    /** @copydoc PhysicsMaterialEditSession::PrepareSave */
    Result<Physics::PhysicsMaterialPayload> PhysicsMaterialEditSession::PrepareSave(const Physics::PhysicsMaterialAsset &current,
                                                                                    const std::uint64_t replacementRevision) const {
        using Output = Result<Physics::PhysicsMaterialPayload>;
        if (const auto admitted = Admit(); admitted.HasError())
            return Output::Failure(admitted.ErrorValue());
        if (current != source_)
            return Output::Failure(MakeError(Errors::InvalidState, "The source material changed. Reopen it before saving."));
        if (draft_ == source_)
            return Output::Failure(MakeError(Errors::InvalidState, "The material has no pending changes."));
        if (replacementRevision == source_.SourceRevision())
            return Output::Failure(MakeError(Errors::MaterialDescriptorInvalid, "A changed material requires a distinct source revision."));
        auto descriptor = draft_.Descriptor();
        descriptor.sourceRevision = replacementRevision;
        const auto replacement = Physics::PhysicsMaterialAsset::Create(descriptor);
        if (replacement.HasError())
            return Output::Failure(replacement.ErrorValue());
        return Physics::EncodePhysicsMaterialAsset(replacement.Value());
    }

    /** @copydoc PhysicsMaterialEditSession::Reset */
    Result<void> PhysicsMaterialEditSession::Reset() {
        if (const auto admitted = Admit(); admitted.HasError())
            return admitted;
        draft_ = source_;
        return Result<void>::Success();
    }

    /** @copydoc PhysicsMaterialEditSession::Close */
    Result<void> PhysicsMaterialEditSession::Close() {
        if (owner_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(Errors::ThreadAffinityViolation));
        closed_ = true;
        source_ = {};
        draft_ = {};
        return Result<void>::Success();
    }
}  // namespace Horo::Editor
