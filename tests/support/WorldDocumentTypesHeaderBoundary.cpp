#include "Horo/Editor/WorldDocumentTypes.h"

namespace Horo::WorldStreaming {
    class WorldCellQuantizationPolicy;
    class WorldPartitionDescriptor;
}  // namespace Horo::WorldStreaming

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(CompleteType<Horo::WorldStreaming::WorldLayerDescriptor>);
    static_assert(!CompleteType<Horo::WorldStreaming::WorldCellQuantizationPolicy>);
    static_assert(!CompleteType<Horo::WorldStreaming::WorldPartitionDescriptor>);
}  // namespace
