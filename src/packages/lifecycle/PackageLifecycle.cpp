#include "Horo/Packages/PackageLifecycle.h"

#include "Horo/Packages/NativePackageModuleHost.h"
#include "Horo/Packages/PackageLifecycleErrors.h"
#include "PackageActivationComposition.h"
#include "PackageModuleComposition.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <map>
#include <set>
#include <thread>
#include <utility>

namespace Horo::Packages {
    struct PackageRemovalLease::State final {
        enum class Status : std::uint8_t {
            Reserved,
            Released,
            Published
        };
        std::filesystem::path projectRoot;
        std::vector<LockedPackageReference> departing;
        std::shared_ptr<const VerifiedPackageInstallRecord> install;
        CancellationSource lifetime;
        bool nativeImporterOwner{};
        std::optional<std::vector<NativePackageImporterBinding>> importerBindings;
        std::atomic<Status> status{Status::Reserved}; /**< Only lease abandonment and durable publication change admission. */
    };

    /** @copydoc PackageRemovalLease::PackageRemovalLease */
    PackageRemovalLease::PackageRemovalLease(std::shared_ptr<State> state) noexcept : state_(std::move(state)) {}

    PackageRemovalLease::~PackageRemovalLease() noexcept {
        auto expected = State::Status::Reserved;
        state_->status.compare_exchange_strong(expected, State::Status::Released);
    }

    /** @copydoc PackageRemovalLease::Matches */
    bool PackageRemovalLease::Matches(const std::filesystem::path &projectRoot,
                                      const std::span<const LockedPackageReference> departing) const {
        return state_->status.load() == State::Status::Reserved && !Lifetime().IsCancellationRequested() &&
               projectRoot == state_->projectRoot && std::ranges::equal(departing, state_->departing);
    }

    /** @copydoc PackageRemovalLease::InstalledRecord */
    std::shared_ptr<const VerifiedPackageInstallRecord> PackageRemovalLease::InstalledRecord() const noexcept {
        return state_->install;
    }

    /** @copydoc PackageRemovalLease::Lifetime */
    CancellationToken PackageRemovalLease::Lifetime() const noexcept {
        return state_->lifetime.Token();
    }

    /** @copydoc PackageRemovalLease::AllowsNativeImporterReview */
    bool PackageRemovalLease::AllowsNativeImporterReview(const PackageRestorePackage &package) const {
        return AllowsNativeImporterReview(package, {});
    }

    /** @copydoc PackageRemovalLease::AllowsNativeImporterReview */
    bool PackageRemovalLease::AllowsNativeImporterReview(const PackageRestorePackage &package, const std::string_view module) const {
        if (!state_->nativeImporterOwner || state_->status.load() != State::Status::Reserved || !package.archive ||
            Lifetime().IsCancellationRequested())
            return false;
        if (std::ranges::find(state_->departing, LockedPackageReference{package.lock.package, package.lock.version}) ==
            state_->departing.end())
            return false;
        const auto sealed = std::ranges::any_of(state_->install->Graph()->packages, [&](const auto &installed) {
            return installed.archive == package.archive && installed.lock == package.lock;
        });
        return sealed && (!state_->importerBindings || std::ranges::any_of(*state_->importerBindings, [&](const auto &binding) {
            return binding.Matches(package, module);
        }));
    }

    /** @copydoc PackageRemovalLease::MarkPublished */
    void PackageRemovalLease::MarkPublished() const noexcept {
        state_->status.store(State::Status::Published);
    }

    namespace {
        /** @brief Validates the same absolute, canonical existing directory before lifecycle configuration is admitted. */
        bool IsPrivateTemporaryRoot(const std::filesystem::path &root) {
            std::error_code error;
            const auto canonical = std::filesystem::canonical(root, error);
            if (error || !root.is_absolute() || canonical != root.lexically_normal())
                return false;
            const bool directory = std::filesystem::is_directory(canonical, error);
            return directory && !error;
        }

