#include "../runtime/save/SaveArchiveReaderTestHelpers.h"
#include "../runtime/save/SaveFilesystemTestSupport.h"
#include "CliHostErrorTranslation.h"
#include "Horo/Application/SaveArchiveInspection.h"
#include "Horo/Cli/CliErrors.h"
#include "Horo/Platform/ProjectReadFiles.h"
#include "SaveCliHost.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <fstream>

namespace Horo::Application::Internal {
    namespace {
        using namespace Cli;
        using namespace Runtime::ArchiveReaderTest;

        /** @brief Exercises real descriptor admission, typed dispatch and contained reads in a unique directory. */
        class SaveCliFixture final {
        public:
            Runtime::SaveFilesystemTest::TemporaryDirectory temporary;
            std::filesystem::path root{temporary.Path() / u8"Kaydet Dünyası"};
            std::string slot{Header().slot.ToString()};

            SaveCliFixture() {
                REQUIRE(std::filesystem::create_directory(root));
            }

            void Write(const ArchiveFixture &fixture) const {
                std::ofstream file(root / (slot + ".horosave"), std::ios::binary);
                file.write(reinterpret_cast<const char *>(fixture.bytes.data()), static_cast<std::streamsize>(fixture.bytes.size()));
                file.close();
                REQUIRE(file.good());
            }

            CliTerminalResult Run(std::string action, std::string id = {}, std::string generation = {}, CancellationToken stop = {},
                                  std::vector<CliParsedOption> options = {}) const {
                const auto descriptors = DescribeSaveCommands();
                const std::vector<CliCapabilityId> grants{{"horo.save.inspect"}};
                auto registry = CliCommandRegistry::Create(descriptors, {.activeHost = CliHostKind::HoroEngine,
                                                                         .supportedContractVersion = {1, 0, 0},
                                                                         .grantedCapabilities = grants});
                REQUIRE(registry.HasValue());
                auto dispatcher = CliDispatcher::Create(std::move(registry).Value(), MakeSaveCommandAdapters(),
                                                        {.activeHost = CliHostKind::HoroEngine,
                                                         .maximumSideEffects = CliSideEffectPolicy::ReadsState,
                                                         .grantedCapabilities = grants});
                REQUIRE(dispatcher.HasValue());
                ConfigurationSchema schema;
                REQUIRE(schema.Seal().HasValue());
                auto configuration = ConfigurationResolver::Resolve(schema, {}, 1);
                REQUIRE(configuration.HasValue());
                const auto spelling = root.generic_u8string();
                CliCommandRequest request{.command = {{"save", std::move(action)}},
                                          .options = {
                                              {.name = "archive-root",
                                               .values = {{.value = CliPathValue{std::string{spelling.begin(), spelling.end()}}}}}}};
                if (!id.empty())
                    request.options.push_back({.name = "slot", .values = {{.value = std::move(id)}}});
                if (!generation.empty())
                    request.options.push_back({.name = "generation", .values = {{.value = std::move(generation)}}});
                for (auto &option : options)
                    request.options.push_back(std::move(option));
                return std::move(dispatcher)
                    .Value()
                    .Dispatch(request, {.invocation = {1}, .configuration = &configuration.Value(), .cancellation = stop});
            }
        };

        CliResultValue Field(const CliTerminalResult &result, std::string_view key) {
            REQUIRE(result.Outcome().HasValue());
            const auto &fields = result.Outcome().Value().fields;
            const auto found = std::ranges::find(fields, key, &CliResultField::name);
            REQUIRE(found != fields.end());
            return found->value;
        }

        void CheckExit(const CliTerminalResult &result, Hosts::ExitCategory category) {
            REQUIRE(result.Outcome().HasError());
            const auto translator = MakeCliHostErrorTranslator();
            REQUIRE(translator.has_value());
            const auto translated = translator->Translate(result.Outcome().ErrorValue());
            REQUIRE(translated.has_value());
            CHECK(translated->Category() == category);
        }

