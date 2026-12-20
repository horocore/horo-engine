#include "Horo/Editor/MixerPanelSession.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Follow enabled routes through all buses, including returns that receive sends. */
        std::vector<Audio::AudioBusId> UpstreamBuses(const Audio::MixerAssetSchema &asset, const Audio::AudioBusId solo) {
            std::vector<Audio::AudioBusId> inputs;
            inputs.reserve(asset.buses.size());
            inputs.push_back(solo);
            for (std::size_t next = 0; next < inputs.size(); ++next) {
                for (const auto &route : asset.routes) {
                    if (route.enabled && route.destination == inputs[next] && std::ranges::find(inputs, route.source) == inputs.end())
                        inputs.push_back(route.source);
                }
            }
            return inputs;
        }

        /** @brief Only buses that accept direct voice inputs can start preview playback. */
        std::vector<Audio::AudioBusId> PreviewInputs(const Audio::MixerAssetSchema &asset, const MixerPanelSelection &selection) {
            const auto upstream = selection.solo ? UpstreamBuses(asset, *selection.solo) : std::vector<Audio::AudioBusId>{};
            std::vector<Audio::AudioBusId> inputs;
            inputs.reserve(asset.buses.size());
            for (const auto &bus : asset.buses) {
                if (bus.role != Audio::MixerBusRole::Return && (!selection.solo || std::ranges::find(upstream, bus.id) != upstream.end()))
                    inputs.push_back(bus.id);
            }
            return inputs;
        }
    }  // namespace

    /** @copydoc MixerPanelSession::Select */
    bool MixerPanelSession::Select(const MixerDocumentSnapshot &source, const MixerPanelSelection selection) {
        const auto &buses = source.Asset().buses;
        const auto exists = [&](const Audio::AudioBusId id) {
            return std::ranges::find(buses, id, &Audio::MixerBusDescriptor::id) != buses.end();
        };
        if (document_ != source.Identity() || source.Revision() < revision_ || !exists(selection.selected) ||
            (selection.solo && !exists(*selection.solo)))
            return false;
        inputs_ = PreviewInputs(source.Asset(), selection);
        selection_ = selection;
        revision_ = source.Revision();
        return true;
    }

    /** @copydoc MixerPanelSession::Selection */
    const MixerPanelSelection *MixerPanelSession::Selection(const MixerDocumentSnapshot &source) const noexcept {
        return selection_ && revision_ == source.Revision() && document_ == source.Identity() ? &*selection_ : nullptr;
    }

    /** @copydoc MixerPanelSession::Audition */
    bool MixerPanelSession::Audition(const MixerDocumentSnapshot &source, const Audio::AudioBusId input) const noexcept {
        return Selection(source) && std::ranges::find(inputs_, input) != inputs_.end();
    }

    /** @copydoc MixerPanelSession::ReadMeter */
    bool MixerPanelSession::ReadMeter(const MixerDocumentSnapshot &source, const Audio::AudioFrontend &frontend,
                                      const Audio::MixerPlanIdentity &identity, Audio::MixerMeterReading &output) const noexcept {
        const auto *selected = Selection(source);
        if (!selected || !selected->metersVisible || source.Revision() != identity.assetRevision)
            return false;
        Audio::MixerMeterReading reading;
        if (!frontend.ReadMixerMeter(identity, reading) || reading.tap.bus != selected->selected)
            return false;
        output = reading;
        return true;
    }

    /** @copydoc MixerPanelSession::Publish */
    Result<Audio::AudioCommandAdmission> MixerPanelSession::Publish(const MixerAssetDocument &document, Audio::AudioFrontend &frontend,
                                                                    const Audio::MixerPlanIdentity &identity,
                                                                    const Audio::MixerCompileProfile &profile,
                                                                    const std::uint64_t sourceGeneration, const std::uint32_t fadeFrames,
                                                                    Audio::IMixerDSPFactory *factory) {
        using Admission = Result<Audio::AudioCommandAdmission>;
        const auto source = document.Snapshot();
        if (source.HasError())
            return Admission::Failure(source.ErrorValue());
        if (document_ != source.Value().Identity() || identity.assetRevision != source.Value().Revision() ||
            identity.assetRevision < revision_)
            return Admission::Failure(MakeError(Audio::AudioErrors::HandleStale));
        auto plan = Audio::CompileMixerGraph(source.Value().Asset(), identity, profile, factory);
        if (plan.HasError())
            return Admission::Failure(plan.ErrorValue());
        auto candidate = std::move(plan).Value();
        auto admission = frontend.PublishMixerReload(candidate, identity, sourceGeneration, fadeFrames);
        if (admission.status == Audio::AudioCommandStagingStatus::Ok && identity.assetRevision > revision_) {
            revision_ = identity.assetRevision;
            selection_.reset();
            inputs_.clear();
        }
        return Admission::Success(std::move(admission));
    }
}  // namespace Horo::Editor
