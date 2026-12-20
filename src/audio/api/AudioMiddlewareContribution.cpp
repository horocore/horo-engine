#include "AudioMiddlewareContribution.h"

#include <algorithm>
#include <bit>
#include <functional>
#include <utility>

namespace Horo::Audio::Internal {
    namespace {
        using Status = MiddlewareContributionStatus;

        /** @brief Require every package, schema, toolchain and source identity explicitly. */
        bool Provenance(const MiddlewareContribution &source) noexcept {
            const auto &cook = source.cook;
            return source.package && source.packageVersion && source.model <= AudioMiddlewareModel::BackendReplacement &&
                   source.adapterAbi && source.runtimeVersion && source.bindingSchema && cook.tool && cook.version &&
                   cook.executable != MiddlewareDigest{} && cook.projectInputs != MiddlewareDigest{} && cook.settings != MiddlewareDigest{};
        }

        /** @brief Match both required entry points and reject duplicate or cross-target dependencies. */
        bool Libraries(const MiddlewareContribution &source) noexcept {
            const auto entries = source.libraries;
            if (entries.empty() || entries.size() > MaximumMiddlewareLibraries)
                return false;
            for (const auto &item : entries) {
                if (!item.id.IsValid() || !item.version || item.content == MiddlewareDigest{} || item.platform != source.profile.platform ||
                    item.architecture != source.profile.architecture || std::ranges::count(entries, item.id, &MiddlewareLibrary::id) != 1)
                    return false;
            }
            const auto adapter = std::ranges::find(entries, source.adapterLibrary, &MiddlewareLibrary::id);
            const auto runtime = std::ranges::find(entries, source.runtimeLibrary, &MiddlewareLibrary::id);
            return adapter != entries.end() && adapter->version == source.profile.adapterVersion && runtime != entries.end() &&
                   runtime->version == source.runtimeVersion;
        }

        /** @brief Reject absent content identities and ambiguous duplicate notice declarations. */
        bool ValidNotices(const std::span<const MiddlewareNotice> notices) noexcept {
            return notices.size() <= MaximumMiddlewareNotices && std::ranges::all_of(notices, [notices](const auto &notice) {
                return notice.id.IsValid() && notice.content != MiddlewareDigest{} &&
                       std::ranges::count(notices, notice.id, &MiddlewareNotice::id) == 1;
            });
        }

        /** @brief Sort copies of validated bounded records without changing the host's discovery order. */
        template <class T, class Key = std::identity> std::vector<T> Sorted(const std::span<const T> rows, const Key key = {}) {
            std::vector<T> ordered(rows.begin(), rows.end());
            std::ranges::sort(ordered, {}, key);
            return ordered;
        }

        /** @brief AMWC v1 encodes little-endian integers and canonical asset/digest byte arrays without ABI padding. */
        struct Encoder final {
            std::vector<std::uint8_t> bytes{'A', 'M', 'W', 'C', 1};

            void Word(std::uint64_t value, const unsigned width = 4) {
                for (unsigned index = 0; index < width; ++index) {
                    bytes.push_back(static_cast<std::uint8_t>(value & 255U));
                    value >>= 8;
                }
            }

            void Fixed(const auto &data) {
                bytes.insert(bytes.end(), data.begin(), data.end());
            }

            void Value(const AudioParameterValue &value) {
                Word(value.index(), 1);
                if (const auto *scalar = std::get_if<float>(&value))
                    Word(std::bit_cast<std::uint32_t>(*scalar == 0 ? 0.0F : *scalar));
                else if (const auto *integer = std::get_if<std::int32_t>(&value))
                    Word(static_cast<std::uint32_t>(*integer));
                else
                    Word(std::get<bool>(value) ? 1 : 0);
            }

            void Package(const MiddlewareContribution &source) {
                const auto &target = source.profile;
                Word(source.package, 8);
                Word(source.packageVersion, 8);
                Word(static_cast<std::uint8_t>(source.model), 1);
                Word(target.adapter.Value(), 8);
                Word(target.adapterVersion);
                Word(target.sdkVersion);
                Word(target.bankFormat);
                Word(target.platform);
                Word(target.architecture);
                Word(target.licenseClass);
                Word(source.adapterAbi);
                Word(source.runtimeVersion);
                Word(source.bindingSchema);
                Fixed(source.adapterLibrary.Bytes());
                Fixed(source.runtimeLibrary.Bytes());
                Word(source.cook.tool, 8);
                Word(source.cook.version);
                Fixed(source.cook.executable);
                Fixed(source.cook.projectInputs);
                Fixed(source.cook.settings);
                Word(source.libraries.size());
                for (const auto &library : Sorted(source.libraries, &MiddlewareLibrary::id)) {
                    Fixed(library.id.Bytes());
                    Word(library.version);
                    Fixed(library.content);
                }
            }

