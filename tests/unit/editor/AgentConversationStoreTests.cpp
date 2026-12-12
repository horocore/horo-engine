#include "AgentConversationStore.h"
#include "AgentHistoryReview.h"
#include "AgentHistorySession.h"
#include "Horo/Foundation/JobSystem.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <future>
#include <iterator>
#include <thread>

namespace Horo::Agent {
    namespace {
        using Availability = AgentHistoryAvailability;
        using MessageState = AgentHistoryMessageState;

        /** @brief Classifies the controlled test vocabulary and models a host-owned redaction callback. */
        AgentHistoryTextDecision HistoryFilter(AgentHistoryTextKind, const std::string_view visible) {
            if (visible == "redactor exception fixture")
                throw std::runtime_error{"filter failure with private input"};
            if (visible == "credential fixture")
                return {Security::AgentDataClass::Credential, std::string{visible}};
            if (visible == "raw sensor fixture")
                return {Security::AgentDataClass::RawSensorData, std::string{visible}};
            if (visible == "raw attachment fixture")
                return {Security::AgentDataClass::ProjectFile, std::string{visible}};
            if (visible == "visible prompt with private fragment")
                return {Security::AgentDataClass::EditorContext, "visible prompt with [redacted]"};
            return {Security::AgentDataClass::EditorContext, std::string{visible}};
        }

        /** @brief Owns a dedicated real project root and durable file authority. */
        struct Project final {
            NativeDurableFileSystem files;
            std::filesystem::path root =
                std::filesystem::temp_directory_path() /
                ("horo agent history " + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

            Project() {
                REQUIRE(std::filesystem::create_directory(root));
                root = std::filesystem::canonical(root);
            }

            ~Project() {
                std::error_code ignored;
                std::filesystem::remove_all(root, ignored);
            }

            [[nodiscard]] AgentConversationStore Open(const std::string_view id = "history-project",
                                                      const AgentHistoryLimits &limits = {}) {
                return AgentConversationStore::Open(files, root, id, HistoryFilter, limits);
            }

            [[nodiscard]] std::filesystem::path Path() const {
                return root / ".horo/local/agent/conversations.sqlite";
            }

            [[nodiscard]] std::vector<std::uint8_t> Image() const {
                const auto result = files.ReadFileBounded(Path(), 2U << 20U);
                REQUIRE(result.HasValue());
                return result.Value();
            }
        };

        /** @brief Requires a typed denial without relying on diagnostic prose. */
        void RequireError(const auto &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected.code.Value());
        }

        /** @brief Compares bytes as opaque ASCII substrings without printing any stored text. */
        bool Contains(const std::vector<std::uint8_t> &bytes, const std::string_view value) {
            return std::string_view{reinterpret_cast<const char *>(bytes.data()), bytes.size()}.find(value) != std::string_view::npos;
        }

        /** @brief Waits outside production lanes while polling the exact lifecycle projection. */
        void PollUntil(AgentHistorySession &session, const auto &complete) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            do {
                session.Poll();
                if (complete())
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL("History worker did not reach the expected lifecycle state");
        }

        /** @brief Writes one printable record through production storage and releases its native lease. */
        void Seed(Project &project, const std::string_view title) {
            auto store = project.Open();
            REQUIRE(store.Create(title, 1).HasValue());
        }

        /** @brief Consumes one correlated terminal operation while the owner pumps the session. */
        AgentHistoryMutationCompletion TakeMutation(AgentHistorySession &session, const AgentHistoryOperationId operation) {
            std::optional<AgentHistoryMutationCompletion> completion;
            PollUntil(session, [&] {
                completion = session.TakeMutation();
                return completion.has_value();
            });
            REQUIRE(completion);
            REQUIRE(completion->operation == operation);
            return std::move(*completion);
        }

        /** @brief Parks the test scheduler's only I/O worker until the scope or explicit release. */
        class PauseHistoryIo final {
        public:
            explicit PauseHistoryIo(const JobSystem &jobs) {
                auto wait = released_.get_future().share();
                auto started = std::make_shared<std::promise<void>>();
                auto acknowledged = started->get_future();
                auto queued = jobs.Submit({.resource = JobResource::Io}, [wait = std::move(wait), started](const CancellationToken &) {
                    started->set_value();
                    wait.wait();
                });
                REQUIRE(queued.HasValue());
                job_ = std::move(queued).Value();
                if (acknowledged.wait_for(std::chrono::seconds{5}) != std::future_status::ready) {
                    Release();
                    FAIL("History I/O worker did not begin the test pause");
                }
            }

            ~PauseHistoryIo() {
                Release();
            }

            void Release() {
                if (releasedOnce_)
                    return;
                releasedOnce_ = true;
                released_.set_value();
                static_cast<void>(job_.Wait());
            }

        private:
            std::promise<void> released_;
            JobHandle job_;
            bool releasedOnce_{};
        };
    }  // namespace

    TEST_CASE("Agent history recovers an interrupted turn with stable identities and safe references",
              "[unit][agent][conversation_history]") {
        Project project;
        AgentConversationId id;
        AgentHistoryMessageId response;
        {
            auto store = project.Open();
            REQUIRE(store.Availability() == Availability::Ready);
            const auto created = store.Create("Conversation", 10);
            if (created.HasError())
                UNSCOPED_INFO(created.ErrorValue().code.Value() << ' ' << created.ErrorValue().message);
            REQUIRE(created.HasValue());
            id = created.Value();
            const std::array attachments{AgentHistoryReference{AgentHistoryReferenceKind::Document, 41, 12}};
            const auto begun = store.BeginTurn(id, "visible prompt with private fragment", attachments, 11);
            REQUIRE(begun.HasValue());
            response = begun.Value();
            const std::array toolReferences{AgentHistoryReference{AgentHistoryReferenceKind::ToolCall, 23, 7}};
            REQUIRE(store.Checkpoint(id, response, MessageState::Streaming, "Partial answer", toolReferences, {15, 2}, 12).HasValue());
            const auto content = project.Image();
            CHECK(Contains(content, "SQLite format 3"));
            CHECK_FALSE(Contains(content, "private fragment"));
            CHECK(store.Conversations().front().messages.back().state == MessageState::Streaming);
            const auto concurrent = project.Open();
            CHECK(concurrent.Availability() == Availability::Unavailable);
            CHECK(concurrent.Conversations().empty());
        }
        auto interruptedStage = project.Path();
        interruptedStage += ".source-publication.tmp";
        const std::array partialImage{std::byte{0x53}, std::byte{0x51}};
        REQUIRE(project.files.WriteDurable(interruptedStage, partialImage).HasValue());
        {
            auto recovered = project.Open();
            REQUIRE(recovered.Availability() == Availability::Recovered);
            CHECK_FALSE(std::filesystem::exists(interruptedStage));
            REQUIRE(recovered.Conversations().size() == 1);
            const auto &record = recovered.Conversations().front();
            REQUIRE(record.id == id);
            REQUIRE(record.messages.size() == 2);
            CHECK(record.messages[0].text == "visible prompt with [redacted]");
            REQUIRE(record.messages[0].references.size() == 1);
            CHECK(record.messages[0].references.front().identity == 41);
            CHECK(record.messages[1].id == response);
            CHECK(record.messages[1].state == MessageState::Incomplete);
            CHECK(record.messages[1].text == "Partial answer");
            CHECK(record.messages[1].usage.inputTokens == 15);
            REQUIRE(record.messages[1].references.size() == 1);
            CHECK(record.messages[1].references.front().revision == 7);
            RequireError(recovered.Checkpoint(id, response, MessageState::Complete, "Late response", {}, {}, 13),
                         AgentHistoryErrors::Stale);
        }
        const auto reopened = project.Open();
        REQUIRE(reopened.Availability() == Availability::Ready);
        CHECK(reopened.Conversations().front().messages.back().state == MessageState::Incomplete);
    }

