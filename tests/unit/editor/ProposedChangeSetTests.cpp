#include "../../support/SourceDocumentTestProject.h"
#include "Horo/Editor/ProposedChangeSet.h"
#include "Horo/Security/AgentPolicy.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <iterator>
#include <limits>
#include <nlohmann/json.hpp>
#include <random>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Proposals;
    using Json = nlohmann::json;

    SourceDocumentId Path(std::string_view value) {
        return SourceDocumentId::Parse(value).Value();
    }

    struct Fixture final {
        Horo::TestSupport::SourceProject project;
        SourceDocumentService documents{project.directory};
        ProjectPolicy policy =
            ProjectPolicy::Capture("project.one", 3,
                                   {{Path("code.cpp"), false}, {Path("old.cpp"), false}, {Path("remove.cpp"), false}, {Path("src"), true}})
                .Value();
        SourceDocumentSnapshot code, old, removed;

        Fixture() {
            project.Put("int x;\n");
            project.Put("old\n", "old.cpp");
            project.Put("remove\n", "remove.cpp");
            code = documents.Open(project.Identity(), project.directory / "code.cpp").Value();
            old = documents.Open(project.Identity("old.cpp", 2), project.directory / "old.cpp").Value();
            removed = documents.Open(project.Identity("remove.cpp", 3), project.directory / "remove.cpp").Value();
        }

        Draft Values() const {
            return {"proposal.one",
                    1,
                    {"provider.one", "model.one", "request.one"},
                    {CreateFile{Path("src/new.cpp"), "hello\n"}, EditFile{FileBase::Capture(code).Value(), {{4, "x", "y"}}},
                     DeleteFile{FileBase::Capture(removed).Value()},
                     RenameFile{FileBase::Capture(old).Value(), Path("src/moved.cpp"), {{0, "old", "new"}}}}};
        }

        ChangeSet Proposal() const {
            return ChangeSet::Capture(policy, Values()).Value();
        }

        std::string Disk(const char *name) const {
            std::ifstream input(project.directory / name, std::ios::binary);
            return {std::istreambuf_iterator<char>{input}, {}};
        }
    };

    void Seal(Json &root) {
        const auto body = root.at("payload").dump();
        root["commitment"] = FormatSha256(ComputeSha256(std::as_bytes(std::span{body})));
    }

    ProposalIdentity PatchIdentity() {
        return {"proposal.patch", 7, {"host.provider", "host.model", "host.request"}};
    }
}  // namespace

TEST_CASE("Structured model patches bind every existing operation to offered source text", "[editor][proposal][patch]") {
    Fixture fixture;
    const std::array sources{fixture.code, fixture.old, fixture.removed};
    constexpr std::string_view patch = R"({"version":1,"files":[
        {"kind":"create","path":"src/new.cpp","text":"hello\n"},
        {"kind":"edit","path":"code.cpp","hunks":[{"offset":4,"before":"x","after":"y"}]},
        {"kind":"delete","path":"remove.cpp"},
        {"kind":"rename","path":"old.cpp","destination":"src/moved.cpp","hunks":[]}]})";
    const auto decoded = DecodeStructuredPatch(patch, fixture.policy, PatchIdentity(), sources);
    REQUIRE(decoded.HasValue());
    const auto &proposal = decoded.Value();
    REQUIRE(proposal.Files().size() == 4);
    CHECK(proposal.Values().id == "proposal.patch");
    CHECK(proposal.Values().revision == 7);
    CHECK(proposal.Values().provenance.provider == "host.provider");
    const auto found = std::ranges::find_if(proposal.Files(), [](const auto &file) {
        return std::holds_alternative<EditFile>(file);
    });
    REQUIRE(found != proposal.Files().end());
    CHECK(std::get<EditFile>(*found).base.revision == fixture.code.Revision());
    CHECK(std::get<EditFile>(*found).base.content == FileBase::Capture(fixture.code).Value().content);
    CHECK(fixture.documents.Snapshot(fixture.code.Identity().instance).Value().SharesStateWith(fixture.code));
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
    CHECK(fixture.Disk("old.cpp") == "old\n");
    CHECK(fixture.Disk("remove.cpp") == "remove\n");
    CHECK_FALSE(std::filesystem::exists(fixture.project.directory / "src"));
}

