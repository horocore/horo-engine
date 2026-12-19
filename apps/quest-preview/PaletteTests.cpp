/** @file PaletteTests.cpp
 * @brief Standalone checks for the right-hand palette.
 */
#include "QuestManipulation.h"
#include "QuestMeshTray.h"
#include "QuestPalette.h"

#include <BoxSnap.h>
#include <cassert>

int main() {
    using namespace Horo::Snap;
    const Box a{{0, 0, 0}, {Point{.5f, 0, 0}, Point{0, .5f, 0}, Point{0, 0, .5f}}};
    Box b = a;
    Match m;
    m.consider(a, b);
    assert(!m.visible);
    b.center = {1.22f, 0, 0};
    m.consider(a, b);
    assert(m.visible && !m.engaged());
    b.center = {1.08f, 0, 0};
    m.consider(a, b);
    assert(m.engaged() && std::abs(m.correction().x - .08f) < 1e-5f && m.source.y == 0 && m.source.z == 0);
    b.center = {1.02f, .5f, 0};
    m.consider(a, b);
    assert(std::abs(m.correction().x - .02f) < 1e-5f && m.correction().y == 0);
    b.center = {1.01f, 1, 1};
    m.consider(a, b);
    assert(m.source.y == .5f && m.source.z == .5f);
    HoroQuest::EditStick edit;
    auto both = edit.update(1, 1, true, true, .02f, 1);
    assert(both.yaw < 0 && both.scale > 1 && both.pitch == 0);
    assert(edit.update(0, 1, true, false, .02f, 1).pitch > 0);
    assert(edit.update(0, 1, false, true, .02f, 9.95f).scale == 1);
    edit.update(0, 1, false, false, .02f, 1);
    assert(edit.captured);
    edit.update(0, 0, false, false, .02f, 1);
    assert(!edit.captured);

    using HoroQuest::Translation;
    const auto still = Translation::step(.15f, -.1f, 0, .02f);
    assert(still.side == 0 && still.depth == 0);
    const auto normal = Translation::step(-1, 1, 0, 1.f / 72);
    assert(normal.side < 0 && normal.depth > 0);
    const auto fine = Translation::step(-1, 1, 1, 1.f / 72);
    assert(std::abs(fine.side * 5 - normal.side) < .00001f);
    const auto reverse = Translation::step(1, -1, 0, 1.f / 90);
    assert(std::abs(reverse.depth * 90 + normal.depth * 72) < .00001f);
    HoroQuest::Recall recall;
    float depth = 3.f;
    for (int i = 0; i < 100; ++i) {
        const float delta = recall.advance(i == 0, depth, .016f, {});
        assert(delta <= 0 && depth + delta >= .38f);
        depth += delta;
    }
    assert(depth < .39f);
    assert(recall.advance(true, .2f, .01f, {}) == 0);
    assert(recall.advance(true, 2, .01f, {}) < 0);
    assert(recall.advance(false, 2, .01f, normal) == 0);
    HoroQuest::TurnGate gate;
    assert(!gate.direction(1, 0, true));
    assert(!gate.direction(1, 0, false));
    assert(!gate.direction(.05f, .98f, false));
    assert(!gate.direction(-1, 0, false));
    assert(!gate.direction(.12f, 0, false));
    assert(gate.direction(-1, 0, false) == -1);
    assert(!gate.direction(-1, 0, false));
    using HoroQuest::Palette;
    Palette p;
    for (int i = 1; i <= 8; ++i) {
        auto pos = Palette::center(i);
        assert(!p.update(0, 0, true, false) && p.open);
        assert(!p.update(pos.x / Palette::orbit, -pos.y / Palette::orbit, false, false));
        assert(p.selected == i);
        assert(p.consumesStick(0, 0));
        assert(p.update(0, 0, true, false) == i && !p.open);
    }
    p.update(0, 0, true, false);
    p.update(.1f, .2f, false, false);
    assert(p.selected == 0);
    p.update(0, 1, false, false);
    p.update(.42f, 1, false, false);
    assert(p.selected == 1);
    p.update(1, 0, false, false);
    assert(p.selected == 3);
    assert(!p.update(1, 0, false, true) && !p.open);
    assert(p.consumesStick(1, 0));
    assert(!p.consumesStick(0, 0));
    p.update(0, 0, true, false);
    assert(p.update(0, 0, true, false) == Palette::addMesh && !p.open);
    p.update(0, 0, true, false);
    assert(p.update(-1, 0, true, false) == 7);
    assert(p.consumesStick(-1, 0));
    using HoroQuest::MeshTray;
    assert(MeshTray::hit(-1, 1) < 0);
    assert(MeshTray::hit(1, 1) > 0);
    assert(MeshTray::hit(1, 1.04f) < 0);
    MeshTray tray;
    for (int i = 0; i < 3; i++) {
        tray.open();
        tray.hovered = i;
        assert(!tray.update(true, true, 0, .7f));
        assert(tray.mesh == -1);
        tray.update(false, true, 0, .7f);
        tray.update(true, true, 0, .7f);
        assert(tray.mesh == i);
        tray.update(true, true, .048f, .7f);
        assert(tray.distance > .7f);
        assert(tray.update(false, true, 0, .7f));
        assert(!tray.update(false, true, 0, .7f));
    }
    tray.open();
    tray.hovered = 1;
    tray.update(false, true, 0, .7f);
    tray.update(true, true, 0, .7f);
    assert(!tray.update(false, false, 0, .7f));
    assert(tray.phase == MeshTray::Phase::Closed && tray.mesh == -1);
}