    TEST_CASE("An empty terminal answer cannot erase the approved draft before recovery", "[unit][agent][conversation_history]") {
        Project project;
        AgentHistoryStartedTurn turn;
        {
            const auto filter = [](const AgentHistoryTextKind kind, const std::string_view text) {
                if (kind == AgentHistoryTextKind::AssistantMessage && text == "filtered answer")
                    return AgentHistoryTextDecision{Security::AgentDataClass::EditorContext, std::string{}};
                return HistoryFilter(kind, text);
            };
            auto store = AgentConversationStore::Open(project.files, project.root, "history-project", filter);
            const auto started = store.BeginTurn({.title = "Draft", .userText = "Prompt", .now = 1});
            REQUIRE(started.HasValue());
            turn = started.Value();
            const std::array references{AgentHistoryReference{AgentHistoryReferenceKind::ToolCall, 42, 1}};
            REQUIRE(store.Checkpoint(turn.conversation, turn.response, MessageState::Streaming, "Approved draft", references, {3, 2}, 2)
                        .HasValue());
            const auto before = project.Image();
            RequireError(store.Checkpoint(turn.conversation, turn.response, MessageState::Complete, {}, {}, {}, 3),
                         AgentHistoryErrors::Invalid);
            RequireError(store.Checkpoint(turn.conversation, turn.response, MessageState::Complete, "filtered answer", {}, {3, 4}, 4),
                         AgentHistoryErrors::RejectedText);
            CHECK(project.Image() == before);
            CHECK(store.Conversations().front().messages.back().state == MessageState::Streaming);
        }
        auto reopened = project.Open();
        REQUIRE(reopened.Availability() == Availability::Recovered);
        REQUIRE(reopened.Conversations().size() == 1);
        const auto &conversation = reopened.Conversations().front();
        REQUIRE(conversation.messages.size() == 2);
        const auto &answer = conversation.messages.back();
        CHECK(answer.id == turn.response);
        CHECK(answer.state == MessageState::Incomplete);
        CHECK(answer.text == "Approved draft");
        CHECK(answer.usage.outputTokens == 2);
        REQUIRE(answer.references.size() == 1);
        CHECK(answer.references.front().identity == 42);
    }

    TEST_CASE("History recovery never erases an approved response when a display filter returns empty text",
              "[unit][agent][conversation_history]") {
        Project project;
        AgentHistoryStartedTurn turn;
        auto state = MessageState::Streaming;
        std::string_view text = "Approved text";
        bool placeholder{};
        SECTION("an interrupted turn keeps its last approved draft") {}
        SECTION("a completed turn keeps its approved answer") {
            state = MessageState::Complete;
        }
        SECTION("a prompt without any checkpoint still recovers") {
            text = {};
            placeholder = true;
        }
        SECTION("an intentionally empty checkpoint keeps its tool reference and usage") {
            text = {};
        }
        {
            auto store = project.Open();
            const auto started = store.BeginTurn({.title = "Checkpoint", .userText = "Prompt", .now = 1});
            REQUIRE(started.HasValue());
            turn = started.Value();
            const std::array references{AgentHistoryReference{AgentHistoryReferenceKind::ToolCall, 42, 1}};
            if (!placeholder)
                REQUIRE(store.Checkpoint(turn.conversation, turn.response, state, text, references, {3, 2}, 2).HasValue());
        }
        const auto before = project.Image();
        const auto filter = [](const AgentHistoryTextKind kind, const std::string_view visible) {
            if (kind == AgentHistoryTextKind::AssistantMessage)
                return AgentHistoryTextDecision{Security::AgentDataClass::EditorContext, std::string{}};
            return HistoryFilter(kind, visible);
        };
        {
            const auto opened = AgentConversationStore::Open(project.files, project.root, "history-project", filter);
            if (text.empty()) {
                REQUIRE(opened.Availability() == Availability::Recovered);
            } else {
                CHECK(opened.Availability() == Availability::Unavailable);
                CHECK(opened.Conversations().empty());
                CHECK(project.Image() == before);
            }
        }
        const auto reopened = project.Open();
        REQUIRE(reopened.Conversations().size() == 1);
        const auto &conversation = reopened.Conversations().front();
        REQUIRE(conversation.messages.size() == 2);
        const auto &answer = conversation.messages.back();
        CHECK(answer.id == turn.response);
        CHECK(answer.state == (state == MessageState::Streaming ? MessageState::Incomplete : state));
        CHECK(answer.text == text);
        CHECK(answer.usage.outputTokens == (placeholder ? 0 : 2));
        REQUIRE(answer.references.size() == (placeholder ? 0U : 1U));
        if (!placeholder)
            CHECK(answer.references.front().identity == 42);
    }

    TEST_CASE("Agent history applies the current display policy before restoring or exporting a saved exchange",
              "[unit][agent][conversation_history]") {
        Project project;
        AgentHistoryStartedTurn saved;
        {
            auto store = project.Open();
            const auto started = store.BeginTurn({std::nullopt, "legacy title", "legacy prompt", {}, 1});
            REQUIRE(started.HasValue());
            saved = started.Value();
            const std::array references{AgentHistoryReference{AgentHistoryReferenceKind::ToolCall, 23, 7}};
            REQUIRE(store.Checkpoint(saved.conversation, saved.response, MessageState::Streaming, "legacy draft", references, {3, 5}, 2)
                        .HasValue());
        }
        const auto before = project.Image();
        bool deny{};
        SECTION("obsolete display text is redacted before recovering the interrupted turn") {}
        SECTION("a rejected message leaves the original image available without publishing its text") {
            deny = true;
        }
        const auto filter = [deny](const AgentHistoryTextKind kind, const std::string_view visible) -> AgentHistoryTextDecision {
            if (visible.starts_with("legacy ")) {
                if (deny && kind == AgentHistoryTextKind::AssistantMessage)
                    return {Security::AgentDataClass::RawSensorData, std::nullopt};
                return {Security::AgentDataClass::EditorContext, "[redacted]"};
            }
            return HistoryFilter(kind, visible);
        };
        auto reopened = AgentConversationStore::Open(project.files, project.root, "history-project", filter);
        if (deny) {
            CHECK(reopened.Availability() == Availability::Unavailable);
            CHECK(reopened.Conversations().empty());
            const auto denied = reopened.Export(saved.conversation);
            RequireError(denied, AgentHistoryErrors::Unavailable);
            CHECK(denied.ErrorValue().message == "Conversation history is unavailable.");
            CHECK(project.Image() == before);
            return;
        }
        REQUIRE(reopened.Availability() == Availability::Recovered);
        REQUIRE(reopened.Conversations().size() == 1);
        const auto &conversation = reopened.Conversations().front();
        CHECK(conversation.id == saved.conversation);
        CHECK(conversation.title == "[redacted]");
        REQUIRE(conversation.messages.size() == 2);
        CHECK(conversation.messages.front().text == "[redacted]");
        const auto &response = conversation.messages.back();
        CHECK(response.id == saved.response);
        CHECK(response.state == MessageState::Incomplete);
        CHECK(response.text == "[redacted]");
        CHECK(response.usage.outputTokens == 5);
        REQUIRE(response.references.size() == 1);
        CHECK(response.references.front().revision == 7);
        const auto exported = reopened.Export(saved.conversation);
        REQUIRE(exported.HasValue());
        CHECK(exported.Value().find("legacy ") == std::string::npos);
        CHECK_FALSE(Contains(project.Image(), "legacy "));
    }

