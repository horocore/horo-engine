#include "Horo/Editor/DocumentRecoveryRecord.h"

namespace Horo::Assets {
    struct AssetSourceCapture;
    struct AssetSourcePublication;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(CompleteType<Horo::Assets::AssetSourceIdentity>);
    static_assert(!CompleteType<Horo::Assets::AssetSourceCapture>);
    static_assert(!CompleteType<Horo::Assets::AssetSourcePublication>);
}

int main() {
    const Horo::Editor::DocumentRecoveryRecord record{};
    return record.revision == 0 && !record.acceptedSource.exists && record.payload.empty() ? 0 : 1;
}
