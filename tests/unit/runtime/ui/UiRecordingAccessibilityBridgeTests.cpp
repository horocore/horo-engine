#include "Horo/Platform/AccessibilityBridge.h"
#include "Horo/Runtime/Ui/UiPresentationReceipt.h"
#include "UiAccessibilityTestUtils.h"

#include <algorithm>

namespace Horo::Runtime::Ui {
    namespace {
        using Admission = Platform::AccessibilityEnqueueResult;

        UiPresentationReceipt Presented(const UiAccessibilitySnapshot &snapshot, const std::uint64_t revision = 1) {
            const auto &source = snapshot.Descriptor();
            return {{source.canvas.ownership, 9, 1},  source.canvas,
                    source.interactionRevision,       UiRenderSnapshotRevision::Create(revision).Value(),
                    UiPresentationOutcome::Presented, UiPresentationReason::None};
        }

        /** @brief Single-session, owner-thread test dispatcher. Queue admission never simulates native speech. */
        class RecordingPlatformAccessibilityBridge final : public Platform::IPlatformAccessibilityBridge {
            struct Record {
                UiAccessibilityAnnouncementCursor cursor;
                UiAccessibilityAnnouncementPolicy policy{};
                std::array<char, 32> bytes{};
                std::size_t length{};
            };

        public:
            explicit RecordingPlatformAccessibilityBridge(const UiPresentedInteractionState &view) : view_(view) {}

            Platform::AccessibilityBridgeDescriptor Descriptor() const noexcept override {
                return {.capability = Platform::AccessibilityBridgeCapability::Unavailable,
                        .sessionGeneration = 1,
                        .minimumSemanticSchema = CurrentUiAccessibilitySchemaVersion,
                        .maximumSemanticSchema = CurrentUiAccessibilitySchemaVersion,
                        .maximumQueuedMessages = records_.size(),
                        .maximumQueuedBytes = sizeof(records_)};
            }

            Admission Submit(const UiAccessibilitySnapshot &snapshot, const UiAccessibilityChangePublisher &publisher,
                             const UiPresentationReceipt &receipt) noexcept override {
                if (closed_)
                    return Admission::ShuttingDown;
                if (!publisher.MatchesPresentation(snapshot, receipt, view_))
                    return Admission::StaleGeneration;
                const auto queue = publisher.Announcements();
                if (count_ || completion_ || queue.size() > records_.size())
                    return Admission::QueueFull;
                for (const auto &entry : queue) {
                    if (entry.cursor.generation.Value() != Descriptor().sessionGeneration)
                        return Admission::StaleGeneration;
                    if (publisher.AnnouncementText(entry.cursor).size() > records_.front().bytes.size())
                        return Admission::QueueFull;
                }
                for (const auto &entry : queue) {
                    if (entry.cursor.sequence <= completed_)
                        continue;
                    auto &record = records_[count_++];
                    const auto text = publisher.AnnouncementText(entry.cursor);
                    record.cursor = entry.cursor;
                    record.policy = entry.policy;
                    record.length = text.size();
                    std::ranges::copy(text, record.bytes.begin());
                }
                return Admission::Accepted;
            }

            /** @brief Advance one scheduler turn, recording a cumulative completion even for observed cancellations. */
            void Dispatch() noexcept {
                if (!count_)
                    return;
                completion_ = records_[count_ - 1].cursor;
                completed_ = completion_->sequence;
                count_ = 0;
            }

            std::string_view Text(const std::size_t index) const noexcept {
                const auto &record = records_[index];
                return {record.bytes.data(), record.length};
            }

            bool TryDequeueAction(UiAccessibilityActionRequest &) noexcept override {
                return false;
            }

            bool TryDequeueAnnouncementCompletion(UiAccessibilityAnnouncementCursor &cursor) noexcept override {
                if (!completion_)
                    return false;
                cursor = *completion_;
                completion_.reset();
                return true;
            }

