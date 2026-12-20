#include "NetworkConsoleInspection.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace Horo::Application::Internal {
    namespace {
        /** @brief Bounded ASCII output over closed enums and scalar counts; no history records or payload bytes are formatted. */
        class StatusText final {
        public:
            /** @brief Reserves only bounded explicit-command output storage. */
            explicit StatusText(const std::size_t limit) : limit_(limit) {
                text_.reserve(std::min(limit, std::size_t{512}));
            }

            /** @brief Appends finite safe text without exceeding the existing command byte budget. */
            void Append(const std::string_view value) {
                text_.append(value.substr(0, limit_ - text_.size()));
            }

            /** @brief Formats one unsigned public identity/count, independently of locale. */
            void Number(const std::uint64_t value) {
                std::array<char, 32> buffer;
                const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
                if (result.ec == std::errc{})
                    Append({buffer.data(), static_cast<std::size_t>(result.ptr - buffer.data())});
            }

            /** @brief Transfers the bounded owned presentation value. @return Safe command output. */
            [[nodiscard]] Debug::DebugCommandOutput Take() {
                return {std::move(text_)};
            }

        private:
            std::size_t limit_;
            std::string text_;
        };

        /** @brief Check the bounded count fields consumed by the status and overlay adapters. */
        bool ValidCounts(const Network::NetworkDebuggerSnapshot &s) {
            return s.connections.size <= s.connections.records.size() && s.replication.size <= s.replication.records.size() &&
                   s.rpc.size <= s.rpc.records.size() && s.prediction.size <= s.prediction.records.size() &&
                   s.interest.size <= s.interest.records.size() && s.capture.size <= s.capture.records.size();
        }

        /** @brief A detached producer has either no source yet or the complete last retired generation. */
        bool Valid(const NetworkDebuggerProjection &projection) {
            const auto &s = projection.snapshot;
            if (s.provider > Network::NetworkDiagnosticProvider::Other || !ValidCounts(s))
                return false;
            const bool stamped = s.source.Valid() && s.revision != 0;
            if (!s.attached)
                return projection.state == NetworkDebuggerState::Detached && (stamped || s.source == Network::NetworkDiagnosticSource{});
            if (!stamped)
                return false;
            if (!s.enabled)
                return projection.state == NetworkDebuggerState::Disabled;
            if (projection.state == NetworkDebuggerState::Live)
                return s.publishedNanoseconds != 0 && !s.metrics.closed;
            return projection.state == NetworkDebuggerState::Stale;
        }

        /** @brief Both binding and execution require the exact audited local inspection policy. */
        bool IsStatusDescriptor(const Debug::DebugCommandDescriptor &actual) {
            const auto expected = NetworkConsoleStatusDescriptor();
            return actual.name == expected.name && actual.permissions == expected.permissions &&
                   actual.threadPolicy == expected.threadPolicy && actual.availability == expected.availability &&
                   actual.arguments.empty() && actual.flags == expected.flags;
        }

        /** @brief Revalidate a retained command against its original local policy before accessing a capability. */
        struct CommandAccess final {
            std::shared_ptr<const Debug::CommandRegistry> registry;
            Debug::DebugCommandId id;
            bool (*matches)(const Debug::DebugCommandDescriptor &);
            std::thread::id owner{std::this_thread::get_id()};

            /** @brief Require the owner lane, a live operation and the exact authorized descriptor. */
            Result<void> Check(const Debug::DebugCommandContext &context, const CancellationToken &cancellation) const {
                if (std::this_thread::get_id() != owner)
                    return Result<void>::Failure(Debug::MakeCommandError(Debug::CommandError::WrongThread));
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(JobCancelled().ErrorValue());
                const auto resolved = registry->Resolve(id, context);
                if (resolved.HasError())
                    return Result<void>::Failure(resolved.ErrorValue());
                if (!matches(resolved.Value()))
                    return Result<void>::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
                return Result<void>::Success();
            }
        };

        /** @brief Retain the immutable command authority and query capability through owner-thread dispatch. */
        class StatusCommand final : public Debug::ICommandHandler {
        public:
            StatusCommand(std::shared_ptr<const Debug::CommandRegistry> registry, std::shared_ptr<const INetworkDebuggerQuery> query)
                : access_{std::move(registry), NetworkConsoleStatusId, IsStatusDescriptor}, query_(std::move(query)) {}

            /** @copydoc Debug::ICommandHandler::Execute */
            Result<Debug::DebugCommandOutput> Execute(const Debug::DebugCommandContext &context, std::span<const Debug::ArgumentValue> args,
                                                      const CancellationToken &cancellation, const JobExecutionContext *) override {
                using Output = Result<Debug::DebugCommandOutput>;
                if (const auto allowed = access_.Check(context, cancellation); allowed.HasError())
                    return Output::Failure(allowed.ErrorValue());
                if (!args.empty())
                    return Output::Failure(Debug::MakeCommandError(Debug::CommandError::Usage));

                // A query may synchronously cancel the operation or retire the last binding.
                const auto registry = access_.registry;
                const auto query = query_;
                const auto token = cancellation;
                const auto limit = registry->Limits().outputBytes;
                const auto projection = ReadNetworkConsoleInspection(*query);
                if (token.IsCancellationRequested())
                    return Output::Failure(JobCancelled().ErrorValue());
                if (projection.HasError())
                    return Output::Failure(projection.ErrorValue());
                static constexpr std::array<std::string_view, 4> states{"detached", "disabled", "stale", "live"};
                static constexpr std::array<std::string_view, 4> providers{"unavailable", "deterministic", "native", "other"};
                const auto &s = projection.Value().snapshot;
                StatusText text(limit);
                text.Append("network diagnostics state=");
                text.Append(states[static_cast<std::size_t>(projection.Value().state)]);
                text.Append(" provider=");
                text.Append(providers[static_cast<std::size_t>(s.provider)]);
                text.Append(" revision=");
                text.Number(s.revision);
                text.Append(" process=");
                text.Number(s.source.process);
                text.Append(" session=");
                text.Number(s.source.session);
                text.Append(" scene=");
                text.Number(s.source.scene);
                text.Append(" generation=");
                text.Number(s.source.sceneGeneration);
                text.Append(" connections=");
                text.Number(s.connections.size);
                text.Append(" replication=");
                text.Number(s.replication.size);
                text.Append(" rpc=");
                text.Number(s.rpc.size);
                text.Append(" prediction=");
                text.Number(s.prediction.size);
                text.Append(" interest=");
                text.Number(s.interest.size);
                text.Append(" capture=");
                text.Number(s.capture.size);
                text.Append(" capture_dropped=");
                text.Number(s.capture.dropped);
                text.Append(" capture_paused=");
                text.Number(s.capturePaused ? 1 : 0);
                return Result<Debug::DebugCommandOutput>::Success(text.Take());
            }

        private:
            CommandAccess access_;
            std::shared_ptr<const INetworkDebuggerQuery> query_;
        };

        constexpr std::array<std::string_view, 5> Actions{"clear", "congested", "blackout", "lag_spike", "pause_traffic"};
        static_assert(Actions.size() == static_cast<std::size_t>(NetworkPreviewAction::Count));

        /** @brief Reject substituted owner, availability, audit or argument policies before binding any mutation. */
        bool IsPreviewDescriptor(const Debug::DebugCommandDescriptor &actual) {
            const auto canonical = NetworkConsolePreviewDescriptor();
            return actual.name == canonical.name && actual.permissions == canonical.permissions &&
                   actual.threadPolicy == canonical.threadPolicy && actual.availability == canonical.availability &&
                   actual.flags == canonical.flags &&
                   std::ranges::equal(actual.arguments, canonical.arguments, [](const auto &left, const auto &right) {
                return left.name == right.name && left.type == right.type && left.required == right.required &&
                       left.option == right.option && left.sensitive == right.sensitive && left.minimum == right.minimum &&
                       left.maximum == right.maximum && std::ranges::equal(left.enumeration, right.enumeration);
            });
        }

        /** @brief Forward only validated typed arguments to a selected host capability, never to a transport. */
        class PreviewCommand final : public Debug::ICommandHandler {
        public:
            /** @brief Retain the selected owner until command retirement. */
            PreviewCommand(std::shared_ptr<const Debug::CommandRegistry> registry, std::shared_ptr<INetworkPreviewControl> control)
                : access_{std::move(registry), NetworkConsolePreviewId, IsPreviewDescriptor}, control_(std::move(control)) {}

            /** @copydoc Debug::ICommandHandler::Execute */
            Result<Debug::DebugCommandOutput> Execute(const Debug::DebugCommandContext &context, std::span<const Debug::ArgumentValue> args,
                                                      const CancellationToken &cancellation, const JobExecutionContext *) override {
                using Output = Result<Debug::DebugCommandOutput>;
                if (const auto allowed = access_.Check(context, cancellation); allowed.HasError())
                    return Output::Failure(allowed.ErrorValue());
                std::array<std::uint64_t, 5> stamp{};
                if (args.size() != stamp.size() + 1)
                    return Output::Failure(Debug::MakeCommandError(Debug::CommandError::Usage));
                for (std::size_t i = 0; i < stamp.size(); ++i) {
                    const auto *number = std::get_if<std::int64_t>(&args[i]);
                    if (!number || *number <= 0)
                        return Output::Failure(Debug::MakeCommandError(Debug::CommandError::Usage));
                    stamp[i] = static_cast<std::uint64_t>(*number);
                }
                const auto *action = std::get_if<std::string>(&args.back());
                const auto found = action ? std::ranges::find(Actions, *action) : Actions.end();
                if (found == Actions.end())
                    return Output::Failure(Debug::MakeCommandError(Debug::CommandError::Usage));
                // Submission may synchronously retire the binding.
                const auto control = control_;
                if (!control->Submit({stamp[0], stamp[1], stamp[2], stamp[3]}, stamp[4],
                                     static_cast<NetworkPreviewAction>(found - Actions.begin())))
                    return Output::Failure(Debug::MakeCommandError(Debug::CommandError::PermissionDenied));
                return Output::Success({"queued"});
            }

        private:
            CommandAccess access_;
            std::shared_ptr<INetworkPreviewControl> control_;
        };
    }  // namespace

    /** @copydoc ReadNetworkConsoleInspection */
    Result<NetworkDebuggerProjection> ReadNetworkConsoleInspection(const INetworkDebuggerQuery &query) {
        try {
            auto projection = query.Query();
            if (!Valid(projection))
                return Result<NetworkDebuggerProjection>::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
            return Result<NetworkDebuggerProjection>::Success(std::move(projection));
        } catch (...) {
            return Result<NetworkDebuggerProjection>::Failure(Debug::MakeCommandError(Debug::CommandError::HandlerFailed));
        }
    }

    /** @copydoc NetworkConsoleStatusDescriptor */
    Debug::DebugCommandDescriptor NetworkConsoleStatusDescriptor() noexcept {
        return {NetworkConsoleStatusId,
                "net.debug_status",
                "Inspect bounded network diagnostic provenance",
                "net.debug_status",
                {},
                Debug::CommandPermission::Developer,
                Debug::CommandThreadPolicy::OwnerThreadNextFrame,
                Debug::CommandAvailability::NonShipping,
                Debug::CommandFlags::AuditLogged};
    }

    /** @copydoc BindNetworkConsoleInspection */
    Result<std::vector<Debug::CommandBinding>> BindNetworkConsoleInspection(std::shared_ptr<const Debug::CommandRegistry> registry,
                                                                            std::shared_ptr<const INetworkDebuggerQuery> query) {
        if (!registry)
            return Result<std::vector<Debug::CommandBinding>>::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
        const auto resolved = registry->Resolve(NetworkConsoleStatusId, {15, true, true});
        if (resolved.HasError())
            return Result<std::vector<Debug::CommandBinding>>::Success({});
        if (!IsStatusDescriptor(resolved.Value()))
            return Result<std::vector<Debug::CommandBinding>>::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
        if (!query)
            return Result<std::vector<Debug::CommandBinding>>::Failure(Debug::MakeCommandError(Debug::CommandError::MissingCapability));
        std::vector<Debug::CommandBinding> bindings;
        bindings.push_back({NetworkConsoleStatusId, std::make_shared<StatusCommand>(std::move(registry), std::move(query))});
        return Result<std::vector<Debug::CommandBinding>>::Success(std::move(bindings));
    }

    /** @copydoc NetworkConsolePreviewDescriptor */
    Debug::DebugCommandDescriptor NetworkConsolePreviewDescriptor() noexcept {
        using enum Debug::DebugArgumentType;
        static constexpr Debug::DebugArgumentDescriptor
            args[]{{"process", "Process generation", Int64, true, {}, false, false, {}, 1, {}},
                   {"session", "Diagnostic session", Int64, true, {}, false, false, {}, 1, {}},
                   {"scene", "Scene identity", Int64, true, {}, false, false, {}, 1, {}},
                   {"generation", "Scene activation generation", Int64, true, {}, false, false, {}, 1, {}},
                   {"revision", "Diagnostic revision", Int64, true, {}, false, false, {}, 1, {}},
                   {"preset", "Simulation preset", Enum, true, {}, false, false, Actions, {}, {}}};
        return {NetworkConsolePreviewId,
                "net.preview_link",
                "Queue a local simulated link preset",
                "net.preview_link <process> <session> <scene> <generation> <revision> <preset>",
                args,
                Debug::CommandPermission::Developer,
                Debug::CommandThreadPolicy::OwnerThreadNextFrame,
                Debug::CommandAvailability::DevelopmentOnly,
                Debug::CommandFlags::AuditLogged};
    }

    /** @copydoc BindNetworkConsolePreview */
    Result<std::vector<Debug::CommandBinding>> BindNetworkConsolePreview(std::shared_ptr<const Debug::CommandRegistry> registry,
                                                                         std::shared_ptr<INetworkPreviewControl> control) {
        using Bindings = Result<std::vector<Debug::CommandBinding>>;
        if (!registry)
            return Bindings::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
        const auto descriptor = registry->Resolve(NetworkConsolePreviewId, {15, true, true});
        if (descriptor.HasError())
            return Bindings::Success({});
        if (!IsPreviewDescriptor(descriptor.Value()))
            return Bindings::Failure(Debug::MakeCommandError(Debug::CommandError::InvalidDescriptor));
        if (!control)
            return Bindings::Failure(Debug::MakeCommandError(Debug::CommandError::MissingCapability));
        std::vector<Debug::CommandBinding> bindings;
        bindings.push_back({NetworkConsolePreviewId, std::make_shared<PreviewCommand>(std::move(registry), std::move(control))});
        return Bindings::Success(std::move(bindings));
    }
}  // namespace Horo::Application::Internal