    TEST_CASE("Agent history rejects raw inputs and enforces project and retention boundaries", "[unit][agent][conversation_history]") {
        Project project;
        const AgentHistoryLimits limits{.conversations = 1, .messagesPerConversation = 2};
        AgentConversationId id;
        {
            auto store = project.Open("history-project", limits);
            REQUIRE(store.Availability() == Availability::Ready);
            RequireError(store.Create("credential fixture", 1), AgentHistoryErrors::RejectedText);
            REQUIRE(store.Conversations().empty());
            const auto created = store.Create("First", 1);
            REQUIRE(created.HasValue());
            id = created.Value();
            RequireError(store.Create("Second", 2), AgentHistoryErrors::Capacity);
            for (const auto text : {"credential fixture", "raw attachment fixture", "raw sensor fixture"})
                RequireError(store.BeginTurn(id, text, {}, 2), AgentHistoryErrors::RejectedText);
            const std::array invalid{AgentHistoryReference{AgentHistoryReferenceKind::Asset, 0, 4}};
            RequireError(store.BeginTurn(id, "Prompt", invalid, 2), AgentHistoryErrors::Invalid);
            REQUIRE(store.Conversations().front().messages.empty());
            const auto begun = store.BeginTurn(id, "Prompt", {}, 2);
            REQUIRE(begun.HasValue());
            RequireError(store.Checkpoint(id, begun.Value(), MessageState::Complete, "raw attachment fixture", {}, {}, 3),
                         AgentHistoryErrors::RejectedText);
            RequireError(store.Checkpoint(id, begun.Value(), MessageState::Complete, "Response", {}, {1'000'001, 0}, 3),
                         AgentHistoryErrors::Invalid);
            CHECK(store.Conversations().front().messages.back().state == MessageState::Streaming);
            REQUIRE(store.Checkpoint(id, begun.Value(), MessageState::Complete, "Response", {}, {10, 2}, 3).HasValue());
            RequireError(store.BeginTurn(id, "Second turn", {}, 4), AgentHistoryErrors::Capacity);
            REQUIRE(store.Rename(id, "Updated").HasValue());
            REQUIRE(store.ArchiveBefore(4).HasValue());
            REQUIRE(store.Conversations().front().archived);
            const auto exportText = store.Export(id);
            REQUIRE(exportText.HasValue());
            CHECK(exportText.Value().find("Updated") != std::string::npos);
            CHECK(exportText.Value().find("raw attachment fixture") == std::string::npos);
        }
        {
            const auto foreign = project.Open("another-project", limits);
            CHECK(foreign.Availability() == Availability::ForeignProject);
            CHECK(foreign.Conversations().empty());
        }
        {
            auto reopened = project.Open("history-project", limits);
            REQUIRE(reopened.Availability() == Availability::Ready);
            REQUIRE(reopened.Delete(id).HasValue());
            const auto fresh = reopened.Create("Fresh", 5);
            REQUIRE(fresh.HasValue());
            CHECK(fresh.Value() > id);
        }
    }

    TEST_CASE("Full default agent history preserves the complete conversation across restart", "[unit][agent][conversation_history]") {
        Project project;
        constexpr AgentHistoryLimits limits;
        AgentConversationId conversation;
        std::vector<std::uint8_t> accepted;
        {
            auto history = project.Open();
            const auto created = history.Create("Long exchange", 1);
            REQUIRE(created.HasValue());
            conversation = created.Value();
            for (std::size_t turn = 0; turn < limits.messagesPerConversation / 2; ++turn) {
                const auto text = "Turn " + std::to_string(turn);
                const auto recorded =
                    history.RecordCompleted({.conversation = conversation, .userText = text, .now = turn + 2}, {"Visible response", {}});
                REQUIRE(recorded.HasValue());
            }
            accepted = project.Image();
            CHECK(accepted.size() <= limits.snapshotBytes);
            RequireError(history.BeginTurn(conversation, "Overflow", {}, limits.messagesPerConversation + 1), AgentHistoryErrors::Capacity);
            CHECK(project.Image() == accepted);
        }

        auto reopened = project.Open();
        REQUIRE(reopened.Availability() == Availability::Ready);
        REQUIRE(reopened.Conversations().size() == 1);
        const auto &saved = reopened.Conversations().front();
        CHECK(saved.id == conversation);
        REQUIRE(saved.messages.size() == limits.messagesPerConversation);
        CHECK(saved.messages.front().text == "Turn 0");
        CHECK(saved.messages.back().state == MessageState::Complete);
        RequireError(reopened.BeginTurn(conversation, "Overflow", {}, limits.messagesPerConversation + 2), AgentHistoryErrors::Capacity);
        CHECK(project.Image() == accepted);
    }

    TEST_CASE("Agent history tolerates corrupt and future images without replacing them", "[unit][agent][conversation_history]") {
        Project project;
        Availability expected = Availability::Corrupt;
        std::vector<std::uint8_t> image;
        SECTION("Malformed database") {
            image = {0, 1, 2, 3};
        }
        SECTION("Unknown SQLite history format") {
            {
                auto store = project.Open();
                REQUIRE(store.Create("Prior conversation", 1).HasValue());
            }
            image = project.Image();
            REQUIRE(image.size() >= 64);
            // SQLite records the application-controlled PRAGMA user_version as a big-endian integer at offset 60.
            image[63] = 99;
            expected = Availability::UnsupportedVersion;
        }
        REQUIRE(project.files.WriteDurable(project.Path(), std::as_bytes(std::span{image})).HasValue());
        auto store = project.Open();
        CHECK(store.Availability() == expected);
        CHECK(store.Conversations().empty());
        RequireError(store.Create("New", 1), AgentHistoryErrors::Unavailable);
        CHECK(project.Image() == image);
    }

    TEST_CASE("Agent history recovers gaps between turns but rejects broken message pairs", "[unit][agent][conversation_history]") {
        Project project;
        {
            auto store = project.Open();
            const auto first = store.RecordCompleted({.title = "Keep", .userText = "First", .now = 1}, {"Done", {}});
            REQUIRE(first.HasValue());
            const auto removed = store.RecordCompleted({.title = "Other", .userText = "Second", .now = 2}, {"Done", {}});
            REQUIRE(removed.HasValue());
            REQUIRE(store.Delete(removed.Value().conversation).HasValue());
            const auto pending = store.BeginTurn(first.Value().conversation, "Third", {}, 3);
            REQUIRE(pending.HasValue());
            REQUIRE(pending.Value().value == 6);
        }

        auto image = project.Image();
        const auto replaceDigit = [&](const std::string_view field, const char digit) {
            const auto match = std::ranges::search(image, field);
            REQUIRE(!match.empty());
            match.back() = static_cast<std::uint8_t>(digit);
        };
        SECTION("a deleted prompt cannot claim a different response") {
            replaceDigit(R"("id":5)", '3');
        }
        SECTION("a response identity cannot begin a turn") {
            replaceDigit(R"("id":5)", '4');
            replaceDigit(R"("id":6)", '5');
        }
        SECTION("the next turn cannot begin with a response identity") {
            replaceDigit(R"("nextMessage":7)", '8');
        }
        SECTION("deleted turns may leave a gap before a valid interrupted turn") {
            auto reopened = project.Open();
            REQUIRE(reopened.Availability() == Availability::Recovered);
            REQUIRE(reopened.Conversations().size() == 1);
            const auto &messages = reopened.Conversations().front().messages;
            REQUIRE(messages.size() == 4);
            CHECK(messages.back().id.value == 6);
            CHECK(messages.back().state == MessageState::Incomplete);
            return;
        }
        REQUIRE(project.files.WriteDurable(project.Path(), std::as_bytes(std::span{image})).HasValue());
        auto reopened = project.Open();
        CHECK(reopened.Availability() == Availability::Corrupt);
        CHECK(reopened.Conversations().empty());
        CHECK(project.Image() == image);
    }

