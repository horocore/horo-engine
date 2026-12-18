#include "Horo/Editor/SequenceTimelineControl.h"

#include "Horo/Editor/EditorUiComponents.h"

#include <algorithm>
#include <array>
#include <format>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <utility>

namespace Horo::Editor::Ui {
    namespace {
        /** @brief Scrubs the focused lane by whole frames and keeps the new playhead inside the visible interval. */
        bool ScrubLane(const std::uint64_t duration, SequenceTimelineState &state) {
            if (duration == 0 || !ImGui::IsItemFocused() || ImGui::GetIO().KeyMods != 0)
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

        /** @brief Keep the curve and lane on the same captured key while the playhead moves. */
        void SelectKey(const Cinematic::SequenceTrackSchema &track, SequenceTimelineState &state) {
            if (state.selectedTrack != track.id.stableValue) {
                state.selectedFrame = state.playhead;
                state.selectedTrack = track.id.stableValue;
            }
            const auto cut = std::ranges::find(track.cuts, state.playhead, &Cinematic::SequenceCameraKey::frame);
            if (cut != track.cuts.end())
                state.cameraObject = cut->object;
            const auto key = std::ranges::lower_bound(track.keys, state.playhead, {}, &Cinematic::ScalarCurveKey::time);
            if (key == track.keys.end() || static_cast<std::uint64_t>(key->time) != state.playhead)
                return;
            state.selectedFrame = state.playhead;
            state.value = key->value;
            state.incoming = key->tangentIn.valueOffset;
            state.outgoing = key->tangentOut.valueOffset;
            state.incomingFrames = key->tangentIn.timeOffset;
            state.outgoingFrames = key->tangentOut.timeOffset;
            state.interpolation = state.compact ? Cinematic::CurveInterpolation::Linear : key->interpolation;
        }

        /** @brief Use the same horizontal hit area for a point and its timeline marker. */
        std::uint64_t PickKey(const SequenceTimelineState &state, std::uint64_t duration, std::span<const Cinematic::ScalarCurveKey> keys,
                              float left, float width) {
            return PickTimelineFrame(state, duration, keys, (ImGui::GetIO().MousePos.x - left) / width,
                                     5.0F * Theme::GetActiveTokens().sizes.uiScale / width);
        }

        float CurveHeight(float value, float low, float high) {
            if (high == low)
                return 0.5F;
            return static_cast<float>((static_cast<double>(value) - low) / (static_cast<double>(high) - low));
        }

        void DrawCurvePoints(const Cinematic::ScalarCurveView &curve, const SequenceTimelineState &state, std::uint64_t duration,
                             ImRect bounds, float low, float high) {
            const auto span = state.VisibleFrames(duration);
            const auto keys = curve.Keys();
            auto it = std::ranges::lower_bound(keys, state.firstFrame, {}, &Cinematic::ScalarCurveKey::time);
            auto *draw = ImGui::GetWindowDrawList();
            float previous = bounds.Min.x - 2;
            for (; it != keys.end(); ++it) {
                const auto time = static_cast<std::uint64_t>(it->time);
                if (time - state.firstFrame >= span)
                    break;
                const auto x =
                    bounds.Min.x + bounds.GetWidth() * static_cast<float>(time - state.firstFrame) / std::max<std::uint64_t>(1, span - 1);
                const bool selected = time == state.selectedFrame;
                if (x < previous + 1 && !selected)
                    continue;
                previous = x;
                const float y = bounds.Max.y - bounds.GetHeight() * CurveHeight(it->value, low, high);
                draw->AddCircleFilled({x, y}, (selected ? 4.0F : 2.5F) * Theme::GetActiveTokens().sizes.uiScale,
                                      Theme::U32(selected ? Theme::Accent() : Theme::Text()));
            }
        }

        /** @brief Draw a bounded preview with the same random-access sampler used for runtime playback. */
        bool CurvePreview(const Cinematic::ScalarCurveView &curve, std::uint64_t duration, SequenceTimelineState &state) {
            std::array<float, 128> samples{};
            for (std::size_t i = 0; i < samples.size(); ++i) {
                const auto frame = state.FrameAt(duration, static_cast<double>(i) / (samples.size() - 1));
                if (!std::in_range<Cinematic::CurveTime>(frame))
                    return false;
                const auto sample = curve.Sample(static_cast<Cinematic::CurveTime>(frame));
                if (sample.HasError())
                    return false;
                samples[i] = sample.Value().value;
            }
            const float width = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            auto [low, high] = std::ranges::minmax(samples);
            const auto keys = curve.Keys();
            const auto first = std::ranges::lower_bound(keys, state.firstFrame, {}, &Cinematic::ScalarCurveKey::time);
            const auto end = std::ranges::upper_bound(keys, state.FrameAt(duration, 1), {}, &Cinematic::ScalarCurveKey::time);
            for (auto key = first; key != end; ++key) {
                low = std::min(low, key->value);
                high = std::max(high, key->value);
            }
            for (auto &value : samples)
                value = CurveHeight(value, low, high);
            const auto padding = ImGui::GetStyle().FramePadding;
            ImGui::PlotLines("##curve", samples.data(), static_cast<int>(samples.size()), 0, nullptr, 0.0F, 1.0F,
                             {width, ImGui::GetFrameHeight() * 3});
            ImRect bounds(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            bounds.Min.x += padding.x;
            bounds.Max.x -= padding.x;
            bounds.Min.y += padding.y;
            bounds.Max.y -= padding.y;
            if (bounds.GetWidth() < 1)
                return false;
            DrawCurvePoints(curve, state, duration, bounds, low, high);
            if (!ImGui::IsItemClicked())
                return false;
            state.playhead = PickKey(state, duration, curve.Keys(), bounds.Min.x, bounds.GetWidth());
            return true;
        }

        /** @brief Use the full lane for numeric entry and keep translated labels inside narrow columns. */
        void CurveField(const std::string &label) {
            ImGui::TextWrapped("%s", label.c_str());
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        }

        /** @brief The left key controls the outgoing segment. Its right neighbour owns the incoming handle. */
        bool CurveControls(SequenceTimelineState &state, const SequenceTimelineLabels &labels) {
            using Mode = Cinematic::CurveInterpolation;
            if (state.compact)
                return false;
            bool changed = false;
            const auto current = static_cast<std::size_t>(state.interpolation);
            if (current >= labels.modes.size())
                return false;
            CurveField(labels.interpolation);
            if (ImGui::BeginCombo("##interpolation", labels.modes[current].c_str())) {
                for (std::size_t i = 0; i < labels.modes.size(); ++i) {
                    if (ImGui::Selectable(labels.modes[i].c_str(), current == i)) {
                        state.interpolation = static_cast<Mode>(i);
                        changed = true;
                    }
                    if (current == i)
                        ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            CurveField(labels.incomingFrames);
            changed |= ImGui::InputScalar("##incomingFrames", ImGuiDataType_S64, &state.incomingFrames);
            CurveField(labels.incoming);
            changed |= ImGui::InputFloat("##incoming", &state.incoming);
            if (state.interpolation == Mode::CubicBezier || state.interpolation == Mode::HermiteSpline) {
                CurveField(labels.outgoingFrames);
                changed |= ImGui::InputScalar("##outgoingFrames", ImGuiDataType_S64, &state.outgoingFrames);
                CurveField(labels.outgoing);
                changed |= ImGui::InputFloat("##outgoing", &state.outgoing);
            }
            return changed;
        }

        bool KeyControls(const Cinematic::SequenceTrackSchema &track, std::uint64_t duration, SequenceTimelineState &state,
                         const SequenceTimelineLabels &labels) {
            CurveField(labels.value);
            bool changed = ImGui::InputFloat("##value", &state.value);
            if (changed && state.recording && !state.compact)
                state.edit = SequenceEdit::RecordKey;
            changed |= CurveControls(state, labels);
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
                    if (CurvePreview(curve.Value(), duration, state)) {
                        SelectKey(track, state);
                        changed = true;
                    }
                    auto sample = curve.Value().Sample(static_cast<Cinematic::CurveTime>(state.playhead));
                    if (sample.HasValue())
                        ImGui::TextWrapped("%s %.6g", labels.sample.c_str(), sample.Value().value);
                }
            }
            return changed || state.edit != SequenceEdit::None;
        }

        /** @brief Collapse adjacent keys that project to the same pixel. */
        void DrawKeyMarkers(const Cinematic::SequenceTrackSchema &track, std::uint64_t duration, const SequenceTimelineState &state,
                            ImVec2 origin, float width, float height) {
            auto *draw = ImGui::GetWindowDrawList();
            const auto visible = state.VisibleFrames(duration);
            auto it = std::ranges::lower_bound(track.keys, state.firstFrame, {}, &Cinematic::ScalarCurveKey::time);
            for (const auto &window : track.windows) {
                if (window.firstFrame >= state.firstFrame + visible)
                    break;
                const auto end = window.firstFrame + window.duration;
                if (end <= state.firstFrame)
                    continue;
                const auto left = std::max(window.firstFrame, state.firstFrame) - state.firstFrame;
                const auto right = std::min(end - state.firstFrame, visible);
                draw->AddRectFilled({origin.x + width * left / visible, origin.y + height * 0.25F},
                                    {origin.x + width * right / visible, origin.y + height * 0.75F}, Theme::U32(Theme::Accent()));
            }
            for (const auto &cut : track.cuts) {
                if (cut.frame < state.firstFrame || cut.frame - state.firstFrame >= visible)
                    continue;
                const auto x = origin.x + width * (cut.frame - state.firstFrame) / std::max<std::uint64_t>(visible - 1, 1);
                draw->AddLine({x, origin.y}, {x, origin.y + height}, Theme::U32(Theme::Accent()),
                              Theme::GetActiveTokens().sizes.uiScale * 2);
            }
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
        }

        /** @brief Focus can survive a disable. End any in-flight drag without committing its preview. */
        bool HandleLaneInput(const Cinematic::SequenceTrackSchema &track, std::uint64_t duration, SequenceTimelineState &state,
                             bool pressed) {
            const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
            const bool dragging = state.draggingKey && state.selectedTrack == track.id.stableValue;
            if (dragging && (disabled || ImGui::IsItemDeactivated())) {
                state.draggingKey = false;
                if (!disabled && state.selectedFrame != state.playhead)
                    state.edit = SequenceEdit::MoveKey;
                return true;
            }
            if (disabled)
                return false;
            const bool scrubbed = ScrubLane(duration, state);
            if (!ImGui::IsItemActive() || !ImGui::IsMouseDown(ImGuiMouseButton_Left))
                return scrubbed || (pressed && ImGui::IsItemActivated() && ImGui::GetIO().KeyMods == 0);

            const float left = ImGui::GetItemRectMin().x;
            const float width = ImGui::GetItemRectSize().x;
            if (ImGui::IsItemActivated()) {
                state.playhead = PickKey(state, duration, track.keys, left, width);
                SelectKey(track, state);
                state.draggingKey = std::ranges::binary_search(track.keys, state.playhead, {}, &Cinematic::ScalarCurveKey::time);
            } else if (!state.draggingKey || ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                state.playhead = state.FrameAt(duration, (ImGui::GetIO().MousePos.x - left) / width);
            }
            return true;
        }

        bool DrawLane(const Cinematic::SequenceTrackSchema &track, const std::uint64_t duration, SequenceTimelineState &state,
                      const float height) {
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float width = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            const bool pressed = ImGui::InvisibleButton("##lane", {width, height}, ImGuiButtonFlags_EnableNav);
            const bool changed = HandleLaneInput(track, duration, state, pressed);
            auto *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(origin, {origin.x + width, origin.y + height}, Theme::U32(Theme::Bg2()),
                                Theme::GetActiveTokens().radii.control);
            constexpr int divisions = 4;
            for (int tick = 0; tick <= divisions; ++tick) {
                const float x = origin.x + width * static_cast<float>(tick) / divisions;
                draw->AddLine({x, origin.y}, {x, origin.y + height}, Theme::U32(Theme::Border()));
            }
            DrawKeyMarkers(track, duration, state, origin, width, height);
            if (ImGui::IsItemFocused())
                draw->AddRect(origin, {origin.x + width, origin.y + height}, Theme::U32(Theme::Accent()),
                              Theme::GetActiveTokens().radii.control, 0, Theme::GetActiveTokens().sizes.uiScale);
            return changed;
        }

        /** @brief Wrap toolbar items at the themed text width instead of clipping the track table. */
        void ContinueRow(const std::string &text, bool checkbox = false) {
            const auto &style = ImGui::GetStyle();
            const auto padding = checkbox ? ImGui::GetFrameHeight() + style.ItemInnerSpacing.x : 2 * style.FramePadding.x;
            const auto required = ImGui::CalcTextSize(text.c_str()).x + padding + style.ItemSpacing.x;
            if (ImGui::GetItemRectMax().x + required <= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
                ImGui::SameLine();
        }

        /** @brief Do not offer destructive edits on metadata-only camera lanes. */
        bool CameraControls(const Cinematic::SequenceAssetData &data, SequenceTimelineState &state, const SequenceTimelineLabels &labels) {
            const auto lane =
                std::ranges::find(data.tracks, Cinematic::SequenceTrackType::CameraCut, &Cinematic::SequenceTrackSchema::type);
            if (lane != data.tracks.end() && lane->cuts.size() != lane->keyframeCount)
                return false;
            bool changed = false;
            if (ImGui::TreeNodeEx("##camera", ImGuiTreeNodeFlags_SpanAvailWidth, "%s",
                                  labels.trackTypes[static_cast<std::size_t>(Cinematic::SequenceTrackType::CameraCut)].c_str())) {
                changed |= ImGui::InputScalar(labels.camera_object.c_str(), ImGuiDataType_U64, &state.cameraObject);
                ImGui::BeginDisabled(state.cameraObject == 0);
                if (ImGui::Button(labels.set_key.c_str()))
                    state.edit = SequenceEdit::SetCamera;
                ImGui::EndDisabled();
                ContinueRow(labels.delete_key);
                if (ImGui::Button(labels.delete_key.c_str()))
                    state.edit = SequenceEdit::DeleteCamera;
                ImGui::TreePop();
            }
            if (lane != data.tracks.end() && !lane->cuts.empty() && ImGui::Checkbox(labels.preview_camera.c_str(), &state.cameraPreview))
                state.edit = SequenceEdit::ToggleCamera;
            return changed || state.edit != SequenceEdit::None;
        }

        /** @brief Playback runs only while this document is presented. Recording is local to this tab. */
        bool Transport(const Cinematic::SequenceAssetData &data, SequenceTimelineState &state, const SequenceTimelineLabels &labels) {
            bool changed = state.playing;
            if (ImGui::Button(state.playing ? labels.pause.c_str() : labels.play.c_str())) {
                state.playing = !state.playing;
                if (state.playing && state.playhead == data.durationFrames - 1)
                    state.playhead = 0;
                state.subframe = 0;
                changed = true;
            }
            if (state.playing && !state.draggingKey)
                state.Advance(data.durationFrames,
                              static_cast<double>(ImGui::GetIO().DeltaTime) * data.frameRate.numerator / data.frameRate.denominator);
            ContinueRow(labels.add_property);
            if (ImGui::Button(labels.add_property.c_str()))
                state.edit = SequenceEdit::AddProperty;
            if (ImGui::TreeNodeEx("##recording", ImGuiTreeNodeFlags_SpanAvailWidth, "%s%s", labels.record.c_str(),
                                  state.recording ? " *" : "")) {
                if (ImGui::Checkbox(labels.compact.c_str(), &state.compact)) {
                    changed = true;
                    state.interpolation = Cinematic::CurveInterpolation::Linear;
                    const auto lane = std::ranges::find_if(data.tracks, [&](const auto &track) {
                        return track.id.stableValue == state.selectedTrack;
                    });
                    if (lane != data.tracks.end())
                        SelectKey(*lane, state);
                }
                if (state.compact) {
                    state.recording = false;
                    ImGui::TextWrapped("%s", labels.linear_only.c_str());
                } else {
                    ContinueRow(labels.record, true);
                    changed |= ImGui::Checkbox(labels.record.c_str(), &state.recording);
                }
                ImGui::TreePop();
            }
            changed |= CameraControls(data, state, labels);
            if (state.conflict && ImGui::Button(labels.reload.c_str()))
                state.edit = SequenceEdit::Reload;
            return changed || state.edit != SequenceEdit::None;
        }

        /** @brief Draws only delivered track types with vertically scrollable, width-constrained labels. */
        bool DrawTracks(const Cinematic::SequenceAssetData &data, SequenceTimelineState &state, const SequenceTimelineLabels &labels) {
            bool changed = false;
            if (const float height = DesignSystem::MetricsFor(Theme::GetActiveTokens(), ComponentSize::Medium).minimumHeight;
                ImGui::BeginTable("##tracks", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                                  {0.0F, std::max(height, ImGui::GetContentRegionAvail().y)})) {
                ImGui::TableSetupColumn("##track", ImGuiTableColumnFlags_WidthStretch, 1.5F);
                ImGui::TableSetupColumn("##timeline", ImGuiTableColumnFlags_WidthStretch, 2.0F);
                for (const auto &track : data.tracks) {
                    if (!IsTimelineTrackAvailable(track.type) && track.windows.empty())
                        continue;
                    const std::string identity = std::format("{}:{}", track.id.stableValue, track.id.generation);
                    ImGui::PushID(identity.c_str());
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextWrapped("%s · %s: %u", labels.trackTypes[static_cast<std::size_t>(track.type)].c_str(), labels.keys.c_str(),
                                       track.keyframeCount);
                    if (track.binding.object) {
                        constexpr std::array channels{"", "T.x", "T.y", "T.z", "Q.x", "Q.y", "Q.z", "Q.w", "S.x", "S.y", "S.z", "I"};
                        const auto label =
                            std::format("#{} · {}", track.binding.object, channels.at(static_cast<std::size_t>(track.binding.channel)));
                        ImGui::TextUnformatted(label.c_str());
                    }
                    ImGui::TableSetColumnIndex(1);
                    if (DrawLane(track, data.durationFrames, state, height)) {
                        if (!state.draggingKey && state.edit == SequenceEdit::None)
                            SelectKey(track, state);
                        changed = true;
                    }
                    if (track.id.stableValue == state.selectedTrack &&
                        (track.type == Cinematic::SequenceTrackType::Property || track.binding.object) &&
                        (!track.keys.empty() || track.keyframeCount == 0))
                        changed |= KeyControls(track, data.durationFrames, state, labels);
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
        ImGui::TextWrapped("%s%s", data.name.c_str(), state.dirty ? " *" : "");
        if (!state.cameraPreview)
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
            ContinueRow(labels.redo);
            if (ImGui::Button(labels.redo.c_str()))
                state.edit = SequenceEdit::Redo;
            ContinueRow(labels.save);
            if (ImGui::Button(labels.save.c_str()))
                state.edit = SequenceEdit::Save;
            ContinueRow(state.playing ? labels.pause : labels.play);
            changed |= Transport(data, state, labels);
        }
        if (const bool unavailable = std::ranges::any_of(data.tracks,
                                                         [](const auto &track) {
            return !IsTimelineTrackAvailable(track.type) && track.windows.empty();
        });
            unavailable)
            ImGui::TextWrapped("%s", labels.unavailable.c_str());
        if (data.tracks.empty())
            ImGui::TextWrapped("%s", labels.empty.c_str());
        return DrawTracks(data, state, labels) || changed;
    }
}  // namespace Horo::Editor::Ui