        /** @brief Rejects ambiguous ownership of any module role independently of selected package contents. */
        bool HostsOverlap(const IPackageModuleHost &first, const IPackageModuleHost &second) {
            using enum Extensions::ExtensionModuleRole;
            constexpr std::array roles{BackendCapability, EditorPresentation, HeadlessTooling, ScriptProvider, RuntimeParticipant};
            return first.Identity() == second.Identity() || std::ranges::any_of(roles, [&first, &second](const auto role) {
                return first.Supports(role) && second.Supports(role);
            });
        }

        /** @brief Checks each withdrawal against one sealed install and consumes each identity once. */
        Result<void> VerifyRemovalMembership(const PackageRestoreGraph &graph, std::span<const LockedPackageReference> departing) {
            std::map<std::string_view, const PackageVersion *, std::less<>> installed;
            for (const auto &package : graph.packages)
                installed.emplace(package.lock.package.Value(), &package.lock.version);
            for (const auto &reference : departing) {
                const auto member = installed.find(reference.package.Value());
                if (member == installed.end())
                    return Result<void>::Failure(MakeError(PackageLifecycleErrors::StaleInstall, reference.package.Value()));
                if (!member->second)
                    return Result<void>::Failure(MakeError(PackageLifecycleErrors::InvalidCandidate, reference.package.Value()));
                if (*member->second != reference.version)
                    return Result<void>::Failure(MakeError(PackageLifecycleErrors::StaleInstall, reference.package.Value()));
                member->second = nullptr;
            }
            return Result<void>::Success();
        }
    }  // namespace

    struct PackageLifecycleService::Impl final {
        Impl(PackageInstallService &installation, const IPackageExtensionTrust &approval, PackageLifecycleConfiguration policy)
            : install(installation), trust(approval), configuration(std::move(policy)) {}

        /** @brief Collects exact package names from all native lifetime owners on the composition lane. */
        Result<std::vector<HoroPackageId>> RetainedPackages() const {
            using Output = Result<std::vector<HoroPackageId>>;
            if (std::this_thread::get_id() != owner || preparing)
                return Output::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
            std::vector<HoroPackageId> retained;
            if (current)
                current->AppendRetainedPackages(retained);
            for (const auto &composition : retired)
                if (composition)
                    composition->AppendRetainedPackages(retained);
            if (const auto &queue = configuration.moduleRetirements) {
                if (const auto read = queue->AppendRetainedPackages(retained); read.HasError())
                    return Output::Failure(read.ErrorValue());
            }
            std::ranges::sort(retained);
            const auto duplicates = std::ranges::unique(retained);
            retained.erase(duplicates.begin(), duplicates.end());
            return Output::Success(std::move(retained));
        }

        /** @brief Keeps the primary typed error and the previous published graph when preparation fails. */
        Result<void> Fail(Error error) {
            journal.outcome = error.code.Value() == PackageLifecycleErrors::Cancelled.code.Value() ? PackageActivationOutcome::Cancelled
                                                                                                   : PackageActivationOutcome::Failed;
            journal.diagnostic = error;
            return Result<void>::Failure(std::move(error));
        }

        /** @brief Retains failed detached native owners if actual callback leases still require draining. */
        Result<void> Reject(std::unique_ptr<Detail::PackageComposition> candidate, Error error) {
            if (!candidate)
                return Fail(std::move(error));
            candidate->Retire();
            journal.modules = candidate->Reports();
            if (candidate->HasRetirementReservation()) {
                configuration.moduleRetirements->Retain(std::move(candidate));
                journal.restartRequired = true;
                return Fail(std::move(error));
            }
            candidate->Retire();
            if (!candidate->Finalize()) {
                retired.push_back(std::move(candidate));
                journal.restartRequired = true;
            }
            return Fail(std::move(error));
        }

