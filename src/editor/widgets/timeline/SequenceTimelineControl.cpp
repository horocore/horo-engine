#include "Horo/Editor/SequenceTimelineControl.h"

#include "Horo/Editor/EditorUiComponents.h"

#include <algorithm>
#include <format>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <utility>

namespace Horo::Editor::Ui {
    namespace {
        /** @brief Scrubs the focused lane by whole frames and keeps the new playhead inside the visible interval. */
        bool ScrubLane(const std::uint64_t duration, SequenceTimelineState &state) {
            if (duration == 0 || !ImGui::IsItemFocused() || ImGui::GetIO().KeyMods != 0 ||
                (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0)
                return false;
            const auto id = ImGui::GetItemID();
            for (const auto key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_Home, ImGuiKey_End})
                if (ImGui::TestKeyOwner(key, id))
                    ImGui::SetKeyOwner(key, id);

            const auto previous = state.playhead;
            if (ImGui::IsKeyPressed(ImGuiKey_Home, ImGuiInputFlags_None, id))
                state.playhead = 0;
            else if (ImGui::IsKeyPressed(ImGuiKey_End, ImGuiInputFlags_None, id))
                state.playhead = duration - 1;
            else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, id) && state.playhead > 0)
                --state.playhead;
            else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, id) && state.playhead < duration - 1)
                ++state.playhead;
            else
                return false;

            const auto span = state.VisibleFrames(duration);
            const auto start = state.firstFrame;
            if (state.playhead < start)
                state.firstFrame = state.playhead;
            else if (state.playhead - start >= span)
                state.firstFrame = state.playhead - (span - 1);
            return state.playhead != previous || state.firstFrame != start;
        }

        /** @brief Draws one bounded lane; source metadata does not contain key times, so none are invented. */
        void SelectKey(const Cinematic::SequenceTrackSchema &track, SequenceTimelineState &state) {
            state.selectedTrack = track.id.stableValue;
            const auto key = std::ranges::lower_bound(track.keys, state.playhead, {}, &Cinematic::ScalarCurveKey::time);
            if (key == track.keys.end() || static_cast<std::uint64_t>(key->time) != state.playhead)
                return;
            state.selectedFrame = state.playhead;
            state.value = key->value;
            state.incoming = key->tangentIn.valueOffset;
            state.outgoing = key->tangentOut.valueOffset;
            state.cubic = key->interpolation == Cinematic::CurveInterpolation::CubicBezier;
        }

        bool KeyControls(const Cinematic::SequenceTrackSchema &track, SequenceTimelineState &state, const SequenceTimelineLabels &labels) {
            bool changed = ImGui::InputFloat(labels.value.c_str(), &state.value);
            changed |= ImGui::Checkbox(labels.cubic.c_str(), &state.cubic);
            if (state.cubic) {
                changed |= ImGui::InputFloat(labels.incoming.c_str(), &state.incoming);
                changed |= ImGui::InputFloat(labels.outgoing.c_str(), &state.outgoing);
            }
            if (ImGui::Button(labels.set_key.c_str()))
                state.edit = SequenceEdit::SetKey;
            if (ImGui::Button(labels.move_key.c_str()))
                state.edit = SequenceEdit::MoveKey;
            if (ImGui::Button(labels.delete_key.c_str()))
                state.edit = SequenceEdit::DeleteKey;
            const auto id = track.id.stableValue;
            const auto toggle = [&](const std::string &label, std::uint64_t &selection) {
                bool enabled = selection == id;
                if (!ImGui::Checkbox(label.c_str(), &enabled))
                    return false;
                selection = enabled ? id : 0;
                return true;
            };
            changed |= toggle(labels.solo, state.soloTrack);
            changed |= toggle(labels.mute, state.mutedTrack);
            if (!track.keys.empty() && state.mutedTrack != id && (!state.soloTrack || state.soloTrack == id) &&
                std::in_range<Cinematic::CurveTime>(state.playhead)) {
                const auto curve = Cinematic::ScalarCurveView::Create(track.keys);
                if (curve.HasValue()) {
                    auto sample = curve.Value().Sample(static_cast<Cinematic::CurveTime>(state.playhead));
                    if (sample.HasValue())
                        ImGui::TextWrapped("%s %.6g", labels.sample.c_str(), sample.Value().value);
                }
            }
            return changed || state.edit != SequenceEdit::None;
        }

        bool DrawLane(const Cinematic::SequenceTrackSchema &track, const std::uint64_t duration, SequenceTimelineState &state,
                      const float height) {
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float width = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            ImGui::InvisibleButton("##lane", {width, height}, ImGuiButtonFlags_EnableNav);
            const bool changed = ScrubLane(duration, state);
            auto *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(origin, {origin.x + width, origin.y + height}, Theme::U32(Theme::Bg2()),
                                Theme::GetActiveTokens().radii.control);
            constexpr int divisions = 4;
            for (int tick = 0; tick <= divisions; ++tick) {
                const float x = origin.x + width * static_cast<float>(tick) / divisions;
                draw->AddLine({x, origin.y}, {x, origin.y + height}, Theme::U32(Theme::Border()));
            }
            const auto visible = state.VisibleFrames(duration);
            auto it = std::ranges::lower_bound(track.keys, state.firstFrame, {}, &Cinematic::ScalarCurveKey::time);
            float lastX = origin.x - 2;
            while (it != track.keys.end()) {
                const auto offset = static_cast<std::uint64_t>(it->time) - state.firstFrame;
                if (offset >= visible)
                    break;
                const auto x = origin.x + width * static_cast<float>(offset) / std::max<std::uint64_t>(visible - 1, 1);
                if (x >= lastX + 1) {
                    draw->AddCircleFilled({x, origin.y + height * 0.5F}, height * 0.16F, Theme::U32(Theme::Accent()));
                    lastX = x;
                }
                ++it;
            }
            if (const auto span = state.VisibleFrames(duration);
                state.playhead >= state.firstFrame && state.playhead - state.firstFrame < span) {
                const double fraction =
                    span <= 1 ? 0.0 : static_cast<double>(state.playhead - state.firstFrame) / static_cast<double>(span - 1);
                const float x = origin.x + static_cast<float>(fraction) * width;
                draw->AddLine({x, origin.y}, {x, origin.y + height}, Theme::U32(Theme::Accent()), Theme::GetActiveTokens().sizes.uiScale);
            }
            if (ImGui::IsItemFocused())
                draw->AddRect(origin, {origin.x + width, origin.y + height}, Theme::U32(Theme::Accent()),
                              Theme::GetActiveTokens().radii.control, 0, Theme::GetActiveTokens().sizes.uiScale);
            if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                state.playhead = state.FrameAt(duration, (ImGui::GetIO().MousePos.x - origin.x) / width);
                return true;
            }
            return changed;
        }

        /** @brief Draws only delivered track types with vertically scrollable, width-constrained labels. */
        bool DrawTracks(const Cinematic::SequenceAssetData &data, SequenceTimelineState &state, const SequenceTimelineLabels &labels) {
            bool changed = false;
            if (const float height = DesignSystem::MetricsFor(Theme::GetActiveTokens(), ComponentSize::Medium).minimumHeight;
                ImGui::BeginTable("##tracks", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                                  {0.0F, std::max(height, ImGui::GetContentRegionAvail().y)})) {
                ImGui::TableSetupColumn("##track", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableSetupColumn("##timeline", ImGuiTableColumnFlags_WidthStretch, 2.0F);
                for (const auto &track : data.tracks) {
                    if (!IsTimelineTrackAvailable(track.type))
                        continue;
                    const std::string identity = std::format("{}:{}", track.id.stableValue, track.id.generation);
                    ImGui::PushID(identity.c_str());
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextWrapped("%s · %s: %u", labels.trackTypes[static_cast<std::size_t>(track.type)].c_str(), labels.keys.c_str(),
                                       track.keyframeCount);
                    ImGui::TableSetColumnIndex(1);
                    if (DrawLane(track, data.durationFrames, state, height)) {
                        SelectKey(track, state);
                        changed = true;
                    }
                    if (track.id.stableValue == state.selectedTrack && track.type == Cinematic::SequenceTrackType::Property &&
                        (!track.keys.empty() || track.keyframeCount == 0))
                        changed |= KeyControls(track, state, labels);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            return changed;
        }
    }  // namespace

    /** @copydoc SequenceTimeline */
    bool SequenceTimeline(const Cinematic::SequenceAsset &asset, SequenceTimelineState &state, const SequenceTimelineLabels &labels,
                          const Theme::Fonts &fonts) {
        const auto &data = asset.Data();
        state.Clamp(data.durationFrames);
        Theme::ScopedTextStyle typography(fonts.sans, Theme::TextPx::Label(), Theme::FontPx::Sans);
        const std::string range =
            std::format("{} – {} / {}", state.firstFrame, state.FrameAt(data.durationFrames, 1.0), data.durationFrames);
        ImGui::TextWrapped("%s", range.c_str());
        ImGui::TextWrapped("%s", data.name.c_str());
        ImGui::TextWrapped("%s", labels.noContext.c_str());
        ImGui::TextWrapped("%s", labels.zoom.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        bool changed = ImGui::SliderScalar("##zoom", ImGuiDataType_Double, &state.zoom, &SequenceTimelineState::MinimumZoom,
                                           &SequenceTimelineState::MaximumZoom, "%.1fx");
        ImGui::TextWrapped("%s", labels.scroll.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        changed = ImGui::InputScalar("##scroll", ImGuiDataType_U64, &state.firstFrame) || changed;
        ImGui::TextWrapped("%s", labels.playhead.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        changed = ImGui::InputScalar("##playhead", ImGuiDataType_U64, &state.playhead) || changed;
        state.Clamp(data.durationFrames);
        if (!labels.save.empty()) {
            if (ImGui::Button(labels.undo.c_str()))
                state.edit = SequenceEdit::Undo;
            ImGui::SameLine();
            if (ImGui::Button(labels.redo.c_str()))
                state.edit = SequenceEdit::Redo;
            if (ImGui::Button(labels.save.c_str()))
                state.edit = SequenceEdit::Save;
            changed |= state.edit != SequenceEdit::None;
        }
        if (const bool unavailable = std::ranges::any_of(data.tracks,
                                                         [](const auto &track) {
            return !IsTimelineTrackAvailable(track.type);
        });
            unavailable)
            ImGui::TextWrapped("%s", labels.unavailable.c_str());
        if (data.tracks.empty())
            ImGui::TextWrapped("%s", labels.empty.c_str());
        return DrawTracks(data, state, labels) || changed;
    }
}  // namespace Horo::Editor::Ui
