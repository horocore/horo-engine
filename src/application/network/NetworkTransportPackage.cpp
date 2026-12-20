#include "Horo/Application/NetworkTransportPackage.h"

#include "Horo/Network/NetworkErrors.h"
#include "Horo/Packages/PackageLifecycleErrors.h"

#include <algorithm>
#include <array>
#include <limits>
#include <new>
#include <thread>
#include <utility>

namespace Horo::Application {
    namespace {
        namespace Net = Network;
        namespace Pkg = Packages;
        using namespace Net::NetworkErrors;
        using Activation = Result<std::unique_ptr<Pkg::IPackageModuleActivation>>;
        using FactsResult = Result<Net::NetworkTargetHostFacts>;
        constexpr std::string_view TransportCapability = "network.transport";
        constexpr auto BackendRole = Extensions::ExtensionModuleRole::BackendCapability;

        /** @brief Require an exact native target in addition to the package resolver's SDK and engine admission. */
        bool MatchesPlatform(const NetworkTransportPackageBinding &binding, const Pkg::PackagePlatform &installed) {
            if (installed != binding.platform || installed.sdkAbi.empty() ||
                (installed.architecture != "arm64" && installed.architecture != "x64"))
                return false;
            using enum Net::NetworkTargetPlatform;
            return (binding.target == Linux && installed.operatingSystem == "linux") ||
                   (binding.target == Windows && installed.operatingSystem == "windows") ||
                   (binding.target == MacOS && installed.operatingSystem == "macos");
        }

        /** @brief This host binds one isolated contribution, never an arbitrary enabled native module. */
        bool Matches(const NetworkTransportPackageBinding &binding, const Pkg::VerifiedPackageModule &verified) {
            const auto &lock = verified.Package().lock;
            const auto &module = verified.Module();
            const auto &manifest = verified.Manifest();
            if (lock.package != binding.package.package || lock.version != binding.package.version || binding.archive == Sha256Digest{} ||
                lock.artifactDigest != binding.archive || verified.Package().archive->Digest() != binding.archive ||
                verified.Descriptor().Value() != binding.descriptor.Value() || verified.Artifact().Value() != binding.artifact.Value() ||
                !MatchesPlatform(binding, verified.Install()->Graph()->platform))
                return false;
            if (module.id != binding.module || module.kind != "native" || module.version != binding.moduleVersion.ToString() ||
                module.roles.size() != 1 || module.roles.front() != BackendRole || !module.dependencies.empty() ||
                !module.imports.empty() || !module.exports.empty() || module.requiredCapabilities.size() != 1 ||
                module.requiredCapabilities.front() != TransportCapability || verified.Capabilities().size() != 1 ||
                verified.Capabilities().front().Capability().value != TransportCapability)
                return false;
            if (manifest.contributions.size() != 1)
                return false;
            const auto &item = manifest.contributions.front();
            return item.type == TransportCapability && item.id == binding.backend.id.value && item.owningModule == binding.module &&
                   binding.provider.IsValid() && binding.backend.factory && binding.protocol.protocol.IsValid() &&
                   binding.protocol.supportedVersions.IsValid() && binding.protocol.schemaFingerprint != 0;
        }

        /** @brief Contain platform exceptions and publish only canonical transport diagnostics. */
        Result<CancellationToken> Authorize(const NetworkTransportPlatformPolicy &policy, const NetworkTransportRequest &request) {
            using Permit = Result<CancellationToken>;
            if (!policy.authorize)
                return Permit::Failure(MakeError(TransportBackendUnavailable));
            try {
                const auto permit = policy.authorize(request);
                if (permit.decision == NetworkTransportPermission::Restricted)
                    return Permit::Failure(MakeError(TransportBackendUnsupported));
                if (permit.decision != NetworkTransportPermission::Allowed || permit.revoked == CancellationToken{})
                    return Permit::Failure(MakeError(TransportBackendUnavailable));
                if (permit.revoked.IsCancellationRequested())
                    return Permit::Failure(MakeError(TransportBackendCancelled));
                return Permit::Success(permit.revoked);
            } catch (...) {
                // A private SDK can throw arbitrary types. Never expose its messages or retry another backend.
                return Permit::Failure(MakeError(TransportBackendUnavailable));
            }
        }

        /** @brief Keep the verified generation alive through the last factory call and transport teardown. */
        struct Registration final {
            explicit Registration(const Pkg::VerifiedPackageModule &value) : module(value) {}

            Pkg::VerifiedPackageModule module;
            Net::TransportBackendComposition composition;
            Net::NetworkTargetHostFacts facts;
            std::optional<NetworkTransportRequest> started;
            CancellationToken revoked;
            bool starting{};
            bool retired{};

