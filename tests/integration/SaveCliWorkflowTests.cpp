#include "../unit/runtime/save/SaveArchiveReaderTestHelpers.h"
#include "../unit/runtime/save/SaveFilesystemTestSupport.h"
#include "CliOutputContractFixture.h"
#include "Horo/Application/SaveArchiveInspection.h"
#include "Horo/Platform/ExternalProcess.h"
#include "Horo/Platform/NativeProjectReadFiles.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Application {
    namespace {
        using namespace Runtime::ArchiveReaderTest;

        /** @brief Keeps path arguments in UTF-8 through the shell-free process boundary. */
        std::string Utf8(const std::filesystem::path &path) {
            const auto spelling = path.generic_u8string();
            return {spelling.begin(), spelling.end()};
        }

        /** @brief Hosts a single exported copy and all child process state under an isolated temporary directory. */
        class Workflow final {
        public:
            Workflow() {
                REQUIRE(std::filesystem::create_directory(root_));
            }

            /** @brief Simulates a publisher replacing an external copy between independent observations. */
            void Publish(const ArchiveFixture &fixture) {
                bytes_ = fixture.bytes;
                std::ofstream output{copy_, std::ios::binary};
                output.write(reinterpret_cast<const char *>(bytes_.data()), static_cast<std::streamsize>(bytes_.size()));
                output.close();
                REQUIRE(output.good());
            }

            /** @brief Observes the same bytes via the application-owned inspection authority. */
            Result<SaveArchiveInspection> Inspect(SaveInspectionDepth depth, std::optional<SaveInspectionQuery> query = std::nullopt,
                                                  Runtime::SlotGenerationId expected = Header().slotGeneration) const {
                const Platform::ProjectReadContext context{.projectIdentity = "save.workflow",
                                                           .projectGeneration = 1,
                                                           .deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30}};
                auto files = Platform::CreateNativeProjectReadFiles(root_, context.projectIdentity, context.projectGeneration);
                REQUIRE(files.HasValue());
                return InspectSaveArchiveCopy(*files.Value(), context, Header().slot, expected, depth, query);
            }

            /** @brief Runs the product command, checks the public response contract and confirms read-only access. */
            nlohmann::json Run(const std::string &action, std::vector<std::string> options = {}, int exitCode = 0) {
                std::vector<std::string> args{"save", action, "--archive-root", Utf8(root_), "--non-interactive", "--output=json"};
                if (action != "list")
                    args.insert(args.end(), {"--slot", Header().slot.ToString()});
                args.insert(args.end(), options.begin(), options.end());
                const auto home = Utf8(temporary_.Path());
                std::string output;
                std::string diagnostics;
                bool truncated{};
                const ExternalProcessRequest request{.executable = HORO_TEST_ENGINE_EXECUTABLE,
                                                     .arguments = std::move(args),
                                                     .workingDirectory = temporary_.Path(),
                                                     .environment = {.set = {{"HOME", home},
                                                                             {"USERPROFILE", home},
                                                                             {"LOCALAPPDATA", home},
                                                                             {"APPDATA", home},
                                                                             {"XDG_STATE_HOME", home},
                                                                             {"XDG_DATA_HOME", home},
                                                                             {"XDG_CONFIG_HOME", home},
                                                                             {"TMP", home},
                                                                             {"TEMP", home},
                                                                             {"TMPDIR", home}}},
                                                     .timeout = std::chrono::seconds{30},
                                                     .maximumLineBytes = 65536,
                                                     .onOutput = [&](const ProcessOutputLine &line) {
                    truncated |= line.truncated;
                    (line.stream == ProcessOutputStream::StandardOutput ? output : diagnostics) += line.text + '\n';
                }};
                const auto child = runner_.Run(request, {});
                REQUIRE(child.HasValue());
                REQUIRE(child.Value().reason == ProcessTerminationReason::Exited);
                REQUIRE(child.Value().exitCode == exitCode);
                REQUIRE_FALSE(truncated);
                for (const auto *privateText : {"private-build", "project.future.dlc", "private-copy", "horo.scene.core"}) {
                    CHECK(output.find(privateText) == std::string::npos);
                    CHECK(diagnostics.find(privateText) == std::string::npos);
                }
                std::ifstream input{copy_, std::ios::binary};
                std::vector<std::byte> actual(bytes_.size());
                REQUIRE(input.read(reinterpret_cast<char *>(actual.data()), static_cast<std::streamsize>(actual.size())).good());
                CHECK(input.peek() == std::char_traits<char>::eof());
                CHECK(actual == bytes_);
                auto envelope = nlohmann::json::parse(output);
                Tests::CliContract::ValidateEnvelope(envelope);
                CHECK(envelope.at("command") == "save." + action);
                CHECK(envelope.at("exitCode") == exitCode);
                CHECK(envelope.at("status") == (exitCode == 0 ? "succeeded" : "failed"));
                CHECK(envelope.at("result").is_null() == (exitCode != 0));
                return envelope;
            }

        private:
            Runtime::SaveFilesystemTest::TemporaryDirectory temporary_;
            std::filesystem::path root_{temporary_.Path() / u8"private-copy Kayıt"};
            std::filesystem::path copy_{root_ / (Header().slot.ToString() + ".horosave")};
            std::vector<std::byte> bytes_;
            NativeExternalProcessRunner runner_;
        };
    }  // namespace

    TEST_CASE("Save native commands project the application inspection of one compressed archive", "[save][cli][integration]") {
        Workflow workflow;
        workflow.Publish(MakeArchiveWithUnknown(false, std::byte{1}, "private-build", true));
        const auto admitted = workflow.Inspect(SaveInspectionDepth::Chunks);
        REQUIRE(admitted.HasValue());
        const auto &copy = admitted.Value();
        const auto listed = workflow.Run("list").at("result");
        CHECK(listed.at("count") == 1);
        CHECK(listed.at("slot0") == copy.slot.ToString());
        auto metadata = workflow.Run("inspect").at("result");
        CHECK(metadata.at("slot") == copy.slot.ToString());
        CHECK(metadata.at("generation") == copy.generation.ToString());
        CHECK(metadata.at("decodedBytes") == copy.decodedBytes);
        CHECK(metadata.at("archiveBytes") == copy.archiveBytes);
        CHECK(metadata.at("chunkCount") == copy.chunks);
        CHECK(metadata.at("participantCount") == copy.participants);
        CHECK(metadata.at("archiveFormatVersion") == copy.archiveVersion.Value());
        metadata.erase("slot");
        metadata.erase("generation");
        CHECK(workflow.Run("diagnostics").at("result") == metadata);
        const auto checked = workflow.Run("validate", {"--generation", copy.generation.ToString()}).at("result");
        CHECK(checked.at("chunksVerified") == true);
        CHECK(checked.at("generation") == copy.generation.ToString());
    }

    TEST_CASE("Save native validation rejects a stale generation without invalidating the current copy", "[save][cli][integration]") {
        Workflow workflow;
        workflow.Publish(MakeArchive("private-build"));
        const auto stale = Id<SlotGenerationId>(9);
        const auto application = workflow.Inspect(SaveInspectionDepth::Chunks, std::nullopt, stale);
        REQUIRE(application.HasError());
        REQUIRE(application.ErrorValue().code.Value() == SaveErrors::SlotGenerationConflict.code.Value());
        const auto rejected = workflow.Run("validate", {"--generation", stale.ToString()}, 3);
        CHECK(rejected.at("error").at("code") == application.ErrorValue().code.Value());
        const auto current = Header().slotGeneration.ToString();
        CHECK(workflow.Run("validate", {"--generation", current}).at("result").at("generation") == current);
    }

    TEST_CASE("Save native continuation rejects replacement bytes even when slot and generation are reused", "[save][cli][integration]") {
        Workflow workflow;
        workflow.Publish(MakeArchiveWithUnknown(false, std::byte{1}, "private-build"));
        const auto first = workflow.Inspect(SaveInspectionDepth::Metadata, SaveInspectionQuery{.limit = 1});
        REQUIRE(first.HasValue());
        REQUIRE(first.Value().page.has_value());
        const auto &page = *first.Value().page;
        REQUIRE(page.nextOffset.has_value());
        const auto initial = workflow.Run("inspect", {"--page-size", "1"}).at("result");
        CHECK(initial.at("nextOffset") == *page.nextOffset);
        const std::vector<std::string> next{"--page-size",    "1",
                                            "--offset",       std::to_string(*page.nextOffset),
                                            "--archive-hash", initial.at("archiveHash").get<std::string>()};
        CHECK(workflow.Run("inspect", next).at("result").at("hasMore") == false);
        SECTION("replacement retains the same directory size") {
            workflow.Publish(MakeArchiveWithUnknown(false, std::byte{2}, "private-build"));
        }
        SECTION("replacement is shorter than the previous continuation") {
            workflow.Publish(MakeArchive("private-build"));
        }
        const auto stale = workflow.Inspect(SaveInspectionDepth::Metadata,
                                            SaveInspectionQuery{.limit = 1, .offset = *page.nextOffset, .expectedContent = page.content});
        REQUIRE(stale.HasError());
        REQUIRE(stale.ErrorValue().code.Value() == SaveErrors::SlotGenerationConflict.code.Value());
        CHECK(workflow.Run("inspect", next, 3).at("error").at("code") == stale.ErrorValue().code.Value());
        const auto reopened = workflow.Run("inspect", {"--page-size", "1"}).at("result");
        CHECK(reopened.at("generation") == initial.at("generation"));
        CHECK(reopened.at("archiveHash") != initial.at("archiveHash"));
        const auto invalid =
            workflow.Run("inspect", {"--page-size", "1", "--offset", "2", "--archive-hash", reopened.at("archiveHash").get<std::string>()},
                         3);
        CHECK(invalid.at("error").at("code") == SaveErrors::StorageOperationInvalid.code.Value());
    }

    TEST_CASE("Save native validation preserves invalid evidence and reopens a restored copy", "[save][cli][integration]") {
        Workflow workflow;
        const auto good = MakeArchive("private-build");
        auto damaged = good;
        int exitCode = 3;
        SECTION("interrupted publication") {
            damaged.bytes.resize(damaged.bytes.size() / 2);
        }
        SECTION("unsupported archive version") {
            PutLittleEndian(damaged.bytes, 8, std::uint32_t{99});
            exitCode = 4;
        }
        SECTION("corrupted content") {
            damaged.bytes.back() ^= std::byte{1};
        }
        SECTION("corrupted decoded chunk under a valid archive digest") {
            damaged.bytes[damaged.chunkEntryOffset + 164] ^= std::byte{1};
            Rehash(damaged);
        }
        workflow.Publish(damaged);
        const auto rejected = workflow.Inspect(SaveInspectionDepth::Chunks);
        REQUIRE(rejected.HasError());
        CHECK(workflow.Run("validate", {}, exitCode).at("error").at("code") == rejected.ErrorValue().code.Value());
        workflow.Publish(good);
        REQUIRE(workflow.Inspect(SaveInspectionDepth::Chunks).HasValue());
        CHECK(workflow.Run("validate").at("result").at("chunksVerified") == true);
    }
}  // namespace Horo::Application