TEST_CASE("Structured model patch admission rejects stale and untrusted evidence", "[editor][proposal][patch]") {
    Fixture fixture;
    auto sources = std::vector{fixture.code};
    Limits limits;
    std::string patch = R"({"version":1,"files":[{"kind":"edit","path":"code.cpp","hunks":[{"offset":4,"before":"x","after":"y"}]}]})";
    const ErrorCodeDescriptor *error = &Errors::Malformed;
    SECTION("duplicate object key is ambiguous") {
        patch.insert(1, R"("version":1,)");
    }
    SECTION("provider cannot issue provenance") {
        patch.insert(1, R"("provenance":{},)");
    }
    SECTION("provider cannot supply base metadata") {
        patch.insert(patch.find("\"hunks\""), R"("base":{},)");
    }
    SECTION("existing source must be offered") {
        sources.clear();
        error = &Errors::StaleBase;
    }
    SECTION("ambiguous base candidates fail closed") {
        sources.push_back(fixture.code);
        error = &Errors::StaleBase;
    }
    SECTION("a newer editor revision revokes the base") {
        REQUIRE(fixture.documents.Edit(fixture.code.Identity().instance, {fixture.code.Revision(), 4, 1, "z"}).HasValue());
        error = &Errors::StaleBase;
    }
    SECTION("the before text must match") {
        patch.replace(patch.find("\"x\""), 3, "\"z\"");
        error = &Errors::StaleBase;
    }
    SECTION("path traversal is malformed") {
        patch.replace(patch.find("code.cpp"), 8, "../code.cpp");
    }
    SECTION("well-formed paths outside policy are denied") {
        patch.replace(patch.find("code.cpp"), 8, "secrets.cpp");
        error = &Errors::PolicyDenied;
    }
    SECTION("versions are explicit") {
        patch[patch.find('1')] = '2';
        error = &Errors::UnsupportedVersion;
    }
    SECTION("wire size is checked before parsing") {
        limits.maximumWireBytes = 32;
        error = &Errors::Bounds;
    }
    SECTION("binary replacement cannot enter the proposal model") {
        patch.replace(patch.find("\"y\""), 3, R"("\u0000")");
        error = &Errors::Invalid;
    }
    SECTION("escaped ASCII delete is rejected like a raw unified patch control byte") {
        patch.replace(patch.find("\"y\""), 3, R"("\u007f")");
        error = &Errors::Invalid;
    }
    SECTION("two replacements cannot share the same base range") {
        patch.insert(patch.find(']'), R"(,{"offset":4,"before":"x","after":"z"})");
        error = &Errors::Invalid;
    }
    SECTION("oversized JSON structure is stopped during parsing") {
        limits.maximumFiles = 1;
        limits.maximumHunksPerFile = 1;
        patch = R"({"version":1,"files":[)";
        for (int index = 0; index < 100; ++index)
            patch += "0,";
        patch += "0]}";
        error = &Errors::Bounds;
    }
    const auto decoded = DecodeStructuredPatch(patch, fixture.policy, PatchIdentity(), sources, limits);
    REQUIRE(decoded.HasError());
    CHECK(decoded.ErrorValue().code.Value() == error->code.Value());
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
}

TEST_CASE("Every short prefix of a structured patch fails transactionally", "[editor][proposal][patch]") {
    Fixture fixture;
    constexpr std::string_view patch = R"({"version":1,"files":[{"kind":"create","path":"src/new.cpp","text":"data"}]})";
    for (std::size_t bytes = 0; bytes < patch.size(); ++bytes)
        CHECK(DecodeStructuredPatch(patch.substr(0, bytes), fixture.policy, PatchIdentity(), {}).HasError());
    CHECK(DecodeStructuredPatch(patch, fixture.policy, PatchIdentity(), {}).HasValue());
    CHECK_FALSE(std::filesystem::exists(fixture.project.directory / "src"));
}

TEST_CASE("Unified patches produce exact create edit and delete operations without I/O", "[editor][proposal][patch]") {
    Fixture fixture;
    const std::array sources{fixture.code, fixture.removed};
    constexpr std::string_view patch = "diff --git a/code.cpp b/code.cpp\nindex 1234567..abcdef0 100644\n"
                                       "--- a/code.cpp\n+++ b/code.cpp\n@@ -1 +1 @@\n-int x;\n+int y;\n"
                                       "--- /dev/null\n+++ b/src/new.cpp\n@@ -0,0 +1 @@\n+hello\n\\ No newline at end of file\n"
                                       "--- a/remove.cpp\n+++ /dev/null\n@@ -1 +0,0 @@\n-remove\n";
    const auto decoded = DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources);
    REQUIRE(decoded.HasValue());
    REQUIRE(decoded.Value().Files().size() == 3);
    const auto &edit = std::get<EditFile>(decoded.Value().Files()[0]);
    CHECK(edit.hunks.front().offset == 0);
    CHECK(edit.hunks.front().before == "int x;\n");
    CHECK(edit.hunks.front().after == "int y;\n");
    CHECK(std::get<DeleteFile>(decoded.Value().Files()[1]).base.path == Path("remove.cpp"));
    CHECK(std::get<CreateFile>(decoded.Value().Files()[2]).text == "hello");
    CHECK(fixture.documents.Snapshot(fixture.code.Identity().instance).Value().SharesStateWith(fixture.code));
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
    CHECK(fixture.Disk("remove.cpp") == "remove\n");
    CHECK_FALSE(std::filesystem::exists(fixture.project.directory / "src"));
}