            /** @brief Build and seal the inert provider inventory before publishing an activation receipt. */
            Result<void> Prepare(const std::shared_ptr<const NetworkTransportPackageBinding> &binding, std::uint64_t revision) {
                const auto &approved = binding->backend;
                auto registered =
                    composition.Register({approved.id, approved.hostSupported, approved.configured, approved.capabilities, [binding] {
                    return binding->backend.factory();
                }});
                if (registered.HasError())
                    return Result<void>::Failure(registered.ErrorValue());
                if (auto sealed = composition.Seal(); sealed.HasError())
                    return Result<void>::Failure(sealed.ErrorValue());
                const std::array mapping{Net::TransportTargetBinding{binding->provider, approved.id}};
                const auto captured =
                    Net::CaptureNetworkTargetHostFacts(composition, Net::NetworkHostCapabilityRevision::Create(revision).Value(),
                                                       binding->target, binding->roles, binding->protocol, mapping);
                if (captured.HasError())
                    return Result<void>::Failure(captured.ErrorValue());
                facts = captured.Value();
                return Result<void>::Success();
            }

            /** @brief Pin the capability during the factory callback and withdraw late results after revocation. */
            Result<void> Start(const NetworkTransportPackageBinding &binding, const NetworkTransportRequest &requested) {
                if (starting || (started && *started != requested))
                    return Result<void>::Failure(MakeError(TransportBackendConflict));

                const auto use =
                    module.Capabilities().front().AcquireUse(module.Manifest().id, module.Module().id, module.Identity().generation);
                if (use.HasError())
                    return Result<void>::Failure(use.ErrorValue());
                if (started)
                    return Result<void>::Success();
                starting = true;

                struct StartScope final {
                    bool &flag;

                    ~StartScope() {
                        flag = false;
                    }
                } scope{starting};

                auto result = ActivateApproved(binding, requested, use.Value());
                // A retryable failure leaves no instance to protect. Keep the permit through all in-flight revocation checks.
                if (result.HasError() && Live())
                    revoked = {};
                return result;
            }

            /** @brief Check the platform session before selection and fence late results from either callback. */
            Result<void> ActivateApproved(const NetworkTransportPackageBinding &binding, const NetworkTransportRequest &requested,
                                          const Extensions::ExtensionCapabilityUseLease &use) {
                if (binding.platformPolicy) {
                    auto permit = Authorize(*binding.platformPolicy, requested);
                    if (permit.HasError())
                        return Result<void>::Failure(permit.ErrorValue());
                    revoked = std::move(permit).Value();
                }
                if (!Live() || !use.IsUsable())
                    return Result<void>::Failure(MakeError(TransportBackendCancelled));
                if (auto selected = composition.Select(binding.backend.id); selected.HasError())
                    return selected;
                auto result = composition.Activate();
                if (!Live() || !use.IsUsable()) {
                    Withdraw();
                    return Result<void>::Failure(MakeError(TransportBackendCancelled));
                }
                if (result.HasValue())
                    started = requested;
                return result;
            }

            bool Live() const noexcept {
                return !retired && module.Activation().IsUsable() && !revoked.IsCancellationRequested();
            }

            /** @brief Observe platform sign-out on the owner lane before reporting or reusing this registration. */
            bool Refresh() noexcept {
                if (revoked.IsCancellationRequested())
                    Withdraw();
                return Live();
            }

            void Withdraw() noexcept {
                if (retired)
                    return;
                retired = true;
                composition.Shutdown();
            }
        };

        /** @brief A package receipt represents a registered adapter, independently of explicit transport activation. */
        class Receipt final : public Pkg::IPackageModuleActivation {
        public:
            explicit Receipt(std::shared_ptr<Registration> value) : state_(std::move(value)) {}

            ~Receipt() override {
                Retire();
            }

            /** @copydoc Pkg::IPackageModuleActivation::IsActive */
            bool IsActive() const noexcept override {
                return state_ && state_->Live();
            }

            /** @copydoc Pkg::IPackageModuleActivation::Retire */
            void Retire() noexcept override {
                if (const auto current = state_)
                    current->Withdraw();
            }

            /** @copydoc Pkg::IPackageModuleActivation::Finalize */
            bool Finalize() noexcept override {
                if (!state_)
                    return true;
                // Start pins this generation even when a foreign factory requests synchronous removal.
                if (!state_->retired || state_.use_count() != 1)
                    return false;
                state_.reset();
                return true;
            }

        private:
            std::shared_ptr<Registration> state_;
        };
    }  // namespace

    /** @brief Single owner-lane revision namespace. A draining registration prevents a second owner. */
    struct NetworkTransportPackageHost::Impl final {
        /** @brief Check affinity before borrowing any registration or inspecting its retirement state. */
        [[nodiscard]] bool OnOwnerLane() const noexcept {
            return owner == std::this_thread::get_id();
        }

        const std::thread::id owner{std::this_thread::get_id()};
        std::shared_ptr<const NetworkTransportPackageBinding> binding;
        std::weak_ptr<Registration> registration;
        std::uint64_t revision{};
    };

