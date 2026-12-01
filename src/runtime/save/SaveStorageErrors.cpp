#include "Horo/Runtime/Save/SaveErrors.h"

namespace Horo::Runtime::SaveErrors {
    namespace {
        const ErrorDomainId kDomain{"horo.save"};
        constexpr auto kError = ErrorSeverity::Error;
    }  // namespace

    const ErrorCodeDescriptor StorageOperationInvalid{kDomain, ErrorCode{"save.storage.operation_invalid"}, kError,
                                                      "A local save storage operation is invalid.",
                                                      "Supply a valid typed namespace, slot, payload, and operation bound."};
    const ErrorCodeDescriptor StorageCapabilityUnsupported{kDomain, ErrorCode{"save.storage.capability_unsupported"}, kError,
                                                           "The local save storage provider does not support this operation.",
                                                           "Select a provider that explicitly advertises the required capability."};
    const ErrorCodeDescriptor StorageResultInvalid{kDomain, ErrorCode{"save.storage.result_invalid"}, kError,
                                                   "The local save storage provider returned a contradictory result.",
                                                   "Fix the provider to return the exact bounded immutable result type requested."};
    const ErrorCodeDescriptor StorageAllocationFailed{kDomain,
                                                      ErrorCode{"save.storage.allocation_failed"},
                                                      kError,
                                                      "Local save storage operation state could not be allocated.",
                                                      "Release retained operation data and retry later.",
                                                      true};
    const ErrorCodeDescriptor SlotCommitInvalid{kDomain, ErrorCode{"save.slot_commit.invalid"}, kError,
                                                "A slot-generation commit record is invalid.",
                                                "Use one valid leased slot, a new generation, and complete finalized archive metadata."};
    const ErrorCodeDescriptor SlotCommitGenerationStale{kDomain, ErrorCode{"save.slot_commit.generation_stale"}, kError,
                                                        "The expected base slot publication no longer matches the selected generation.",
                                                        "Refresh the slot publication and explicitly retry from the current base."};
    const ErrorCodeDescriptor SlotCommitOutcomeUnknown{kDomain,
                                                       ErrorCode{"save.slot_commit.outcome_unknown"},
                                                       kError,
                                                       "Atomic slot publication has an unknown outcome.",
                                                       "Keep the slot lease and reconcile the durable journal against catalog evidence.",
                                                       true};
    const ErrorCodeDescriptor SlotCommitRecoveryFailed{kDomain,
                                                       ErrorCode{"save.slot_commit.recovery_failed"},
                                                       kError,
                                                       "Slot-generation recovery could not converge safely.",
                                                       "Quarantine slot mutation and preserve the journal for bounded operator recovery.",
                                                       true};
    const ErrorCodeDescriptor SlotRecoveryInvalid{kDomain, ErrorCode{"save.slot_recovery.invalid"}, kError,
                                                  "Last-known-good recovery evidence or policy is invalid.",
                                                  "Preserve the current evidence and correct the bounded recovery input."};
    const ErrorCodeDescriptor SlotRecoveryLimitExceeded{kDomain,
                                                        ErrorCode{"save.slot_recovery.limit_exceeded"},
                                                        kError,
                                                        "Last-known-good recovery evidence exceeds a trusted retention bound.",
                                                        "Preserve the evidence and revise the explicit recovery retention policy.",
                                                        false,
                                                        true};
    const ErrorCodeDescriptor SlotRecoveryAllocationFailed{kDomain,
                                                           ErrorCode{"save.slot_recovery.allocation_failed"},
                                                           kError,
                                                           "Last-known-good recovery bookkeeping could not be allocated.",
                                                           "Keep the current generation and retry recovery after reducing memory pressure.",
                                                           true};
    const ErrorCodeDescriptor StoragePolicyInvalid{kDomain, ErrorCode{"save.storage.policy_invalid"}, kError,
                                                   "Save storage capacity or recovery policy evidence is invalid.",
                                                   "Supply bounded ordered capacity evidence and a finite retry policy."};
    const ErrorCodeDescriptor StorageDiskFull{kDomain,
                                              ErrorCode{"save.storage.disk_full"},
                                              kError,
                                              "Physical storage lacks space for the save transaction peak.",
                                              "Free space or explicitly remove a presented reclaimable generation.",
                                              false,
                                              true};
    const ErrorCodeDescriptor StorageQuotaExceeded{kDomain,
                                                   ErrorCode{"save.storage.quota_exceeded"},
                                                   kError,
                                                   "The storage provider quota cannot admit the save transaction peak.",
                                                   "Free provider quota or select storage with sufficient capacity.",
                                                   false,
                                                   true};
    const ErrorCodeDescriptor StoragePermissionDenied{kDomain,
                                                      ErrorCode{"save.storage.permission_denied"},
                                                      kError,
                                                      "The storage authority denied the save operation.",
                                                      "Correct storage permissions before retrying.",
                                                      false,
                                                      true};
    const ErrorCodeDescriptor StorageReadOnly{kDomain,
                                              ErrorCode{"save.storage.read_only"},
                                              kError,
                                              "The selected save storage is read-only.",
                                              "Select writable storage or change the platform storage state.",
                                              false,
                                              true};
    const ErrorCodeDescriptor StorageVolumeUnavailable{kDomain,
                                                       ErrorCode{"save.storage.volume_unavailable"},
                                                       kError,
                                                       "The selected save storage volume is unavailable.",
                                                       "Reconnect or remount the storage volume before retrying.",
                                                       false,
                                                       true};
    const ErrorCodeDescriptor StorageTransientIo{kDomain,
                                                 ErrorCode{"save.storage.transient_io"},
                                                 kError,
                                                 "A transient save storage I/O operation failed.",
                                                 "Retry only within the admitted finite backoff budget.",
                                                 true};
    const ErrorCodeDescriptor StoragePermanentIo{kDomain,
                                                 ErrorCode{"save.storage.permanent_io"},
                                                 kError,
                                                 "A permanent save storage I/O operation failed.",
                                                 "Do not retry until external state or the request changes.",
                                                 false,
                                                 true};
}  // namespace Horo::Runtime::SaveErrors
