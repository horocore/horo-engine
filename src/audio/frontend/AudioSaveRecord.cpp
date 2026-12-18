#include "AudioSaveRecord.h"

#include "Horo/Audio/AudioSaveAdapter.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <new>

namespace Horo::Audio {
    namespace {
        using namespace Runtime;
        constexpr CanonicalCodecLimits Limits{.maximumBytes = Detail::MaximumAudioRecordBytes, .maximumStringBytes = 16};

        /** @brief Transfer individual scalars through the runtime codec, without native layouts or unused array tails. */
        class RecordWriter final {
        public:
            bool Field(bool value) {
                return writer_.WriteBool(value).HasValue();
            }

            bool Field(std::uint8_t value) {
                return writer_.WriteUInt8(value).HasValue();
            }

            bool Field(std::uint32_t value) {
                return writer_.WriteUInt32(value).HasValue();
            }

            bool Field(std::uint64_t value) {
                return writer_.WriteUInt64(value).HasValue();
            }

            bool Field(std::int32_t value) {
                return writer_.WriteInt32(value).HasValue();
            }

            bool Field(float value) {
                return writer_.WriteFloat32(value).HasValue();
            }

            bool Field(const Assets::AssetId &asset) {
                return writer_.WriteBytes(std::as_bytes(std::span{asset.Bytes()})).HasValue();
            }

            template <class Tag> bool Field(AudioAssetIdentity<Tag> id) {
                return Field(id.Asset());
            }

            template <class Tag> bool Field(AudioStableIdentity<Tag> id) {
                return Field(id.Value());
            }

            Result<CanonicalEncodedValue> Finish() && {
                return std::move(writer_).Finalize();
            }

        private:
            CanonicalValueWriter writer_{Limits};
        };

        class RecordReader final {
        public:
            explicit RecordReader(CanonicalValueReader &reader) : reader_(reader) {}

            bool Field(bool &value) {
                return Assign(value, reader_.ReadBool());
            }

            bool Field(std::uint8_t &value) {
                return Assign(value, reader_.ReadUInt8());
            }

            bool Field(std::uint32_t &value) {
                return Assign(value, reader_.ReadUInt32());
            }

            bool Field(std::uint64_t &value) {
                return Assign(value, reader_.ReadUInt64());
            }

            bool Field(std::int32_t &value) {
                return Assign(value, reader_.ReadInt32());
            }

            bool Field(float &value) {
                return Assign(value, reader_.ReadFloat32());
            }

            bool Field(Assets::AssetId &asset) {
                std::array<std::uint8_t, 16> bytes{};
                auto encoded = reader_.ReadBytes(bytes.size());
                if (encoded.HasError() || encoded.Value().size() != bytes.size())
                    return false;
                std::ranges::copy(encoded.Value(), std::as_writable_bytes(std::span{bytes}).begin());
                asset = Assets::AssetId::FromBytes(bytes);
                return asset.IsValid();
            }

            template <class Tag> bool Field(AudioAssetIdentity<Tag> &id) {
                Assets::AssetId asset;
                return Field(asset) && Assign(id, AudioAssetIdentity<Tag>::Create(asset));
            }

            template <class Tag> bool Field(AudioStableIdentity<Tag> &id) {
                std::uint64_t value{};
                return Field(value) && Assign(id, AudioStableIdentity<Tag>::Create(value));
            }

        private:
            template <class T> static bool Assign(T &target, Result<T> result) {
                if (result.HasError())
                    return false;
                target = std::move(result).Value();
                return true;
            }

            CanonicalValueReader &reader_;
        };

        template <class Archive, class... Fields> bool Transfer(Archive &archive, Fields &...fields) {
            return (archive.Field(fields) && ...);
        }

        /** @brief One schema for both directions. Check every count before deriving a prefix. */
        bool Music(auto &archive, AdaptiveMusicCheckpoint &music) {
            auto &binding = music.binding;
            auto policy = static_cast<std::uint8_t>(music.policy);
            if (!Transfer(archive, music.definition, binding.definitionRevision, binding.state, binding.segment, binding.contentRevision,
                          music.loopOrdinal, music.frame, music.marker, policy, music.valueCount) ||
                music.valueCount > music.values.size())
                return false;
            music.policy = static_cast<AdaptiveMusicResumePolicy>(policy);
            for (auto &value : std::span{music.values}.first(music.valueCount))
                if (!Transfer(archive, value.id, value.value))
                    return false;
            return true;
        }

        bool Counted(auto &archive, auto &count, auto &rows, auto transfer) {
            if (!archive.Field(count) || count > rows.size())
                return false;
            for (auto &row : std::span{rows}.first(count))
                if (!transfer(row))
                    return false;
            return true;
        }

        bool TransferRecord(auto &archive, AudioSaveState &state) {
            bool music = state.music.has_value();
            bool dialogue = state.dialogue.has_value();
            if (!Transfer(archive, state.version, music, dialogue) || state.version != AudioSaveVersion)
                return false;
            if (music && !Music(archive, state.music ? *state.music : state.music.emplace()))
                return false;
            if (dialogue) {
                auto &cue = state.dialogue ? *state.dialogue : state.dialogue.emplace();
                if (!Transfer(archive, cue.cue, cue.revision))
                    return false;
            }
            const auto ambience = [&](SavedAudioAmbience &item) {
                return Transfer(archive, item.emitter, item.sound, item.contentRevision);
            };
            const auto snapshot = [&](SavedMixerSnapshot &item) {
                return Transfer(archive, item.preset, item.mixer, item.revision, item.priority);
            };
            return Counted(archive, state.ambienceCount, state.ambience, ambience) &&
                   Counted(archive, state.snapshotCount, state.snapshots, snapshot);
        }
    }  // namespace

    Result<Runtime::CanonicalEncodedValue> Detail::EncodeAudioSaveRecord(const AudioSaveState &state) {
        using Encoded = Result<Runtime::CanonicalEncodedValue>;
        if (ValidateAudioSaveState(state) != AudioRestoreStatus::Ready)
            return Encoded::Failure(MakeError(Runtime::SaveErrors::CaptureRecordInvalid));
        RecordWriter writer;
        auto detached = state;
        if (!TransferRecord(writer, detached))
            return Encoded::Failure(MakeError(Runtime::SaveErrors::CaptureRecordInvalid));
        return std::move(writer).Finish();
    }

    /** @copydoc DecodeAudioSaveRecord */
    Result<AudioSaveState> DecodeAudioSaveRecord(std::span<const std::byte> bytes) {
        using Decoded = Result<AudioSaveState>;
        try {
            auto opened = Runtime::CanonicalValueReader::Create(bytes, Limits);
            if (opened.HasError())
                return Decoded::Failure(opened.ErrorValue());
            auto reader = std::move(opened).Value();
            RecordReader archive{reader};
            AudioSaveState state;
            if (!TransferRecord(archive, state) || reader.RequireFinished().HasError() ||
                ValidateAudioSaveState(state) != AudioRestoreStatus::Ready)
                return Decoded::Failure(MakeError(Runtime::SaveErrors::CanonicalCodecCorrupt));
            return Decoded::Success(std::move(state));
        } catch (const std::bad_alloc &) {
            return Decoded::Failure(MakeError(Runtime::SaveErrors::RestoreAllocationFailed));
        }
    }
}  // namespace Horo::Audio
