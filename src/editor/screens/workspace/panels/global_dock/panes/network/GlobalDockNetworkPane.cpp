#include "editor/screens/workspace/panels/global_dock/panes/network/GlobalDockNetworkPane.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneLayout.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <tuple>
#include <type_traits>

namespace Horo::Editor {
    namespace {
        constexpr std::array PreviewKeys{"preview.clear", "preview.congested", "preview.blackout", "preview.lag_spike",
                                         "preview.pause_traffic"};
        static_assert(PreviewKeys.size() == static_cast<std::size_t>(Application::NetworkPreviewAction::Count));
        constexpr std::array ViewKeys{"connections", "replication", "rpc",    "prediction", "interest",
                                      "trace",       "divergence",  "budget", "rpc_log",    "objects"};

        /** @brief Returns closed localizable transport states; connectivity never implies gameplay admission. */
        const char *EventKey(const Network::NetworkTransportEventKind event) {
            using enum Network::NetworkTransportEventKind;
            switch (event) {
                case ListenerReady:
                    return "event.listener";
                case Accepted:
                    return "event.accepted";
                case Connected:
                    return "event.connected";
                case PacketReceived:
                    return "event.received";
                case Closed:
                    return "event.closed";
                case Failed:
                    return "event.failed";
            }
            return "unavailable";
        }

        /** @brief Identifies an exact occurrence across authority replacements and slot reuse. */
        std::string Occurrence(Network::NetworkObjectId object) {
            return std::format("{}:{}:{}", object.Epoch().Value(), object.Slot(), object.Generation());
        }

        /** @brief Maps only validated diagnostic reasons to localized display text. */
        const std::string &BudgetReason(Network::NetworkBudgetOutcome reason, const EditorGuiContext &context) {
            constexpr std::array keys{"unavailable",  "reason.selected", "reason.oversized", "reason.reserved", "reason.messages",
                                      "reason.bytes", "reason.fields",   "reason.work",      "reason.tokens"};
            static_assert(keys.size() == static_cast<std::size_t>(Network::NetworkBudgetOutcome::Count));
            const auto index = static_cast<std::size_t>(reason);
            return GlobalDockNetworkPane::kTextScope.Text(context.localization, index < keys.size() ? keys[index] : keys[0]);
        }

        /** @brief Searchable recipient and object without conflating peer and transport identity. */
        std::string DescribeRecord(const Network::NetworkScheduleRecord &record, const EditorGuiContext &context) {
            return std::format("{} {} · {} · {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.recipient"),
                               record.recipient.Value(), Occurrence(record.object), BudgetReason(record.reason, context));
        }

        /** @brief Protocol identity is known only after successful session negotiation. */
        std::string ProtocolLabel(const Network::NetworkConnectionRecord &record, const EditorGuiContext &context) {
            if (!record.protocol.IsValid() || !record.version.IsValid())
                return GlobalDockNetworkPane::kTextScope.Text(context.localization, "unavailable");
            return std::format("{} / {}.{}", record.protocol.Value(), record.version.major, record.version.minor);
        }

        /** @brief A lifecycle event carries no packet size, even if its storage defaults to zero. */
        std::string PacketBytes(const Network::NetworkConnectionRecord &record, const EditorGuiContext &context) {
            if (record.event == Network::NetworkTransportEventKind::PacketReceived && !record.peerSessionGeneration)
                return std::to_string(record.bytes);
            return GlobalDockNetworkPane::kTextScope.Text(context.localization, "unavailable");
        }