            void Banks(const MiddlewareBankLoad &load) {
                Word(load.projectRevision, 8);
                Fixed(load.manifest);
                Word(load.language.Value(), 8);
                Word(load.banks.size());
                for (const auto &bank : Sorted(load.banks, [](const auto &row) {
                    return row.identity.id;
                })) {
                    const auto &identity = bank.identity;
                    Fixed(identity.id.Asset().Bytes());
                    Word(static_cast<std::uint8_t>(identity.role), 1);
                    Word(identity.language.Value(), 8);
                    Word(identity.residentBytes, 8);
                    Fixed(identity.content);
                    Word(bank.dependencies.size());
                    for (const auto &dependency : Sorted(bank.dependencies))
                        Fixed(dependency.Asset().Bytes());
                }
            }

            void Registry(const MiddlewareBankLoad &load) {
                Word(load.registry.events.size());
                for (const auto &item : Sorted(load.registry.events, &MiddlewareEventBinding::event)) {
                    Word(item.event.Value(), 8);
                    const auto owner = std::ranges::find(load.owners, item.event, &MiddlewareEventBank::event);
                    Fixed(owner->bank.Asset().Bytes());
                    Word(item.token);
                    Word(item.bus.Value(), 8);
                    Word(item.physical);
                    Word(item.virtualVoices);
                    Word(item.virtualStart ? 1 : 0, 1);
                }
                Word(load.registry.parameters.size());
                const auto key = [](const auto &row) {
                    return std::pair{row.event, row.parameter};
                };
                for (const auto &parameter : Sorted(load.registry.parameters, key)) {
                    Word(parameter.event.Value(), 8);
                    Word(parameter.parameter.Value(), 8);
                    Word(parameter.token);
                    Value(parameter.minimum);
                    Value(parameter.maximum);
                }
            }
        };
    }  // namespace

    /** @copydoc BuildMiddlewareContribution */
    MiddlewareContributionStatus BuildMiddlewareContribution(const MiddlewareContribution &source, MiddlewareContributionManifest &output) {
        if (!Provenance(source))
            return Status::InvalidProvenance;
        if (!Libraries(source))
            return Status::InvalidLibraries;
        if (!ValidateMiddlewareBankCatalog(source.content, source.profile))
            return Status::InvalidCatalog;
        Encoder encoder;
        encoder.Package(source);
        encoder.Banks(source.content);
        encoder.Registry(source.content);
        const auto fingerprint = ComputeSha256(std::as_bytes(std::span{encoder.bytes}));
        output = {std::move(encoder.bytes), fingerprint};
        return Status::Ready;
    }

    /** @copydoc CheckMiddlewareContribution */
    MiddlewareContributionStatus CheckMiddlewareContribution(const MiddlewareContributionManifest &locked,
                                                             const MiddlewareContribution &discovered) {
        MiddlewareContributionManifest candidate;
        if (const auto result = BuildMiddlewareContribution(discovered, candidate); result != Status::Ready)
            return result;
        return candidate == locked ? Status::Ready : Status::Incompatible;
    }

    /** @copydoc CheckMiddlewareDistribution */
    MiddlewareDistributionReport CheckMiddlewareDistribution(const MiddlewareContributionManifest &locked,
                                                             const MiddlewareContribution &discovered,
                                                             const MiddlewareDistributionProfile &profile,
                                                             const std::span<const MiddlewareNotice> supplied) {
        MiddlewareDistributionReport report;
        report.contribution = CheckMiddlewareContribution(locked, discovered);
        if (profile.contribution == Sha256Digest{} || profile.contribution != locked.fingerprint)
            return report;
        report.rights = profile.rights;
        if (!ValidNotices(profile.required) || !ValidNotices(supplied)) {
            report.notices = MiddlewareNoticeStatus::InvalidInventory;
            return report;
        }

        for (const auto &notice : Sorted(profile.required, &MiddlewareNotice::id)) {
            const auto found = std::ranges::find(supplied, notice.id, &MiddlewareNotice::id);
            if (found == supplied.end())
                report.missing.push_back(notice.id);
            else if (found->content != notice.content)
                report.changed.push_back(notice.id);
        }
        report.notices =
            report.missing.empty() && report.changed.empty() ? MiddlewareNoticeStatus::Complete : MiddlewareNoticeStatus::Incomplete;
        return report;
    }

    /** @copydoc LoadMiddlewareContribution */
    MiddlewareBankStatus LoadMiddlewareContribution(AudioMiddlewareBanks &banks, const MiddlewareContributionManifest &locked,
                                                    const MiddlewareContribution &discovered) {
        if (discovered.model != AudioMiddlewareModel::EventBridge || CheckMiddlewareContribution(locked, discovered) != Status::Ready)
            return MiddlewareBankStatus::Incompatible;
        return banks.Load(discovered.content);
    }
}  // namespace Horo::Audio::Internal