        /** @brief Completes fallible publication bookkeeping before moving the current executable composition. */
        void Publish(std::unique_ptr<Detail::PackageComposition> &staged) {
            const auto snapshot = staged->Snapshot();
            retired.reserve(retired.size() + 1);
            journal.modules = snapshot->modules;
            auto previous = std::move(current);
            current = std::move(staged);
            active = snapshot;
            journal.outcome = PackageActivationOutcome::Succeeded;
            if (previous) {
                previous->Retire();
                if (previous->HasRetirementReservation())
                    configuration.moduleRetirements->Retain(std::move(previous));
                else
                    retired.push_back(std::move(previous));
            }
        }

        /** @brief Reads live shutdown state after host callbacks can reenter the lifecycle service. */
        bool StopRequested() const noexcept {
            return shutdownRequested;
        }

        /** @brief Old native admission stays revoked after the withdrawal commit. */
        bool RemovalReserved() const noexcept {
            return removal && removal->status.load() != PackageRemovalLease::State::Status::Released;
        }

        /** @brief Applies common owner, transaction, and safe-point rules to both native activation paths. */
        Result<void> CheckActivationBoundary(const PackageActivationBoundary boundary) const {
            if (std::this_thread::get_id() != owner || closed || StopRequested() || preparing ||
                (boundary != PackageActivationBoundary::Startup && boundary != PackageActivationBoundary::Quiescent))
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
            if (RemovalReserved())
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::RemovalReserved));
            return Result<void>::Success();
        }

        /** @brief Stages validated native owners and checks cancellation, install identity and leases before publication. */
        Result<void> PrepareStaged(std::shared_ptr<const VerifiedPackageInstallRecord> installed,
                                   std::span<const EnabledPackageExtension> enabled, std::uint64_t nextGeneration,
                                   const CancellationToken &cancellation, std::unique_ptr<Detail::PackageComposition> &staged) {
            if (cancellation.IsCancellationRequested() || StopRequested())
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::Cancelled));
            auto candidates = Detail::PreparePackageCandidates(installed, enabled, trust, configuration);
            if (candidates.HasError())
                return Result<void>::Failure(candidates.ErrorValue());
            if (cancellation.IsCancellationRequested() || StopRequested())
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::Cancelled));
            if (install.InstalledRecord() != installed)
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::StaleInstall));
            retired.reserve(retired.size() + 1U);
            auto native = std::make_unique<Detail::PackageActivationComposition>(configuration, installed, nextGeneration);
            auto *preparingNative = native.get();
            staged = std::move(native);
            if (auto prepared = preparingNative->Prepare(candidates.Value(), configuration, cancellation); prepared.HasError())
                return Result<void>::Failure(prepared.ErrorValue());
            if (cancellation.IsCancellationRequested() || StopRequested())
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::Cancelled));
            if (install.InstalledRecord() != installed)
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::StaleInstall));
            if (const auto snapshot = staged->Snapshot(); !std::ranges::all_of(snapshot->activations, [nextGeneration](const auto &lease) {
                return lease.IsUsable() && lease.Activation().Generation() == nextGeneration;
            }))
                return Result<void>::Failure(MakeError(PackageLifecycleErrors::InvalidCandidate));
            return Result<void>::Success();
        }

        /** @brief Restores preparation state and services deferred reentrant shutdown only after staged rollback completes. */
        struct PreparationGuard final {
            PackageLifecycleService &service;
            Impl &state;

            PreparationGuard(PackageLifecycleService &lifecycle, Impl &lifecycleState) noexcept
                : service(lifecycle), state(lifecycleState) {}

            PreparationGuard(const PreparationGuard &) = delete;
            PreparationGuard &operator=(const PreparationGuard &) = delete;
            PreparationGuard(PreparationGuard &&) = delete;
            PreparationGuard &operator=(PreparationGuard &&) = delete;

            ~PreparationGuard() {
                state.preparing = false;
                if (state.shutdownRequested)
                    service.Shutdown();
            }
        };

        PackageInstallService &install;
        const IPackageExtensionTrust &trust;
        PackageLifecycleConfiguration configuration;
        std::thread::id owner{std::this_thread::get_id()};
        PackageLifecycleState journal;
        std::uint64_t generation{};
        bool preparing{};
        bool closed{};
        bool shutdownRequested{};
        std::unique_ptr<Detail::PackageComposition> current;
        std::shared_ptr<const PackageActivationSnapshot> active;
        std::vector<std::unique_ptr<Detail::PackageComposition>> retired;
        std::shared_ptr<PackageRemovalLease::State> removal;
    };

    /** @copydoc PackageLifecycleService::Create */
    Result<std::unique_ptr<PackageLifecycleService>> PackageLifecycleService::Create(PackageInstallService &install,
                                                                                     const IPackageExtensionTrust &trust,
                                                                                     PackageLifecycleConfiguration configuration) {
        if (!IsPrivateTemporaryRoot(configuration.temporaryRoot) || !configuration.artifactGate || configuration.maximumExtensions == 0U ||
            configuration.maximumExtensions > 64U || configuration.maximumRetiredCompositions == 0U ||
            configuration.maximumRetiredCompositions > 64U || configuration.capabilities.size() > 256U ||
            (configuration.moduleHosts.size() > 5) || (!configuration.moduleHosts.empty() && !configuration.moduleRetirements))
            return Result<std::unique_ptr<PackageLifecycleService>>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        if (configuration.profile != Extensions::ExtensionHostProfile::Headless &&
            configuration.profile != Extensions::ExtensionHostProfile::Interactive)
            return Result<std::unique_ptr<PackageLifecycleService>>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        for (std::size_t index = 0; index < configuration.moduleHosts.size(); ++index) {
            const auto &host = configuration.moduleHosts[index];
            if (!host || host->Identity().empty() || host->Identity().size() > 256)
                return Result<std::unique_ptr<PackageLifecycleService>>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
            for (std::size_t other = 0; other < index; ++other)
                if (HostsOverlap(*host, *configuration.moduleHosts[other]))
                    return Result<std::unique_ptr<PackageLifecycleService>>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        }
        // Seal and validate the capability catalog rather than silently omitting invalid host policy.
        std::ranges::sort(configuration.capabilities);
        if (std::ranges::adjacent_find(configuration.capabilities) != configuration.capabilities.end())
            return Result<std::unique_ptr<PackageLifecycleService>>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        for (const auto &capability : configuration.capabilities)
            if (capability.empty() || capability.size() > 256U)
                return Result<std::unique_ptr<PackageLifecycleService>>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        // The validated factory retains the private constructor; make_unique cannot invoke it.
        auto service = std::unique_ptr<PackageLifecycleService>(  // NOSONAR(cpp:S5950) Sealed private constructor.
            new PackageLifecycleService{std::make_unique<Impl>(install, trust, std::move(configuration))});
        return Result<std::unique_ptr<PackageLifecycleService>>::Success(std::move(service));
    }

    /** @copydoc PackageLifecycleService::PackageLifecycleService */
    PackageLifecycleService::PackageLifecycleService(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

    /** @copydoc PackageLifecycleService::~PackageLifecycleService */
    PackageLifecycleService::~PackageLifecycleService() noexcept {
        Shutdown();
    }

    /** @copydoc PackageLifecycleService::Activate */
    Result<void> PackageLifecycleService::Activate(const std::span<const EnabledPackageExtension> enabled,
                                                   const PackageActivationBoundary boundary, const CancellationToken &cancellation) {
        if (auto admitted = impl_->CheckActivationBoundary(boundary); admitted.HasError())
            return admitted;
        FinalizeRetirements();
        if (enabled.size() > impl_->configuration.maximumExtensions ||
            impl_->retired.size() >= impl_->configuration.maximumRetiredCompositions ||
            impl_->generation == std::numeric_limits<std::uint64_t>::max())
            return impl_->Fail(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        const auto install = impl_->install.InstalledRecord();
        if (!install)
            return impl_->Fail(MakeError(PackageLifecycleErrors::InvalidCandidate));
        const auto generation = ++impl_->generation;
        impl_->journal = {PackageActivationOutcome::Preparing, generation, install->Revision(), {}, !impl_->retired.empty()};
        impl_->preparing = true;

        Impl::PreparationGuard guard{*this, *impl_};

        std::unique_ptr<Detail::PackageComposition> staged;
        try {
            if (auto prepared = impl_->PrepareStaged(install, enabled, generation, cancellation, staged); prepared.HasError())
                return impl_->Reject(std::move(staged), prepared.ErrorValue());
            const auto snapshot = staged->Snapshot();
            // All fallible work is complete. Publish the exact graph and registrations together before retiring prior owners.
            impl_->journal.modules = snapshot->modules;
            auto previous = std::move(impl_->current);
            impl_->current = std::move(staged);
            impl_->active = snapshot;
            impl_->journal.outcome = PackageActivationOutcome::Succeeded;
            if (previous) {
                previous->Retire();
                if (previous->HasRetirementReservation())
                    impl_->configuration.moduleRetirements->Retain(std::move(previous));
                else
                    impl_->retired.push_back(std::move(previous));
            }
            return Result<void>::Success();
        } catch (const std::exception &exception) {  // NOSONAR(cpp:S1181) Trusted host callbacks form an exception containment boundary.
            auto error = MakeError(PackageLifecycleErrors::InvalidCandidate, exception.what());
            return impl_->Reject(std::move(staged), std::move(error));
        } catch (...) {  // NOSONAR(cpp:S2738) Trusted host callbacks may throw arbitrary types; staged rollback must still run.
            auto error = MakeError(PackageLifecycleErrors::InvalidCandidate);
            return impl_->Reject(std::move(staged), std::move(error));
        }
    }

    /** @copydoc PackageLifecycleService::ActivateModules */
    Result<void> PackageLifecycleService::ActivateModules(const std::span<const EnabledPackageModule> enabled,
                                                          const PackageActivationBoundary boundary, const CancellationToken &cancellation) {
        if (!impl_->configuration.moduleRetirements)
            return Result<void>::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        if (auto admitted = impl_->CheckActivationBoundary(boundary); admitted.HasError())
            return admitted;
        FinalizeRetirements();
        if (enabled.size() > impl_->configuration.maximumExtensions || impl_->generation == std::numeric_limits<std::uint64_t>::max())
            return impl_->Fail(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        const auto install = impl_->install.InstalledRecord();
        if (!install)
            return impl_->Fail(MakeError(PackageLifecycleErrors::InvalidCandidate));
        const auto generation = ++impl_->generation;
        impl_->journal = {PackageActivationOutcome::Preparing, generation, install->Revision(), {}, false};
        // Empty enablement cannot invoke a host or publish a receipt; its metadata needs no executable retirement slot.
        const bool requiresRetirement = !enabled.empty();
        auto mixed = std::make_unique<Detail::PackageModuleComposition>(install, generation, requiresRetirement);
        if (requiresRetirement && !impl_->configuration.moduleRetirements->Reserve())
            return impl_->Fail(
                MakeError(PackageLifecycleErrors::InvalidLifecycle, "The explicit package retirement owner is full or unavailable."));
        std::unique_ptr<Detail::PackageComposition> staged = std::move(mixed);
        impl_->preparing = true;
        Impl::PreparationGuard guard{*this, *impl_};
        try {
            auto *modules = static_cast<Detail::PackageModuleComposition *>(staged.get());
            if (auto prepared = modules->Prepare(enabled, impl_->configuration, impl_->trust, cancellation, impl_->shutdownRequested);
                prepared.HasError())
                return impl_->Reject(std::move(staged), prepared.ErrorValue());
            if (cancellation.IsCancellationRequested() || impl_->shutdownRequested)
                return impl_->Reject(std::move(staged), MakeError(PackageLifecycleErrors::Cancelled));
            if (impl_->install.InstalledRecord() != install)
                return impl_->Reject(std::move(staged), MakeError(PackageLifecycleErrors::StaleInstall));
            if (const auto snapshot = staged->Snapshot(); !std::ranges::all_of(snapshot->activations, [generation](const auto &lease) {
                return lease.IsUsable() && lease.Activation().Generation() == generation;
            }))
                return impl_->Reject(std::move(staged), MakeError(PackageLifecycleErrors::InvalidCandidate));
            impl_->Publish(staged);
            return Result<void>::Success();
        } catch (const std::exception &error) {  // NOSONAR(cpp:S1181) Preserve foreign callback diagnostics.
            return impl_->Reject(std::move(staged), MakeError(PackageLifecycleErrors::InvalidCandidate, error.what()));
        } catch (...) {  // NOSONAR(cpp:S2738) Native module boundary contains arbitrary plugin exceptions and preserves rollback ownership.
            return impl_->Reject(std::move(staged), MakeError(PackageLifecycleErrors::InvalidCandidate));
        }
    }

    /** @copydoc PackageLifecycleService::Active */
    std::shared_ptr<const PackageActivationSnapshot> PackageLifecycleService::Active() const {
        return std::this_thread::get_id() == impl_->owner ? impl_->active : nullptr;
    }

    /** @copydoc PackageLifecycleService::MissingRetainedPackages */
    Result<std::vector<HoroPackageId>> PackageLifecycleService::MissingRetainedPackages(const PackageRestoreGraph &replacement) const {
        auto retained = impl_->RetainedPackages();
        if (retained.HasError() || retained.Value().empty())
            return retained;
        std::set<std::string_view, std::less<>> available;
        for (const auto &package : replacement.packages)
            available.insert(package.lock.package.Value());
        auto packages = std::move(retained).Value();
        std::erase_if(packages, [&available](const auto &package) {
            return available.contains(package.Value());
        });
        return Result<std::vector<HoroPackageId>>::Success(std::move(packages));
    }

    /** @copydoc PackageLifecycleService::RetainedRemovalPackages */
    Result<std::vector<HoroPackageId>> PackageLifecycleService::RetainedRemovalPackages(
        const std::span<const LockedPackageReference> departing) const {
        auto retained = impl_->RetainedPackages();
        if (retained.HasError())
            return retained;
        std::set<std::string_view, std::less<>> removed;
        for (const auto &package : departing)
            removed.insert(package.package.Value());
        auto packages = std::move(retained).Value();
        std::erase_if(packages, [&removed](const auto &package) {
            return !removed.contains(package.Value());
        });
        return Result<std::vector<HoroPackageId>>::Success(std::move(packages));
    }

    /** @copydoc PackageLifecycleService::ReserveRemoval */
    Result<std::shared_ptr<const PackageRemovalLease>> PackageLifecycleService::ReserveRemoval(
        const std::span<const LockedPackageReference> departing) {
        using Output = Result<std::shared_ptr<const PackageRemovalLease>>;
        if (std::this_thread::get_id() != impl_->owner || impl_->closed || impl_->StopRequested() || impl_->preparing || departing.empty())
            return Output::Failure(MakeError(PackageLifecycleErrors::InvalidLifecycle));
        if (impl_->RemovalReserved())
            return Output::Failure(MakeError(PackageLifecycleErrors::RemovalReserved));
        const auto installed = impl_->install.InstalledRecord();
        if (!installed)
            return Output::Failure(MakeError(PackageLifecycleErrors::StaleInstall));
        if (const auto membership = VerifyRemovalMembership(*installed->Graph(), departing); membership.HasError())
            return Output::Failure(membership.ErrorValue());
        const auto retained = RetainedRemovalPackages(departing);
        if (retained.HasError())
            return Output::Failure(retained.ErrorValue());
        if (!retained.Value().empty()) {
            auto error = MakeError(PackageLifecycleErrors::PackageInUse);
            for (const auto &package : retained.Value())
                error.diagnostics.emplace_back(DiagnosticCode{error.code.Value()}, DiagnosticSeverity::Error, package.Value(),
                                               SourceLocation{"packages.activation"}, package.Value());
            return Output::Failure(std::move(error));
        }
        auto state = std::make_shared<PackageRemovalLease::State>();
        state->projectRoot = impl_->install.ProjectRoot();
        state->departing.assign(departing.begin(), departing.end());
        state->install = installed;
        const auto &hosts = impl_->configuration.moduleHosts;
        const auto backend = std::ranges::find_if(hosts, [](const auto &host) {
            return host && host->Supports(Extensions::ExtensionModuleRole::BackendCapability);
        });
        if (backend != hosts.end()) {
            if (const auto *native = dynamic_cast<const NativePackageModuleHost *>(backend->get())) {
                state->nativeImporterOwner = true;
                state->importerBindings = native->ImporterBindings();
            }
        }
        auto lease = std::shared_ptr<const PackageRemovalLease>{new PackageRemovalLease{state}};
        impl_->removal = std::move(state);
        return Output::Success(std::move(lease));
    }

    /** @copydoc PackageLifecycleService::State */
    PackageLifecycleState PackageLifecycleService::State() const {
        return impl_->journal;
    }

    /** @copydoc PackageLifecycleService::FinalizeRetirements */
    void PackageLifecycleService::FinalizeRetirements() {
        if (std::this_thread::get_id() != impl_->owner || impl_->preparing)
            return;
        if (impl_->configuration.moduleRetirements)
            (void)impl_->configuration.moduleRetirements->Drain();
        std::erase_if(impl_->retired, [](const auto &retired) {
            return retired->Finalize();
        });
        if (impl_->closed && impl_->current && impl_->current->Finalize())
            impl_->current.reset();
        impl_->journal.restartRequired = !impl_->retired.empty() || (impl_->closed && static_cast<bool>(impl_->current)) ||
                                         (impl_->configuration.moduleRetirements && impl_->configuration.moduleRetirements->Pending() != 0);
    }

    /** @copydoc PackageLifecycleService::Shutdown */
    void PackageLifecycleService::Shutdown() noexcept {
        impl_->shutdownRequested = true;
        if (impl_->removal)
            impl_->removal->lifetime.RequestCancellation();
        if (impl_->closed || impl_->preparing)
            return;
        impl_->closed = true;
        impl_->active.reset();
        if (impl_->current) {
            impl_->current->Retire();
            if (impl_->current->HasRetirementReservation())
                impl_->configuration.moduleRetirements->Retain(std::move(impl_->current));
        }
        for (auto previous = impl_->retired.rbegin(); previous != impl_->retired.rend(); ++previous)
            (*previous)->Retire();
        impl_->journal.outcome = PackageActivationOutcome::Closed;
        // Native finalization is never forced by callback/worker last-owner release.
        try {
            FinalizeRetirements();
            impl_->journal.restartRequired =
                !impl_->retired.empty() || static_cast<bool>(impl_->current) ||
                (impl_->configuration.moduleRetirements && impl_->configuration.moduleRetirements->Pending() != 0);
        } catch (...) {  // NOSONAR(cpp:S2738) Trusted host callbacks may throw arbitrary types; staged rollback must still run.
            impl_->journal.restartRequired = true;
        }
    }

    /** @copydoc PackageLifecycleService::UsesInstallService */
    bool PackageLifecycleService::UsesInstallService(const PackageInstallService &install) const noexcept {
        return &impl_->install == &install;
    }
}  // namespace Horo::Packages