        TEST_CASE("Save CLI lists opaque external candidates and withholds private archive metadata", "[save-cli]") {
            SaveCliFixture fixture;
            fixture.Write(MakeArchive("private-build"));
            const auto other = Id<SaveGameSlotId>(42).ToString();
            std::ofstream(fixture.root / (other + ".horosave"));
            std::ofstream(fixture.root / "not-a-slot.horosave");
            const auto list = fixture.Run("list");
            CHECK(std::get<std::int64_t>(Field(list, "count")) == 2);
            CHECK(std::get<std::string>(Field(list, "slot0")) == fixture.slot);
            CHECK(std::get<std::string>(Field(list, "slot1")) == other);
            const auto inspection = fixture.Run("inspect", fixture.slot);
            CHECK(std::get<std::string>(Field(inspection, "generation")) == Header().slotGeneration.ToString());
            CHECK(std::get<std::int64_t>(Field(inspection, "saveSchemaVersion")) == 1);
            for (const auto &field : inspection.Outcome().Value().fields)
                if (const auto *value = std::get_if<std::string>(&field.value))
                    CHECK((*value == fixture.slot || *value == Header().slotGeneration.ToString()));
            const auto diagnostics = fixture.Run("diagnostics", fixture.slot);
            CHECK(std::get<std::int64_t>(Field(diagnostics, "decodedBytes")) == 4);
            CHECK(std::ranges::none_of(diagnostics.Outcome().Value().fields, [](const auto &field) {
                return std::holds_alternative<std::string>(field.value);
            }));
            CHECK(std::get<bool>(Field(fixture.Run("validate", fixture.slot, Header().slotGeneration.ToString()), "chunksVerified")));
        }

        TEST_CASE("Save CLI fails closed on identity mismatches, cancellation and redirects", "[save-cli]") {
            SaveCliFixture fixture;
            fixture.Write(MakeArchive());
            CheckExit(fixture.Run("inspect", "../x"), Hosts::ExitCategory::Usage);
            CheckExit(fixture.Run("inspect", fixture.slot, "path"), Hosts::ExitCategory::Usage);
            CheckExit(fixture.Run("inspect", fixture.slot, Id<SlotGenerationId>(9).ToString()), Hosts::ExitCategory::Validation);
            const auto other = Id<SaveGameSlotId>(42).ToString();
            const auto copy = fixture.root / (other + ".horosave");
            const auto source = fixture.root / (fixture.slot + ".horosave");
            std::filesystem::copy_file(source, copy);
            CheckExit(fixture.Run("validate", other), Hosts::ExitCategory::Validation);
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            CheckExit(fixture.Run("list", {}, {}, cancelled.Token()), Hosts::ExitCategory::Cancelled);
            const auto redirect = Id<SaveGameSlotId>(90).ToString();
            std::error_code error;
            std::filesystem::create_symlink(source, fixture.root / (redirect + ".horosave"), error);
            if (!error)
                CheckExit(fixture.Run("inspect", redirect), Hosts::ExitCategory::Permission);
        }

        TEST_CASE("Save CLI distinguishes missing bytes, corrupt archives and incompatible framing", "[save-cli]") {
            SaveCliFixture fixture;
            CheckExit(fixture.Run("inspect", fixture.slot), Hosts::ExitCategory::Operation);
            auto copy = MakeArchive();
            copy.bytes.back() ^= std::byte{1};
            fixture.Write(copy);
            CheckExit(fixture.Run("inspect", fixture.slot), Hosts::ExitCategory::Validation);
            copy = MakeArchive();
            PutLittleEndian(copy.bytes, 8, std::uint32_t{99});
            fixture.Write(copy);
            CheckExit(fixture.Run("validate", fixture.slot), Hosts::ExitCategory::Capability);
            copy = MakeArchive();
            copy.bytes[copy.chunkEntryOffset + 164] ^= std::byte{1};
            Rehash(copy);
            fixture.Write(copy);
            CheckExit(fixture.Run("validate", fixture.slot), Hosts::ExitCategory::Validation);
        }