        /** @brief Formats measured bytes without duplicating the event and connection columns. */
        std::string DescribeRecord(const Network::NetworkConnectionRecord &record, const EditorGuiContext &context) {
            if (record.peerSessionGeneration)
                return std::format("{} {} · {} {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.session"),
                                   record.peerSessionGeneration,
                                   GlobalDockNetworkPane::kTextScope.Text(context.localization, "metric.protocol"),
                                   ProtocolLabel(record, context));
            return std::format("{}: {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.bytes"),
                               PacketBytes(record, context));
        }

        /** @brief Summarizes actual committed replication publications. */
        std::string DescribeRecord(const Network::NetworkReplicationRecord &record, const EditorGuiContext &context) {
            return std::format("{}: {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.published"), record.published);
        }

        /** @brief Map a closed diagnostic domain without exposing native messages or parameter content. */
        template <typename Enum, std::size_t N>
        const std::string &EnumLabel(Enum value, const std::array<const char *, N> &keys, const EditorGuiContext &context) {
            static_assert(N == static_cast<std::size_t>(Enum::Count));
            const auto index = static_cast<std::size_t>(value);
            return GlobalDockNetworkPane::kTextScope.Text(context.localization, index < N ? keys[index] : "unavailable");
        }

        constexpr std::array PredictionCategories{"unavailable",        "category.gameplay",  "category.scene", "category.physics",
                                                  "category.character", "category.animation", "category.clock", "category.random_stream"};

        /** @brief A missing grant cannot identify a client from its transport connection. */
        std::string RecipientLabel(Network::NetworkPeerId recipient, const EditorGuiContext &context) {
            return recipient.IsValid() ? std::to_string(recipient.Value())
                                       : GlobalDockNetworkPane::kTextScope.Text(context.localization, "unavailable");
        }

        /** @brief Searchable recipient, object, receipt interval and measured absolute error. */
        std::string DescribeRecord(const Network::NetworkPredictionDivergence &record, const EditorGuiContext &context) {
            return std::format("{} {} · {} · {} · {} {}–{} · {} {}",
                               GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.recipient"),
                               RecipientLabel(record.recipient, context), Occurrence(record.object),
                               EnumLabel(record.comparison.category, PredictionCategories, context),
                               GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.ack"), record.firstSequence,
                               record.lastSequence, GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.correction"),
                               record.comparison.correctionMicrounits);
        }

        constexpr std::array RpcOutcomes{"call.rejected", "call.queued",    "call.duplicate",       "call.rate",     "call.permission",
                                         "call.target",   "call.capacity",  "call.invalid",         "call.executed", "call.cancelled",
                                         "call.handler",  "call.submitted", "call.transport_failed"};
        constexpr std::array RpcDirections{"call.to_authority", "call.to_client"};
        constexpr std::array RpcTargets{"role.authority", "call.invoker", "call.owner", "call.all_clients"};
        constexpr std::array RpcPhases{"call.receive", "call.execute", "call.retired", "call.send"};
        constexpr std::array RpcTickLabels{"field.receipt_tick", "field.execution_tick", "field.receipt_tick", "field.send_tick"};
        constexpr std::array Deliveries{"call.unordered", "call.sequenced", "call.ordered", "call.reliable_unordered"};

        /** @brief Show the validated route and local recipient. Rejected wire recipient IDs are never published. */
        std::string RpcDestination(const Network::NetworkRpcEvent &event, const EditorGuiContext &context) {
            const auto &target = EnumLabel(event.target, RpcTargets, context);
            if (!event.recipient.IsValid())
                return target;
            return std::format("{} · {} {}", target, GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.recipient"),
                               event.recipient.Value());
        }

        /** @brief Searchable only by bounded identifiers and localized outcomes, including pre-decode rejections. */
        std::string DescribeRecord(const Network::NetworkRpcEvent &r, const EditorGuiContext &context) {
            const auto &absent = GlobalDockNetworkPane::kTextScope.Text(context.localization, "unavailable");
            return std::format("{} · {} · {} {} · {} · {} · {} · {}", EnumLabel(r.outcome, RpcOutcomes, context),
                               EnumLabel(r.direction, RpcDirections, context),
                               GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.sender"), r.sender.Value(),
                               r.id.IsValid() ? std::to_string(r.id.Value()) : absent, r.object.IsValid() ? Occurrence(r.object) : absent,
                               EnumLabel(r.delivery, Deliveries, context), RpcDestination(r, context));
        }

        constexpr std::array ObjectRoles{"role.standalone", "role.authority", "role.autonomous", "role.simulated"};
        constexpr std::array ObjectCadence{"unavailable", "cadence.irrelevant", "cadence.active", "cadence.reduced", "cadence.dormant"};

        /** @brief Match navigation evidence against the current recipient page without retaining a world lease. */
        bool CurrentObject(const Network::NetworkDebuggerSnapshot &shown, const Network::NetworkObjectRecord &record,
                           const Application::NetworkDebuggerProjection &current) {
            const auto &snapshot = current.snapshot;
            if (current.state != Application::NetworkDebuggerState::Live || !snapshot.attached || !snapshot.enabled ||
                snapshot.source != shown.source || snapshot.revision != shown.revision)
                return false;
            const auto pageIdentity = [](const Network::NetworkObjectPage &page) {
                return std::tie(page.session, page.recipient, page.mappingRevision, page.first, page.size, page.total);
            };
            const auto &page = snapshot.objects;
            if (pageIdentity(page) != pageIdentity(shown.objects) || page.size > page.records.size())
                return false;
            const auto identity = [](const Network::NetworkObjectRecord &item) {
                return std::tie(item.object, item.entityIndex, item.entityGeneration, item.authoredObject, item.schema, item.version);
            };
            const auto records = std::span{page.records}.first(page.size);
            return std::ranges::find(records, identity(record), identity) != records.end();
        }

        /** @brief Searchable only by metadata, never by replicated values. */
        std::string DescribeRecord(const Network::NetworkObjectRecord &r, const EditorGuiContext &context) {
            const auto text = [&](const char *key) -> const std::string & {
                return GlobalDockNetworkPane::kTextScope.Text(context.localization, key);
            };
            return std::format("{} · {} {} · {} · {} {:#x} · {}", Occurrence(r.object), text("field.type"), r.schema.Value(),
                               EnumLabel(r.role, ObjectRoles, context), text("field.groups"), r.groups,
                               EnumLabel(r.cadence, ObjectCadence, context));
        }

        /** @brief Summarizes admitted RPC execution outcomes. */
        std::string DescribeRecord(const Network::NetworkRpcRecord &record, const EditorGuiContext &context) {
            return std::format("{}: {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.succeeded"), record.succeeded);
        }

        /** @brief Formats timing evidence while retaining unavailable and stale provenance. */
        std::string DescribeRecord(const Network::NetworkPredictionRecord &record, const EditorGuiContext &context) {
            const auto text = [&](const char *key) -> const std::string & {
                return GlobalDockNetworkPane::kTextScope.Text(context.localization, key);
            };
            auto timing = record.hasMapping && !record.stale ? std::format("{}: {}", text("field.local_tick"), record.localTick)
                                                             : text(record.hasMapping ? "timing.stale" : "unavailable");
            if (record.connection.IsValid())
                return std::format("{} · {} {} · {} {}", timing, text("field.session"), record.peerSessionGeneration,
                                   text("field.clock_epoch"), record.clockEpoch);
            return timing;
        }

        /** @brief Localizes the selected authority decision independently of scoring and budget. */
        const std::string &InterestReason(Network::NetworkInterestOutcome reason, const EditorGuiContext &context) {
            constexpr std::array keys{"unavailable",    "route.denied", "route.outside", "route.owner",
                                      "route.explicit", "route.always", "route.group",   "route.spatial"};
            static_assert(keys.size() == static_cast<std::size_t>(Network::NetworkInterestOutcome::Count));
            const auto index = static_cast<std::size_t>(reason);
            return GlobalDockNetworkPane::kTextScope.Text(context.localization, index < keys.size() ? keys[index] : keys[0]);
        }

        /** @brief Summarizes owner-provided relevant object counts. */
        std::string DescribeRecord(const Network::NetworkInterestRecord &record, const EditorGuiContext &context) {
            if (record.outcome != Network::NetworkInterestOutcome::Aggregate)
                return std::format("{} {} · {} · {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.recipient"),
                                   record.recipient.Value(), Occurrence(record.object), InterestReason(record.outcome, context));
            return std::format("{}: {}", GlobalDockNetworkPane::kTextScope.Text(context.localization, "field.relevant"), record.relevant);
        }

        /** @brief Formats metadata-only capture entries with their localized evidence category. */
        std::string DescribeRecord(const Network::NetworkCaptureRecord &record, const EditorGuiContext &context) {
            const std::array amountKeys{"field.bytes", "field.published", "field.accepted", "field.local_tick", "field.relevant"};
            return std::format("{}: {}",
                               GlobalDockNetworkPane::kTextScope.Text(context.localization,
                                                                      amountKeys[static_cast<std::size_t>(record.kind)]),
                               record.amount);
        }

        /** @brief Resolves the event category without treating transport connectivity as admission. */
        template <typename T> const std::string &RecordEvent(const T &record, const EditorGuiContext &context, const std::size_t view) {
            const char *key = ViewKeys[view];
            if constexpr (std::is_same_v<T, Network::NetworkRpcEvent>)
                return EnumLabel(record.phase, RpcPhases, context);
            if constexpr (std::is_same_v<T, Network::NetworkConnectionRecord>)
                key = record.peerSessionGeneration && record.gameplayAdmitted ? "event.admitted" : EventKey(record.event);
            if constexpr (std::is_same_v<T, Network::NetworkCaptureRecord>)
                key = ViewKeys[static_cast<std::size_t>(record.kind)];
            return GlobalDockNetworkPane::kTextScope.Text(context.localization, key);
        }

        /** @brief Keeps absent connection evidence explicit for aggregate records. */
        template <typename T> std::string RecordConnection(const T &record) {
            if constexpr (requires { record.connection; }) {
                if (record.connection.IsValid())
                    return std::format("{}:{}", record.connection.Slot(), record.connection.Generation());
            }
            return "—";
        }

        /** @brief Derive elapsed-time weighted rates only from measured transport intervals. */
        std::string DescribeTraffic(const Network::NetworkTrafficWindow &window, const EditorGuiContext &context) {
            const auto text = [&](const char *key) -> const std::string & {
                return GlobalDockNetworkPane::kTextScope.Text(context.localization, key);
            };
            if (!window.elapsedNanoseconds)
                return text("unavailable");
            const double seconds = static_cast<double>(window.elapsedNanoseconds) / 1e9;
            return std::format("{} ns · {} {:.2f} {} · {} {:.2f} {}", window.elapsedNanoseconds, text("metric.send"),
                               static_cast<double>(window.sentBytes) / seconds, text("metric.rate"), text("metric.receive"),
                               static_cast<double>(window.receivedBytes) / seconds, text("metric.rate"));
        }

        /** @brief Render only the last bounded audit entry belonging to the displayed source. */
        void DrawPreviewAudit(const Application::INetworkPreviewControl *preview, const Network::NetworkDiagnosticSource &source,
                              const auto &text, const auto &row) {
            if (!preview)
                return;
            const auto status = preview->Status();
            const auto &audit = status.audit;
            if (status.source != source || !audit.size || audit.size > audit.records.size())
                return;
            const auto &last = audit.records[audit.size - 1];
            constexpr std::array outcomes{"preview.denied", "preview.queued", "preview.applied", "preview.failed"};
            const auto preset = static_cast<std::size_t>(last.action);
            const auto outcome = static_cast<std::size_t>(last.outcome);
            if (preset < PreviewKeys.size() && outcome < outcomes.size())
                row("preview.status", std::format("{}:{} · {} · {}", status.connection.Slot(), status.connection.Generation(),
                                                  text(PreviewKeys[preset]), text(outcomes[outcome])));
        }

        /** @brief Measure the same localized controls and icons used by the horizontally scrolling toolbar. */
        float NetworkToolbarWidth(const EditorGuiContext &context, bool multipleSources, bool preview, bool paused) {
            const auto metrics = ResolveGlobalDockPaneMetrics();
            float width = metrics.contentPadding * 2;
            const auto add = [&](const char *key, Ui::UiIcon icon = Ui::UiIcon::None) {
                const auto &label = GlobalDockNetworkPane::kTextScope.Text(context.localization, key);
                width += MeasureGlobalDockToolbarChip({.id = key, .label = label, .icon = icon}, context.theme.fonts) + metrics.toolbarGap;
            };
            if (multipleSources)
                add("next_source");
            for (const auto *key : ViewKeys)
                add(key);
            if (preview)
                for (const auto *key : PreviewKeys)
                    add(key);
            add(paused ? "resume_capture" : "pause_capture", paused ? Ui::UiIcon::Play : Ui::UiIcon::Pause);
            add("clear", Ui::UiIcon::ClearAll);
            return width;
        }

        /** @brief Bind pending gestures to the exact authorized link, including connection generation. */
        void DrawPreviewActions(Application::INetworkPreviewControl &preview, const Application::NetworkDebuggerProjection &projection,
                                const EditorGuiContext &context, const auto &chip) {
            const auto status = preview.Status();
            const auto &snapshot = projection.snapshot;
            const bool unavailable = projection.state != Application::NetworkDebuggerState::Live ||
                                     snapshot.provider != Network::NetworkDiagnosticProvider::Deterministic || !status.enabled ||
                                     status.pending || status.source != snapshot.source || !status.connection.IsValid();
            const auto link = std::format("{}/{}", status.connection.Slot(), status.connection.Generation());
            ImGui::PushID(link.c_str());
            ImGui::BeginDisabled(unavailable);
            for (std::size_t index = 0; index < PreviewKeys.size(); ++index) {
                const auto *key = PreviewKeys[index];
                if (chip({.id = key, .label = GlobalDockNetworkPane::kTextScope.Text(context.localization, key), .disabled = unavailable}))
                    (void)preview.Submit(snapshot.source, snapshot.revision, static_cast<Application::NetworkPreviewAction>(index));
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }

        /** @brief Preserve the selected sample's own session and clock even when the connection is reused. */
        void DrawTimingFields(const Network::NetworkPredictionRecord &r, const auto &text, const auto &field) {
            field("field.local_tick", r.localTick);
            field("field.session", r.peerSessionGeneration ? std::to_string(r.peerSessionGeneration) : text("unavailable"));
            field("field.clock_epoch", r.clockEpoch ? std::to_string(r.clockEpoch) : text("unavailable"));
            if (r.hasMapping && !r.stale)
                field("field.server_tick", r.serverTick);
            if (r.hasMapping)
                field("field.sample_age", r.sampleAgeTicks);
            field("field.mapping", text(!r.hasMapping ? "unavailable" : r.stale ? "timing.stale" : "timing.measured"));
        }

        /** @brief Render timing, interest and scheduling evidence using the selected record's own attribution. */
        template <typename T> void DrawSimulationFields(const T &r, const EditorGuiContext &context, const auto &text, const auto &field) {
            if constexpr (std::is_same_v<T, Network::NetworkPredictionRecord>) {
                DrawTimingFields(r, text, field);
            } else if constexpr (std::is_same_v<T, Network::NetworkInterestRecord>) {
                field("field.considered", r.considered);
                field("field.relevant", r.relevant);
                if (r.outcome == Network::NetworkInterestOutcome::Aggregate) {
                    field("field.deferred", r.deferred);
                } else {
                    field("field.session", r.session.Value());
                    field("field.recipient", r.recipient.Value());
                    field("field.object", Occurrence(r.object));
                    field("field.server_tick", r.tick);
                    field("interest", InterestReason(r.outcome, context));
                }
            } else if constexpr (std::is_same_v<T, Network::NetworkPredictionDivergence> ||
                                 std::is_same_v<T, Network::NetworkScheduleRecord>) {
                field("field.session", r.session.Value());
                field("field.object", Occurrence(r.object));
                if constexpr (std::is_same_v<T, Network::NetworkPredictionDivergence>) {
                    field("field.recipient", RecipientLabel(r.recipient, context));
                    field("field.category", EnumLabel(r.comparison.category, PredictionCategories, context));
                    field("field.server_tick", r.comparison.tick);
                    field("field.ownership", r.ownership.Value());
                    field("field.schema", std::format("{}:{}.{}:{}", r.schema.Value(), r.schemaVersion.major, r.schemaVersion.minor,
                                                      r.comparison.field.Value()));
                    field("field.stream", r.inputStream);
                    field("field.ack", std::format("{}–{}", r.firstSequence, r.lastSequence));
                    field("field.correction", r.comparison.correctionMicrounits);
                    if (r.latestMissingTick)
                        field("field.missing", r.latestMissingTick);
                } else {
                    field("field.recipient", r.recipient.Value());
                    field("field.server_tick", r.tick);
                    field("field.bytes", r.bytes);
                    field("field.age", r.age);
                    field("field.priority", r.priority);
                    field("field.relevance", r.relevance);
                    field("field.decision", BudgetReason(r.reason, context));
                }
            } else {
                field("field.sequence", r.sequence);
                field("field.amount", r.amount);
            }
        }
    }  // namespace

    /** @copydoc GlobalDockNetworkPane::AttachSources */
    bool GlobalDockNetworkPane::AttachSources(const std::span<const Endpoint> endpoints) {
        if (std::ranges::any_of(endpoints, [](const Endpoint &endpoint) {
            return !endpoint.query;
        }))
            return false;
        if (endpoints.empty()) {
            Detach();
            return true;
        }
        std::vector<Endpoint> roster(endpoints.begin(), endpoints.end());
        Attach(endpoints.front().query, endpoints.front().control);
        endpoints_.swap(roster);
        return true;
    }

    /** @copydoc GlobalDockNetworkPane::Attach */
    void GlobalDockNetworkPane::Attach(const Application::INetworkDebuggerQuery *query,
                                       Application::INetworkDebuggerControl *control) noexcept {
        endpoints_.clear();
        endpointIndex_ = 0;
        advanceEndpoint_ = false;
        query_ = query;
        control_ = control;
        projection_ = {};
        selection_.reset();
        rowsDirty_ = true;
    }

    /** @copydoc GlobalDockNetworkPane::Detach */
    void GlobalDockNetworkPane::Detach() noexcept {
        Attach(nullptr, nullptr);
    }

    /** @copydoc GlobalDockNetworkPane::StateKey */
    const char *GlobalDockNetworkPane::StateKey(const Application::NetworkDebuggerState state) noexcept {
        using enum Application::NetworkDebuggerState;
        switch (state) {
            case Detached:
                return "workspace.global_dock.network.source.detached";
            case Disabled:
                return "workspace.global_dock.network.source.disabled";
            case Stale:
                return "workspace.global_dock.network.source.stale";
            case Live:
                return "workspace.global_dock.network.source.live";
        }
        return "workspace.global_dock.network.source.detached";
    }

    /** @brief Submits exact rendered source/revision; never locally toggles runtime capture state. */
    void GlobalDockNetworkPane::Request(const Network::NetworkCaptureAction action) {
        if (control_ && projection_.state == Application::NetworkDebuggerState::Live &&
            control_->Request(projection_.snapshot.source, projection_.snapshot.revision, action) &&
            action == Network::NetworkCaptureAction::Clear)
            selection_.reset();
    }

    /** @brief Refresh details by exact occurrence, never by the old table row or a reused object slot. */
    void GlobalDockNetworkPane::RefreshObjectSelection(const Network::NetworkDebuggerSnapshot &next) {
        if (!selection_ || view_ != View::Objects)
            return;
        const auto &prior = projection_.snapshot.objects;
        const auto &page = next.objects;
        if (prior.session == page.session && prior.recipient == page.recipient) {
            const auto selected = std::get<Network::NetworkObjectRecord>(selection_->record).object;
            for (std::size_t i = 0; i < std::min(page.size, page.records.size()); ++i) {
                if (page.records[i].object == selected) {
                    selection_ = Selection{next.source, next.revision, page.first + i + 1, page.records[i]};
                    return;
                }
            }
        }
        selection_.reset();
    }

    /** @copydoc GlobalDockNetworkPane::Draw */
    void GlobalDockNetworkPane::Draw(const ImVec2 &origin, const float width, const EditorGuiContext &context) {
        if (advanceEndpoint_) {
            advanceEndpoint_ = false;
            endpointIndex_ = (endpointIndex_ + 1) % endpoints_.size();
            query_ = endpoints_[endpointIndex_].query;
            control_ = endpoints_[endpointIndex_].control;
            selection_.reset();
            rowsDirty_ = true;
        }
        auto next = query_ ? query_->Query() : Application::NetworkDebuggerProjection{};
        const bool sourceChanged = next.snapshot.source != projection_.snapshot.source;
        rowsDirty_ = rowsDirty_ || sourceChanged || next.snapshot.revision != projection_.snapshot.revision;
        if (sourceChanged || next.snapshot.attached != projection_.snapshot.attached ||
            next.snapshot.lastClearRevision != projection_.snapshot.lastClearRevision)
            selection_.reset();
        else if (rowsDirty_)
            RefreshObjectSelection(next.snapshot);
        projection_ = std::move(next);
        if (const auto &language = kTextScope.Text(context.localization, "connections"); languageLabel_ != language) {
            languageLabel_ = language;
            rowsDirty_ = true;
        }
        ImGui::SetCursorScreenPos(origin);
        DrawToolbar(std::max(1.0F, width), context);
        const auto metrics = ResolveGlobalDockPaneMetrics();
        const float scale = Theme::GetActiveTokens().sizes.uiScale;
        const ImVec2 filterOrigin = ImGui::GetCursorScreenPos();
        DrawGlobalDockToolbarSurface(filterOrigin, width, metrics.toolbarHeight);
        const char *statusKey = projection_.state == Application::NetworkDebuggerState::Live
                                    ? (projection_.snapshot.capturePaused ? "status.paused" : "status.live")
                                : projection_.state == Application::NetworkDebuggerState::Stale    ? "status.stale"
                                : projection_.state == Application::NetworkDebuggerState::Disabled ? "status.disabled"
                                                                                                   : "status.detached";
        const auto &status = kTextScope.Text(context.localization, statusKey);
        const float statusWidth =
            MeasureGlobalDockTextWidth(context.theme.fonts.sansCompact, Theme::TextPx::Caption(), status) + 30 * scale;
        const float innerWidth = std::max(1.0F, width - metrics.contentPadding * 2);
        // Keep a useful input area even when the localized status is wider than the remaining toolbar.
        const bool stacked = innerWidth - statusWidth - metrics.toolbarGap < metrics.controlHeight * 3;
        const float searchWidth = stacked ? innerWidth : innerWidth - statusWidth - metrics.toolbarGap;
        ImGui::SetCursorScreenPos(
            {filterOrigin.x + metrics.contentPadding, filterOrigin.y + (metrics.toolbarHeight - metrics.controlHeight) * 0.5F});
        if (Ui::InputTextControl("##NetworkSearch", search_.data(), search_.size(), context.theme.fonts,
                                 {.width = searchWidth / scale,
                                  .hint = kTextScope.Text(context.localization, "search").c_str(),
                                  .componentSize = Ui::ComponentSize::Small,
                                  .surface = Ui::InputTextSurface::BottomDockToolbar}))
            rowsDirty_ = true;
        const auto tone = projection_.state == Application::NetworkDebuggerState::Live ? GlobalDockTone::Positive : GlobalDockTone::Neutral;
        float evidenceY = filterOrigin.y + metrics.toolbarHeight;
        if (stacked) {
            ImGui::SetCursorScreenPos({filterOrigin.x + metrics.contentPadding, evidenceY});
            DrawGlobalDockWrappedText(innerWidth, status, tone, context.theme.fonts);
            evidenceY = ImGui::GetCursorScreenPos().y;
        } else {
            (void)DrawGlobalDockStatePill({filterOrigin.x + width - metrics.contentPadding - statusWidth,
                                           filterOrigin.y + (metrics.toolbarHeight - 22 * scale) * 0.5F},
                                          status, tone, context.theme.fonts);
        }
        ImGui::SetCursorScreenPos({filterOrigin.x, evidenceY});
        DrawEvidence(width, context);
    }

    /** @brief Keeps full-size localized controls reachable by horizontal scrolling at narrow widths. */
    void GlobalDockNetworkPane::DrawToolbar(const float width, const EditorGuiContext &context) {
        const auto metrics = ResolveGlobalDockPaneMetrics();
        const auto &nextSource = kTextScope.Text(context.localization, "next_source");
        auto *preview = endpoints_.empty() ? nullptr : endpoints_[endpointIndex_].preview;
        const float requiredWidth =
            NetworkToolbarWidth(context, endpoints_.size() > 1, preview != nullptr, projection_.snapshot.capturePaused);
        const float height = metrics.toolbarHeight + (requiredWidth > width ? ImGui::GetStyle().ScrollbarSize : 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {metrics.contentPadding, (metrics.toolbarHeight - metrics.controlHeight) * 0.5F});
        ImGui::BeginChild("##NetworkToolbar", {width, height}, false,
                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_AlwaysUseWindowPadding);
        const auto origin = ImGui::GetCursorScreenPos();
        DrawGlobalDockToolbarSurface(ImGui::GetWindowPos(), width, height);
        float x = origin.x;
        const auto chip = [&](const GlobalDockToolbarChipProps &props) {
            const float chipWidth = MeasureGlobalDockToolbarChip(props, context.theme.fonts);
            const bool clicked = DrawGlobalDockToolbarChip({x, origin.y}, chipWidth, props, context.theme.fonts);
            x += chipWidth + metrics.toolbarGap;
            return clicked;
        };
        if (endpoints_.size() > 1 && chip({.id = "NetworkNextSource", .label = nextSource}))
            advanceEndpoint_ = true;
        for (const View view : {View::Capture, View::Connections, View::Replication, View::Rpc, View::Prediction, View::Interest,
                                View::Divergence, View::Budget, View::RpcLog, View::Objects}) {
            const auto i = static_cast<std::size_t>(view);
            if (chip({.id = ViewKeys[i],
                      .label = GlobalDockNetworkPane::kTextScope.Text(context.localization, ViewKeys[i]),
                      .active = static_cast<std::size_t>(view_) == i})) {
                view_ = static_cast<View>(i);
                selection_.reset();
                rowsDirty_ = true;
            }
        }
        // A release belongs to the source that received the press. Ordinary publications keep focus.
        const auto &source = projection_.snapshot.source;
        const auto scope = std::format("{}/{}/{}/{}", source.process, source.session, source.scene, source.sceneGeneration);
        ImGui::PushID(scope.c_str());
        if (preview)
            DrawPreviewActions(*preview, projection_, context, chip);
        const bool disabled = !control_ || projection_.state != Application::NetworkDebuggerState::Live;
        ImGui::BeginDisabled(disabled);
        if (const bool paused = projection_.snapshot.capturePaused;
            chip({.id = paused ? "NetworkResume" : "NetworkPause",
                  .label = GlobalDockNetworkPane::kTextScope.Text(context.localization, paused ? "resume_capture" : "pause_capture"),
                  .disabled = disabled,
                  .icon = paused ? Ui::UiIcon::Play : Ui::UiIcon::Pause}))
            Request(paused ? Network::NetworkCaptureAction::Resume : Network::NetworkCaptureAction::Pause);
        if (chip({.id = "NetworkClear",
                  .label = GlobalDockNetworkPane::kTextScope.Text(context.localization, "clear"),
                  .disabled = disabled,
                  .icon = Ui::UiIcon::ClearAll}))
            Request(Network::NetworkCaptureAction::Clear);
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::SetCursorScreenPos({x, origin.y});
        ImGui::Dummy({1.0F, metrics.controlHeight});
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    /** @brief Draws one localized field from selected evidence. */
    void GlobalDockNetworkPane::DrawEvidenceRow(const float width, const EditorGuiContext &context, const std::string &label,
                                                const std::string &value) const {
        DrawGlobalDockWrappedText(width, std::format("{}: {}", label, value), GlobalDockTone::Neutral, context.theme.fonts);
    }

    /** @brief Session totals stay independent of the client filter and of pinned historical event details. */
    void GlobalDockNetworkPane::DrawOverview(float width, const EditorGuiContext &context) const {
        const auto &s = projection_.snapshot;
        const auto &m = s.metrics;
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto row = [&](const char *key, const std::string &value) {
            DrawEvidenceRow(width, context, text(key), value);
        };
        const auto &absent = text("unavailable");
        const auto &source = s.source;
        if (source.Valid())
            row("source.identity",
                std::format("{} / {} / {} / {} | {}", source.process, source.session, source.scene, source.sceneGeneration, s.revision));
        if (!endpoints_.empty())
            DrawPreviewAudit(endpoints_[endpointIndex_].preview, source, text, row);
        if (!projection_.metricsFresh) {
            row("metric.session", m.closed ? text("event.closed") : m.enabled ? text("status.stale") : absent);
            return;
        }
        row("metric.session", std::format("{} {} · {} {} · {} {}", text("metric.active"),
                                          m.activeConnectionsObserved ? std::to_string(m.activeConnections) : absent, text("metric.rtt"),
                                          m.rttAvailable && !m.saturated ? std::format("{} ms", m.rttMilliseconds) : absent,
                                          text("metric.loss"), m.lossAvailable ? std::to_string(m.packetsLost) : absent));
        row("metric.window", DescribeTraffic(s.traffic, context));
        row("metric.recent",
            s.recentIntervals ? std::format("{} · {}", s.recentIntervals, DescribeTraffic(s.recentTraffic, context)) : absent);
        row("metric.totals", std::format("{} {} · {} {}", text("metric.send"), m.bytes[0][0], text("metric.receive"), m.bytes[1][0]));
        const auto queue = [&](Network::NetworkMetricQueue kind) {
            const auto i = static_cast<std::size_t>(kind);
            return m.queueObserved[i] ? std::to_string(m.queueDepth[i]) : absent;
        };
        row("metric.queues", std::format("{} / {} / {}", queue(Network::NetworkMetricQueue::Inbound),
                                         queue(Network::NetworkMetricQueue::Outbound), queue(Network::NetworkMetricQueue::Completion)));
        static_assert(Network::NetworkMetricDropCount == 5);
        row("metric.drops", std::format("{} / {} / {} / {} / {}", m.drops[0], m.drops[1], m.drops[2], m.drops[3], m.drops[4]));
        if (m.saturated)
            DrawGlobalDockWrappedText(width, text("metric.saturated"), GlobalDockTone::Neutral, context.theme.fonts);
    }

    /** @brief Keep retrieval bounded even when the recipient has a large authorized route set. */
    void GlobalDockNetworkPane::DrawPageControls(float width, const EditorGuiContext &context) {
        const auto &s = projection_.snapshot;
        const auto &page = s.objects;
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        DrawGlobalDockWrappedText(width,
                                  std::format("{} {}–{} / {} · {} {}", text("objects"), page.size ? page.first + 1 : 0,
                                              page.first + page.size, page.total, text("field.matches"), rowsUsed_),
                                  GlobalDockTone::Neutral, context.theme.fonts);
        if (!control_ || projection_.state != Application::NetworkDebuggerState::Live)
            return;
        for (bool next : {false, true}) {
            if (next ? page.first + page.size >= page.total : !page.first)
                continue;
            const auto *key = next ? "objects.next" : "objects.previous";
            if (Ui::TextLink(key, text(key).c_str(), context.theme.fonts.sansCompact, Theme::TextPx::Label()))
                (void)control_->RequestObjects(s.source, s.revision, next);
        }
    }

    /** @brief Present only stable metadata, including explicit unknown descriptors and field clipping. */
    void GlobalDockNetworkPane::DrawObjectDetails(float width, const EditorGuiContext &context,
                                                  const Network::NetworkObjectRecord &r) const {
        const auto &s = projection_.snapshot;
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto row = [&](const char *key, const std::string &value) {
            DrawEvidenceRow(width, context, text(key), value);
        };
        row("field.object", Occurrence(r.object));
        row("field.recipient", std::to_string(s.objects.recipient.Value()));
        row("field.entity", std::format("{}:{}", r.entityIndex, r.entityGeneration));
        if (r.authoredObject)
            row("field.authored", std::to_string(r.authoredObject));
        row("field.type", std::format("{} / {}.{}", r.schema.Value(), r.version.major, r.version.minor));
        row("field.role", EnumLabel(r.role, ObjectRoles, context));
        row("field.owner", r.owner.IsValid() ? std::to_string(r.owner.Value()) : text("field.unowned"));
        row("field.groups", std::format("{:#x}", r.groups));
        row("field.cadence", EnumLabel(r.cadence, ObjectCadence, context));
        row("field.update", r.lastUpdate ? std::to_string(r.lastUpdate) : text("unavailable"));
        row("field.baseline", r.baselineRevision ? std::to_string(r.baselineRevision) : text("unavailable"));
        if (!r.descriptorKnown)
            row("field.identifiers", text("objects.unknown"));
        else {
            const auto shown = std::min(r.fieldCount, r.fields.size());
            std::string ids = std::format("{} / {}", shown, r.fieldCount);
            for (std::size_t i = 0; i < shown; ++i)
                ids += std::format(" · {}", r.fields[i].Value());
            row("field.identifiers", ids);
        }
        auto *navigation = endpoints_.empty() ? nullptr : endpoints_[endpointIndex_].navigation;
        if (!navigation || projection_.state != Application::NetworkDebuggerState::Live)
            return;
        for (bool authored : {false, true}) {
            if (authored && !r.authoredObject)
                continue;
            const auto *key = authored ? "objects.source" : "objects.entity";
            if (!Ui::TextLink(key, text(key).c_str(), context.theme.fonts.sansCompact, Theme::TextPx::Label()))
                continue;
            if (CurrentObject(s, r, query_->Query()))
                (void)navigation->Reveal(s.source, s.revision, s.objects.session, r.object, authored);
            return;
        }
    }

    /** @brief Rebuilds cached presentation only on publication, view, locale or filter changes. */
    bool GlobalDockNetworkPane::DrawHistory(const float width, const EditorGuiContext &context) {
        const auto &s = projection_.snapshot;
        if (rowsDirty_) {
            rowsUsed_ = 0;
            records_.clear();
            ordinals_.clear();
            const auto append = [this, &context](const auto &history, bool labelFirst = false) {
                for (std::size_t i = 0; i < std::min(history.size, history.records.size()); ++i) {
                    const auto &record = history.records[i];
                    const auto &event = labelFirst && i == 0 ? kTextScope.Text(context.localization, "first_divergence")
                                                             : RecordEvent(record, context, static_cast<std::size_t>(view_));
                    const auto connection = RecordConnection(record);
                    auto summary = DescribeRecord(record, context);
                    if constexpr (requires { history.recipient; })
                        summary = std::format("{} {} · {}", kTextScope.Text(context.localization, "field.recipient"),
                                              history.recipient.Value(), summary);
                    if (!GlobalDockContainsCaseInsensitive(event, search_.data()) &&
                        !GlobalDockContainsCaseInsensitive(connection, search_.data()) &&
                        !GlobalDockContainsCaseInsensitive(summary, search_.data()))
                        continue;
                    std::uint64_t ordinal = i + 1;
                    if constexpr (requires { history.first; })
                        ordinal += history.first;
                    else
                        ordinal += history.dropped;
                    if constexpr (requires { record.sequence; })
                        ordinal = record.sequence;
                    if (rowsUsed_ == rows_.size())
                        rows_.emplace_back();
                    auto &cells = rows_[rowsUsed_++].cells;
                    cells.resize(4);
                    cells[0].text = std::to_string(ordinal);
                    cells[1].text = event;
                    cells[2].text = connection;
                    cells[3].text = summary;
                    records_.emplace_back(record);
                    ordinals_.push_back(ordinal);
                }
            };
            switch (view_) {
                case View::Connections:
                    append(s.connections);
                    break;
                case View::Replication:
                    append(s.replication);
                    break;
                case View::Rpc:
                    append(s.rpc);
                    break;
                case View::Prediction:
                    append(s.prediction);
                    break;
                case View::Interest:
                    append(s.interest);
                    break;
                case View::Capture:
                    append(s.capture);
                    break;
                case View::Divergence:
                    // Preserve ordinal one when the rolling window advances beyond the first observation.
                    if (s.firstDivergence && s.divergence.dropped)
                        append(Network::NetworkDiagnosticHistory<Network::NetworkPredictionDivergence, 1>{{*s.firstDivergence}, 1}, true);
                    append(s.divergence, s.firstDivergence && !s.divergence.dropped);
                    break;
                case View::Budget:
                    append(s.scheduling);
                    break;
                case View::RpcLog:
                    append(s.rpcEvents);
                    break;
                case View::Objects:
                    append(s.objects);
                    break;
                case View::Count:
                    break;
            }
            rowsDirty_ = false;
        }
        const float scale = Theme::GetActiveTokens().sizes.uiScale;
        const std::array keys{"column.record", "column.event", "column.connection", "column.summary"};
        const std::array widths{52.0F * scale, std::min(190.0F * scale, width * 0.3F), 90.0F * scale, 0.0F};
        for (std::size_t i = 0; i < columns_.size(); ++i) {
            columns_[i].id = keys[i];
            columns_[i].label = kTextScope.Text(context.localization, keys[i]);
            columns_[i].width = widths[i];
        }
        for (std::size_t row = 0; row < rowsUsed_; ++row)
            for (auto &cell : rows_[row].cells)
                cell.color = selection_ && selection_->ordinal == ordinals_[row] ? Theme::Accent() : Theme::Text();
        if ((view_ == View::Objects && !s.objects.mappingRevision) || (view_ == View::RpcLog && !s.rpcEvents.size) ||
            (view_ == View::Prediction && !s.prediction.size) || (view_ == View::Interest && !s.interest.size) ||
            (view_ == View::Divergence && !s.divergence.size) || (view_ == View::Budget && !s.scheduling.size)) {
            DrawGlobalDockWrappedText(width, kTextScope.Text(context.localization, "unavailable"), GlobalDockTone::Neutral,
                                      context.theme.fonts);
            return false;
        }
        const std::array losses{s.connections.dropped, s.replication.dropped, s.rpc.dropped,
                                s.prediction.dropped,  s.interest.dropped,    s.capture.dropped,
                                s.divergence.dropped,  s.scheduling.dropped,  s.rpcEvents.dropped};
        static_assert(losses.size() == static_cast<std::size_t>(View::Objects));
        if (view_ == View::Objects)
            DrawPageControls(width, context);
        else
            DrawGlobalDockWrappedText(width,
                                      std::format("{}: {} · {}: {}", kTextScope.Text(context.localization, "field.records"), rowsUsed_,
                                                  kTextScope.Text(context.localization,
                                                                  view_ == View::Capture ? "field.dropped" : "field.evicted"),
                                                  losses[static_cast<std::size_t>(view_)]),
                                      GlobalDockTone::Neutral, context.theme.fonts);
        if (rowsUsed_ == 0) {
            DrawGlobalDockWrappedText(width, kTextScope.Text(context.localization, search_[0] ? "empty.filter" : "empty.title"),
                                      GlobalDockTone::Neutral, context.theme.fonts);
            if (!search_[0])
                DrawGlobalDockWrappedText(width,
                                          kTextScope.Text(context.localization, projection_.state == Application::NetworkDebuggerState::Live
                                                                                    ? "empty.live"
                                                                                    : "empty.offline"),
                                          GlobalDockTone::Neutral, context.theme.fonts);
        }
        if (const auto interaction = Ui::DrawTable({.id = "##NetworkRecords"}, columns_,
                                                   std::span<const Ui::TableRow>{rows_.data(), rowsUsed_}, context.theme.fonts);
            interaction.activatedRow.has_value()) {
            const auto index = *interaction.activatedRow;
            selection_ = Selection{s.source, s.revision, ordinals_[index], records_[index]};
        }
        return rowsUsed_ != 0;
    }

    /** @brief Resolve only the selected RPC occurrence and revalidate the source at activation. */
    void GlobalDockNetworkPane::DrawRpcSource(const EditorGuiContext &context, const Network::NetworkRpcEvent &r) const {
        auto *navigation = endpoints_.empty() ? nullptr : endpoints_[endpointIndex_].rpcNavigation;
        const Application::NetworkRpcSelection target{selection_->source, selection_->revision, selection_->ordinal, r};
        if (navigation && target.Matches(projection_) &&
            Ui::TextLink("NetworkRpcSource", kTextScope.Text(context.localization, "call.source").c_str(), context.theme.fonts.sansCompact,
                         Theme::TextPx::Label()) &&
            target.Matches(query_->Query()))
            (void)navigation->Reveal(target);
    }

    /** @brief Shows named typed fields from the selected immutable record, never a mutable runtime owner. */
    void GlobalDockNetworkPane::DrawDetails(const float width, const EditorGuiContext &context) {
        if (!selection_)
            return;
        const auto text = [&context](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        if (Ui::TextLink("NetworkCloseDetails", text("details.close").c_str(), context.theme.fonts.sansCompact, Theme::TextPx::Label())) {
            selection_.reset();
            return;
        }
        Ui::SectionTitle(text("details.title").c_str(), context.theme.fonts);
        const auto field = [&](const char *key, const auto value) {
            DrawEvidenceRow(width, context, text(key), std::format("{}", value));
        };
        std::visit([&]<typename VisitedValue>(const VisitedValue &r) {
            using T = std::decay_t<decltype(r)>;
            DrawEvidenceRow(width, context, text("column.event"), RecordEvent(r, context, static_cast<std::size_t>(view_)));
            DrawEvidenceRow(width, context, text("column.connection"), RecordConnection(r));
            if constexpr (std::is_same_v<T, Network::NetworkConnectionRecord>) {
                DrawEvidenceRow(width, context, text("field.bytes"), PacketBytes(r, context));
                if (r.peerSessionGeneration)
                    field("field.session", r.peerSessionGeneration);
                field("metric.protocol", ProtocolLabel(r, context));
                const auto *admitted = r.gameplayAdmitted ? "value.yes" : "value.no";
                DrawEvidenceRow(width, context, text("field.admitted"), text(r.peerSessionGeneration ? admitted : "unavailable"));
            } else if constexpr (std::is_same_v<T, Network::NetworkReplicationRecord>) {
                field("field.registered", r.registered);
                field("field.retired", r.retired);
                field("field.considered", r.considered);
                field("field.published", r.published);
                field("field.failed", r.failed);
                field("field.deferred", r.deferred);
            } else if constexpr (std::is_same_v<T, Network::NetworkObjectRecord>) {
                DrawObjectDetails(width, context, r);
            } else if constexpr (std::is_same_v<T, Network::NetworkRpcEvent>) {
                DrawRpcSource(context, r);
                field("field.session", r.peerSessionGeneration);
                field("field.sender", r.sender.Value());
                field("field.destination", RpcDestination(r, context));
                DrawEvidenceRow(width, context, EnumLabel(r.phase, RpcTickLabels, context), std::to_string(r.tick));
                field("field.direction", EnumLabel(r.direction, RpcDirections, context));
                field("field.delivery", EnumLabel(r.delivery, Deliveries, context));
                field("field.result", EnumLabel(r.outcome, RpcOutcomes, context));
                field("field.rpc_id", r.id.IsValid() ? std::to_string(r.id.Value()) : text("unavailable"));
                field("field.object", r.object.IsValid() ? Occurrence(r.object) : text("unavailable"));
                if (r.invocation)
                    field("field.sequence", r.invocation);
            } else if constexpr (std::is_same_v<T, Network::NetworkRpcRecord>) {
                field("field.accepted", r.accepted);
                field("field.succeeded", r.succeeded);
                field("field.failed", r.failed);
                field("field.cancelled", r.cancelled);
            } else {
                DrawSimulationFields(r, context, text, field);
            }
        }, selection_->record);
        ImGui::Spacing();
        DrawGlobalDockWrappedText(width, context.localization.Get("editor", StateKey(projection_.state)), GlobalDockTone::Neutral,
                                  context.theme.fonts);
        const std::array providerKeys{"provider.unavailable", "provider.deterministic", "provider.native", "provider.other"};
        DrawGlobalDockWrappedText(width, text(providerKeys[static_cast<std::size_t>(projection_.snapshot.provider)]),
                                  GlobalDockTone::Neutral, context.theme.fonts);
        const auto &source = selection_->source;
        DrawEvidenceRow(width, context, text("source.identity"),
                        std::format("{} / {} / {} / {} | {}", source.process, source.session, source.scene, source.sceneGeneration,
                                    selection_->revision));
    }

    /** @brief Keeps filter, record table and selected evidence in padded responsive regions. */
    void GlobalDockNetworkPane::DrawEvidence(const float width, const EditorGuiContext &context) {
        const auto metrics = ResolveGlobalDockPaneMetrics();
        const auto origin = ImGui::GetCursorScreenPos();
        const float scale = Theme::GetActiveTokens().sizes.uiScale;
        const float availableHeight =
            std::max(1.0F, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - origin.y - metrics.contentPadding);
        const float innerWidth = std::max(1.0F, width - metrics.contentPadding * 2);
        const bool sideBySide = selection_.has_value() && innerWidth >= 760.0F * scale;
        const float detailsWidth = sideBySide ? std::min(360.0F * scale, innerWidth * 0.36F) : innerWidth;
        const float listWidth = sideBySide ? innerWidth - detailsWidth - metrics.columnGap : innerWidth;
        const float listHeight = selection_ && !sideBySide ? std::max(90.0F * scale, availableHeight * 0.45F) : availableHeight;
        ImGui::SetCursorScreenPos({origin.x + metrics.contentPadding, origin.y + 6.0F * scale});
        ImGui::BeginChild("##NetworkEvidence", {listWidth, listHeight}, false, ImGuiWindowFlags_NoSavedSettings);
        if (view_ == View::Connections)
            DrawOverview(listWidth, context);
        (void)DrawHistory(listWidth, context);
        ImGui::EndChild();
        if (selection_) {
            ImGui::SetCursorScreenPos(
                sideBySide ? ImVec2{origin.x + metrics.contentPadding + listWidth + metrics.columnGap, origin.y + 6.0F * scale}
                           : ImVec2{origin.x + metrics.contentPadding, origin.y + listHeight + metrics.columnGap});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {metrics.contentPadding, metrics.contentPadding});
            ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::Bg1());
            ImGui::BeginChild("##NetworkDetails",
                              {detailsWidth,
                               sideBySide ? availableHeight : std::max(90.0F * scale, availableHeight - listHeight - metrics.columnGap)},
                              false, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysUseWindowPadding);
            DrawDetails(std::max(1.0F, detailsWidth - metrics.contentPadding * 2), context);
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
    }
}  // namespace Horo::Editor
