#include "Horo/Editor/GuiLiveReload.h"
#include "InspectorComponentCard.h"
#include "InspectorComponentWidgets.h"
#include "definitions/scene/AudioListenerFields.h"
#include "definitions/scene/AudioSourceFields.h"

#include <array>
#include <variant>

namespace Horo::Editor::InspectorComponentWidgets {
    using namespace InspectorPanelDetail;

    namespace {
        /** @brief Resolves localized audio-inspector copy without changing authored identity. */
        const char *Label(const EditorGuiContext &context, const char *key) {
            return context.localization.Get("editor", key).c_str();
        }

        /** @brief Edits a stable typed identity exactly; zero remains an explicit invalid draft. */
        template <typename Id> bool DrawIdentity(const EditorGuiContext &context, const char *key, Id &id) {
            std::uint64_t value = id.Value();
            const auto edit = Ui::DrawUnsignedPropRow(Label(context, key), key, value, context.theme.fonts, value == 0);
            if (edit.changed) {
                auto parsed = GuiLive::HostSymbol<&Id::Create>()(value);
                id = parsed.HasValue() ? parsed.Value() : Id{};
            }
            return edit.committed;
        }

        /** @brief Parses persistent asset UUIDs into their distinct Audio-owned asset type. */
        template <typename Id> bool DrawAssetIdentity(const EditorGuiContext &context, const char *key, Id &id, std::string &text) {
            Ui::DrawPropRow(Label(context, key), "", context.theme.fonts);
            const bool changed = Ui::InputTextControl(key, text, 36, context.theme.fonts);
            const bool committed = ImGui::IsItemDeactivatedAfterEdit();
            if (changed) {
                const auto parsed = Assets::AssetId::Parse(text);
                id = parsed.HasValue() ? GuiLive::HostSymbol<&Id::Create>()(parsed.Value()).Value() : Id{};
            }
            return committed;
        }

        /** @brief Edits an optional identity, with zero meaning explicit default routing/no group. */
        template <typename Id> bool DrawOptionalIdentity(const EditorGuiContext &context, const char *key, std::optional<Id> &id) {
            std::uint64_t value = id ? id->Value() : 0;
            const auto edit = Ui::DrawUnsignedPropRow(Label(context, key), key, value, context.theme.fonts);
            if (edit.changed)
                id = value == 0 ? std::nullopt : std::optional{GuiLive::HostSymbol<&Id::Create>()(value).Value()};
            return edit.committed;
        }

        /** @brief Edits the complete typed reference family and the identities owned by that family. */
        bool DrawSoundReference(const EditorGuiContext &context, Audio::AudioSoundReference &sound, std::string &soundIdentity) {
            const std::array entries{Label(context, "workspace.inspector.audio.unassigned"),
                                     Label(context, "workspace.inspector.audio.clip"),
                                     Label(context, "workspace.inspector.audio.variation"),
                                     Label(context, "workspace.inspector.audio.stream"),
                                     Label(context, "workspace.inspector.audio.music"),
                                     Label(context, "workspace.inspector.audio.extension")};
            auto kind = static_cast<int>(sound.kind);
            bool committed = Ui::DrawComboPropRow(Label(context, "workspace.inspector.audio.sound_kind"), "audio_kind", kind, entries,
                                                  context.theme.fonts);
            if (committed) {
                soundIdentity.clear();
                sound.kind = static_cast<Audio::AudioSoundReferenceKind>(kind);
                using enum Audio::AudioSoundReferenceKind;
                switch (sound.kind) {
                    case Unassigned:
                        sound.target = std::monostate{};
                        break;
                    case Clip:
                        sound.target = Audio::AudioClipId{};
                        break;
                    case Extension:
                        sound.target = Audio::AudioSoundExtensionReference{};
                        break;
                    default:
                        sound.target = Audio::AudioSoundId{};
                        break;
                }
            }
            if (auto *clip = std::get_if<Audio::AudioClipId>(&sound.target))
                committed = DrawAssetIdentity(context, "workspace.inspector.audio.sound_id", *clip, soundIdentity) || committed;
            if (auto *definition = std::get_if<Audio::AudioSoundId>(&sound.target))
                committed = DrawAssetIdentity(context, "workspace.inspector.audio.sound_id", *definition, soundIdentity) || committed;
            if (auto *extension = std::get_if<Audio::AudioSoundExtensionReference>(&sound.target)) {
                committed = DrawIdentity(context, "workspace.inspector.audio.provider_id", extension->contribution) || committed;
                committed =
                    DrawAssetIdentity(context, "workspace.inspector.audio.sound_id", extension->definition, soundIdentity) || committed;
            }
            return committed;
        }