TEST_CASE("Unified patches preserve source line endings and check context", "[editor][proposal][patch]") {
    Fixture fixture;
    const auto changed = fixture.documents.Edit(fixture.code.Identity().instance, {fixture.code.Revision(), 0, 7, "a\r\nb\r\nc\r\n"});
    REQUIRE(changed.HasValue());
    const std::array sources{changed.Value()};
    std::string patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1,3 +1,3 @@\n a\r\n-b\r\n+new\r\n c\r\n";
    SECTION("LF framing carries exact CRLF source bytes") {}
    SECTION("CRLF transport preserves the offered source endings") {
        patch = "--- a/code.cpp\r\n+++ b/code.cpp\r\n@@ -1,3 +1,3 @@\r\n a\r\n-b\r\n+new\r\n c\r\n";
    }
    const auto decoded = DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources);
    REQUIRE(decoded.HasValue());
    const auto files = decoded.Value().Files();
    const auto &hunk = std::get<EditFile>(files.front()).hunks.front();
    CHECK(hunk.before == "a\r\nb\r\nc\r\n");
    CHECK(hunk.after == "a\r\nnew\r\nc\r\n");
    patch.replace(patch.find(" c"), 2, " z");
    CHECK(DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources).HasError());
}

TEST_CASE("Header-only unified file sections cannot propose empty structural changes", "[editor][proposal][patch]") {
    Fixture fixture;
    fixture.project.Put("", "remove.cpp");
    const auto empty = fixture.documents.Reload(fixture.removed.Identity().instance, fixture.removed.Revision()).Value();
    const std::array sources{fixture.code, empty};
    constexpr auto create = "--- /dev/null\n+++ b/src/empty.cpp\n";
    constexpr auto remove = "--- a/remove.cpp\n+++ /dev/null\n";
    std::string patch;
    SECTION("a newly announced path has no hunk") {
        patch = create;
    }
    SECTION("an empty source deletion has no hunk") {
        patch = remove;
    }
    SECTION("a complete earlier edit cannot publish before a truncated file section") {
        patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1 +1 @@\n-int x;\n+int y;\n";
        patch += create;
    }
    const auto rejected = DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources);
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == Errors::Malformed.code.Value());

    const auto explicitOperations = DecodeStructuredPatch(
        R"({"version":1,"files":[{"kind":"create","path":"src/empty.cpp","text":""},{"kind":"delete","path":"remove.cpp"}]})",
        fixture.policy, PatchIdentity(), sources);
    REQUIRE(explicitOperations.HasValue());
    REQUIRE(explicitOperations.Value().Files().size() == 2);
    CHECK(std::get<DeleteFile>(explicitOperations.Value().Files()[0]).base.bytes == 0);
    CHECK(std::get<CreateFile>(explicitOperations.Value().Files()[1]).text.empty());
    CHECK(fixture.code.IsCurrent());
    CHECK(empty.IsCurrent());
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
    CHECK(std::filesystem::is_regular_file(fixture.project.directory / "remove.cpp"));
    CHECK_FALSE(std::filesystem::exists(fixture.project.directory / "src"));
}

TEST_CASE("Structured patch hunks cannot split a CRLF terminator", "[editor][proposal][patch]") {
    Fixture fixture;
    constexpr std::string_view text = "a\r\nb\r\n";
    const auto changed =
        fixture.documents.Edit(fixture.code.Identity().instance, {fixture.code.Revision(), 0, fixture.code.Text().size(), text});
    REQUIRE(changed.HasValue());
    const std::array sources{changed.Value()};
    const auto decode = [&](const std::string_view hunk) {
        const auto prefix = R"({"version":1,"files":[{"kind":"edit","path":"code.cpp","hunks":[)";
        return DecodeStructuredPatch(std::string{prefix} + std::string{hunk} + "]}]}", fixture.policy, PatchIdentity(), sources);
    };
    for (const auto hunk : {R"({"offset":2,"before":"","after":"x"})", R"({"offset":1,"before":"\r","after":""})",
                            R"({"offset":2,"before":"\n","after":"x"})"}) {
        const auto rejected = decode(hunk);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == Errors::Invalid.code.Value());
    }
    REQUIRE(decode(R"({"offset":1,"before":"\r\n","after":"\n"})").HasValue());
    CHECK(fixture.documents.Snapshot(changed.Value().Identity().instance).Value().SharesStateWith(changed.Value()));
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
}

