#include "Horo/Runtime/Save/RuntimeSaveSession.h"
#include "Horo/Runtime/Save/SaveShutdown.h"
#include "Horo/Runtime/Save/SaveWorldSnapshot.h"

#include <type_traits>
static_assert(!std::is_copy_constructible_v<Horo::Runtime::RuntimeSaveSession>);
static_assert(!std::is_copy_constructible_v<Horo::Runtime::SaveWorldSnapshot>);
static_assert(!std::is_copy_constructible_v<Horo::Runtime::SaveShutdown>);
static_assert(std::is_copy_constructible_v<Horo::Runtime::RuntimeSaveRequest>);
static_assert(std::is_copy_constructible_v<Horo::Runtime::SaveLoadPresentation>);
static_assert(Horo::Runtime::SaveLoadPresentation{}.HoldsGameplay());

int main() {
    return 0;
}
