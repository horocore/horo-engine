#include "SaveCliHost.h"

#include "Horo/Application/SaveArchiveInspection.h"
#include "Horo/Cli/CliErrors.h"
#include "Horo/Platform/NativeProjectReadFiles.h"

#include <algorithm>
#include <array>
#include <filesystem>

namespace Horo::Application::Internal {
    namespace {
        using namespace Cli;
        using Outcome = Result<CliCommandResult>;

        enum class Action {
            List,
            Inspect,
            Validate,
            Diagnostics
        };

        struct Command final {
            Action action;
            const char *verb;
            const char *summary;
        };

        constexpr std::array Commands{
            Command{Action::List, "list", "List candidate slot UUIDs in a directory of exported save copies."},
            Command{Action::Inspect, "inspect", "Inspect bounded metadata for one exported save copy."},
            Command{Action::Validate, "validate", "Verify framing, archive integrity and chunk hashes for an unsigned save copy."},
            Command{Action::Diagnostics, "diagnostics", "Report aggregate archive diagnostics without slot or account identifiers."},
        };

        /** @brief Produces the same inert contract for discovery and adapter admission. */
        CliCommandDescriptor Describe(const Command &command) {
            CliCommandDescriptor descriptor{.path = {{"save", command.verb}},
                                            .summary = command.summary,
                                            .options = {{.name = "archive-root",
                                                         .summary = "Absolute directory containing external <slot UUID>.horosave copies.",
                                                         .valueKind = CliOptionValueKind::Path,
                                                         .required = true}},
                                            .requiredCapabilities = {{"horo.save.inspect"}},
                                            .output = {.id = std::string{"horo.save."} + command.verb,
                                                       .version = 1,
                                                       .formats =
                                                           CliOutputFormat::Human | CliOutputFormat::Json | CliOutputFormat::JsonLines},
                                            .interactive = CliInteractivePolicy::Forbidden,
                                            .hosts = CliHostAvailability::HoroEngine,
                                            .contractVersion = {1, 0, 0},
                                            .sideEffects = CliSideEffectPolicy::ReadsState,
                                            .cancellation = CliCancellationPolicy::Cooperative,
                                            .timeout = {.defaultMilliseconds = 30000, .maximumMilliseconds = 30000},
                                            .ownerId = "horo.save.cli"};
            if (command.action != Action::List) {
                descriptor.options.push_back(
                    {.name = "generation", .summary = "Require this exact generation UUID.", .valueKind = CliOptionValueKind::String});
                descriptor.options.push_back({.name = "slot",
                                              .summary = "Canonical lowercase slot UUID.",
                                              .valueKind = CliOptionValueKind::String,
                                              .required = true});
            }
            return descriptor;
        }

        /** @brief Requires a single explicitly supplied parser value, excluding descriptor/configuration defaults. */
        template <typename T> const T *Explicit(const CliCommandRequest &request, std::string_view name) {
            const auto option = std::ranges::find(request.options, name, &CliParsedOption::name);
            if (option == request.options.end() || option->values.size() != 1 ||
                option->values.front().source != CliValueSource::Invocation)
                return nullptr;
            return std::get_if<T>(&option->values.front().value);
        }

        /** @brief Typed external selector. The directory is never interpreted as a slot identity. */
        struct Selection final {
            std::filesystem::path root;
            Runtime::SaveGameSlotId slot;
            std::optional<Runtime::SlotGenerationId> generation;
        };

        /** @brief Rejects invalid command values before any directory access. */
        Result<Selection> ParseSelection(const CliCommandRequest &request, const Action action) {
            using Parsed = Result<Selection>;
            const auto *path = Explicit<CliPathValue>(request, "archive-root");
            if (!path || path->value.empty() || path->value.find('\0') != std::string::npos)
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            Selection selection{.root = std::filesystem::path{std::u8string{path->value.begin(), path->value.end()}}};
            if (!selection.root.is_absolute() || selection.root != selection.root.lexically_normal())
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            if (action == Action::List)
                return Parsed::Success(std::move(selection));
            const auto *id = Explicit<std::string>(request, "slot");
            const auto slot = Runtime::SaveGameSlotId::Parse(id ? *id : std::string_view{});
            if (slot.HasError())
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            selection.slot = slot.Value();
            if (std::ranges::find(request.options, "generation", &CliParsedOption::name) != request.options.end()) {
                const auto *expected = Explicit<std::string>(request, "generation");
                const auto version = Runtime::SlotGenerationId::Parse(expected ? *expected : std::string_view{});
                if (version.HasError())
                    return Parsed::Failure(MakeError(CliErrors::ParseFailed));
                selection.generation = version.Value();
            }
            return Parsed::Success(std::move(selection));
        }