TEST_CASE("Unified patches reject malformed coordinates and stale or ambiguous input", "[editor][proposal][patch]") {
    Fixture fixture;
    std::vector sources{fixture.code};
    Limits limits;
    std::string patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1 +1 @@\n-int x;\n+int y;\n";
    SECTION("old and new coordinates disagree") {
        patch.replace(patch.find("+1"), 2, "+2");
    }
    SECTION("hunk counts do not match") {
        patch.replace(patch.find("-1"), 2, "-1,2");
    }
    SECTION("range overflows") {
        patch.replace(patch.find("-1"), 2, "-184467440737095516160");
    }
    SECTION("source path escapes root") {
        patch.replace(patch.find("a/code.cpp"), 10, "a/../code.cpp");
    }
    SECTION("different paths are ambiguous in plain unified diff") {
        patch.replace(patch.find("b/code.cpp"), 10, "b/old.cpp");
    }
    SECTION("an offered base is required") {
        sources.clear();
    }
    SECTION("base candidates must be unique") {
        sources.push_back(fixture.code);
    }
    SECTION("binary diff marker is unsupported") {
        patch = "diff --git a/code.cpp b/code.cpp\nGIT binary patch\n";
    }
    SECTION("raw binary bytes are rejected") {
        patch[patch.find('y')] = '\0';
    }
    SECTION("wire budget is checked before scanning") {
        limits.maximumWireBytes = 32;
    }
    SECTION("partial deletion is not a delete-file operation") {
        patch = "--- a/code.cpp\n+++ /dev/null\n";
    }
    CHECK(DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources, limits).HasError());
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
}

TEST_CASE("Unified patch prefix fuzzing rejects incomplete edits", "[editor][proposal][patch]") {
    Fixture fixture;
    const std::array sources{fixture.code};
    constexpr std::string_view patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1 +1 @@\n-int x;\n+int y;\n";
    for (std::size_t bytes = 0; bytes < patch.size(); ++bytes)
        CHECK(DecodeUnifiedPatch(patch.substr(0, bytes), fixture.policy, PatchIdentity(), sources).HasError());
    CHECK(DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources).HasValue());
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
}

TEST_CASE("Patch diagnostics point to malformed input without exposing its contents", "[editor][proposal][patch]") {
    Fixture fixture;
    const std::array sources{fixture.code};
    const auto unified =
        DecodeUnifiedPatch("--- a/code.cpp\n+++ b/code.cpp\n@@ -1 +1 @@\n-secret\n+change\n", fixture.policy, PatchIdentity(), sources);
    REQUIRE(unified.HasError());
    CHECK(unified.ErrorValue().message.find("line 4") != std::string::npos);
    CHECK(unified.ErrorValue().message.find("secret") == std::string::npos);
    const auto structured = DecodeStructuredPatch("{\"version\":1,\"files\":secret}", fixture.policy, PatchIdentity(), sources);
    REQUIRE(structured.HasError());
    CHECK(structured.ErrorValue().message.find("byte") != std::string::npos);
    CHECK(structured.ErrorValue().message.find("secret") == std::string::npos);
}

TEST_CASE("Unified hunks use original offsets across earlier insertions", "[editor][proposal][patch]") {
    Fixture fixture;
    const auto source = fixture.documents.Edit(fixture.code.Identity().instance, {fixture.code.Revision(), 0, 7, "a\nb\nc\nd\n"});
    REQUIRE(source.HasValue());
    const std::array sources{source.Value()};
    constexpr std::string_view patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1,0 +2 @@\n+added\n@@ -3 +4 @@\n-c\n+updated\n";
    const auto decoded = DecodeUnifiedPatch(patch, fixture.policy, PatchIdentity(), sources);
    REQUIRE(decoded.HasValue());
    const auto &edit = std::get<EditFile>(decoded.Value().Files().front());
    REQUIRE(edit.hunks.size() == 2);
    CHECK(edit.hunks[0].offset == 2);
    CHECK(edit.hunks[0].before.empty());
    CHECK(edit.hunks[0].after == "added\n");
    CHECK(edit.hunks[1].offset == 4);
    CHECK(edit.hunks[1].before == "c\n");
    CHECK(ValidateAgainstSnapshot(edit.base, edit.hunks, source.Value()).HasValue());
}

TEST_CASE("Seeded patch mutations never publish an unchecked edit", "[editor][proposal][patch]") {
    Fixture fixture;
    const std::array sources{fixture.code};
    using Decoder = decltype(&DecodeUnifiedPatch);
    const std::array<std::pair<Decoder, std::string_view>, 2> corpus{{
        {&DecodeUnifiedPatch, "--- a/code.cpp\n+++ b/code.cpp\n@@ -1 +1 @@\n-int x;\n+int y;\n"},
        {&DecodeStructuredPatch,
         R"({"version":1,"files":[{"kind":"edit","path":"code.cpp","hunks":[{"offset":4,"before":"x","after":"y"}]}]})"},
    }};
    std::mt19937 random{254};
    for (const auto &[decode, input] : corpus) {
        for (int trial = 0; trial < 256; ++trial) {
            std::string changed{input};
            const auto index = std::uniform_int_distribution<std::size_t>{0, changed.size() - 1}(random);
            changed[index] = static_cast<char>(std::uniform_int_distribution<int>{0, 255}(random));
            const auto result = decode(changed, fixture.policy, PatchIdentity(), sources, Limits{});
            if (result.HasError())
                continue;
            REQUIRE(result.Value().Files().size() == 1);
            REQUIRE(std::holds_alternative<EditFile>(result.Value().Files().front()));
            const auto &edit = std::get<EditFile>(result.Value().Files().front());
            CHECK(fixture.policy.Allows(edit.base.path));
            CHECK(ValidateAgainstSnapshot(edit.base, edit.hunks, fixture.code).HasValue());
        }
    }
    CHECK(fixture.documents.Snapshot(fixture.code.Identity().instance).Value().SharesStateWith(fixture.code));
    CHECK(fixture.Disk("code.cpp") == "int x;\n");
}

