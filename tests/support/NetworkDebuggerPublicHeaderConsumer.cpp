#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Network/NetworkDebugger.h"
#include "Horo/Network/NetworkInputLimits.h"

#include <type_traits>
static_assert(Horo::Network::MaximumNetworkInputWindow >= Horo::Network::MaximumNetworkInputBatch);
static_assert(std::is_trivially_copyable_v<Horo::Network::NetworkDebuggerSnapshot>);
static_assert(!std::is_copy_constructible_v<Horo::Network::NetworkDebugger>);
static_assert(std::is_trivially_copyable_v<Horo::Network::NetworkPredictionDivergence>);
static_assert(std::is_same_v<decltype(Horo::Network::NetworkPredictionComparison::predicted), Horo::Sha256Digest>);

int main() {
    Horo::Application::NetworkDebuggerService service;
    return service.Query().state == Horo::Application::NetworkDebuggerState::Detached ? 0 : 1;
}