        /** @brief Keeps typed asset/routing identity editing with its owning transaction adapters. */
        bool DrawPlaybackReferences(const EditorGuiContext &context, Runtime::AudioSourceComponent &source, std::string &soundIdentity) {
            const bool sound = DrawSoundReference(context, source.sound, soundIdentity);
            const bool bus = DrawOptionalIdentity(context, "workspace.inspector.audio.bus", source.playback.bus);
            const bool group =
                DrawOptionalIdentity(context, "workspace.inspector.audio.concurrency_group", source.playback.concurrency.group);
            return sound || bus || group;
        }
    }  // namespace

    /** @copydoc DrawAudioSource */
    InspectorAudioSourceEdit DrawAudioSource(std::optional<Runtime::AudioSourceComponent> &source, std::string &soundIdentity,
                                             const EditorGuiContext &context) {
        if (!source.has_value())
            return {};

        Ui::Card card(Ui::CardProps{.id = "##AudioSourceCard"});
        const ComponentTitleBarResult header =
            DrawComponentTitleBar(card, Label(context, "workspace.inspector.audio_source"), {.enabled = source->enabled}, context);
        if (header.resetRequested) {
            const bool enabled = source->enabled;
            source = Runtime::AudioSourceComponent{};
            source->enabled = enabled;
        }
        if (header.toggleEnabledRequested)
            source->enabled = !source->enabled;
        const bool cancelRequested = IsInspectorCardEscapeRequested();
        if (!card.BeginBody())
            return {.cancelRequested = cancelRequested,
                    .committed = header.resetRequested || header.toggleEnabledRequested,
                    .removeRequested = header.removeRequested};
        ImGui::BeginDisabled(!source->enabled);

        const auto fields = InspectorFields::Draw(*source, context);
        const bool references = DrawPlaybackReferences(context, *source, soundIdentity);
        const bool committed = references || fields.committed || header.resetRequested || header.toggleEnabledRequested;
        ImGui::EndDisabled();
        card.Finish();
        return {.cancelRequested = cancelRequested, .committed = committed, .removeRequested = header.removeRequested};
    }

    /** @copydoc DrawAudioListener */
    InspectorAudioListenerEdit DrawAudioListener(std::optional<Runtime::AudioListenerComponent> &listener,
                                                 const EditorGuiContext &context) {
        if (!listener)
            return {};
        Ui::Card card(Ui::CardProps{.id = "##AudioListenerCard"});
        const auto header =
            DrawComponentTitleBar(card, Label(context, "workspace.inspector.audio_listener"), {.enabled = listener->enabled}, context);
        if (header.resetRequested)
            listener = Runtime::AudioListenerComponent{.enabled = listener->enabled};
        if (header.toggleEnabledRequested)
            listener->enabled = !listener->enabled;
        const bool cancelled = IsInspectorCardEscapeRequested();
        if (!card.BeginBody())
            return {cancelled, header.resetRequested || header.toggleEnabledRequested, header.removeRequested};
        ImGui::BeginDisabled(!listener->enabled);
        const auto fields = InspectorFields::Draw(*listener, context);
        ImGui::EndDisabled();
        card.Finish();
        return {cancelled, fields.committed || header.resetRequested || header.toggleEnabledRequested, header.removeRequested};
    }

    /** @copydoc DrawAudioPreview */
    AudioPreviewAction DrawAudioPreview(const AudioPreviewView preview, const EditorGuiContext &context) {
        const bool start = Ui::Button(
            {.label = Label(context, "workspace.inspector.audio.preview"), .enabled = preview.canStart, .font = context.theme.fonts.sans});
        const bool stop = Ui::Button({.label = Label(context, "workspace.inspector.audio.stop"),
                                      .variant = Ui::ButtonVariant::Secondary,
                                      .enabled = preview.canStop,
                                      .font = context.theme.fonts.sans});
        if (preview.failure)
            DrawValidationMessageIfInvalid(false, *preview.failure, context.theme.fonts, 8.0F);
        else if (preview.progress)
            ImGui::TextWrapped("%s", preview.progress->c_str());
        if (stop)
            return AudioPreviewAction::Stop;
        return start ? AudioPreviewAction::Start : AudioPreviewAction::None;
    }
}  // namespace Horo::Editor::InspectorComponentWidgets