TEST_CASE("Untrusted source proposal review changes neither actual buffers history nor disk", "[editor][proposal]") {
    Fixture fixture;
    const auto proposal = fixture.Proposal();
    const auto before = fixture.documents.Snapshot(fixture.code.Identity().instance).Value();
    const auto disk = fixture.Disk("code.cpp");
    const auto history = fixture.documents.History(before.Identity().instance).Value();
    REQUIRE(proposal.Files().size() == 4);
    for (const auto choice : {ReviewChoice::Accept, ReviewChoice::Reject}) {
        const auto decision = Review(proposal, choice, "local.reviewer");
        REQUIRE(decision.HasValue());
        CHECK(decision.Value().digest == proposal.Digest());
        const auto after = fixture.documents.Snapshot(before.Identity().instance).Value();
        CHECK(after.SharesStateWith(before));
        CHECK(after.Revision() == before.Revision());
        CHECK(after.BaseRevision() == before.BaseRevision());
        CHECK(after.Dirty() == before.Dirty());
        CHECK(after.Text() == before.Text());
        CHECK(after.DiskBase() == before.DiskBase());
        CHECK(fixture.documents.History(before.Identity().instance).Value().undoEntries == history.undoEntries);
        CHECK(fixture.Disk("code.cpp") == disk);
        CHECK(fixture.Disk("old.cpp") == "old\n");
        CHECK(fixture.Disk("remove.cpp") == "remove\n");
        CHECK_FALSE(std::filesystem::exists(fixture.project.directory / "src/new.cpp"));
        CHECK_FALSE(std::filesystem::exists(fixture.project.directory / "src/moved.cpp"));
        Security::AgentPolicy security;
        REQUIRE(security.SetProjectTrust(true, 1));
        CHECK(security
                  .EvaluateTool(Security::AgentProviderResidence::Local, {7, proposal.Values().revision, Security::AgentToolRisk::Mutation},
                                1)
                  .reason == Security::AgentPolicyReason::ApprovalRequired);
    }
    const auto encoded = EncodeRecovery(proposal);
    REQUIRE(encoded.HasValue());
    const auto restored = DecodeRecovery(encoded.Value(), fixture.policy);
    REQUIRE(restored.HasValue());
    CHECK(restored.Value().Digest() == proposal.Digest());
    CHECK(fixture.documents.Snapshot(before.Identity().instance).Value().SharesStateWith(before));
}

TEST_CASE("Source proposal bases use actual immutable revisions and exact UTF8 hunk boundaries", "[editor][proposal]") {
    Fixture fixture;
    const auto base = FileBase::Capture(fixture.code).Value();
    const std::array hunks{TextHunk{4, "x", "y"}};
    REQUIRE(ValidateAgainstSnapshot(base, hunks, fixture.code).HasValue());
    const auto changed = fixture.documents.Edit(fixture.code.Identity().instance, {fixture.code.Revision(), 4, 1, "z"});
    REQUIRE(changed.HasValue());
    CHECK(ValidateAgainstSnapshot(base, hunks, changed.Value()).ErrorValue().code.Value() == Errors::StaleBase.code.Value());
    CHECK(ValidateAgainstSnapshot(base, hunks, fixture.code).HasValue());
    CHECK(ValidateAgainstSnapshot(base, std::array{TextHunk{4, "q", "y"}}, fixture.code).HasError());
    CHECK(ValidateAgainstSnapshot(base, std::array{TextHunk{0, "int", "z"}, TextHunk{2, "t", "q"}}, fixture.code).HasError());
    fixture.project.Put("a\xc3\xa9\n", "unicode.cpp");
    const auto unicode =
        fixture.documents.Open(fixture.project.Identity("unicode.cpp", 4), fixture.project.directory / "unicode.cpp").Value();
    CHECK(ValidateAgainstSnapshot(FileBase::Capture(unicode).Value(), std::array{TextHunk{2, "", "x"}}, unicode).HasError());
    CHECK(FileBase::Capture({}).HasError());
}

