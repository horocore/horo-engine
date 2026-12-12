#include "CharacterDebugTable.h"

#include <algorithm>
#include <format>
#include <utility>

namespace Horo::Editor {
    namespace {
        constexpr std::size_t MaximumRows = 64;

        /** @brief No movement observation is a separate state from observed airborne movement. */
        const char *SupportKey(const Character::CharacterDebugSnapshot &snapshot) noexcept {
            if (!snapshot.Locomotion())
                return "character.no_movement";
            const auto &movement = snapshot.Locomotion()->movement;
            if (movement.groundingRevalidationRequired)
                return "character.revalidate";
            return movement.grounded ? "character.grounded" : "character.airborne";
        }

        /** @brief Project the published probe and contact prefixes without running additional queries. */
        CharacterPaneDetails Details(const Character::CharacterDebugSnapshot &snapshot) {
            const auto &identity = snapshot.Identity();
            CharacterPaneDetails details;
            details.sourceTick = identity.sourceTick;
            details.age = identity.ageTicks;
            details.stateRevision = identity.controllerStateRevision;
            details.probes = snapshot.Probes().size();
            details.probeCapacity = snapshot.ProbeRetentionCapacity();
            details.omittedProbes = snapshot.OmittedProbes();
            details.omittedContacts = snapshot.OmittedContacts();
            if (const auto &locomotion = snapshot.Locomotion()) {
                const auto &movement = locomotion->movement;
                details.contacts = movement.contactCount;
                details.truncated = movement.truncated;
                if (movement.grounded && !movement.groundingRevalidationRequired)
                    details.slopeDegrees = movement.groundSlopeDegrees;
                if (const auto &platform = movement.platformAttachment)
                    details.platform = std::format("{}.{}", platform->body.slot.index, platform->body.slot.generation);
            }
            return details;
        }

        /** @brief Copy the exact resident slot. A stale selection never follows a replacement through the same slot. */
        bool Append(PhysicsPaneSection &section, const Character::CharacterWorld &world,
                    const Physics::PhysicsSceneCharacterBinding &binding, std::size_t ordinal) {
            const auto &owner = world.Descriptor();
            if (!binding.object.IsValid() || !binding.component.IsValid() || !binding.owner.IsValid() ||
                binding.owner.runtime.value != owner.sceneGeneration || binding.handle.sceneGeneration != owner.sceneGeneration ||
                binding.handle.world != owner.identity)
                return false;
            const auto capture =
                world.CaptureDebugSnapshot({binding.handle, owner.physicsWorld, owner.collisionFilterGeneration, owner.originGeneration});
            if (!capture.snapshot)
                return false;
            const auto &snapshot = *capture.snapshot;
            const auto slot = binding.handle.slot;
            auto details = Details(snapshot);
            details.key = {owner.physicsWorld.Value(),
                           owner.identity.Value(),
                           owner.sceneGeneration,
                           binding.object.value,
                           binding.component.value,
                           binding.owner.entity.index,
                           binding.owner.entity.generation,
                           slot.index,
                           slot.generation};
            section.rows.push_back({ordinal,
                                    std::format("{} / {}", binding.object.value, binding.component.value),
                                    std::format("{}.{}", slot.index, slot.generation),
                                    SupportKey(snapshot),
                                    {},
                                    std::move(details)});
            return true;
        }
    }  // namespace

    /** @copydoc CaptureCharacterPane */
    PhysicsPaneSection CaptureCharacterPane(const CharacterPaneSource &source, PhysicsPaneStamp stamp) {
        const auto &world = source.world;
        if (world.State() != Character::CharacterWorldState::Active || !stamp.world || !stamp.tick || !stamp.revision ||
            world.Descriptor().physicsWorld.Value() != stamp.world || world.PublishedTick().completedTick != stamp.tick)
            return {};
        PhysicsPaneSection section;
        section.available = true;
        const auto count = std::min(source.bindings.size(), MaximumRows);
        section.truncated = source.bindings.size() - count;
        section.rows.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            if (!Append(section, world, source.bindings[i], i))
                ++section.dropped;
        return section;
    }
}  // namespace Horo::Editor
