#include "Horo/Runtime/Ui/UiAccessibilityReview.h"
#include "UiAccessibilityTestUtils.h"

namespace Horo::Runtime::Ui {
    TEST_CASE("Accessibility review follows renamed labels in retained order without replacing explicit names",
              "[runtime_ui][accessibility][review][labels]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        fixture.nodes[2].name = {"\u00A0", UiAccessibilityTextSource::ResolvedMessage};
        fixture.nodes[1].role = UiAccessibilityRole::Group;
        fixture.nodes[1].name = {};
        const std::array links{UiAccessibilityRelationInput{UiAccessibilityRelationKind::LabelledBy, fixture.nodes[3].element}};
        fixture.nodes[1].relations = links;
        fixture.nodes[0].relations = links;
        std::swap(fixture.nodes[1], fixture.nodes[3]);

        const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE(publisher.Publish(first).HasValue());
        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        REQUIRE(log.Record(first, publisher).Value() == 4);
        CHECK(log.Entry(0)->Name() == "Main menu");
        CHECK(log.Entry(2)->Name() == "Open inventory");
        CHECK(first.Nodes()[2].name.offset == first.Nodes()[3].name.offset);
        CHECK(first.Nodes()[2].name.source == UiAccessibilityTextSource::UserContent);

        fixture.nodes[1].name = {"Envanteri aç", UiAccessibilityTextSource::ResolvedMessage};
        const auto next = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
        REQUIRE(publisher.Publish(next).HasValue());
        REQUIRE(log.Record(next, publisher).Value() == 3);
        CHECK(log.Entry(5)->node == next.Nodes()[2].id);
        CHECK(log.Entry(5)->properties == static_cast<std::uint32_t>(UiAccessibilityProperty::Name));
        CHECK(log.Entry(5)->Name() == "Envanteri aç");
        CHECK(first.Text(first.Nodes()[2].name) == "Open inventory");
        log.SetEnabled(true);
        REQUIRE(log.Record(next, publisher).Value() == 3);
        CHECK(log.Entry(1)->Name().empty());
    }

    TEST_CASE("Accessibility QA journal requires the exact adopted publication even when revisions and nodes match",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto independentExtractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        const auto published = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        fixture.nodes[0].name = {"Different publication", UiAccessibilityTextSource::UserContent};
        const auto independent = independentExtractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE_FALSE(publisher.IsCurrentSnapshot(published));
        REQUIRE(publisher.Publish(published).HasValue());
        REQUIRE(publisher.IsCurrentSnapshot(published));
        const auto copiedLease = published;
        REQUIRE(publisher.IsCurrentSnapshot(copiedLease));
        REQUIRE_FALSE(publisher.IsCurrentSnapshot(independent));
        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        REQUIRE(log.Record(independent, publisher).HasError());
        REQUIRE(log.Size() == 0);
        REQUIRE(log.Record(copiedLease, publisher).HasValue());
        REQUIRE(log.Entry(0)->Name() == "Main menu");
        publisher.Retire();
        REQUIRE_FALSE(publisher.IsCurrentSnapshot(copiedLease));
        REQUIRE(log.Record(copiedLease, publisher).HasError());
        REQUIRE(log.Size() == 4);
    }

    TEST_CASE("Accessibility QA log rejects moved snapshot leases and omits oversized text without UTF-8 truncation",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        const std::string oversized(300, 'x');
        fixture.nodes[0].name = {oversized, UiAccessibilityTextSource::UserContent};
        auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE(publisher.Publish(snapshot).HasValue());
        auto retained = std::move(snapshot);
        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        REQUIRE(log.Record(snapshot, publisher).HasError());
        REQUIRE(log.Size() == 0);
        REQUIRE(log.Record(retained, publisher).HasValue());
        REQUIRE(log.Entry(0)->textOmitted);
        REQUIRE(log.Entry(0)->Name().empty());
    }