TEST_CASE("Source proposal policy admits only canonical portable paths and collision-free operations", "[editor][proposal]") {
    Fixture fixture;
    for (const auto text : {"../escape.cpp", "/tmp/outside.cpp", "C:/outside.cpp", "\\server\\outside.cpp", "src/../code.cpp"})
        CHECK(SourceDocumentId::Parse(text).HasError());
    CHECK_FALSE(fixture.policy.Allows(Path("src")));
    for (const auto text : {"src-other/a.cpp", ".git/config", "src/CON", "src/a.", "src/trailing "}) {
        auto draft = fixture.Values();
        draft.files = {CreateFile{Path(text), "x"}};
        CHECK(ChangeSet::Capture(fixture.policy, std::move(draft)).HasError());
    }
    SECTION("case collision") {
        auto draft = fixture.Values();
        draft.files = {CreateFile{Path("src/a.cpp"), "a"}, CreateFile{Path("src/A.cpp"), "b"}};
        CHECK(ChangeSet::Capture(fixture.policy, std::move(draft)).HasError());
    }
    SECTION("rename target collides with another source") {
        auto draft = fixture.Values();
        std::get<RenameFile>(draft.files.back()).destination = Path("code.cpp");
        CHECK(ChangeSet::Capture(fixture.policy, std::move(draft)).HasError());
    }
    SECTION("rename escapes allowed roots") {
        auto draft = fixture.Values();
        std::get<RenameFile>(draft.files.back()).destination = Path("outside.cpp");
        CHECK(ChangeSet::Capture(fixture.policy, std::move(draft)).HasError());
    }
    SECTION("a full set of exact rename endpoints stays bounded") {
        std::vector<PathRule> rules;
        for (std::size_t index = 0; index < 2 * Limits{}.maximumFiles; ++index)
            rules.push_back({Path("src/file-" + std::to_string(index) + ".cpp"), false});
        const auto policy = ProjectPolicy::Capture("p", 1, rules);
        REQUIRE(policy.HasValue());
        CHECK(policy.Value().Allows(rules.back().path));
        CHECK_FALSE(policy.Value().Allows(Path("src/other.cpp")));
        rules.push_back({Path("src/other.cpp"), false});
        CHECK(ProjectPolicy::Capture("p", 1, std::move(rules)).HasError());
    }
    CHECK(ProjectPolicy::Capture("p", 1, {}).HasError());
    CHECK(ProjectPolicy::Capture("p", 0, {{Path("src"), true}}).HasError());
}

TEST_CASE("Source proposals exclude portable device aliases from policy and operation paths", "[editor][proposal]") {
    Fixture fixture;
    for (const auto text :
         {"src/ConIn$", "src/CONOUT$.cpp", "src/clock$/child.cpp", "src/coM\xc2\xb9.cpp", "src/LPT\xc2\xb2/sub.cpp", "src/com\xc2\xb3"}) {
        const auto path = Path(text);
        CHECK_FALSE(fixture.policy.Allows(path));
        CHECK(ProjectPolicy::Capture("p", 1, {{path, false}}).HasError());
        auto draft = fixture.Values();
        draft.files = {CreateFile{path, "text"}};
        CHECK(ChangeSet::Capture(fixture.policy, draft).HasError());
        draft.files = {RenameFile{FileBase::Capture(fixture.old).Value(), path, {}}};
        const auto proposal = ChangeSet::Capture(fixture.policy, std::move(draft));
        REQUIRE(proposal.HasError());
        CHECK(proposal.ErrorValue().code.Value() == Errors::PolicyDenied.code.Value());
    }
    for (const auto text : {"src/com10.cpp", "src/CONIN$-copy", "src/lpt\xc2\xb2-extra.cpp", "src/clock.cpp"})
        CHECK(fixture.policy.Allows(Path(text)));
}

TEST_CASE("Workspace planning reapplies narrower proposal text limits before copying hunks", "[editor][proposal][plan]") {
    Fixture fixture;
    auto draft = fixture.Values();
    const auto destination = Path("src/new.cpp");
    draft.files = {CreateFile{destination, "created\n"},
                   EditFile{FileBase::Capture(fixture.code).Value(), {{0, "int x;\n", "int abc;\n"}}}};
    const auto proposal = ChangeSet::Capture(fixture.policy, draft).Value();
    const std::array observations{SourcePathObservation{fixture.code.Identity().key.source, fixture.code},
                                  SourcePathObservation{destination, SourcePathState::Absent}};

    // The source and disk base use 14 bytes, previews use 17, and both hunk sides plus the create use 24.
    Limits limits;
    limits.maximumTotalTextBytes = 24;
    REQUIRE(ChangeSet::Capture(fixture.policy, draft, limits).HasValue());
    REQUIRE(PlanWorkspaceEdits(proposal, fixture.policy, observations, limits).HasValue());
    REQUIRE(PlanRecoveredWorkspaceEdits(proposal, fixture.policy, observations, limits).HasValue());

    --limits.maximumTotalTextBytes;
    CHECK(ChangeSet::Capture(fixture.policy, draft, limits).HasError());
    for (const auto plan : {PlanWorkspaceEdits, PlanRecoveredWorkspaceEdits}) {
        const auto result = plan(proposal, fixture.policy, observations, limits);
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == Errors::Bounds.code.Value());
    }
    CHECK(fixture.code.IsCurrent());
    CHECK(fixture.code.Text() == "int x;\n");
}

