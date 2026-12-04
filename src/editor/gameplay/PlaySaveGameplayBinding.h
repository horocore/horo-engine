#pragma once

#include "Horo/Gameplay/GameplayPersistenceDeclaration.h"
#include "Horo/Gameplay/PersistenceInstallation.h"

#include <memory>

namespace Horo::Runtime {
    class GameplayPersistenceAdapter;
}

namespace Horo::Editor {
    /** @brief Actual native registration metadata and privately issued installation/source leases for one Play activation.
     * @details Construct only through the current project gameplay owner. The installation revokes callback admission on
     * reload; the adapter pins its source and module code until accepted capture/restore operations retire.
     */
    struct PlaySaveGameplayBinding final {
        Gameplay::GameplayPersistenceDeclaration declaration;
        Runtime::GameplayPersistenceInstallation installation;
        std::shared_ptr<const Runtime::GameplayPersistenceAdapter> adapter;
    };
}  // namespace Horo::Editor