    TEST_CASE("Agent history rejects conflicting response states before recovering an interrupted turn",
              "[unit][agent][conversation_history]") {
        Project project;
        {
            auto store = project.Open();
            const auto started = store.BeginTurn({.title = "Pending", .userText = "Prompt", .now = 1});
            REQUIRE(started.HasValue());
            const auto &turn = started.Value();
            REQUIRE(store.Checkpoint(turn.conversation, turn.response, MessageState::Streaming, "unfinished", {}, {}, 2).HasValue());
        }
        // Keep the SQLite record length intact while introducing two competing states for the same response.
        constexpr std::string_view original = R"("state":0,"text":"unfinished")";
        constexpr std::string_view ambiguous = R"("state":0,"state":1,"text":"")";
        static_assert(original.size() == ambiguous.size());
        auto image = project.Image();
        const auto match = std::ranges::search(image, original);
        REQUIRE(!match.empty());
        std::ranges::copy(ambiguous, match.begin());
        REQUIRE(project.files.WriteDurable(project.Path(), std::as_bytes(std::span{image})).HasValue());

        auto reopened = project.Open();
        CHECK(reopened.Availability() == Availability::Corrupt);
        CHECK(reopened.Conversations().empty());
        RequireError(reopened.Create("New", 3), AgentHistoryErrors::Unavailable);
        CHECK(project.Image() == image);
    }

    TEST_CASE("Agent history checks the declared reference format before recovering an interrupted turn",
              "[unit][agent][conversation_history]") {
        Project project;
        auto kind = AgentHistoryReferenceKind::BuildOutput;
        SECTION("version one cannot carry a version two build reference") {}
        SECTION("version one permits a tool call reference") {
            kind = AgentHistoryReferenceKind::ToolCall;
        }
        {
            auto store = project.Open();
            const auto created = store.Create("Prior conversation", 1);
            REQUIRE(created.HasValue());
            const std::array references{AgentHistoryReference{kind, 41, 12}};
            REQUIRE(store.BeginTurn(created.Value(), "Pending question", references, 2).HasValue());
        }
        auto image = project.Image();
        REQUIRE(image.size() >= 64);
        image[63] = 1;
        REQUIRE(project.files.WriteDurable(project.Path(), std::as_bytes(std::span{image})).HasValue());

        auto reopened = project.Open();
        if (kind == AgentHistoryReferenceKind::BuildOutput) {
            CHECK(reopened.Availability() == Availability::Corrupt);
            CHECK(reopened.Conversations().empty());
            RequireError(reopened.Create("New", 3), AgentHistoryErrors::Unavailable);
            CHECK(project.Image() == image);
        } else {
            REQUIRE(reopened.Availability() == Availability::Recovered);
            REQUIRE(reopened.Conversations().size() == 1);
            const auto &messages = reopened.Conversations().front().messages;
            REQUIRE(messages.size() == 2);
            REQUIRE(messages.front().references.size() == 1);
            CHECK(messages.front().references.front().kind == kind);
            CHECK(messages.back().state == MessageState::Incomplete);
            CHECK(project.Image()[63] == 2);
        }
    }

