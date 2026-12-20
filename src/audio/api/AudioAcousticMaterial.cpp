#include "Horo/Audio/AudioAcousticMaterial.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::Audio {
    namespace {
        constexpr std::array<std::uint8_t, 4> Signature{'A', 'C', 'M', 1};

        /** @brief Reject nonconserving bands without normalizing malformed material data. */
        bool ValidEnergy(const AudioAcousticProperties &properties) noexcept {
            return std::ranges::all_of(properties, [](const AudioAcousticBand band) {
                return static_cast<std::uint32_t>(band.absorption) + band.transmission <= AudioAcousticUnity;
            });
        }

        /** @brief Runtime material bindings need a persistent asset ID and a live generation. */
        bool ValidReference(const AudioAcousticMaterialReference &material) noexcept {
            return material.asset.IsValid() && material.assetGeneration != 0;
        }

        /** @brief Decode exactly one payload, checking its persisted world identity before accepting coefficients. */
        bool Decode(const AudioAcousticMaterialBinding &binding, AudioAcousticProperties &properties) noexcept {
            const auto payload = binding.payload;
            const auto &id = binding.material.asset.Bytes();
            if (payload.size() != CookedAudioAcousticMaterial{}.size() || !std::ranges::equal(payload.first(Signature.size()), Signature) ||
                !std::ranges::equal(payload.subspan(Signature.size(), id.size()), id))
                return false;
            auto offset = Signature.size() + id.size();
            const auto read = [&]() {
                const auto value = static_cast<std::uint16_t>(payload[offset] | (payload[offset + 1] << 8));
                offset += 2;
                return value;
            };
            for (auto &band : properties)
                band = {read(), read()};
            return ValidEnergy(properties);
        }
    }  // namespace

    /** @copydoc CookAudioAcousticMaterial */
    Result<CookedAudioAcousticMaterial> CookAudioAcousticMaterial(const Assets::AssetId asset, const AudioAcousticProperties &properties) {
        if (!asset.IsValid())
            return Result<CookedAudioAcousticMaterial>::Failure(MakeError(AudioErrors::IdentityInvalid));
        if (!ValidEnergy(properties))
            return Result<CookedAudioAcousticMaterial>::Failure(MakeError(AudioErrors::AssetSchemaInvalid));
        CookedAudioAcousticMaterial payload{};
        auto next = std::ranges::copy(Signature, payload.begin()).out;
        next = std::ranges::copy(asset.Bytes(), next).out;
        const auto write = [&](const std::uint16_t value) {
            *next++ = static_cast<std::uint8_t>(value);
            *next++ = static_cast<std::uint8_t>(value >> 8);
        };
        for (const auto band : properties) {
            write(band.absorption);
            write(band.transmission);
        }
        return Result<CookedAudioAcousticMaterial>::Success(payload);
    }

    /** @copydoc AudioAcousticMaterialTable::Prepare */
    Result<AudioAcousticMaterialTable> AudioAcousticMaterialTable::Prepare(const std::span<const AudioAcousticMaterialBinding> bindings,
                                                                           const std::size_t maximumEntries) {
        using Output = Result<AudioAcousticMaterialTable>;
        AudioAcousticMaterialTable table;
        const auto capacity = std::min(maximumEntries, table.entries_.max_size());
        if (bindings.size() > capacity)
            return Output::Failure(AudioErrors::BudgetFailure(AudioErrors::MemoryBudgetExceeded,
                                                              DiagnosticCode{"audio.budget.acoustic_material_entries"}, bindings.size(),
                                                              capacity));
        try {
            table.entries_.reserve(bindings.size());
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
        for (const auto &binding : bindings) {
            if (!ValidReference(binding.material))
                return Output::Failure(MakeError(AudioErrors::IdentityInvalid));
            Entry entry{binding.material, {}};
            if (!Decode(binding, entry.properties))
                return Output::Failure(MakeError(AudioErrors::CookPayloadInvalid));
            table.entries_.push_back(entry);
        }
        const auto key = [](const Entry &entry) {
            return entry.material.asset;
        };
        std::ranges::sort(table.entries_, {}, key);
        if (std::ranges::adjacent_find(table.entries_, {}, key) != table.entries_.end())
            return Output::Failure(MakeError(AudioErrors::IdentityInvalid));
        return Output::Success(std::move(table));
    }

    /** @copydoc AudioAcousticMaterialTable::Lookup */
    AudioAcousticMaterialResult AudioAcousticMaterialTable::Lookup(std::optional<AudioAcousticMaterialReference> material) const noexcept {
        using enum AudioAcousticMaterialStatus;
        if (!material)
            return {Defaulted, AudioAcousticProperties{}};
        if (!ValidReference(*material))
            return {InvalidReference, {}};
        const auto entry = std::ranges::lower_bound(entries_, material->asset, {}, [](const Entry &item) {
            return item.material.asset;
        });
        if (entry == entries_.end() || entry->material.asset != material->asset)
            return {Defaulted, AudioAcousticProperties{}};
        if (entry->material.assetGeneration != material->assetGeneration)
            return {StaleGeneration, {}};
        return {Contributed, entry->properties};
    }
}  // namespace Horo::Audio
