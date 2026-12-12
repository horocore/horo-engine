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

        constexpr auto MaximumOffset = static_cast<std::int64_t>(Runtime::SaveArchiveReaderLimits{}.maximumEntries - 1);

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
            if (command.action == Action::Inspect) {
                descriptor.options.push_back({.name = "page-size",
                                              .summary = "Inspect up to 32 ordered chunk and participant references.",
                                              .valueKind = CliOptionValueKind::SignedInteger,
                                              .numericRange = {.minimumInteger = 1, .maximumInteger = MaximumSaveInspectionPageSize}});
                descriptor.options.push_back({.name = "archive-hash",
                                              .summary = "Require the verified SHA-256 from the first inspection page.",
                                              .valueKind = CliOptionValueKind::String});
                descriptor.options.push_back({.name = "offset",
                                              .summary = "Continue at this entry with --page-size and --archive-hash.",
                                              .valueKind = CliOptionValueKind::SignedInteger,
                                              .numericRange = {.minimumInteger = 0, .maximumInteger = MaximumOffset}});
                std::ranges::sort(descriptor.options, {}, &CliOptionDescriptor::name);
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
            std::optional<SaveInspectionQuery> page;
        };

        /** @brief Decodes a bounded page and rejects a continuation lacking the previous archive digest. */
        Result<std::optional<SaveInspectionQuery>> ParsePage(const CliCommandRequest &request, const Action action) {
            using Parsed = Result<std::optional<SaveInspectionQuery>>;
            const auto *limit = Explicit<std::int64_t>(request, "page-size");
            const auto *offset = Explicit<std::int64_t>(request, "offset");
            const auto *hash = Explicit<std::string>(request, "archive-hash");
            if (!limit && !offset && !hash)
                return Parsed::Success(std::nullopt);
            if (action != Action::Inspect || !limit || *limit < 1 || *limit > static_cast<std::int64_t>(MaximumSaveInspectionPageSize))
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            if (offset && (*offset < 0 || *offset > MaximumOffset || (*offset && !hash)))
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            SaveInspectionQuery query{.limit = static_cast<std::size_t>(*limit), .offset = offset ? static_cast<std::size_t>(*offset) : 0U};
            if (hash) {
                const auto digest = ParseSha256(*hash);
                if (digest.HasError())
                    return Parsed::Failure(MakeError(CliErrors::ParseFailed));
                query.expectedContent = Runtime::ArchiveContentHash{digest.Value()};
            }
            return Parsed::Success(query);
        }

        /** @brief Rejects invalid command values before any directory access. */
        Result<Selection> ParseSelection(const CliCommandRequest &request, const Action action) {
            using Parsed = Result<Selection>;
            const auto *path = Explicit<CliPathValue>(request, "archive-root");
            if (!path || path->value.empty() || path->value.find('\0') != std::string::npos)
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            Selection selection{.root = std::filesystem::path{std::u8string{path->value.begin(), path->value.end()}}};
            if (!selection.root.is_absolute() || selection.root != selection.root.lexically_normal())
                return Parsed::Failure(MakeError(CliErrors::ParseFailed));
            const auto page = ParsePage(request, action);
            if (page.HasError())
                return Parsed::Failure(page.ErrorValue());
            selection.page = page.Value();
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

        /** @brief Converts the detached page into bounded stable CLI scalars, without participant text or record IDs. */
        void AppendPage(CliCommandResult &result, const SaveInspectionPage &page) {
            auto &fields = result.fields;
            fields.push_back({"archiveHash", FormatSha256(page.content.value)});
            fields.push_back({"pageOffset", static_cast<std::int64_t>(page.offset)});
            fields.push_back({"pageEntryCount", static_cast<std::int64_t>(page.entries.size())});
            fields.push_back({"hasMore", page.nextOffset.has_value()});
            if (page.nextOffset)
                fields.push_back({"nextOffset", static_cast<std::int64_t>(*page.nextOffset)});
            for (std::size_t i = 0; i < page.entries.size(); ++i) {
                const auto &entry = page.entries[i];
                const auto prefix = "entry" + std::to_string(i);
                fields.push_back({prefix + "ParticipantIndex", static_cast<std::int64_t>(entry.participantIndex)});
                fields.push_back({prefix + "ParticipantVersion", std::int64_t{entry.participantVersion.Value()}});
                fields.push_back({prefix + "Required", entry.required});
                fields.push_back({prefix + "RecordIndex", static_cast<std::int64_t>(entry.recordIndex)});
                fields.push_back({prefix + "Codec", static_cast<std::int64_t>(entry.codec)});
                fields.push_back({prefix + "StoredBytes", static_cast<std::int64_t>(entry.storedBytes)});
                fields.push_back({prefix + "DecodedBytes", static_cast<std::int64_t>(entry.decodedBytes)});
            }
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
                if (copy.page)
                    AppendPage(result, *copy.page);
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
                const auto copy =
                    InspectSaveArchiveCopy(*files.Value(), context, selection.slot, selection.generation, depth, selection.page);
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
