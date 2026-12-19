#include "SequenceReplayFixture.h"

#include <fstream>
#include <iterator>
#include <vector>

/** @brief Runtime-only consumer launched in the package directory after the author exits. */
int main() {
    try {
        using namespace SequenceReplay;
        std::ifstream archive("assets.horo", std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(archive), {}};
        const auto provider = Require(Assets::AssetArchiveProvider::Open(bytes, Target()));
        const auto size = provider.StoredByteLength(ParentIdentity()).value() + provider.StoredByteLength(Identity()).value();
        if (LoadSequenceGraph(provider, ParentIdentity(), SequenceCookTier::Standard, {}, size - 1).HasValue())
            throw std::runtime_error("Nested graph exceeded its aggregate load budget");
        const auto graph = Require(LoadSequenceGraph(provider, ParentIdentity(), SequenceCookTier::Standard, {}, size));
        if (graph.children.size() != 1 || graph.plan.Size() != 1)
            throw std::runtime_error("Expected one mounted take");
        Replay(graph.children.front(), Runtime::CameraViewDomain::Runtime, &graph.plan);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