    TEST_CASE("Accessibility QA log suppresses retained retries without conflating independent publishers",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto firstPublisher = MakePublisher(tree);
        auto secondPublisher = MakePublisher(tree);
        ProjectionFixture fixture;
        const auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE(firstPublisher.Publish(snapshot).HasValue());
        REQUIRE(secondPublisher.Publish(snapshot).HasValue());

        UiAccessibilityReviewLog log;
        log.SetEnabled(true);
        REQUIRE(log.Record(snapshot, firstPublisher).Value() == 4);
        REQUIRE(log.Record(snapshot, secondPublisher).Value() == 4);
        auto movedPublisher = std::move(firstPublisher);
        CHECK(log.Record(snapshot, movedPublisher).Value() == 0);
        CHECK(log.Record(snapshot, secondPublisher).Value() == 0);
        CHECK(log.Size() == 8);
        CHECK(log.Overwritten() == 0);

        log.Clear();
        CHECK(log.Record(snapshot, movedPublisher).Value() == 4);
        CHECK(log.Size() == 4);
    }

    TEST_CASE("Accessibility QA log is opt-in, owns copied content and never acknowledges delivery",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree, 3);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE(publisher.Publish(first).HasValue());
        UiAccessibilityReviewLog log;
        REQUIRE(log.Record(first, publisher).Value() == 0);
        REQUIRE(log.Size() == 0);
        log.SetEnabled(true);
        REQUIRE(log.Record(first, publisher).Value() == 4);
        REQUIRE(log.Entry(0)->Name().empty());
        log.SetEnabled(true, true);
        REQUIRE(log.Size() == 0);
        REQUIRE(log.Record(first, publisher).Value() == 4);
        REQUIRE(log.Entry(0)->Name() == "Main menu");
        fixture.nodes[0].name = {"Changed menu", UiAccessibilityTextSource::ResolvedMessage};
        fixture.nodes[2].value.number = 0.75;
        fixture.nodes[2].range.current = 0.75;
        fixture.nodes[2].state = UiAccessibilityStateFlag::Focusable | UiAccessibilityStateFlag::Focused;
        const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
        REQUIRE(publisher.Publish(second).HasValue());
        REQUIRE(log.Record(first, publisher).HasError());
        REQUIRE(log.Size() == 4);
        REQUIRE(log.Record(second, publisher).Value() == 3);
        REQUIRE(log.Entry(0)->Name() == "Main menu");
        REQUIRE(log.Entry(5)->number == 0.75);
        REQUIRE(log.Entry(6)->kind == UiAccessibilityChangeKind::Focus);
        REQUIRE(publisher.Announcements().empty());
        log.SetEnabled(false);
        REQUIRE(log.Size() == 0);
        REQUIRE(log.Entry(0) == nullptr);
    }

    TEST_CASE("Accessibility review captures range and checked state updates without requiring duplicate scalar values",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        auto &slider = fixture.nodes[2];
        auto &toggle = fixture.nodes[3];
        slider.value = {};
        toggle.role = UiAccessibilityRole::Toggle;
        toggle.actions = {};
        const auto initial = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE(publisher.Publish(initial).HasValue());
        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        REQUIRE(log.Record(initial, publisher).Value() == 4);
        CHECK(log.Entry(2)->valueKind == UiAccessibilityValueKind::Number);
        CHECK(log.Entry(2)->number == 0.5);
        CHECK(log.Entry(3)->valueKind == UiAccessibilityValueKind::Boolean);
        CHECK_FALSE(log.Entry(3)->boolean);

        slider.range.current = 0.75;
        toggle.state = UiAccessibilityStateFlag::Checked;
        const auto changed = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
        REQUIRE(publisher.Publish(changed).HasValue());
        REQUIRE(log.Record(changed, publisher).Value() == 2);
        CHECK(log.Entry(4)->number == 0.75);
        CHECK(log.Entry(5)->boolean);
        CHECK(log.Entry(2)->number == 0.5);
        CHECK_FALSE(log.Entry(3)->boolean);

        log.SetEnabled(true);
        REQUIRE(log.Record(changed, publisher).Value() == 2);
        CHECK(log.Entry(0)->number == 0.0);
        CHECK_FALSE(log.Entry(1)->boolean);
        CHECK(log.Entry(1)->Name().empty());
    }

    TEST_CASE("Accessibility review preserves opt-in item selection changes without duplicate checked flags",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        auto &item = fixture.nodes[3];
        item.hasSelection = true;
        item.selection = {UiAccessibilitySelectionMode::Single, false, 1, 3};
        SECTION("Radio") {
            item.role = UiAccessibilityRole::Radio;
        }
        SECTION("Tab") {
            item.role = UiAccessibilityRole::TabItem;
        }

        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        const auto initial = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        REQUIRE(publisher.Publish(initial).HasValue());
        REQUIRE(log.Record(initial, publisher).Value() == 4);
        CHECK(log.Entry(3)->valueKind == UiAccessibilityValueKind::Boolean);
        CHECK_FALSE(log.Entry(3)->boolean);

        item.selection.selected = true;
        item.state = UiAccessibilityStateFlag::Selected;
        const auto selected = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
        REQUIRE(publisher.Publish(selected).HasValue());
        REQUIRE(log.Record(selected, publisher).Value() == 1);
        CHECK(log.Entry(4)->valueKind == UiAccessibilityValueKind::Boolean);
        CHECK(log.Entry(4)->boolean);
        CHECK_FALSE(log.Entry(3)->boolean);

        log.SetEnabled(true);
        REQUIRE(log.Record(selected, publisher).Value() == 1);
        CHECK_FALSE(log.Entry(0)->boolean);
        CHECK(log.Entry(0)->Name().empty());
    }

    TEST_CASE("Accessibility QA preserves announcement identity and priority without text consent",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        ProjectionFixture fixture;
        const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        const std::array events{
            UiAccessibilityAnnouncementInput{{11}, first.Nodes()[0].id, UiAccessibilityAnnouncementPolicy::Polite, {"Ready", {}}},
            UiAccessibilityAnnouncementInput{{12}, first.Nodes()[0].id, UiAccessibilityAnnouncementPolicy::Assertive, {"Busy", {}}}};
        for (const auto budget : {1U, 8U}) {
            auto publisher = MakePublisher(tree, {.changes = budget});
            REQUIRE(publisher.Publish(first, events).HasValue());
            UiAccessibilityReviewLog log;
            log.SetEnabled(true);
            const auto offset = budget == 1 ? 1U : 4U;
            REQUIRE(log.Record(first, publisher).Value() == offset + events.size());
            for (std::size_t index = 0; index < events.size(); ++index) {
                const auto *entry = log.Entry(offset + index);
                REQUIRE(entry);
                CHECK(entry->announcement == events[index].id);
                CHECK(entry->policy == events[index].policy);
                CHECK(entry->Name().empty());
                CHECK(entry->Text().empty());
            }
        }
    }

    TEST_CASE("Accessibility QA records only newly retained announcements when the semantic delta overflows",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree, {.changes = 1});
        ProjectionFixture fixture;
        const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        std::array events{UiAccessibilityAnnouncementInput{{1}, first.Nodes()[0].id, UiAccessibilityAnnouncementPolicy::Polite,
                                                           {"Ready", {}}}};
        REQUIRE(publisher.Publish(first, events).HasValue());
        REQUIRE(publisher.Status() == UiAccessibilityChangeStatus::Resynchronize);
        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        REQUIRE(log.Record(first, publisher).Value() == 2);
        CHECK(log.Entry(0)->kind == UiAccessibilityChangeKind::Resynchronize);
        CHECK(log.Entry(1)->kind == UiAccessibilityChangeKind::Announcement);
        CHECK(log.Entry(1)->Text() == "Ready");

        fixture.nodes[0].name = {"New menu", UiAccessibilityTextSource::ResolvedMessage};
        const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
        events[0].id = {2};
        events[0].text.text = "Busy";
        REQUIRE(publisher.Publish(second, events).HasValue());
        REQUIRE(publisher.Status() == UiAccessibilityChangeStatus::Resynchronize);
        const auto before = accessibilityAllocations.load();
        const auto recorded = log.Record(second, publisher);
        const auto after = accessibilityAllocations.load();
        CHECK(before == after);
        REQUIRE(recorded.Value() == 2);
        CHECK(log.Entry(3)->Name() == "New menu");
        CHECK(log.Entry(3)->Text() == "Busy");
        CHECK(log.Record(second, publisher).Value() == 0);
        REQUIRE(publisher.Announcements().size() == 2);
        REQUIRE(publisher.Acknowledge(publisher.Announcements().back().cursor).HasValue());
        CHECK(log.Entry(1)->Text() == "Ready");
        CHECK(log.Entry(3)->Text() == "Busy");
        log.Clear();
        CHECK(log.Record(second, publisher).Value() == 1);
    }

    TEST_CASE("Accessibility QA resync retains the adopted focus before pending announcement evidence",
              "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree);
        auto publisher = MakePublisher(tree, {.changes = 1});
        ProjectionFixture fixture;
        fixture.nodes[2].state = UiAccessibilityStateFlag::Focusable | UiAccessibilityStateFlag::Focused;
        const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
        const std::array events{
            UiAccessibilityAnnouncementInput{{11}, first.Nodes()[0].id, UiAccessibilityAnnouncementPolicy::Polite, {"Ready", {}}},
            UiAccessibilityAnnouncementInput{{12}, first.Nodes()[0].id, UiAccessibilityAnnouncementPolicy::Assertive, {"Busy", {}}}};
        REQUIRE(publisher.Publish(first, events).HasValue());
        REQUIRE(publisher.Status() == UiAccessibilityChangeStatus::Resynchronize);
        REQUIRE(publisher.Acknowledge(publisher.Announcements().front().cursor).HasValue());
        UiAccessibilityReviewLog log;
        for (const bool capture : {false, true}) {
            log.SetEnabled(true, capture);
            const auto before = accessibilityAllocations.load();
            const auto recorded = log.Record(first, publisher);
            CHECK(before == accessibilityAllocations.load());
            REQUIRE(recorded.Value() == 2);
            const auto &resync = *log.Entry(0);
            CHECK(resync.kind == UiAccessibilityChangeKind::Resynchronize);
            CHECK(resync.node == first.Nodes()[2].id);
            CHECK(resync.role == UiAccessibilityRole::Slider);
            CHECK(resync.Name() == (capture ? "Volume" : ""));
            CHECK(resync.number == (capture ? 0.5 : 0.0));
            CHECK(log.Entry(1)->announcement == events[1].id);
            CHECK(log.Record(first, publisher).Value() == 0);
        }
        fixture.nodes[2].state = UiAccessibilityState{UiAccessibilityStateFlag::Focusable};
        const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
        REQUIRE(publisher.Publish(second).HasValue());
        REQUIRE(publisher.Status() == UiAccessibilityChangeStatus::Resynchronize);
        REQUIRE(log.Record(second, publisher).Value() == 1);
        CHECK_FALSE(log.Entry(2)->node.IsValid());
        CHECK(log.Entry(2)->Name().empty());
        CHECK(log.Entry(0)->Name() == "Volume");
    }

    TEST_CASE("Accessibility QA journal overwrites only diagnostics within its fixed capacity", "[runtime_ui][accessibility][review]") {
        auto tree = MakeTree();
        auto extractor = MakeExtractor(tree, 3);
        auto publisher = MakePublisher(tree);
        ProjectionFixture fixture;
        UiAccessibilityReviewLog log;
        log.SetEnabled(true, true);
        std::size_t observed = 0;
        for (std::uint64_t revision = 1; revision <= 100; ++revision) {
            fixture.nodes[0].name = {revision % 2 ? "Odd menu" : "Even menu", UiAccessibilityTextSource::ResolvedMessage};
            const auto snapshot = extractor.Extract(tree, Descriptor(tree, revision), fixture.View()).Value();
            REQUIRE(publisher.Publish(snapshot).HasValue());
            observed += log.Record(snapshot, publisher).Value();
        }
        REQUIRE(log.Size() == UiAccessibilityReviewLog::Capacity);
        REQUIRE(log.Overwritten() == observed - UiAccessibilityReviewLog::Capacity);
        REQUIRE(log.Entry(log.Size() - 1)->Name() == "Even menu");
        REQUIRE(log.Entry(log.Size()) == nullptr);
        log.Clear();
        REQUIRE(log.Size() == 0);
        REQUIRE(log.Overwritten() == 0);
    }
}  // namespace Horo::Runtime::Ui
