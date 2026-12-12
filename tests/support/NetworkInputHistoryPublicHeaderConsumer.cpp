#include "Horo/Network/NetworkInputHistory.h"

#include <type_traits>

static_assert(!std::is_default_constructible_v<Horo::Network::NetworkInputHistory>);
static_assert(!std::is_copy_constructible_v<Horo::Network::NetworkInputHistory>);
static_assert(std::is_same_v<decltype(Horo::Network::NetworkInputDecision::frame), Horo::Input::GameplayInputFrame>);

int main() {
    return Horo::Network::NetworkInputHistory::Create({}, {1, 1}).HasError() ? 0 : 1;
}
