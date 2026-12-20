#include "Horo/Editor/AudioClipDocument.h"

#include "Horo/Audio/AudioErrors.h"
#include "Horo/Editor/SemanticDocumentHistory.h"

#include <algorithm>
#include <limits>
#include <new>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    namespace {
        using namespace Audio;
        enum class Action : std::uint8_t {
            Apply,
            Undo,
            Redo
        };

        /** @brief Retain only one annotation delta and charge both owned marker labels. */
        struct Change final {
            ClipAnnotationEdit edit;
            std::size_t bytes{};

            Change() = default;

            explicit Change(const ClipAnnotationEdit &value) : edit(value), bytes(sizeof(Change)) {
                if (const auto *marker = std::get_if<ClipRowEdit<AudioMarker>>(&edit)) {
                    if (marker->before)
                        bytes += marker->before->label.capacity();
                    if (marker->after)
                        bytes += marker->after->label.capacity();
                }
            }
        };

        /** @brief Compare the expected row before insertion, replacement or removal in detached storage. */
        template <typename Record> bool Modify(std::vector<Record> &rows, const ClipRowEdit<Record> &edit, const bool undo) {
            const auto &expected = undo ? edit.after : edit.before;
            const auto &desired = undo ? edit.before : edit.after;
            if (edit.index > rows.size() || (!expected && !desired))
                return false;
            if (expected && (edit.index == rows.size() || rows[edit.index] != *expected))
                return false;
            if constexpr (std::is_same_v<Record, AudioMarker>) {
                if (desired && desired->label.size() > MaximumAudioMarkerLabelBytes)
                    return false;
            }
            if (!expected)
                rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(edit.index), *desired);
            else if (!desired)
                rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(edit.index));
            else if (expected->id != desired->id || *expected == *desired)
                return false;
            else
                rows[edit.index] = *desired;
            return true;
        }

        /** @brief Preserve the typed Audio error vocabulary for document callers. */
        Result<void> Reject(const ErrorCodeDescriptor &error) {
            return Result<void>::Failure(MakeError(error));
        }
    }  // namespace

    /** @copydoc ClipWaveform */
    std::span<const Audio::AudioWaveformPoint> ClipWaveform(const Audio::AudioAnalysisMetadata &analysis, const std::uint64_t begin,
                                                            const std::uint64_t end, const std::size_t maximumPoints) noexcept {
        if (begin >= end || !maximumPoints)
            return {};
        for (const auto &level : analysis.waveformLevels) {
            if (!level.windowFrames)
                continue;
            const auto first = begin / level.windowFrames;
            const auto last = (end - 1) / level.windowFrames;
            if (last >= level.points.size() || last - first >= maximumPoints)
                continue;
            const auto &tail = level.points[last];
            if (tail.firstFrame >= end || end - tail.firstFrame > tail.frameCount)
                continue;
            return std::span{level.points}.subspan(first, last - first + 1);
        }
        return {};
    }

    /** @brief Mutable owner-thread state. No native stream, PCM or callback is retained. */
    struct AudioClipDocument::State final {
        DocumentIdentity identity;
        std::uint64_t revision;
        Audio::AudioClipAssetSchema source;
        SemanticDocumentHistory<Change> history{{64, 1024 * 1024}};

        /** @brief Marker and waveform seeks share decoded clip bounds and the runtime command width. */
        std::optional<Audio::AudioVoiceControlRequest> Seek(const Audio::AudioVoiceHandle voice, const std::uint64_t frame) const noexcept {
            if (frame >= source.payload.media.frameCount || !std::in_range<std::uint32_t>(frame))
                return {};
            const Audio::AudioVoiceControlRequest request{.voice = voice,
                                                          .control = Audio::AudioVoiceControl::Seek,
                                                          .seekFrame = static_cast<std::uint32_t>(frame)};
            if (!ValidateAudioVoiceControlRequest(request))
                return {};
            return request;
        }

        /** @brief Validate the full candidate before changing history or source revision. */
        Result<void> Commit(const DocumentInstanceId instance, const std::uint64_t expected, const Action action,
                            const ClipAnnotationEdit *command = nullptr) try {
            if (instance != identity.instance || expected != revision || revision == std::numeric_limits<std::uint64_t>::max())
                return Reject(AudioErrors::HandleStale);
            if (action != Action::Apply) {
                const auto *entry = history.Next(action == Action::Redo);
                if (!entry)
                    return Reject(AudioErrors::AssetSchemaInvalid);
                command = &entry->edit;
            }
            if (!command || command->valueless_by_exception())
                return Reject(AudioErrors::AssetSchemaInvalid);
            auto candidate = source;
            const auto changed = std::visit([&]<typename Record>(const ClipRowEdit<Record> &edit) {
                if constexpr (std::is_same_v<Record, Audio::AudioMarker>)
                    return Modify(candidate.annotations.markers, edit, action == Action::Undo);
                else
                    return Modify(candidate.annotations.loops, edit, action == Action::Undo);
            }, *command);
            if (!changed)
                return Reject(AudioErrors::AssetSchemaInvalid);
            if (auto validated = ValidateAudioClipAssetSchema(candidate); !validated.HasValue())
                return validated;
            if (action == Action::Apply) {
                auto prepared = history.Prepare(Change{*command});
                if (!prepared)
                    return Reject(AudioErrors::MemoryBudgetExceeded);
                history.Commit(*prepared);
            } else {
                history.DidReplay(action == Action::Redo);
            }
            static_assert(std::is_nothrow_move_assignable_v<Audio::AudioClipAssetSchema>);
            source = std::move(candidate);
            ++revision;
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {  // Use the same rejection path as validation failures.

            return Reject(AudioErrors::MemoryAllocationFailed);
        }
    };

    /** @copydoc AudioClipDocument::AudioClipDocument */
    AudioClipDocument::AudioClipDocument(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc AudioClipDocument::~AudioClipDocument */
    AudioClipDocument::~AudioClipDocument() = default;

    /** @copydoc AudioClipDocument::Open */
    Result<std::unique_ptr<AudioClipDocument>> AudioClipDocument::Open(DocumentIdentity identity, const std::uint64_t revision,
                                                                       const Audio::AudioClipAssetSchema &source) try {
        using Opened = Result<std::unique_ptr<AudioClipDocument>>;
        if (!identity.IsValid() || identity.key.kind != DocumentKind::Asset || !revision)
            return Opened::Failure(MakeError(AudioErrors::HandleStale));
        if (auto valid = ValidateAudioClipAssetSchema(source); !valid.HasValue())
            return Opened::Failure(valid.ErrorValue());
        auto state = std::make_unique<State>(State{std::move(identity), revision, source});
        return Opened::Success(std::unique_ptr<AudioClipDocument>{new AudioClipDocument(std::move(state))});
    } catch (const std::bad_alloc &) {  // Keep allocation errors in the document result.

        return Result<std::unique_ptr<AudioClipDocument>>::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
    }

    /** @copydoc AudioClipDocument::Source */
    const Audio::AudioClipAssetSchema &AudioClipDocument::Source() const noexcept {
        return state_->source;
    }

    /** @copydoc AudioClipDocument::Revision */
    std::uint64_t AudioClipDocument::Revision() const noexcept {
        return state_->revision;
    }

    /** @copydoc AudioClipDocument::Apply */
    Result<void> AudioClipDocument::Apply(const DocumentInstanceId instance, const std::uint64_t revision, const ClipAnnotationEdit &edit) {
        return state_->Commit(instance, revision, Action::Apply, &edit);
    }

    /** @copydoc AudioClipDocument::Undo */
    Result<void> AudioClipDocument::Undo(const DocumentInstanceId instance, const std::uint64_t revision) {
        return state_->Commit(instance, revision, Action::Undo);
    }

    /** @copydoc AudioClipDocument::Redo */
    Result<void> AudioClipDocument::Redo(const DocumentInstanceId instance, const std::uint64_t revision) {
        return state_->Commit(instance, revision, Action::Redo);
    }

    /** @copydoc AudioClipDocument::Scrub */
    std::optional<Audio::AudioVoiceControlRequest> AudioClipDocument::Scrub(const DocumentInstanceId instance, const std::uint64_t revision,
                                                                            const Audio::AudioVoiceHandle voice,
                                                                            const std::uint64_t frame) const noexcept {
        if (state_->identity.instance != instance || revision != state_->revision)
            return {};
        return state_->Seek(voice, frame);
    }

    /** @copydoc AudioClipDocument::Preview */
    std::optional<Audio::AudioVoiceControlRequest> AudioClipDocument::Preview(const DocumentInstanceId instance,
                                                                              const std::uint64_t revision,
                                                                              const Audio::AudioVoiceHandle voice,
                                                                              const ClipPreviewAction action,
                                                                              const Audio::AudioAssetElementId id) const noexcept {
        if (state_->identity.instance != instance || revision != state_->revision)
            return {};
        const auto &annotations = state_->source.annotations;
        if (action == ClipPreviewAction::SeekMarker) {
            const auto marker = std::ranges::find(annotations.markers, id, &Audio::AudioMarker::id);
            if (marker == annotations.markers.end())
                return {};
            return state_->Seek(voice, marker->frame);
        }
        if (action != ClipPreviewAction::RepeatLoop)
            return {};
        const auto loop = std::ranges::find(annotations.loops, id, &Audio::AudioLoopRegion::id);
        if (loop == annotations.loops.end() || !std::in_range<std::uint32_t>(loop->endFrame))
            return {};
        Audio::AudioVoiceControlRequest result{.voice = voice, .control = Audio::AudioVoiceControl::SetLoop};
        result.loop = {true, static_cast<std::uint32_t>(loop->startFrame), static_cast<std::uint32_t>(loop->endFrame)};
        if (!ValidateAudioVoiceControlRequest(result))
            return {};
        return result;
    }
}  // namespace Horo::Editor