    /** @copydoc NetworkTransportPackageHost::NetworkTransportPackageHost */
    NetworkTransportPackageHost::NetworkTransportPackageHost(NetworkTransportPackageBinding binding) : impl_(std::make_unique<Impl>()) {
        impl_->binding = std::make_shared<const NetworkTransportPackageBinding>(std::move(binding));
    }

    NetworkTransportPackageHost::~NetworkTransportPackageHost() = default;

    /** @copydoc NetworkTransportPackageHost::Identity */
    std::string_view NetworkTransportPackageHost::Identity() const noexcept {
        return "network.transport";
    }

    /** @copydoc NetworkTransportPackageHost::Supports */
    bool NetworkTransportPackageHost::Supports(Extensions::ExtensionModuleRole role) const noexcept {
        return role == BackendRole;
    }

    /** @copydoc NetworkTransportPackageHost::Activate */
    Activation NetworkTransportPackageHost::Activate(const Pkg::VerifiedPackageModule &module,
                                                     std::span<const std::shared_ptr<Pkg::IPackageModuleActivation>> dependencies,
                                                     const CancellationToken &cancellation) {
        if (!impl_->OnOwnerLane())
            return Activation::Failure(MakeError(Pkg::PackageLifecycleErrors::InvalidLifecycle));
        if (cancellation.IsCancellationRequested() || !module.Activation().IsUsable())
            return Activation::Failure(MakeError(TransportBackendCancelled));
        if (!impl_->registration.expired())
            return Activation::Failure(MakeError(TransportBackendConflict));
        if (impl_->revision == std::numeric_limits<std::uint64_t>::max())
            return Activation::Failure(MakeError(TransportBackendCapacityExceeded));
        try {
            const auto binding = impl_->binding;
            if (!dependencies.empty() || module.Identity().host != Identity() || !Supports(module.Identity().role) ||
                !Matches(*binding, module))
                return Activation::Failure(MakeError(TransportBackendInvalid));
            auto current = std::make_shared<Registration>(module);
            if (const auto ready = current->Prepare(binding, impl_->revision + 1); ready.HasError())
                return Activation::Failure(ready.ErrorValue());
            auto receipt = std::make_unique<Receipt>(current);
            if (cancellation.IsCancellationRequested() || !current->Live())
                return Activation::Failure(MakeError(TransportBackendCancelled));
            impl_->registration = current;
            ++impl_->revision;
            return Activation::Success(std::move(receipt));
        } catch (const std::bad_alloc &) {
            return Activation::Failure(MakeError(TransportBackendCapacityExceeded));
        }
    }

    /** @copydoc NetworkTransportPackageHost::Facts */
    FactsResult NetworkTransportPackageHost::Facts() const {
        if (!impl_->OnOwnerLane())
            return FactsResult::Failure(MakeError(Pkg::PackageLifecycleErrors::InvalidLifecycle));
        const auto current = impl_->registration.lock();
        if (!current || !current->Refresh())
            return FactsResult::Failure(MakeError(TransportBackendUnavailable));
        return FactsResult::Success(current->facts);
    }

    /** @copydoc NetworkTransportPackageHost::Status */
    Net::TransportBackendStatus NetworkTransportPackageHost::Status() const noexcept {
        if (!impl_->OnOwnerLane())
            return {};
        const auto current = impl_->registration.lock();
        if (!current || !current->Refresh())
            return {};
        return current->composition.Status(impl_->binding->backend.id).Value();
    }

    /** @copydoc NetworkTransportPackageHost::Start */
    Result<void> NetworkTransportPackageHost::Start(const Net::NetworkProjectSettings &project,
                                                    const Net::NetworkProductCapabilityManifest &product,
                                                    const Net::NetworkTargetPackageInventory &inventory,
                                                    Net::NetworkTargetRequirements requirements, Net::NetworkTargetSelection selection) {
        if (!impl_->OnOwnerLane())
            return Result<void>::Failure(MakeError(Pkg::PackageLifecycleErrors::InvalidLifecycle));
        const auto current = impl_->registration.lock();
        const auto binding = impl_->binding;
        if (!current || !current->Refresh() || selection.provider != binding->provider ||
            selection.expectedHostRevision != current->facts.revision)
            return Result<void>::Failure(MakeError(TransportBackendUnavailable));
        if (!Net::AssessNetworkTarget(project, product, inventory, current->facts, requirements, selection).Admitted())
            return Result<void>::Failure(MakeError(NetworkTargetManifestInvalid));
        const auto packaged = std::span{product.providers}.first(product.providerCount);
        const auto found = std::ranges::find(packaged, selection.provider, &Net::NetworkPackagedTransport::id);
        if (found == packaged.end() || found->capabilities != binding->backend.capabilities)
            return Result<void>::Failure(MakeError(NetworkTargetManifestInvalid));
        const NetworkTransportRequest requested{project.Fingerprint(), product.build,  product.revision,         current->facts.revision,
                                                selection.provider,    selection.role, selection.protocolVersion};
        return current->Start(*binding, requested);
    }
}  // namespace Horo::Application
