#include "Horo/Runtime/Save/SaveErrors.h"

namespace Horo::Runtime::SaveErrors {
    namespace {
        const ErrorDomainId kDomain{"horo.save"};
        constexpr auto kError = ErrorSeverity::Error;
    }  // namespace

    const ErrorCodeDescriptor NamespaceInvalid{kDomain, ErrorCode{"save.namespace.invalid"}, kError,
                                               "A save namespace identity or revision is invalid.",
                                               "Supply complete non-zero typed namespace identities and revisions."};
    const ErrorCodeDescriptor NamespaceUnavailable{kDomain, ErrorCode{"save.namespace.unavailable"}, kError,
                                                   "No save namespace is available for the requested operation.",
                                                   "Bind an available user/profile or server-world namespace first."};
    const ErrorCodeDescriptor NamespaceStale{kDomain, ErrorCode{"save.namespace.stale"}, kError,
                                             "The captured save namespace binding is stale.",
                                             "Reject the operation and acquire the current namespace binding."};
    const ErrorCodeDescriptor SlotMetadataInvalid{kDomain, ErrorCode{"save.slot.metadata_invalid"}, kError,
                                                  "Trusted save-slot publication metadata is invalid.",
                                                  "Supply complete typed catalog facts from a committed publication."};
    const ErrorCodeDescriptor SlotMetadataLimitExceeded{kDomain, ErrorCode{"save.slot.metadata_limit_exceeded"}, kError,
                                                        "Trusted save-slot publication metadata exceeds an admission bound.",
                                                        "Reduce bounded provenance metadata or revise the trusted product limit."};
    const ErrorCodeDescriptor SlotDisplayMetadataInvalid{kDomain, ErrorCode{"save.slot.display_metadata_invalid"}, kError,
                                                         "Save-slot presentation metadata is invalid.",
                                                         "Use optional bounded well-formed UTF-8 presentation text."};
    const ErrorCodeDescriptor SlotGenerationConflict{kDomain, ErrorCode{"save.slot.generation_conflict"}, kError,
                                                     "A save-slot replacement does not advance the same logical slot.",
                                                     "Keep the slot identity and allocate a new publication generation."};
    const ErrorCodeDescriptor SlotIndexInvalid{kDomain, ErrorCode{"save.slot_index.invalid"}, kError,
                                               "The save-slot index operation or revision is invalid.",
                                               "Use the current index schema, a non-zero revision, and a fresh rebuild operation."};
    const ErrorCodeDescriptor SlotIndexCorrupt{kDomain, ErrorCode{"save.slot_index.corrupt"}, kError,
                                               "The derived save-slot index is corrupt.",
                                               "Rebuild the index from bounded validation of committed slot artifacts."};
    const ErrorCodeDescriptor SlotIndexLimitExceeded{kDomain, ErrorCode{"save.slot_index.limit_exceeded"}, kError,
                                                     "The save-slot index exceeds a trusted rebuild bound.",
                                                     "Increase an explicit product limit or remove unexpected storage artifacts."};
    const ErrorCodeDescriptor SlotIndexAllocationFailed{kDomain,
                                                        ErrorCode{"save.slot_index.allocation_failed"},
                                                        kError,
                                                        "Private save-slot index reconstruction storage could not be allocated.",
                                                        "Keep the previous index and retry after reducing memory pressure.",
                                                        true};
}  // namespace Horo::Runtime::SaveErrors