        TEST_CASE("Save CLI verifies compressed chunks and refuses over-budget results", "[save-cli]") {
            SaveCliFixture fixture;
            const std::array<std::byte, 256> canonical{};
            fixture.Write(MakeCompressedArchive(canonical));
            CHECK(std::get<bool>(Field(fixture.Run("validate", fixture.slot), "chunksVerified")));
            CHECK(std::get<std::int64_t>(Field(fixture.Run("diagnostics", fixture.slot), "decodedBytes")) == 256);
            const auto path = fixture.root / (fixture.slot + ".horosave");
            std::filesystem::resize_file(path, (16ULL << 20U) + 1);
            CheckExit(fixture.Run("inspect", fixture.slot), Hosts::ExitCategory::Operation);
            CHECK(std::filesystem::file_size(path) == (16ULL << 20U) + 1);
            for (std::size_t index = 2; index <= 129; ++index) {
                const auto name = Id<SaveGameSlotId>(static_cast<std::uint8_t>(index)).ToString();
                std::ofstream(fixture.root / (name + ".horosave"));
            }
            CheckExit(fixture.Run("list"), Hosts::ExitCategory::Validation);
        }

        TEST_CASE("Save inspection pages bind manifest references to the exact archive content", "[save-cli][save-inspection]") {
            SaveCliFixture fixture;
            fixture.Write(MakeArchiveWithUnknown(false, std::byte{1}, "private-build"));
            const CliParsedOption size{.name = "page-size", .values = {{.value = std::int64_t{1}}}};
            const auto first = fixture.Run("inspect", fixture.slot, {}, {}, {size});
            CHECK(std::get<std::int64_t>(Field(first, "pageEntryCount")) == 1);
            CHECK(std::get<std::int64_t>(Field(first, "entry0ParticipantIndex")) == 0);
            CHECK(std::get<std::int64_t>(Field(first, "entry0ParticipantVersion")) == 1);
            CHECK(std::get<bool>(Field(first, "entry0Required")));
            CHECK(std::get<std::int64_t>(Field(first, "entry0RecordIndex")) == 0);
            CHECK(std::get<std::int64_t>(Field(first, "entry0StoredBytes")) == 4);
            const auto digest = std::get<std::string>(Field(first, "archiveHash"));
            REQUIRE(ParseSha256(digest).HasValue());
            const CliParsedOption fence{.name = "archive-hash", .values = {{.value = digest}}};
            const CliParsedOption offset{.name = "offset", .values = {{.value = std::get<std::int64_t>(Field(first, "nextOffset"))}}};
            const auto second = fixture.Run("inspect", fixture.slot, {}, {}, {size, offset, fence});
            CHECK(std::get<std::int64_t>(Field(second, "entry0ParticipantIndex")) == 1);
            CHECK(std::get<std::int64_t>(Field(second, "entry0ParticipantVersion")) == 9);
            CHECK_FALSE(std::get<bool>(Field(second, "entry0Required")));
            CHECK(std::get<std::int64_t>(Field(second, "entry0RecordIndex")) == 0);
            CHECK(std::get<std::int64_t>(Field(second, "entry0DecodedBytes")) == 3);
            CHECK_FALSE(std::get<bool>(Field(second, "hasMore")));
            for (const auto &field : second.Outcome().Value().fields)
                if (const auto *value = std::get_if<std::string>(&field.value))
                    CHECK((*value == fixture.slot || *value == Header().slotGeneration.ToString() || *value == digest));
            CheckExit(fixture.Run("inspect", fixture.slot, {}, {}, {size, offset}), Hosts::ExitCategory::Usage);
            CheckExit(fixture.Run("inspect", fixture.slot, {}, {},
                                  {size, fence, {.name = "offset", .values = {{.value = std::int64_t{2}}}}}),
                      Hosts::ExitCategory::Validation);
            fixture.Write(MakeArchiveWithUnknown(false, std::byte{2}, "private-build"));
            CheckExit(fixture.Run("inspect", fixture.slot, {}, {}, {size, offset, fence}), Hosts::ExitCategory::Validation);
        }

