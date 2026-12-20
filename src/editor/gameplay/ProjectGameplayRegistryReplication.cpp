#include "Horo/Application/ProjectNetworkSettings.h"
#include "Horo/Foundation/Utf8.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "Horo/Gameplay/ReplicationRegistration.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/gameplay/ReplicationInspectorProjection.h"

#include <algorithm>

namespace Horo::Editor {
    namespace {
        /** @brief Project only typed errors without copying messages, source paths or gameplay diagnostics. */
        bool Matches(const Error &error, const ErrorCodeDescriptor &descriptor) {
            return error.domain.Value() == descriptor.domain.Value() && error.code.Value() == descriptor.code.Value();
        }

        /** @brief A rejected registration has no lease, but its absence is still an inspector failure. */
        void IncludeDiscoveryFailures(ReplicationInspectorProjection &projection, std::span<const ProjectGameplayDiagnostic> diagnostics) {
            using namespace Gameplay::GameplayErrors;
            for (const auto &entry : diagnostics) {
                if (Matches(entry.error, DuplicateReplicationSchema))
                    projection.duplicate = true;
                if (projection.duplicate || Matches(entry.error, InvalidReplicationRegistration) ||
                    Matches(entry.error, ReplicationOwnerMissing) || Matches(entry.error, ReplicationRegistryFrozen))
                    projection.failed = true;
            }
        }

        /** @brief Preserve the discovered file spelling without exposing a host path or redirecting a normalized name. */
        std::optional<ProjectPath> ScriptSource(const std::filesystem::path &root, const std::filesystem::path &source) {
            if (root.empty() || source.extension() != ".horo_script")
                return std::nullopt;
            try {
                const auto relative = source.lexically_relative(root).generic_u8string();
                const std::string portable{relative.begin(), relative.end()};
                if (portable.empty() || !IsValidUtf8ScalarSequence(portable) || portable.find('\0') != std::string::npos)
                    return std::nullopt;
                auto parsed = ProjectPath::Parse(portable);
                if (parsed.HasValue() && parsed.Value().String() == portable)
                    return std::move(parsed).Value();
            } catch (const std::system_error &) {
                // A source path that cannot be represented portably does not invalidate the descriptor.
            }
            return std::nullopt;
        }

        /** @brief Resolve only the typed authoring owner. Service registrations have no component or behavior selection. */
        Result<void> AppendInspectorRows(ReplicationInspectorProjection &projection, const Gameplay::GameplayReplicationLease &lease,
                                         const bool scripted) {
            for (const auto &registration : lease.Registrations()) {
                ReplicationInspectorSchema row;
                if (const auto *component = std::get_if<Gameplay::ComponentTypeId>(&registration.owner)) {
                    row.kind = ReplicationInspectorOwner::Component;
                    row.typeId = component->Value();
                } else if (const auto *behavior = std::get_if<Gameplay::BehaviorTypeId>(&registration.owner)) {
                    row.kind = ReplicationInspectorOwner::Behavior;
                    row.typeId = behavior->Value();
                } else {
                    continue;
                }
                const auto found = lease.Descriptors()->Find(registration.schema);
                if (found.HasError())
                    return Result<void>::Failure(found.ErrorValue());
                const auto &schema = *found.Value();
                row.scripted = scripted;
                row.id = schema.id;
                row.version = schema.version;
                row.compatibility = schema.compatibility;
                row.module = schema.owner.value;
                row.tombstonedFields = schema.tombstonedFields;
                row.fields.reserve(schema.fields.size());
                for (const auto &field : schema.fields)
                    row.fields.push_back({field.id, field.valueType, field.codec, field.introducedVersion, field.condition,
                                          field.requirement, field.writePolicy, field.limits, field.customCondition});
                projection.schemas.push_back(std::move(row));
            }
            return Result<void>::Success();
        }

        /** @brief Copies only bounded inert descriptors while the actual gameplay code generation remains pinned locally. */
        Result<void> AppendSchemas(std::vector<Network::ReplicationSchemaDescriptor> &schemas,
                                   const Gameplay::GameplayReplicationLease &lease, ReplicationInspectorProjection &projection,
                                   bool scripted) {
            const auto contribution = lease.Descriptors()->Schemas();
            if (contribution.size() > Network::NetworkReplicationInventory::DescriptorLimits.maximumSchemas - schemas.size())
                return Result<void>::Failure(MakeError(Network::NetworkErrors::ReplicationCapacityExceeded));
            schemas.insert(schemas.end(), contribution.begin(), contribution.end());
            return AppendInspectorRows(projection, lease, scripted);
        }

