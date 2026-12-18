#include "Horo/Editor/CinematicPropertyBindings.h"

#include "Horo/Cinematic/CinematicErrors.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace Horo::Editor {
    /** @copydoc CinematicPropertyProblems::CinematicPropertyProblems */
    CinematicPropertyProblems::CinematicPropertyProblems(DiagnosticsEngine &diagnostics, BuildOutputStore &output, std::string sourcePath,
                                                         const std::span<const PropertyTrackSource> sources)
        : diagnostics_(diagnostics), output_(output), sourcePath_(std::move(sourcePath)), sources_(sources.begin(), sources.end()) {}

    /** @copydoc CinematicPropertyProblems::Sink */
    Cinematic::PropertyDiagnosticSink CinematicPropertyProblems::Sink() noexcept {
        return {this};
    }

    /** @copydoc CinematicPropertyProblems::Publish */
    void CinematicPropertyProblems::Publish(const Cinematic::PropertyBindingDiagnosticEvent &event) {
        if (!event.diagnostic.error.has_value())
            return;
        const auto &error = *event.diagnostic.error;
        const auto source = std::ranges::find(sources_, event.diagnostic.track, &PropertyTrackSource::track);
        const std::uint32_t line = source == sources_.end() ? 0 : source->line;
        const std::uint32_t column = source == sources_.end() ? 0 : source->column;
        const DiagnosticCode code{error.code.Value()};
        const auto severity = DiagnosticSeverityForError(error.severity).value_or(DiagnosticSeverity::Error);
        Diagnostic diagnostic{.code = code,
                              .severity = severity,
                              .message = error.message,
                              .location = {sourcePath_, line, column},
                              .path = std::format("sequence/{}/tracks/{}", event.sequence.stableValue, event.diagnostic.track.stableValue)};
        Error surfaced = error;
        surfaced.diagnostics.push_back(std::move(diagnostic));
        diagnostics_.Report(std::move(surfaced));
        output_.Append({.severity = severity,
                        .stage = "cinematic.property_binding",
                        .code = code,
                        .message = error.message,
                        .source = DiagnosticSourceLocation{sourcePath_, line, column}});
    }

    /** @copydoc InspectorPropertyBindings::InspectorPropertyBindings */
    InspectorPropertyBindings::InspectorPropertyBindings(const Runtime::PropertyBindingRegistry &registry) noexcept : registry_(registry) {}

    /** @copydoc InspectorPropertyBindings::Enumerate */
    Result<std::size_t> InspectorPropertyBindings::Enumerate(const Gameplay::ComponentTypeId &componentType,
                                                             const std::span<const Runtime::PropertyBindingDescriptor *> output) const {
        if (!registry_.IsFrozen())
            return Result<std::size_t>::Failure(MakeError(Cinematic::CinematicErrors::PropertyRegistryUnfrozen));
        std::size_t count{};
        for (const auto &descriptor : registry_.Descriptors()) {
            if (descriptor.componentType != componentType || descriptor.writePolicy == Runtime::PropertyWritePolicy::ReadOnly)
                continue;
            if (count == output.size())
                return Result<std::size_t>::Failure(MakeError(Cinematic::CinematicErrors::PropertyLimitExceeded));
            output[count++] = &descriptor;
        }
        return Result<std::size_t>::Success(count);
    }

    /** @copydoc InspectorPropertyBindings::Read */
    Result<Runtime::PropertyBindingValue> InspectorPropertyBindings::Read(const Cinematic::PropertyBindingTargetSnapshot &target) const {
        if (!registry_.IsFrozen())
            return Result<Runtime::PropertyBindingValue>::Failure(MakeError(Cinematic::CinematicErrors::PropertyRegistryUnfrozen));
        const auto *descriptor = registry_.Find(target.binding);
        if (descriptor == nullptr)
            return Result<Runtime::PropertyBindingValue>::Failure(MakeError(Cinematic::CinematicErrors::PropertyBindingMissing));
        if (!target.targetObject.IsValid() || target.component == nullptr || target.componentRevision == 0)
            return Result<Runtime::PropertyBindingValue>::Failure(MakeError(Cinematic::CinematicErrors::PropertyBindingTargetMissing));
        if (target.componentType != descriptor->componentType)
            return Result<Runtime::PropertyBindingValue>::Failure(MakeError(Cinematic::CinematicErrors::PropertyComponentMismatch));
        return descriptor->getter(target.component);
    }

    /** @copydoc InspectorPropertyBindings::RecordScalar */
    Result<SequenceTimelineState> InspectorPropertyBindings::RecordScalar(const SequenceTimelineState &state,
                                                                          const Cinematic::PropertyTrackDescriptor &track,
                                                                          const Cinematic::PropertyBindingTargetSnapshot &target) const {
        using Return = Result<SequenceTimelineState>;
        using namespace Cinematic::CinematicErrors;
        if (state.compact)
            return Return::Failure(MakeError(SequenceCookTierExceeded));
        if (!state.recording || !track.track.IsValid() || track.binding != target.binding || track.targetObject != target.targetObject)
            return Return::Failure(MakeError(PropertyBindingTargetMissing));
        if (!registry_.IsFrozen())
            return Return::Failure(MakeError(PropertyRegistryUnfrozen));
        const auto *descriptor = registry_.Find(target.binding);
        if (!descriptor || descriptor->writePolicy == Runtime::PropertyWritePolicy::ReadOnly)
            return Return::Failure(MakeError(PropertyBindingMissing));
        if (descriptor->type != Runtime::PropertyBindingType::Float || track.curves.type != descriptor->type)
            return Return::Failure(MakeError(PropertyTypeMismatch));
        auto read = Read(target);
        if (read.HasError())
            return Return::Failure(read.ErrorValue());
        const auto *value = std::get_if<float>(&read.Value());
        if (!value || !std::isfinite(*value))
            return Return::Failure(MakeError(PropertySampleInvalid));
        auto edit = state;
        edit.edit = SequenceEdit::RecordKey;
        edit.selectedTrack = track.track.stableValue;
        edit.selectedFrame = state.playhead;
        edit.value = *value;
        edit.interpolation = Cinematic::CurveInterpolation::Linear;
        edit.incomingFrames = edit.outgoingFrames = 0;
        edit.incoming = edit.outgoing = 0;
        return Return::Success(edit);
    }
}  // namespace Horo::Editor
