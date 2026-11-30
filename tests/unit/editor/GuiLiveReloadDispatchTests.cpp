#include "Horo/Editor/GuiLiveReload.h"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <utility>

namespace {
    using namespace Horo::Editor;

    struct State {
        int clicks{};
        std::string search{"kept"};
    };

    int Draw(State &state, const int step) {
        return state.clicks += step;
    }

    void Clear(State &state) {
        state.clicks = 0;
    }

    struct Registry : GuiLive::IRegistry {
        bool incompatible{};

        GuiLive::Binding Find(GuiLive::Id route, GuiLive::Id signature) const noexcept override {
            if (incompatible)
                return {};
            if (route == GuiLive::EntryId<&Draw>())
                return GuiLive::Adapter<decltype(Draw), &Draw>::Bind(signature);
            if (route == GuiLive::EntryId<&Clear>())
                return GuiLive::Adapter<decltype(Clear), &Clear>::Bind(signature);
            return {};
        }
    };
}  // namespace

TEST_CASE("GUI dispatch retains host state and preserves function signatures", "[editor][live-ui][unit]") {
    Registry registry;
    State state;
    auto draw = GuiLive::Find<decltype(Draw)>(&registry, GuiLive::EntryId<&Draw>());
    REQUIRE(static_cast<bool>(draw));
    REQUIRE(draw(state, 3) == 3);
    REQUIRE(state.search == "kept");
    REQUIRE_FALSE(static_cast<bool>(GuiLive::Find<void(State &)>(&registry, GuiLive::EntryId<&Draw>())));
    REQUIRE_FALSE(static_cast<bool>(GuiLive::Find<decltype(Draw)>(nullptr, GuiLive::EntryId<&Draw>())));
    REQUIRE_FALSE(static_cast<bool>(GuiLive::Find<decltype(Draw)>(&registry, GuiLive::Id{"Missing"})));
    auto clear = GuiLive::Find<decltype(Clear)>(&registry, GuiLive::EntryId<&Clear>());
    REQUIRE(static_cast<bool>(clear));
    clear(state);
    REQUIRE(state.clicks == 0);
    registry.incompatible = true;
    REQUIRE_FALSE(static_cast<bool>(GuiLive::Find<decltype(Draw)>(&registry, GuiLive::EntryId<&Draw>())));
    REQUIRE(GuiLive::Invoke<&Draw>(&registry, state, 4) == 4);
    REQUIRE(GuiLive::Invoke<&Draw>(nullptr, state, 2) == 6);
    GuiLive::Invoke<&Clear>(nullptr, state);
    REQUIRE(state.clicks == 0);
}

namespace {
    struct Owner {
        virtual ~Owner() = default;

        virtual void Draw(int &result) {
            result += 1;
        }
    };

    struct Derived : Owner {
        void Draw(int &result) override {
            result += 100;
        }
    };

    struct Unregistered : Owner {
        void Draw(int &result) override {
            result += 200;
        }
    };

    struct MemberRegistry : GuiLive::IRegistry {
        GuiLive::Binding Find(GuiLive::Id route, GuiLive::Id signature) const noexcept override {
            if (route != GuiLive::TypeId(typeid(Derived)))
                return {};
            return GuiLive::Adapter<GuiLive::MethodSignature<&Owner::Draw>, [](auto &self, auto &&...args) {
                self.Owner::Draw(std::forward<decltype(args)>(args)...);
            }>::Bind(signature);
        }
    };
}  // namespace

TEST_CASE("Member GUI adapters bypass the original object's virtual table", "[editor][live-ui][unit]") {
    MemberRegistry registry;
    Derived owner;
    int result = 0;
    Owner &base = owner;
    GuiLive::InvokeVirtual<&Owner::Draw>(&registry, base, result);
    REQUIRE(result == 1);
    GuiLive::InvokeVirtual<&Owner::Draw>(nullptr, base, result);
    REQUIRE(result == 101);
    Unregistered unregistered;
    Owner &other = unregistered;
    GuiLive::InvokeVirtual<&Owner::Draw>(&registry, other, result);
    REQUIRE(result == 301);
}

namespace {
    const int hostMetadata = 7;

    int HostApi(int value) {
        return value + hostMetadata;
    }
}  // namespace

TEST_CASE("GUI host symbols retain original data and inline API identity", "[editor][live-ui][unit]") {
    REQUIRE(&GuiLive::HostSymbol<&hostMetadata>() == &hostMetadata);
    REQUIRE(GuiLive::HostSymbol<&HostApi>()(3) == 10);
}

namespace {
    struct Pane {
        int Draw(State &state, int step) const {
            return state.clicks += step;
        }
    };

    struct PaneRegistry : GuiLive::IRegistry {
        GuiLive::Binding Find(GuiLive::Id route, GuiLive::Id signature) const noexcept override {
            if (route != GuiLive::EntryId<&Pane::Draw>())
                return {};
            return GuiLive::Adapter<GuiLive::MethodSignature<&Pane::Draw>, [](const Pane &, State &state, int step) {
                return state.clicks += step * 2;
            }>::Bind(signature);
        }
    };
}  // namespace

TEST_CASE("Common invocation routes concrete const members and retains their fallback", "[editor][live-ui][unit]") {
    const Pane pane;
    PaneRegistry registry;
    State state;
    REQUIRE(GuiLive::Invoke<&Pane::Draw>(&registry, pane, state, 3) == 6);
    REQUIRE(GuiLive::Invoke<&Pane::Draw>(nullptr, pane, state, 3) == 9);
    REQUIRE(state.search == "kept");
}
