#include "Horo/Editor/SceneTransactionTypes.h"

#include "Horo/Scene/SceneSource.h"
#include "SceneObjectMemory.h"

namespace Horo::Editor {
    /** @copydoc FingerprintSceneObjectContent */
    Result<Sha256Digest> FingerprintSceneObjectContent(const SceneSource::SceneObjectSnapshot &object, const std::size_t maximumBytes) {
        if (!maximumBytes || maximumBytes > MaximumSceneObjectFingerprintBytes ||
            SceneDocumentDetail::EstimateSceneObjectOwnedMemoryBytes(object) > maximumBytes)
            return Result<Sha256Digest>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Capacity)));
        auto authored = object;
        authored.generated.reset();
        const auto encoded = SceneSource::EncodeSceneSource({std::span{&authored, 1}, {}});
        if (encoded.size() > maximumBytes)
            return Result<Sha256Digest>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Capacity)));
        if (auto parsed = SceneSource::DecodeSceneSource(encoded); parsed.HasError())
            return Result<Sha256Digest>::Failure(parsed.ErrorValue());
        return Result<Sha256Digest>::Success(ComputeSha256(std::as_bytes(std::span{encoded.data(), encoded.size()})));
    }
}  // namespace Horo::Editor
