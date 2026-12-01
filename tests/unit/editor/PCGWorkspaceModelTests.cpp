#include "editor/screens/workspace/pcg/PCGWorkspace.h"
#include "PCGDocumentTestSupport.h"

#include <limits>
#include <utility>

namespace Horo::Editor {
    using namespace PCGDocumentTestSupport;

    TEST_CASE("PCG catalog replacement clears pending connection against the actual document owner", "[unit][editor][pcg][canvas]") {
        auto opened = PCGGraphDocument::Open(Asset(), Identity(), {Asset(9), 1}, Capture(), Catalog());
        REQUIRE(opened.HasValue());
        auto document = std::move(opened).Value();
        PCGWorkspaceDocument projection;
        RefreshPCGCanvas(projection, document.Snapshot().Value());
        projection.canvas.connectingNode = Id<PCG::NodeId>(1);
        projection.canvas.connectingPin = Id<PCG::PinId>(2);
        REQUIRE(document.ReplaceCatalog(Catalog(2)).HasValue());
        RefreshPCGCanvas(projection, document.Snapshot().Value());
        CHECK_FALSE(projection.canvas.connectingPin);
        CHECK(projection.snapshot.catalogRevision == 2);
        CHECK_FALSE(projection.snapshot.dirty);
    }

    TEST_CASE("PCG node and pin identity exhaustion rejects without a partial creation transaction", "[unit][editor][pcg][canvas]") {
        auto data = Graph();
        SECTION("node identity") {
            data.nodes[1].id = Id<PCG::NodeId>(std::numeric_limits<std::uint64_t>::max());
            data.edges.front().targetNode = data.nodes[1].id;
        }
        SECTION("pin identity") {
            data.nodes[1].pins.front().id = Id<PCG::PinId>(std::numeric_limits<std::uint64_t>::max());
            data.edges.front().targetPin = data.nodes[1].pins.front().id;
        }
        auto graph = PCG::PCGGraphAsset::Create(data, {.supportedNodeTypes = Catalog().types});
        REQUIRE(graph.HasValue());
        const auto palette = CreatePCGEditorCatalog();
        REQUIRE(palette.HasValue());
        PCGEditorRequest request;
        request.action = PCGEditorAction::CreateNode;
        request.type = palette.Value().palette.front().prototype.type;
        ErrorIs(PreparePCGEdit(request, graph.Value(), palette.Value().palette),
                PCGDocumentError(PCGDocumentCommandFailureReason::Exhausted));
        CHECK(graph.Value().Data().nodes.size() == 2);
    }
}  // namespace Horo::Editor