        /** @brief Exposes only sorted typed candidate names, never the directory contents or paths. */
        Outcome List(const Platform::IProjectReadFiles &files, const Platform::ProjectReadContext &context) {
            const auto candidates = ListSaveArchiveCopies(files, context);
            if (candidates.HasError())
                return Outcome::Failure(candidates.ErrorValue());
            const auto &slots = candidates.Value();
            CliCommandResult result{.fields = {{"count", static_cast<std::int64_t>(slots.size())}}};
            for (std::size_t i = 0; i < slots.size(); ++i)
                result.fields.push_back({"slot" + std::to_string(i), slots[i].ToString()});
            return Outcome::Success(std::move(result));
        }

        /** @brief Keeps exported diagnostics independent of the selected slot and generation. */
        CliCommandResult Project(const SaveArchiveInspection &copy, const Action action) {
            if (action == Action::Validate)
                return {.fields = {{"chunksVerified", true}, {"generation", copy.generation.ToString()}}};
            CliCommandResult result{.fields = {{"archiveFormatVersion", std::int64_t{copy.archiveVersion.Value()}},
                                               {"saveSchemaVersion", std::int64_t{copy.schemaVersion.Value()}},
                                               {"productCompatibilityVersion", std::int64_t{copy.productVersion.Value()}},
                                               {"participantCount", static_cast<std::int64_t>(copy.participants)},
                                               {"chunkCount", static_cast<std::int64_t>(copy.chunks)},
                                               {"archiveBytes", static_cast<std::int64_t>(copy.archiveBytes)},
                                               {"decodedBytes", static_cast<std::int64_t>(copy.decodedBytes)},
                                               {"signaturePresent", copy.signaturePresent}}};
            if (action == Action::Inspect) {
                result.fields.push_back({"slot", copy.slot.ToString()});
                result.fields.push_back({"generation", copy.generation.ToString()});
            }
            return result;
        }

        /** @brief One-shot read authority for external copies only, without profile discovery or storage mutation. */
        class SaveAdapter final : public ICliCommandAdapter {
        public:
            explicit SaveAdapter(const Command &command) : descriptor_(Describe(command)), action_(command.action) {}

            const CliCommandDescriptor &GetDescriptor() const noexcept override {
                return descriptor_;
            }

            Outcome Execute(const CliCommandRequest &request, CliExecutionContext &execution) override {
                if (execution.IsStopRequested())
                    return Outcome::Failure(MakeError(CliErrors::ExecutionCancelled));
                const auto parsed = ParseSelection(request, action_);
                if (parsed.HasError())
                    return Outcome::Failure(parsed.ErrorValue());
                const auto &selection = parsed.Value();
                Platform::ProjectReadContext context{.projectIdentity = "horo.save.inspection",
                                                     .projectGeneration = 1,
                                                     .cancellation = execution.Cancellation(),
                                                     .deadline = execution.AbsoluteDeadline().value_or(
                                                         std::chrono::steady_clock::time_point::max())};
                auto files = Platform::CreateNativeProjectReadFiles(selection.root, context.projectIdentity, context.projectGeneration);
                if (files.HasError())
                    return Outcome::Failure(files.ErrorValue());
                if (action_ == Action::List)
                    return List(*files.Value(), context);
                const auto depth = action_ == Action::Validate ? SaveInspectionDepth::Chunks : SaveInspectionDepth::Metadata;
                const auto copy = InspectSaveArchiveCopy(*files.Value(), context, selection.slot, selection.generation, depth);
                if (copy.HasError())
                    return Outcome::Failure(copy.ErrorValue());
                return Outcome::Success(Project(copy.Value(), action_));
            }

        private:
            CliCommandDescriptor descriptor_;
            Action action_;
        };
    }  // namespace

    /** @copydoc DescribeSaveCommands */
    std::vector<Cli::CliCommandDescriptor> DescribeSaveCommands() {
        std::vector<Cli::CliCommandDescriptor> descriptors;
        for (const auto &command : Commands)
            descriptors.push_back(Describe(command));
        return descriptors;
    }

    /** @copydoc MakeSaveCommandAdapters */
    std::vector<Cli::CliCommandAdapterRegistration> MakeSaveCommandAdapters() {
        std::vector<Cli::CliCommandAdapterRegistration> registrations;
        for (const auto &command : Commands)
            registrations.push_back({.adapter = std::make_unique<SaveAdapter>(command), .capabilities = {{"horo.save.inspect"}}});
        return registrations;
    }
}  // namespace Horo::Application::Internal