        TEST_CASE("Large admitted archives page without any chunk read work", "[save-cli][save-inspection]") {
            auto manifest = Manifest();
            auto &owner = manifest.participants.front();
            owner.chunks.clear();
            const std::vector<std::byte> bytes(64U << 10U, std::byte{42});
            const auto digest = ComputeSha256(bytes);
            std::vector<PreservedSaveChunk> chunks;
            for (std::size_t n = 1; n <= 129; ++n) {
                const auto record = Id<SaveRecordId>(static_cast<std::uint8_t>(n));
                owner.chunks.push_back(record);
                chunks.push_back({.entry = {.record = record,
                                            .owner = owner.participant,
                                            .storedByteLength = bytes.size(),
                                            .decodedByteLength = bytes.size(),
                                            .decodedHash = digest},
                                  .storedBytes = bytes});
            }
            const auto written = SaveArchiveContainerWriter::Write(Header(), manifest, chunks, V<ArchiveFormatVersion>(1));
            REQUIRE(written.HasValue());
            const auto source = written.Value().Bytes();
            const auto initial = ComputeSha256(source);
            SaveArchiveReaderLimits limits;
            limits.maximumReadWorkBytes = 3 * source.size();
            const auto archive = SaveArchiveReader{limits}.Read(source);
            REQUIRE(archive.HasValue());
            SaveInspectionQuery query{.limit = MaximumSaveInspectionPageSize};
            std::size_t observed{};
            for (std::size_t pageIndex = 0; pageIndex < 5; ++pageIndex) {
                const auto page = InspectSaveArchivePage(archive.Value(), query);
                REQUIRE(page.HasValue());
                CHECK(page.Value().offset == observed);
                CHECK(page.Value().entries.size() == (pageIndex == 4 ? 1 : MaximumSaveInspectionPageSize));
                for (const auto &row : page.Value().entries) {
                    CHECK(row.participantIndex == 0);
                    CHECK(row.recordIndex == observed);
                    ++observed;
                }
                CHECK(page.Value().nextOffset.has_value() == (pageIndex < 4));
                if (!page.Value().nextOffset)
                    break;
                query.offset = *page.Value().nextOffset;
                query.expectedContent = page.Value().content;
            }
            CHECK(observed == chunks.size());
            CHECK(archive.Value().SelectChunk(owner.chunks.front()).HasError());
            CHECK(ComputeSha256(source) == initial);
        }

        TEST_CASE("Save inspection respects page bounds and never claims decoded validation", "[save-cli][save-inspection]") {
            SaveCliFixture fixture;
            auto archive = MakeArchive();
            archive.bytes[archive.chunkEntryOffset + 164] ^= std::byte{1};
            Rehash(archive);
            fixture.Write(archive);
            const CliParsedOption size{.name = "page-size", .values = {{.value = std::int64_t{32}}}};
            const auto inspected = fixture.Run("inspect", fixture.slot, {}, {}, {size});
            CHECK(std::get<std::int64_t>(Field(inspected, "pageEntryCount")) == 1);
            CheckExit(fixture.Run("validate", fixture.slot), Hosts::ExitCategory::Validation);
            for (const auto limit : {0, 33, -1})
                CheckExit(fixture.Run("inspect", fixture.slot, {}, {}, {{.name = "page-size", .values = {{.value = std::int64_t{limit}}}}}),
                          Hosts::ExitCategory::Usage);
            archive.bytes.back() ^= std::byte{1};
            fixture.Write(archive);
            CheckExit(fixture.Run("inspect", fixture.slot, {}, {}, {size}), Hosts::ExitCategory::Validation);
        }

        TEST_CASE("Save CLI has no mutation or live namespace authority", "[save-cli]") {
            const auto commands = DescribeSaveCommands();
            REQUIRE(commands.size() == 4);
            for (const auto &command : commands) {
                CHECK(command.sideEffects == CliSideEffectPolicy::ReadsState);
                CHECK(command.interactive == CliInteractivePolicy::Forbidden);
                CHECK(command.requiredCapabilities == std::vector<CliCapabilityId>{{"horo.save.inspect"}});
            }
            CHECK(CliCommandRegistry::Create(commands, {.activeHost = CliHostKind::HoroEngine, .supportedContractVersion = {1, 0, 0}})
                      .HasError());
        }
    }  // namespace
}  // namespace Horo::Application::Internal
