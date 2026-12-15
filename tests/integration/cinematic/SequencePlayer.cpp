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
        Replay(Require(LoadSequenceMember(provider, Identity())));
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