        /** @brief Reads the existing source watch identity; parsing and deep copies happen only on a changed publication. */
        auto PolicyStamp(const std::filesystem::path &root) {
            std::error_code error;
            const auto path = root / ".horo/project.json";
            const auto time = std::filesystem::last_write_time(path, error);
            const auto size = error ? 0 : std::filesystem::file_size(path, error);
            using Stamp = std::pair<std::filesystem::file_time_type, std::uintmax_t>;
            return error ? std::optional<Stamp>{} : std::optional<Stamp>{{time, size}};
        }

        /** @brief Copies actual native metadata under its exact acquired code lease, preserving all non-empty errors. */
        Result<void> AppendNative(const Gameplay::LoadedGameModule &loadedModule,
                                  std::vector<Network::ReplicationSchemaDescriptor> &schemas, ReplicationInspectorProjection &projection) {
            auto acquired = loadedModule.Replication().Acquire();
            if (acquired.HasValue())
                return AppendSchemas(schemas, acquired.Value(), projection, false);
            if (loadedModule.Replication().IsFrozen() &&
                Matches(acquired.ErrorValue(), Gameplay::GameplayErrors::InvalidReplicationRegistration))
                return Result<void>::Success();
            return Result<void>::Failure(acquired.ErrorValue());
        }
    }  // namespace

    /** @copydoc ProjectGameplayRegistry::BuildReplicationMetadata */
    Result<Network::ReplicationMetadataCapturePtr> ProjectGameplayRegistry::BuildReplicationMetadata(
        ReplicationInspectorProjection &projection, const Gameplay::LuaBehaviorProgram *replacement,
        const std::size_t replacementIndex) const {
        auto source = Application::LoadProjectSourceDocument(projectRoot_);
        if (source.HasError())
            return Result<Network::ReplicationMetadataCapturePtr>::Failure(source.ErrorValue());
        auto settings = Application::ResolveProjectNetworkSettings(source.Value());
        if (settings.HasError())
            return Result<Network::ReplicationMetadataCapturePtr>::Failure(settings.ErrorValue());
        std::optional<Network::NetworkReplicationInventory> inventory;
        if (settings.Value())
            inventory = settings.Value()->ReplicationInventory();
        std::vector<Network::ReplicationSchemaDescriptor> schemas;
        std::vector<ModuleId> modules;
        if (nativeModule_) {
            modules.emplace_back(nativeModuleId_);
            if (auto copied = AppendNative(*nativeModule_, schemas, projection); copied.HasError())
                return Result<Network::ReplicationMetadataCapturePtr>::Failure(copied.ErrorValue());
        }
        for (std::size_t index = 0; index < luaPrograms_.size(); ++index) {
            const auto &program = replacement && index == replacementIndex ? *replacement : *luaPrograms_[index];
            const auto *declaration = program.ReplicationDeclaration();
            if (!declaration)
                continue;
            auto acquired = program.AcquireReplication();
            if (acquired.HasError())
                return Result<Network::ReplicationMetadataCapturePtr>::Failure(acquired.ErrorValue());
            const auto priorRows = projection.schemas.size();
            if (auto copied = AppendSchemas(schemas, acquired.Value(), projection, true); copied.HasError())
                return Result<Network::ReplicationMetadataCapturePtr>::Failure(copied.ErrorValue());
            // Each Lua program owns a single declaration. Never infer a source from a module or type name.
            if (projection.schemas.size() == priorRows + 1) {
                auto &row = projection.schemas.back();
                if (row.kind == ReplicationInspectorOwner::Behavior && row.typeId == program.Descriptor().typeId.Value() &&
                    row.id == declaration->schema.id)
                    row.scriptSource = ScriptSource(projectRoot_, luaSources_[index]);
            }
            modules.push_back(declaration->schema.owner);
        }
        return Network::ReplicationMetadataCapture::Build(inventory, schemas, modules);
    }

    /** @copydoc ProjectGameplayRegistry::CaptureReplicationMetadata */
    void ProjectGameplayRegistry::CaptureReplicationMetadata(const std::filesystem::path &projectRoot) {
        projectRoot_ = projectRoot;
        replicationSourceStamp_ = PolicyStamp(projectRoot);
        rejectedLuaReplication_.resize(luaPrograms_.size());
        auto unavailable = std::make_shared<ReplicationInspectorProjection>();
        unavailable->failed = unavailable->stale = true;
        unavailableProjection_ = std::move(unavailable);
        if (auto result = PublishReplicationMetadata(true); result.HasError()) {
            replicationError_ = result.ErrorValue();
            diagnostics_.emplace_back(projectRoot / ".horo/project.json", *replicationError_);
        }
    }