    TEST_CASE("Editor history upgrades a version one image when saving an approved opaque reference",
              "[unit][agent][conversation_history]") {
        Project project;
        AgentConversationId prior;
        {
            auto store = project.Open();
            const auto created = store.Create("Previous conversation", 1);
            REQUIRE(created.HasValue());
            prior = created.Value();
        }
        auto legacy = project.Image();
        REQUIRE(legacy.size() >= 64);
        legacy[63] = 1;
        REQUIRE(project.files.WriteDurable(project.Path(), std::as_bytes(std::span{legacy})).HasValue());

        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, RedactHistoryDisplayText};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&] {
            return session.View().phase == AgentHistorySessionPhase::Settled;
        });
        REQUIRE(session.View().availability == Availability::Ready);
        REQUIRE(session.View().conversations.front().id == prior);
        CHECK(project.Image() == legacy);
        const auto revision = session.View().project;
        const std::array references{AgentHistoryReference{AgentHistoryReferenceKind::BuildOutput, 49, 20},
                                    AgentHistoryReference{AgentHistoryReferenceKind::ToolCall, 17, 4}};
        for (const auto reference : references) {
            const auto operation =
                RecordApprovedHistoryReference(session, revision, reference, "Reference review", "Reference only", "Reply complete", 2);
            REQUIRE(operation.HasValue());
            REQUIRE_FALSE(TakeMutation(session, operation.Value()).error);
        }
        session.Shutdown();
        auto reopened = project.Open();
        REQUIRE(reopened.Availability() == Availability::Ready);
        REQUIRE(reopened.Conversations().size() == 3);
        CHECK(reopened.Conversations()[0].id == prior);
        for (std::size_t index = 0; index < references.size(); ++index) {
            const auto messages = std::span{reopened.Conversations()[index + 1].messages};
            REQUIRE(messages.size() == 2);
            CHECK(messages[0].text == "Reference only");
            CHECK(messages[1].text == "Reply complete");
            REQUIRE(messages[1 - index].references.empty());
            REQUIRE(messages[index].references.size() == 1);
            CHECK(messages[index].references[0].kind == references[index].kind);
            CHECK(messages[index].references[0].identity == references[index].identity);
            CHECK(messages[index].references[0].revision == references[index].revision);
        }
        CHECK(project.Image()[63] == 2);
    }

    TEST_CASE("Editor history switches committed projects on its I/O lane without publishing stale history",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project first;
        Project second;
        Seed(first, "First history");
        Seed(second, "Second history");
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, first.files, HistoryFilter};
        const auto settled = [&] {
            return session.View().phase == Phase::Settled;
        };
        const AgentHistoryProject a{first.root, "history-project"};
        const AgentHistoryProject b{second.root, "history-project"};
        REQUIRE(session.View().phase == Phase::NoProject);

        SECTION("Rapid project changes coalesce while the I/O lane is unavailable") {
            PauseHistoryIo pause{jobs};
            session.SelectProject(a);
            CHECK(session.View().phase == Phase::Opening);
            session.SelectProject(b);
            CHECK(session.View().phase == Phase::Opening);
            CHECK(session.View().conversations.empty());
            pause.Release();
        }

        SECTION("Switching hides the open project immediately and releases its lease on the worker") {
            session.SelectProject(a);
            PollUntil(session, settled);
            REQUIRE(session.View().availability == Availability::Ready);
            REQUIRE(session.View().conversations.size() == 1);
            CHECK(session.View().conversations.front().title == "First history");
            CHECK(first.Open().Availability() == Availability::Unavailable);

            session.SelectProject(b);
            CHECK(session.View().phase == Phase::Opening);
            CHECK(session.View().conversations.empty());
        }

        PollUntil(session, settled);
        REQUIRE(session.View().availability == Availability::Ready);
        REQUIRE(session.View().conversations.size() == 1);
        CHECK(session.View().conversations.front().title == "Second history");
        CHECK(first.Open().Availability() == Availability::Ready);
        CHECK(second.Open().Availability() == Availability::Unavailable);
        session.SelectProject(std::nullopt);
        CHECK(session.View().phase == Phase::NoProject);
        CHECK(session.View().conversations.empty());
        PollUntil(session, [&] {
            return second.Open().Availability() == Availability::Ready;
        });
    }

    TEST_CASE("Editor history stays opening while I/O queue admission is full", "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        Seed(project, "Existing conversation");
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 1, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, HistoryFilter};
        PauseHistoryIo pause{jobs};
        const auto queued = jobs.Submit({.resource = JobResource::Io}, [](const CancellationToken &) {
        });
        REQUIRE(queued.HasValue());
        constexpr auto priority = static_cast<std::size_t>(JobPriority::Background);
        const auto previousRejections = jobs.AdmissionSnapshot().rejected[priority];

        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        REQUIRE(jobs.AdmissionSnapshot().rejected[priority] == previousRejections + 1U);
        const auto waiting = session.View();
        REQUIRE(waiting.project.value != 0);
        CHECK(waiting.phase == Phase::Opening);
        CHECK_FALSE(waiting.availability);
        CHECK(waiting.conversations.empty());

        pause.Release();
        PollUntil(session, [&] {
            return session.View().availability == Availability::Ready;
        });
        const auto opened = session.View();
        CHECK(opened.phase == Phase::Settled);
        CHECK(opened.project == waiting.project);
        REQUIRE(opened.conversations.size() == 1);
        CHECK(opened.conversations.front().title == "Existing conversation");
    }

    TEST_CASE("Opening local history archives idle conversations and restores their activity", "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        constexpr std::uint64_t Now = 2'000'000'000;
        constexpr auto Duration = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::days{30}).count();
        constexpr auto Threshold = Now - static_cast<std::uint64_t>(Duration);
        constexpr auto RestoredAt = Now + 60;
        Project project;
        AgentConversationId restore;
        AgentConversationId idle;
        AgentConversationId threshold;
        AgentConversationId fresh;
        {
            auto store = project.Open();
            const auto create = [&](const std::string_view title, const std::uint64_t updated) {
                const auto saved = store.RecordCompleted({.title = title, .userText = "Approved saved prompt", .now = updated},
                                                         {"Approved saved answer", {}});
                REQUIRE(saved.HasValue());
                return saved.Value().conversation;
            };
            restore = create("Old conversation to restore", Threshold - 1);
            idle = create("Another idle conversation", Threshold - 2);
            threshold = create("Conversation at the exact threshold", Threshold);
            fresh = create("Fresh conversation", Now);
        }

        const auto openAt = [&](AgentHistorySession &session, const std::uint64_t now) {
            const AgentHistoryProject selected{project.root, "history-project"};
            session.SelectProject(selected, {.nowUnixSeconds = now, .idleDays = 30});
            PollUntil(session, [&] {
                return session.View().phase == Phase::Settled;
            });
            REQUIRE(session.View().availability == Availability::Ready);
            REQUIRE(session.View().conversations.size() == 4);
        };
        const auto requireConversation = [](const std::span<const AgentConversation> conversations,
                                            const AgentConversationId id) -> const AgentConversation & {
            const auto found = std::ranges::find(conversations, id, &AgentConversation::id);
            REQUIRE(found != conversations.end());
            REQUIRE(found->messages.size() == 2);
            CHECK(found->messages.front().text == "Approved saved prompt");
            CHECK(found->messages.back().text == "Approved saved answer");
            return *found;
        };

        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        {
            AgentHistorySession session{jobs, project.files, HistoryFilter};
            openAt(session, Now);
            const auto view = session.View().conversations;
            CHECK(requireConversation(view, restore).archived);
            CHECK(requireConversation(view, idle).archived);
            CHECK_FALSE(requireConversation(view, threshold).archived);
            CHECK_FALSE(requireConversation(view, fresh).archived);
            const auto restored = session.SetArchived(session.View().project, restore, false, RestoredAt);
            REQUIRE(restored.HasValue());
            CHECK_FALSE(TakeMutation(session, restored.Value()).error);
            const auto &active = requireConversation(session.View().conversations, restore);
            CHECK_FALSE(active.archived);
            CHECK(active.updatedUnixSeconds == RestoredAt);
            session.Shutdown();
        }
        {
            const auto persisted = project.Open();
            REQUIRE(persisted.Availability() == Availability::Ready);
            CHECK(requireConversation(persisted.Conversations(), idle).archived);
            CHECK_FALSE(requireConversation(persisted.Conversations(), restore).archived);
        }
        {
            AgentHistorySession reopened{jobs, project.files, HistoryFilter};
            openAt(reopened, RestoredAt + 60);
            const auto view = reopened.View().conversations;
            CHECK_FALSE(requireConversation(view, restore).archived);
            CHECK(requireConversation(view, idle).archived);
            CHECK(requireConversation(view, threshold).archived);
            CHECK_FALSE(requireConversation(view, fresh).archived);
        }
    }

    TEST_CASE("Local history archive honors a configured idle age or disabled policy", "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        constexpr std::uint64_t Now = 2'000'000'000;
        constexpr auto FarOlder = static_cast<std::uint64_t>(std::chrono::seconds{std::chrono::days{75}}.count());
        constexpr auto RecentlyOlder = static_cast<std::uint64_t>(std::chrono::seconds{std::chrono::days{45}}.count());
        Project project;
        {
            auto store = project.Open();
            REQUIRE(store.Create("Far older", Now - FarOlder).HasValue());
            REQUIRE(store.Create("Recently older", Now - RecentlyOlder).HasValue());
        }
        const auto initial = project.Image();
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        const auto open = [&](const AgentHistoryArchivePolicy archive, const bool archiveOldest) {
            AgentHistorySession session{jobs, project.files, HistoryFilter};
            session.SelectProject(AgentHistoryProject{project.root, "history-project"}, archive);
            PollUntil(session, [&] {
                return session.View().phase == Phase::Settled;
            });
            const auto conversations = session.View().conversations;
            REQUIRE(conversations.size() == 2);
            CHECK(conversations.front().title == "Far older");
            CHECK(conversations.front().archived == archiveOldest);
            CHECK_FALSE(conversations.back().archived);
        };
        open({.nowUnixSeconds = Now, .idleDays = 0}, false);
        CHECK(project.Image() == initial);
        open({.nowUnixSeconds = 1, .idleDays = 60}, false);
        CHECK(project.Image() == initial);
        open({.nowUnixSeconds = Now, .idleDays = 60}, true);
    }

    TEST_CASE("Editor history startup remains available when history cannot open", "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        const std::array invalidImage{std::byte{1}, std::byte{2}};
        REQUIRE(project.files.WriteDurable(project.Path(), invalidImage).HasValue());
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        REQUIRE(session.View().phase == Phase::Opening);
        CHECK(session.View().conversations.empty());
        PollUntil(session, [&] {
            return session.View().phase == Phase::Settled;
        });
        CHECK(session.View().availability == Availability::Corrupt);
        CHECK(session.View().conversations.empty());

        session.Shutdown();
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        CHECK(session.View().phase == Phase::NoProject);
    }

    TEST_CASE("Idle editor history shutdown releases its lease without waiting for unrelated I/O", "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        Seed(project, "Committed conversation");
        const auto image = project.Image();
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&] {
            return session.View().phase == Phase::Settled;
        });
        REQUIRE(session.View().availability == Availability::Ready);
        REQUIRE(project.Open().Availability() == Availability::Unavailable);

        PauseHistoryIo unrelatedIo{jobs};
        constexpr auto backgroundQueue = static_cast<std::size_t>(JobPriority::Background);
        REQUIRE(jobs.AdmissionSnapshot().queued[backgroundQueue] == 0);
        enum class ReleaseReason {
            OwnerClosed,
            QueuedIo,
            Deadline
        };
        auto releaseReason = ReleaseReason::Deadline;
        std::promise<void> reopenedStore;
        auto reopenedSignal = reopenedStore.get_future();
        std::jthread release([&] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (std::chrono::steady_clock::now() < deadline) {
                if (reopenedSignal.wait_for(std::chrono::milliseconds{1}) == std::future_status::ready) {
                    releaseReason = ReleaseReason::OwnerClosed;
                    break;
                }
                if (jobs.AdmissionSnapshot().queued[backgroundQueue] != 0) {
                    releaseReason = ReleaseReason::QueuedIo;
                    break;
                }
            }
            unrelatedIo.Release();
        });

        session.Shutdown();
        const auto reopened = project.Open();
        reopenedStore.set_value();
        release.join();
        CHECK(releaseReason == ReleaseReason::OwnerClosed);
        CHECK(session.View().phase == Phase::NoProject);
        CHECK(session.View().conversations.empty());
        REQUIRE(reopened.Availability() == Availability::Ready);
        REQUIRE(reopened.Conversations().size() == 1);
        CHECK(reopened.Conversations().front().title == "Committed conversation");
        CHECK(project.Image() == image);
    }

    TEST_CASE("Editor history commits visible turns and terminal responses through one bounded writer",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&] {
            return session.View().phase == Phase::Settled;
        });
        REQUIRE(session.View().availability == Availability::Ready);
        const auto revision = session.View().project;
        REQUIRE(revision.value != 0);

        const std::string oversized((16U << 10U) + 1U, 'x');
        RequireError(session.BeginTurn(revision, {.title = "Never created", .userText = oversized, .now = 1}),
                     AgentHistoryErrors::Capacity);
        for (const auto text : {"credential fixture", "redactor exception fixture"}) {
            const auto queued = session.BeginTurn(revision, {.title = "Never created", .userText = text, .now = 1});
            REQUIRE(queued.HasValue());
            const auto failed = TakeMutation(session, queued.Value());
            REQUIRE(failed.project == revision);
            REQUIRE(failed.error);
            CHECK(failed.error->code.Value() == AgentHistoryErrors::RejectedText.code.Value());
            CHECK_FALSE(failed.started);
            CHECK(session.View().conversations.empty());
            CHECK_FALSE(std::filesystem::exists(project.Path()));
        }

        auto input = std::string{"visible prompt with private fragment"};
        std::array references{AgentHistoryReference{AgentHistoryReferenceKind::Document, 17, 2}};
        PauseHistoryIo pause{jobs};
        const auto began = session.BeginTurn(revision, {.title = "Turn title", .userText = input, .references = references, .now = 2});
        REQUIRE(began.HasValue());
        input = "rewritten after admission";
        references.front().identity = 99;
        RequireError(session.BeginTurn(revision, {.title = "Busy", .userText = "Busy", .now = 2}), AgentHistoryErrors::Busy);
        CHECK(session.View().conversations.empty());
        pause.Release();
        const auto beginReceipt = TakeMutation(session, began.Value());
        REQUIRE(beginReceipt.started);
        REQUIRE_FALSE(beginReceipt.error);
        REQUIRE(session.View().conversations.size() == 1);
        const auto started = *beginReceipt.started;
        const auto user = session.View().conversations.front().messages.front();
        CHECK(user.text == "visible prompt with [redacted]");
        REQUIRE(user.references.size() == 1);
        CHECK(user.references.front().identity == 17);
        const auto checkpoint = session.Checkpoint(revision, {.conversation = started.conversation,
                                                              .response = started.response,
                                                              .state = MessageState::Complete,
                                                              .visibleText = "Visible answer",
                                                              .usage = {20, 5},
                                                              .now = 3});
        REQUIRE(checkpoint.HasValue());
        const auto answerReceipt = TakeMutation(session, checkpoint.Value());
        CHECK(answerReceipt.project == revision);
        CHECK_FALSE(answerReceipt.error);
        CHECK_FALSE(answerReceipt.started);
        CHECK(session.View().conversations.front().messages.back().state == MessageState::Complete);
        session.Shutdown();
        const auto reopened = project.Open();
        REQUIRE(reopened.Availability() == Availability::Ready);
        const auto answer = reopened.Conversations().front().messages.back();
        CHECK(answer.id == started.response);
        CHECK(answer.text == "Visible answer");
        CHECK(answer.usage.outputTokens == 5);
        CHECK_FALSE(Contains(project.Image(), "private fragment"));
    }

    TEST_CASE("Editor history rejects edits when the worker queue is full and drops writes after project change",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project first;
        Project second;
        Seed(second, "Second project");
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 1, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, first.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{first.root, "history-project"});
        const auto settled = [&] {
            return session.View().phase == Phase::Settled;
        };
        PollUntil(session, settled);
        const auto prior = session.View().project;
        PauseHistoryIo pause{jobs};
        auto blocker = jobs.Submit({.resource = JobResource::Io}, [](const CancellationToken &) {
        });
        REQUIRE(blocker.HasValue());
        const AgentHistoryTurnRequest request{.title = "Stale write", .userText = "Stale prompt", .now = 2};
        CHECK(session.BeginTurn(prior, request).HasError());
        CHECK_FALSE(session.TakeMutation());
        CHECK(session.View().conversations.empty());
        REQUIRE(blocker.Value().RequestCancel().HasValue());
        const auto queued = session.BeginTurn(prior, request);
        REQUIRE(queued.HasValue());
        session.SelectProject(AgentHistoryProject{second.root, "history-project"});
        CHECK(session.View().conversations.empty());
        CHECK_FALSE(session.TakeMutation());
        pause.Release();
        PollUntil(session, settled);
        CHECK(session.View().project != prior);
        CHECK_FALSE(session.TakeMutation());
        RequireError(session.BeginTurn(prior, request), AgentHistoryErrors::Stale);
        REQUIRE(session.View().conversations.size() == 1);
        CHECK(session.View().conversations.front().title == "Second project");
        CHECK_FALSE(std::filesystem::exists(first.Path()));
    }

    TEST_CASE("History review stores exactly the approved display pair with credential-bearing text removed",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, RedactHistoryDisplayText};
        const AgentHistoryProject selected{project.root, "history-project"};
        session.SelectProject(selected);
        PollUntil(session, [&] {
            return session.View().phase == Phase::Settled;
        });
        REQUIRE(session.View().availability == Availability::Ready);

        constexpr auto prompt = "Keep this question.\nExample: Api-Key=example-value\nAfter the header.";
        constexpr auto response = "Summary.\nAuthorization: Bearer synthetic-value\n-----BEGIN PRIVATE KEY-----\nprivate fixture line\n"
                                  "-----END PRIVATE KEY-----\nProject answer.";
        const auto review =
            AgentHistoryExchangeReview::Prepare(session.View().project, prompt, response, AgentHistoryUsage::FromReported(100, 19));
        REQUIRE(review.HasValue());
        CHECK(review.Value().Prompt() == "Keep this question.\n[redacted]\nAfter the header.");
        CHECK(review.Value().Response() == "Summary.\n[redacted]\n[redacted]\nProject answer.");
        CHECK(session.View().conversations.empty());
        CHECK_FALSE(std::filesystem::exists(project.Path()));

        const auto submitted = review.Value().SaveApproved(session, "Local exchange", 2);
        REQUIRE(submitted.HasValue());
        const auto committed = TakeMutation(session, submitted.Value());
        REQUIRE_FALSE(committed.error);
        REQUIRE(committed.started);
        REQUIRE(session.View().conversations.size() == 1);
        const auto messages = session.View().conversations.front().messages;
        REQUIRE(messages.size() == 2);
        CHECK(messages.front().text == review.Value().Prompt());
        CHECK(messages.back().text == review.Value().Response());
        CHECK(messages.back().state == MessageState::Complete);
        CHECK(messages.back().usage.inputTokens == 100);
        CHECK(messages.back().usage.outputTokens == 19);
        CHECK(messages.front().references.empty());
        CHECK(messages.back().references.empty());
        const auto image = project.Image();
        CHECK_FALSE(Contains(image, "synthetic-value"));
        CHECK_FALSE(Contains(image, "example-value"));
        CHECK_FALSE(Contains(image, "private fixture line"));

        session.SelectProject(std::nullopt);
        RequireError(review.Value().SaveApproved(session, "Local exchange", 3), AgentHistoryErrors::Stale);
    }

    TEST_CASE("History review rejects invalid display bytes and handles incomplete sensitive blocks",
              "[unit][agent][conversation_history]") {
        constexpr AgentHistoryProjectRevision revision{1};
        RequireError(AgentHistoryExchangeReview::Prepare(revision, std::string_view{"not\0display", 11}, "Answer"),
                     AgentHistoryErrors::RejectedText);
        RequireError(AgentHistoryExchangeReview::Prepare(revision, "Prompt", std::string(16U * 1024U + 1U, 'x')),
                     AgentHistoryErrors::Capacity);
        const auto review = AgentHistoryExchangeReview::Prepare(revision, "Here is an example ghp_0123456789abcdef",
                                                                "-----BEGIN OPENSSH PRIVATE KEY-----\nprivate fixture line");
        REQUIRE(review.HasValue());
        CHECK(review.Value().Prompt() == "[redacted]");
        CHECK(review.Value().Response() == "[redacted]\n");
    }

    TEST_CASE("History rejects an unadmitted terminal answer without writing a partial conversation",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&] {
            return session.View().phase == Phase::Settled;
        });
        const auto operation =
            session.RecordCompleted(session.View().project, {.title = "Discarded", .userText = "Visible prompt", .now = 1},
                                    {"credential fixture", {}});
        REQUIRE(operation.HasValue());
        const auto failure = TakeMutation(session, operation.Value());
        REQUIRE(failure.error);
        CHECK(failure.error->code.Value() == AgentHistoryErrors::RejectedText.code.Value());
        CHECK(session.View().conversations.empty());
        CHECK_FALSE(std::filesystem::exists(project.Path()));
    }

    TEST_CASE("Editor history manages one exact conversation and exports display data without a file write",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        AgentConversationId conversation;
        {
            auto store = project.Open();
            const auto recorded = store.RecordCompleted({.title = "Original", .userText = "visible prompt with private fragment", .now = 2},
                                                        {"Visible answer", {}});
            REQUIRE(recorded.HasValue());
            conversation = recorded.Value().conversation;
        }
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&] {
            return session.View().phase == Phase::Settled;
        });
        REQUIRE(session.View().availability == Availability::Ready);
        const auto projectRevision = session.View().project;
        const auto finish = [&session, projectRevision](const Result<AgentHistoryOperationId> &submission) {
            REQUIRE(submission.HasValue());
            auto completion = TakeMutation(session, submission.Value());
            CHECK(completion.project == projectRevision);
            CHECK_FALSE(completion.started);
            return completion;
        };

        RequireError(session.Rename(projectRevision, conversation, std::string(256 + 1, 'x')), AgentHistoryErrors::Capacity);
        const auto denied = finish(session.Rename(projectRevision, conversation, "credential fixture"));
        REQUIRE(denied.error);
        CHECK(denied.error->code.Value() == AgentHistoryErrors::RejectedText.code.Value());
        CHECK(session.View().conversations.front().title == "Original");

        PauseHistoryIo pause{jobs};
        std::string title{"Reviewed name"};
        const auto submitted = session.Rename(projectRevision, conversation, title);
        title = "Edited after queue admission";
        REQUIRE(submitted.HasValue());
        RequireError(session.Delete(projectRevision, conversation), AgentHistoryErrors::Busy);
        pause.Release();
        CHECK_FALSE(finish(submitted).error);
        CHECK(session.View().conversations.front().title == "Reviewed name");

        CHECK_FALSE(finish(session.SetArchived(projectRevision, conversation, true)).error);
        CHECK(session.View().conversations.front().archived);
        const auto persisted = project.Image();
        const auto exported = finish(session.Export(projectRevision, conversation));
        REQUIRE_FALSE(exported.error);
        REQUIRE(exported.exportedText);
        CHECK(exported.exportedText->find("Reviewed name") != std::string::npos);
        CHECK(exported.exportedText->find("Visible answer") != std::string::npos);
        CHECK(exported.exportedText->find("private fragment") == std::string::npos);
        CHECK(project.Image() == persisted);
        const auto directory = std::filesystem::directory_iterator{project.Path().parent_path()};
        CHECK(std::distance(directory, std::filesystem::directory_iterator{}) == 1);

        CHECK_FALSE(finish(session.SetArchived(projectRevision, conversation, false)).error);
        CHECK_FALSE(session.View().conversations.front().archived);
        CHECK_FALSE(finish(session.Delete(projectRevision, conversation)).error);
        CHECK(session.View().conversations.empty());
        const auto deleted = finish(session.Export(projectRevision, conversation));
        REQUIRE(deleted.error);
        CHECK(deleted.error->code.Value() == AgentHistoryErrors::Stale.code.Value());
        CHECK_FALSE(deleted.exportedText);
        session.Shutdown();
        const auto reopened = project.Open();
        REQUIRE(reopened.Availability() == Availability::Ready);
        CHECK(reopened.Conversations().empty());
    }

    TEST_CASE("Editor history discards a queued export across exact project replacement", "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project first;
        Project second;
        Seed(first, "First project history");
        Seed(second, "Second project history");
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, first.files, HistoryFilter};
        session.SelectProject(AgentHistoryProject{first.root, "history-project"});
        const auto settled = [&session] {
            return session.View().phase == Phase::Settled;
        };
        PollUntil(session, settled);
        REQUIRE(session.View().conversations.size() == 1);
        const auto oldRevision = session.View().project;
        const auto reusedConversationId = session.View().conversations.front().id;
        PauseHistoryIo pause{jobs};
        REQUIRE(session.Export(oldRevision, reusedConversationId).HasValue());
        session.SelectProject(AgentHistoryProject{second.root, "history-project"});
        CHECK_FALSE(session.TakeMutation());
        pause.Release();
        PollUntil(session, settled);
        CHECK_FALSE(session.TakeMutation());
        REQUIRE(session.View().conversations.size() == 1);
        CHECK(session.View().conversations.front().id == reusedConversationId);
        RequireError(session.Export(oldRevision, reusedConversationId), AgentHistoryErrors::Stale);
        const auto current = session.Export(session.View().project, reusedConversationId);
        REQUIRE(current.HasValue());
        const auto exported = TakeMutation(session, current.Value());
        REQUIRE(exported.exportedText);
        CHECK(exported.exportedText->find("Second project history") != std::string::npos);
        CHECK(exported.exportedText->find("First project history") == std::string::npos);
    }

    TEST_CASE("A live history draft preserves only the exact approved complete lines across settlement",
              "[unit][agent][conversation_history]") {
        Project project;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, RedactHistoryDisplayText};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&] {
            return session.View().phase == AgentHistorySessionPhase::Settled;
        });
        const auto projectRevision = session.View().project;
        const auto started = session.BeginTurn(projectRevision, {.title = "Draft test", .userText = "Prompt", .now = 1});
        REQUIRE(started.HasValue());
        const auto opened = TakeMutation(session, started.Value());
        REQUIRE(opened.started);
        const AgentHistoryRecoveryTurn recovery{projectRevision, *opened.started};

        AgentHistoryLiveDraft draft;
        std::size_t displayedBytes{};
        CHECK_FALSE(draft.DisplayIfChanged(displayedBytes));
        draft.Append("Public line");
        CHECK_FALSE(draft.DisplayIfChanged(displayedBytes));
        RequireError(draft.Review(recovery), AgentHistoryErrors::Invalid);
        draft.Append("\nAuthorization: Bear");
        CHECK(draft.DisplayIfChanged(displayedBytes) == "Public line\n");
        CHECK_FALSE(draft.DisplayIfChanged(displayedBytes));
        const auto early = draft.Review(recovery);
        REQUIRE(early.HasValue());
        CHECK(early.Value().Answer() == "Public line\n");
        draft.Append("er split-secret\nUnapproved suffix");
        CHECK(draft.DisplayIfChanged(displayedBytes) == "Public line\n[redacted]\n");
        const auto preview = draft.Review(recovery);
        REQUIRE(preview.HasValue());
        CHECK(preview.Value().Answer() == "Public line\n[redacted]\n");
        draft.Append(" becomes complete later\n");
        CHECK(session.View().conversations.front().messages.back().text.empty());
        const auto save = preview.Value().SaveApproved(session, 2);
        REQUIRE(save.HasValue());
        REQUIRE_FALSE(TakeMutation(session, save.Value()).error);
        CHECK(session.View().conversations.front().messages.back().state == MessageState::Streaming);

        auto expected = MessageState::Incomplete;
        SECTION("A cancelled response preserves the last approved checkpoint") {
            expected = MessageState::Cancelled;
            const auto settlement = session.Checkpoint(projectRevision, {.conversation = recovery.turn.conversation,
                                                                         .response = recovery.turn.response,
                                                                         .state = expected,
                                                                         .now = 3});
            REQUIRE(settlement.HasValue());
            REQUIRE_FALSE(TakeMutation(session, settlement.Value()).error);
        }
        SECTION("Restart recovers the approved checkpoint as incomplete") {}
        session.Shutdown();
        const auto reopened = project.Open();
        REQUIRE(reopened.Conversations().size() == 1);
        const auto response = reopened.Conversations().front().messages.back();
        CHECK(response.id == recovery.turn.response);
        CHECK(response.state == expected);
        CHECK(response.text == preview.Value().Answer());
        const auto image = project.Image();
        CHECK_FALSE(Contains(image, "split-secret"));
        CHECK_FALSE(Contains(image, "Unapproved suffix"));
    }

    TEST_CASE("An explicitly approved recoverable prompt survives interruption without saving the unapproved response",
              "[unit][agent][conversation_history]") {
        using Phase = AgentHistorySessionPhase;
        Project project;
        JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2, .ioWorkerCount = 1}};
        AgentHistorySession session{jobs, project.files, RedactHistoryDisplayText};
        session.SelectProject(AgentHistoryProject{project.root, "history-project"});
        PollUntil(session, [&session] {
            return session.View().phase == Phase::Settled;
        });
        const auto revision = session.View().project;
        const auto review = AgentHistoryPromptReview::Prepare(revision, "Visible prompt.\nPassword: prompt-secret");
        REQUIRE(review.HasValue());
        CHECK(review.Value().Prompt() == "Visible prompt.\n[redacted]");
        CHECK_FALSE(std::filesystem::exists(project.Path()));
        const auto start = review.Value().StartApproved(session, "Recoverable local ask", 2);
        REQUIRE(start.HasValue());
        const auto accepted = TakeMutation(session, start.Value());
        REQUIRE_FALSE(accepted.error);
        REQUIRE(accepted.started);
        const AgentHistoryRecoveryTurn recovery{accepted.project, *accepted.started};
        const auto saved = session.View().conversations.front().messages;
        REQUIRE(saved.size() == 2);
        CHECK(saved.front().text == review.Value().Prompt());
        CHECK(saved.back().state == MessageState::Streaming);
        CHECK(saved.back().text.empty());
        const auto checkpoint = project.Image();
        CHECK_FALSE(Contains(checkpoint, "prompt-secret"));

        const auto answer =
            AgentHistoryAnswerReview::Prepare(recovery, "Visible answer.\nAuthorization: Bearer response-secret",
                                              AgentHistoryUsage::FromReported(AgentHistoryUsage::MaximumTokenCount + 1, 12));
        REQUIRE(answer.HasValue());
        CHECK(answer.Value().Answer() == "Visible answer.\n[redacted]");
        CHECK(project.Image() == checkpoint);
        bool approved{};
        SECTION("Ending the owner before approval keeps the response empty and recovers it as incomplete") {}
        SECTION("Explicit answer approval updates the same response without appending a second conversation") {
            const auto save = answer.Value().SaveApproved(session, 3);
            REQUIRE(save.HasValue());
            const auto settled = TakeMutation(session, save.Value());
            REQUIRE_FALSE(settled.error);
            CHECK_FALSE(settled.started);
            approved = true;
        }
        session.Shutdown();
        const auto reopened = project.Open();
        REQUIRE(reopened.Availability() == (approved ? Availability::Ready : Availability::Recovered));
        REQUIRE(reopened.Conversations().size() == 1);
        const auto &conversation = reopened.Conversations().front();
        CHECK(conversation.id == recovery.turn.conversation);
        REQUIRE(conversation.messages.size() == 2);
        CHECK(conversation.messages.back().id == recovery.turn.response);
        CHECK(conversation.messages.back().state == (approved ? MessageState::Complete : MessageState::Incomplete));
        CHECK(conversation.messages.back().text == (approved ? answer.Value().Answer() : std::string_view{}));
        CHECK(conversation.messages.back().usage.inputTokens == 0);
        CHECK(conversation.messages.back().usage.outputTokens == (approved ? 12 : 0));
        const auto image = project.Image();
        CHECK_FALSE(Contains(image, "response-secret"));
        CHECK(Contains(image, "Visible answer.") == approved);
    }
}  // namespace Horo::Agent
