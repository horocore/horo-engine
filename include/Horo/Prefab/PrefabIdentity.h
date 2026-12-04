#pragma once

/**
 * @file PrefabIdentity.h
 * @brief Prefab identity and component property/payload authoring contracts.
 */

#include "Horo/Gameplay/SerializedComponent.h"
#include "Horo/Prefab/PrefabObjectIdentity.h"

namespace Horo::Prefab {
    struct PrefabComponentInstanceIdTag;
    struct PrefabPropertyIdTag;

    /** @brief Stable identity of one component occurrence on a prefab-local object. */
    using PrefabComponentInstanceId = Foundation::Detail::NonZeroId64<PrefabComponentInstanceIdTag, PrefabErrors::IdentityInvalid>;
    /** @brief Stable registered identity of one prefab-addressable property. */
    using PrefabPropertyId = Foundation::Detail::NonZeroId64<PrefabPropertyIdTag, PrefabErrors::IdentityInvalid>;

    /** @brief Stable component/property target within an exact prefab-local object scope. */
    class PrefabPropertyAddress final {
    public:
        /**
         * @brief Validates every identity dimension of a property target.
         * @param object Exact prefab-local object address.
         * @param componentType Registered project/component schema identity.
         * @param componentInstance Stable occurrence identity on the object.
         * @param property Stable property identity independent from names or offsets.
         * @return Address or PrefabErrors::AddressInvalid.
         */
        [[nodiscard]] static Result<PrefabPropertyAddress> Create(PrefabObjectAddress object, Gameplay::ComponentTypeId componentType,
                                                                  PrefabComponentInstanceId componentInstance, PrefabPropertyId property);

        /** @brief Returns the object target. @return Exact nested object address. */
        [[nodiscard]] const PrefabObjectAddress &Object() const noexcept;
        /** @brief Returns the component schema identity. @return Registered component type. */
        [[nodiscard]] const Gameplay::ComponentTypeId &ComponentType() const noexcept;

        /** @brief Returns the component occurrence identity. @return Stable non-zero identity. */
        [[nodiscard]] constexpr PrefabComponentInstanceId ComponentInstance() const noexcept {
            return componentInstance_;
        }

        /** @brief Returns the property identity. @return Stable non-zero identity. */
        [[nodiscard]] constexpr PrefabPropertyId Property() const noexcept {
            return property_;
        }

        [[nodiscard]] auto operator<=>(const PrefabPropertyAddress &) const noexcept = default;

    private:
        PrefabPropertyAddress(PrefabObjectAddress object, Gameplay::ComponentTypeId componentType,
                              PrefabComponentInstanceId componentInstance, PrefabPropertyId property) noexcept
            : object_(std::move(object)), componentType_(std::move(componentType)), componentInstance_(componentInstance),
              property_(property) {}

        PrefabObjectAddress object_{};
        Gameplay::ComponentTypeId componentType_{};
        PrefabComponentInstanceId componentInstance_{};
        PrefabPropertyId property_{};
    };

    /** @brief Opaque project-owned component payload with a stable occurrence identity. */
    struct RawComponentPayload final {
        PrefabComponentInstanceId instance;      /**< Stable occurrence on its prefab object. */
        Gameplay::SerializedComponent component; /**< Canonical bytes preserved when project code is unavailable. */

        [[nodiscard]] bool operator==(const RawComponentPayload &) const noexcept = default;
    };

    /**
     * @brief Validates an opaque component envelope without interpreting its payload.
     * @param payload Candidate identity, schema and canonical bytes.
     * @return Success, a prefab identity/document error, or the owning Gameplay validation error.
     */
    [[nodiscard]] Result<void> ValidateRawComponentPayload(const RawComponentPayload &payload);
}  // namespace Horo::Prefab