    /** @copydoc ProjectGameplayRegistry::ReplicationProjection */
    std::shared_ptr<const ReplicationInspectorProjection> ProjectGameplayRegistry::ReplicationProjection() const noexcept {
        if (replicationSourceUnavailable_ ||
            (replicationProjection_ && !replicationProjection_->stale && std::ranges::any_of(rejectedLuaReplication_, [](bool rejected) {
            return rejected;
        })))
            return unavailableProjection_;
        return replicationProjection_;
    }

    /** @copydoc ProjectGameplayRegistry::ReplicationMetadata */
    const Network::ReplicationMetadataCapturePtr &ProjectGameplayRegistry::ReplicationMetadata() const noexcept {
        return replicationMetadata_;
    }

    /** @copydoc ProjectGameplayRegistry::ReplicationInspection */
    const Network::ReplicationDeclarationAssessment *ProjectGameplayRegistry::ReplicationInspection() const noexcept {
        return replicationInspection_ ? &*replicationInspection_ : nullptr;
    }

    /** @copydoc ProjectGameplayRegistry::ReplicationMetadataError */
    const Error *ProjectGameplayRegistry::ReplicationMetadataError() const noexcept {
        return replicationError_ ? &*replicationError_ : nullptr;
    }

    /** @copydoc ProjectGameplayRegistry::RefreshReplicationSource */
    Result<void> ProjectGameplayRegistry::RefreshReplicationSource() {
        const auto stamp = PolicyStamp(projectRoot_);
        if (stamp == replicationSourceStamp_)
            return Result<void>::Success();
        replicationSourceStamp_ = stamp;
        if (auto result = PublishReplicationMetadata(false); result.HasError()) {
            replicationError_ = result.ErrorValue();
            return result;
        }
        replicationError_.reset();
        std::erase_if(diagnostics_, [this](const auto &diagnostic) {
            return diagnostic.source == projectRoot_ / ".horo/project.json";
        });
        return Result<void>::Success();
    }

    /** @brief Build a detached candidate before replacing any Lua code or last-good cook capture. */
    Result<void> ProjectGameplayRegistry::PublishReplicationMetadata(const bool initial,
                                                                     std::unique_ptr<Gameplay::LuaBehaviorProgram> replacement,
                                                                     const std::size_t replacementIndex) {
        auto projection = std::make_shared<ReplicationInspectorProjection>();
        const auto reject = [&](const Error &error) {
            projection->schemas.clear();
            projection->failed = true;
            projection->stale = !initial;
            projection->duplicate = Matches(error, Network::NetworkErrors::ReplicationDescriptorConflict);
            replicationProjection_ = projection;
            return Result<void>::Failure(error);
        };
        auto capture = BuildReplicationMetadata(*projection, replacement.get(), replacementIndex);
        if (capture.HasError())
            return reject(capture.ErrorValue());
        auto inspection = capture.Value()->Assess(Network::ReplicationDeclarationUse::EditorInspection);
        if (inspection.HasError())
            return reject(inspection.ErrorValue());
        const auto diagnostics = inspection.Value().Diagnostics();
        projection->diagnostics.assign(diagnostics.begin(), diagnostics.end());
        projection->overflow = inspection.Value().DiagnosticsOverflowed();
        const bool blocking =
            projection->overflow || std::ranges::any_of(diagnostics, &Network::ReplicationDeclarationDiagnostic::blocking);
        projection->failed = blocking;
        IncludeDiscoveryFailures(*projection, diagnostics_);
        if (blocking && !initial) {
            projection->rejectedLuaCandidate = static_cast<bool>(replacement);
            return reject(MakeError(Network::NetworkErrors::ReplicationDescriptorIncompatible));
        }
        const bool publishCapture =
            replacement || !replicationMetadata_ || replicationMetadata_->Fingerprint() != capture.Value()->Fingerprint();
        if (replacement) {
            if (auto result = luaPrograms_[replacementIndex]->ReplaceCompatible(std::move(replacement)); result.HasError())
                return reject(result.ErrorValue());
        }
        if (publishCapture) {
            replicationMetadata_ = std::move(capture).Value();
            replicationInspection_ = std::move(inspection).Value();
        }
        replicationProjection_ = std::move(projection);
        if (blocking)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::ReplicationDescriptorIncompatible));
        replicationError_.reset();
        return Result<void>::Success();
    }
}  // namespace Horo::Editor