TEST_CASE("Source proposal structure text and arithmetic obey finite exact boundaries", "[editor][proposal]") {
    Fixture fixture;
    auto limits = Limits{};
    limits.maximumFiles = 4;
    limits.maximumTotalTextBytes = 14;
    REQUIRE(ChangeSet::Capture(fixture.policy, fixture.Values(), limits).HasValue());
    --limits.maximumTotalTextBytes;
    CHECK(ChangeSet::Capture(fixture.policy, fixture.Values(), limits).HasError());
    limits = {};
    limits.maximumFiles = 3;
    CHECK(ChangeSet::Capture(fixture.policy, fixture.Values(), limits).HasError());
    auto draft = fixture.Values();
    SECTION("unknown empty edit") {
        std::get<EditFile>(draft.files[1]).hunks.clear();
    }
    SECTION("binary create") {
        std::get<CreateFile>(draft.files[0]).text = std::string(1, '\0');
    }
    SECTION("ASCII delete cannot enter through the typed create contract") {
        std::get<CreateFile>(draft.files[0]).text = std::string(1, '\x7f');
    }
    SECTION("malformed UTF8") {
        std::get<CreateFile>(draft.files[0]).text = "\xc0\xaf";
    }
    SECTION("offset overflow") {
        std::get<EditFile>(draft.files[1]).hunks[0].offset = std::numeric_limits<std::uint64_t>::max();
    }
    SECTION("overlap") {
        std::get<EditFile>(draft.files[1]).hunks = {{0, "int", "a"}, {2, "t", "b"}};
    }
    SECTION("duplicate insertion") {
        std::get<EditFile>(draft.files[1]).hunks = {{0, "", "a"}, {0, "", "b"}};
    }
    SECTION("missing base") {
        std::get<EditFile>(draft.files[1]).base.revision = 0;
    }
    SECTION("oversized provenance") {
        draft.provenance.provider.assign(129, 'a');
    }
    CHECK(ChangeSet::Capture(fixture.policy, std::move(draft)).HasError());
}

TEST_CASE("Proposal recovery is canonical checked versioned and non-authorizing", "[editor][proposal]") {
    Fixture fixture;
    const auto proposal = fixture.Proposal();
    auto reversed = fixture.Values();
    std::ranges::reverse(reversed.files);
    const auto ordered = ChangeSet::Capture(fixture.policy, std::move(reversed));
    REQUIRE(ordered.HasValue());
    CHECK(ordered.Value().Digest() == proposal.Digest());
    const auto encoded = EncodeRecovery(proposal).Value();
    CHECK(EncodeRecovery(DecodeRecovery(encoded, fixture.policy).Value()).Value() == encoded);
    const auto changedPolicy = ProjectPolicy::Capture("project.one", 4, {{Path("code.cpp"), false}, {Path("src"), true}}).Value();
    CHECK(DecodeRecovery(encoded, changedPolicy).ErrorValue().code.Value() == Errors::PolicyDenied.code.Value());
    auto exact = Limits{};
    exact.maximumWireBytes = encoded.size();
    CHECK(EncodeRecovery(proposal, exact).HasValue());
    --exact.maximumWireBytes;
    CHECK(EncodeRecovery(proposal, exact).HasError());
    CHECK(DecodeRecovery(encoded.substr(0, encoded.size() - 1), fixture.policy).HasError());
    auto root = Json::parse(encoded);
    SECTION("future version") {
        root["version"] = std::uint64_t{2};
    }
    SECTION("unknown operation") {
        root["payload"]["files"][0]["kind"] = "provider-unified-diff";
        Seal(root);
    }
    SECTION("inconsistent commitment") {
        root["payload"]["id"] = "tampered";
    }
    SECTION("unknown payload field") {
        root["payload"]["rawPatch"] = "untrusted provider syntax";
        Seal(root);
    }
    SECTION("negative offset") {
        root["payload"]["files"][0]["hunks"][0]["offset"] = -1;
        Seal(root);
    }
    CHECK(DecodeRecovery(root.dump(), fixture.policy).HasError());
    std::string duplicate = encoded;
    const auto at = duplicate.find("\"version\":1");
    REQUIRE(at != std::string::npos);
    duplicate.replace(at, 11, "\"version\":1,\"version\":1");
    CHECK(DecodeRecovery(duplicate, fixture.policy).HasError());
    CHECK(DecodeRecovery(std::string(100, '[') + "0" + std::string(100, ']'), fixture.policy).HasError());
}