            void Shutdown() noexcept override {
                closed_ = true;
                records_ = {};
                count_ = 0;
            }

        private:
            const UiPresentedInteractionState &view_;
            std::array<Record, 2> records_{};
            std::optional<UiAccessibilityAnnouncementCursor> completion_;
            std::uint64_t completed_{};
            std::size_t count_{};
            bool closed_{};
        };

        TEST_CASE("Accessibility presentation requires the exact published lease and current view completion",
                  "[runtime_ui][accessibility][platform]") {
            auto tree = MakeTree();
            ProjectionFixture fixture;
            auto publisher = MakePublisher(tree);
            auto extractor = MakeExtractor(tree);
            const auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            const auto receipt = Presented(snapshot);
            auto view = UiPresentedInteractionState::Create(receipt.view, receipt.canvas).Value();
            RecordingPlatformAccessibilityBridge bridge{view};
            REQUIRE(view.Apply(receipt).HasValue());
            CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::StaleGeneration);
            REQUIRE(publisher.Publish(snapshot).HasValue());
            CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::Accepted);
            const auto foreign = MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()).Value();
            CHECK(bridge.Submit(foreign, publisher, receipt) == Admission::StaleGeneration);
            auto next = Presented(snapshot, 2);
            SECTION("skipped frame with unchanged interaction") {
                next.outcome = UiPresentationOutcome::Skipped;
                next.reason = UiPresentationReason::Suppressed;
            }
            SECTION("failed frame") {
                next.outcome = UiPresentationOutcome::Failed;
                next.reason = UiPresentationReason::ExecutionFailure;
            }
            SECTION("different interaction generation") {
                next.interactionRevision = UiInteractionRevision::Create(8).Value();
            }
            SECTION("different canvas with the same interaction and render revisions") {
                next.canvas = {Owner(), 10, 1};
                view = UiPresentedInteractionState::Create(next.view, next.canvas).Value();
            }
            SECTION("different view") {
                view = UiPresentedInteractionState::Create({Owner(), 10, 1}, receipt.canvas).Value();
                auto other = receipt;
                other.view = view.View();
                REQUIRE(view.Apply(other).HasValue());
                CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::StaleGeneration);
                next.view = other.view;
                next.interactionRevision = UiInteractionRevision::Create(8).Value();
            }
            REQUIRE(view.Apply(next).HasValue());
            CHECK(bridge.Submit(snapshot, publisher, next) == Admission::StaleGeneration);
            CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::StaleGeneration);
            if (next.outcome != UiPresentationOutcome::Presented) {
                CHECK(view.LastPresentedInteraction() == receipt.interactionRevision);
                const auto conflicting = Presented(snapshot, 2);
                REQUIRE(view.Apply(conflicting).HasError());
                CHECK(bridge.Submit(snapshot, publisher, conflicting) == Admission::StaleGeneration);
                const auto retry = Presented(snapshot, 3);
                REQUIRE(view.Apply(retry).HasValue());
                CHECK(bridge.Submit(snapshot, publisher, retry) == Admission::Accepted);
            }
        }

        TEST_CASE("Recording bridge copies retained speech, respects backpressure and drains completions on shutdown",
                  "[runtime_ui][accessibility][platform]") {
            auto tree = MakeTree();
            ProjectionFixture fixture;
            auto publisher = MakePublisher(tree, {.changes = 1});
            auto extractor = MakeExtractor(tree);
            const auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            const auto receipt = Presented(snapshot);
            auto view = UiPresentedInteractionState::Create(receipt.view, receipt.canvas).Value();
            REQUIRE(view.Apply(receipt).HasValue());
            RecordingPlatformAccessibilityBridge bridge{view};
            REQUIRE(bridge.Descriptor().capability == Platform::AccessibilityBridgeCapability::Unavailable);
            const auto event = [&](std::uint64_t occurrence, std::string_view text) {
                return UiAccessibilityAnnouncementInput{{occurrence},
                                                        snapshot.Nodes()[3].id,
                                                        UiAccessibilityAnnouncementPolicy::Polite,
                                                        {text, UiAccessibilityTextSource::ResolvedMessage}};
            };
            SECTION("one oversized occurrence rejects the entire batch") {
                const std::array oversized{event(1, "First"), event(2, "This announcement exceeds the test adapter byte budget")};
                REQUIRE(publisher.Publish(snapshot, oversized).HasValue());
                CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::QueueFull);
                bridge.Dispatch();
                UiAccessibilityAnnouncementCursor untouched{};
                CHECK_FALSE(bridge.TryDequeueAnnouncementCompletion(untouched));
                CHECK(bridge.Text(0).empty());
                CHECK(publisher.Announcements().size() == 2);
            }
            SECTION("admitted batch") {
                const std::array events{event(1, "First"), event(2, "İkinci")};
                REQUIRE(publisher.Publish(snapshot, events).HasValue());
                REQUIRE(publisher.Announcements().size() == 2);
                const auto last = publisher.Announcements().back().cursor;
                UiAccessibilityAnnouncementCursor cursor{};
                SECTION("resubmission before acknowledgment cannot duplicate completed speech") {
                    REQUIRE(bridge.Submit(snapshot, publisher, receipt) == Admission::Accepted);
                    bridge.Dispatch();
                    REQUIRE(bridge.TryDequeueAnnouncementCompletion(cursor));
                    REQUIRE(cursor == last);
                    REQUIRE(bridge.Submit(snapshot, publisher, receipt) == Admission::Accepted);
                    bridge.Dispatch();
                    CHECK_FALSE(bridge.TryDequeueAnnouncementCompletion(cursor));
                    REQUIRE(publisher.Acknowledge(cursor).HasValue());
                }
                SECTION("shutdown before dispatch does not fabricate completion") {
                    REQUIRE(bridge.Submit(snapshot, publisher, receipt) == Admission::Accepted);
                    bridge.Shutdown();
                    bridge.Dispatch();
                    CHECK_FALSE(bridge.TryDequeueAnnouncementCompletion(cursor));
                    CHECK(publisher.Announcements().size() == 2);
                }
                SECTION("drain after dispatch") {
                    SECTION("cancelled prefix cannot replay its original speech") {
                        fixture.nodes[3].state = UiAccessibilityStateFlag::Disabled;
                        const auto updated = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
                        REQUIRE(publisher.Publish(updated).HasValue());
                        CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::StaleGeneration);
                        REQUIRE(bridge.Submit(updated, publisher, receipt) == Admission::Accepted);
                        CHECK(bridge.Text(0).empty());
                        CHECK(bridge.Text(1).empty());
                        bridge.Dispatch();
                    }
                    SECTION("retirement releases publisher storage independently of the recorded copy") {
                        const auto before = accessibilityAllocations.load();
                        const auto result = bridge.Submit(snapshot, publisher, receipt);
                        const auto after = accessibilityAllocations.load();
                        REQUIRE(result == Admission::Accepted);
                        CHECK(after == before);
                        CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::QueueFull);
                        CHECK_FALSE(bridge.TryDequeueAnnouncementCompletion(cursor));
                        CHECK(cursor.sequence == 0);
                        bridge.Dispatch();
                        publisher.Retire();
                        CHECK(bridge.Text(0) == "First");
                        CHECK(bridge.Text(1) == "İkinci");
                        CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::StaleGeneration);
                    }
                    bridge.Shutdown();
                    CHECK(bridge.Submit(snapshot, publisher, receipt) == Admission::ShuttingDown);
                    REQUIRE(bridge.TryDequeueAnnouncementCompletion(cursor));
                    CHECK(cursor == last);
                    REQUIRE(publisher.Acknowledge(cursor).HasValue());
                    CHECK(publisher.Announcements().empty());
                    CHECK_FALSE(bridge.TryDequeueAnnouncementCompletion(cursor));
                    CHECK(cursor == last);
                }
            }
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