TEST_CASE("Proposal recovery bounds parsed structure under the caller's limits", "[editor][proposal]") {
    Fixture fixture;
    auto draft = fixture.Values();
    draft.files = {std::move(draft.files.back())};
    Limits limits{.maximumFiles = 1, .maximumHunksPerFile = 1};
    const auto proposal = ChangeSet::Capture(fixture.policy, std::move(draft), limits);
    REQUIRE(proposal.HasValue());
    const auto encoded = EncodeRecovery(proposal.Value(), limits);
    REQUIRE(encoded.HasValue());
    const auto decoded = DecodeRecovery(encoded.Value(), fixture.policy, limits);
    REQUIRE(decoded.HasValue());
    CHECK(decoded.Value().Digest() == proposal.Value().Digest());

    auto oversized = Json::parse(encoded.Value());
    oversized["payload"]["files"][0]["hunks"] = std::vector(128, 0);
    // The event limit must stop decoding before commitment validation.
    const auto rejected = DecodeRecovery(oversized.dump(), fixture.policy, limits);
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == Errors::Bounds.code.Value());
    CHECK(fixture.Disk("old.cpp") == "old\n");
}

TEST_CASE("Review application and durable save receipts remain distinct with redacted audit", "[editor][proposal]") {
    Fixture fixture;
    const auto proposal = fixture.Proposal();
    const auto review = Review(proposal, ReviewChoice::Accept, "local.reviewer").Value();
    ApplicationReceipt application{proposal.Values().id, proposal.Values().revision, proposal.Digest()};
    DiskSaveReceipt save{application.proposal, application.revision, application.digest, DiskSaveState::Durable};
    CHECK(ValidateReceipts(proposal, application, save).HasError());
    application.state = ApplicationState::AppliedToWorkspace;
    application.appliedOperations = 4;
    REQUIRE(ValidateReceipts(proposal, application, save).HasValue());
    const auto record = Audit(proposal, review, application, save);
    REQUIRE(record.HasValue());
    const auto encoded = EncodeAudit(record.Value());
    REQUIRE(encoded.HasValue());
    CHECK(encoded.Value().find("code.cpp") == std::string::npos);
    CHECK(encoded.Value().find("hello") == std::string::npos);
    CHECK(encoded.Value().find("provider.one") == std::string::npos);
    CHECK(encoded.Value().find("proposal.one") == std::string::npos);
    const auto decoded = DecodeAudit(encoded.Value());
    REQUIRE(decoded.HasValue());
    CHECK(decoded.Value().operationCounts == std::array<std::uint32_t, 4>{1, 1, 1, 1});
    CHECK(decoded.Value().review == ReviewChoice::Accept);
    CHECK(decoded.Value().application == ApplicationState::AppliedToWorkspace);
    CHECK(decoded.Value().save == DiskSaveState::Durable);
    application.state = ApplicationState::PartiallyApplied;
    application.appliedOperations = 1;
    CHECK(ValidateReceipts(proposal, application).HasValue());
    CHECK(ValidateReceipts(proposal, application, save).HasError());
    auto stale = review;
    ++stale.revision;
    CHECK(Audit(proposal, stale).HasError());
    CHECK(Review(proposal, static_cast<ReviewChoice>(255), "local").HasError());
    auto wire = Json::parse(encoded.Value());
    wire["version"] = std::uint64_t{2};
    CHECK(DecodeAudit(wire.dump()).ErrorValue().code.Value() == Errors::UnsupportedVersion.code.Value());
    wire = Json::parse(encoded.Value());
    wire["hunks"] = "secret";
    CHECK(DecodeAudit(wire.dump()).HasError());
}

TEST_CASE("Proposal hunks check final simultaneous size and protect the source BOM", "[editor][proposal]") {
    Fixture fixture;
    auto draft = fixture.Values();
    draft.files = {EditFile{FileBase::Capture(fixture.code).Value(), {{0, "", "abcdef"}, {1, "nt x;\n", ""}}}};
    auto limits = Limits{};
    limits.maximumTextBytes = 7;
    const auto proposal = ChangeSet::Capture(fixture.policy, draft, limits);
    REQUIRE(proposal.HasValue());
    const auto &edit = std::get<EditFile>(proposal.Value().Files().front());
    CHECK(ValidateAgainstSnapshot(edit.base, edit.hunks, fixture.code).HasValue());
    fixture.project.Put("\xef\xbb\xbfint x;\n", "bom.cpp");
    const auto bom = fixture.documents.Open(fixture.project.Identity("bom.cpp", 4), fixture.project.directory / "bom.cpp").Value();
    const auto policy = ProjectPolicy::Capture("project.one", 3, {{Path("bom.cpp"), false}}).Value();
    draft.files = {EditFile{FileBase::Capture(bom).Value(), {{0, "", "x"}}}};
    CHECK(ChangeSet::Capture(policy, draft).HasError());
    auto rejected = Review(fixture.Proposal(), ReviewChoice::Reject, "local").Value();
    const auto original = fixture.Proposal();
    ApplicationReceipt applied{original.Values().id, original.Values().revision, original.Digest(), ApplicationState::AppliedToWorkspace,
                               4};
    CHECK(Audit(original, rejected, applied).HasError());
}
