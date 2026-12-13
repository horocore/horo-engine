#pragma once

/**
 * @file SaveRepositoryAccount.h
 * @brief Server-owned progression and character records. No platform identifier or player slot is an account capability.
 */

#include "Horo/Runtime/Save/SaveRepository.h"

#include <span>

namespace Horo::Runtime {
    struct SaveRepositoryAccountTag;
    struct SaveRepositoryCharacterTag;
    using SaveRepositoryAccountId = PersistentSaveIdentity<SaveRepositoryAccountTag>;
    using SaveRepositoryCharacterId = PersistentSaveIdentity<SaveRepositoryCharacterTag>;

    /** @brief Trusted host mapping. A binding revision changes on account switch, relink or revocation. */
    struct SaveRepositoryAccountBinding final {
        SaveRepositoryAccountId account;
        SaveRepositoryScope progression;
        SaveRepositoryScope realm;
        std::uint64_t revision{};
        [[nodiscard]] constexpr auto operator<=>(const SaveRepositoryAccountBinding &) const noexcept = default;
    };

    /** @brief Only the approved server simulation can supply new progression or inventory. */
    enum class SaveRepositoryStateSource : std::uint8_t {
        Unavailable,
        LocalSave,
        ServerSimulation
    };

    /** @brief Product-owned canonical fields borrowed until the next host call. */
    struct SaveRepositoryAccountCapture final {
        SaveRepositoryStateSource source{};
        std::span<const std::byte> progression;
        std::span<const std::byte> characterAndInventory;
    };

    /** @brief Installed by the trusted server, never selected by a request. No platform or local-slot fallback. */
    class ISaveRepositoryAccountHost {
    public:
        virtual ~ISaveRepositoryAccountHost() = default;
        /** @brief Returns the currently authorized server account and realm. Absence denies access. */
        [[nodiscard]] virtual std::optional<SaveRepositoryAccountBinding> Current() const noexcept = 0;
        /** @brief Supplies authoritative server state. An absent character requests account-only progression. */
        [[nodiscard]] virtual SaveRepositoryAccountCapture Capture(std::optional<SaveRepositoryCharacterId> character) const noexcept = 0;
    };

    /** @brief Complete first-page readback from a trusted host under one exact pinned head. Partial scans cannot prove absence. */
    struct SaveRepositoryAccountCut final {
        SaveRepositoryHead expected;
        SaveRepositoryQuery query; /**< Original host-issued query. A terminal continuation is still partial. */
        const SaveRepositoryResult &page;
    };

    /** @brief Detached live gameplay state. An account-wide record is shared by characters in its mapped realms. */
    struct SaveRepositoryCharacterState final {
        std::uint64_t generation{};
        std::vector<std::byte> progression;
        std::vector<std::byte> characterAndInventory;
    };

    enum class SaveRepositoryCharacterAction : std::uint8_t {
        Invalid,
        Create,
        Update,
        Delete,
        Restore
    };
    enum class SaveRepositoryAccountMode : std::uint8_t {
        Invalid,
        Atomic,
        Compensating
    };

    /** @brief No user-provided gameplay bytes. Split updates require three distinct stable mutation IDs. */
    struct SaveRepositoryCharacterRequest final {
        SaveRepositoryAccountBinding binding;
        SaveRepositoryCharacterId character;
        SaveRepositoryCharacterAction action{};
        std::uint64_t expectedGeneration{}; /**< Zero only on first creation. */
        SaveRepositoryAccountMode mode{};
        SaveRepositoryMutationId first;
        SaveRepositoryMutationId second;
        SaveRepositoryMutationId compensate;
    };

    /** @brief Trusted journal pairing of an admitted mutation ID and its own terminal result. */
    struct SaveRepositoryAccountReceipt final {
        SaveRepositoryMutationId mutation;
        const SaveRepositoryResult &reply;
    };

    /** @brief Reads only the exact live character owned by this binding. Both pages must come from the trusted repository. */
    [[nodiscard]] Result<SaveRepositoryCharacterState> ReadSaveRepositoryCharacter(const ISaveRepositoryAccountHost &host,
                                                                                   const SaveRepositoryAccountBinding &binding,
                                                                                   SaveRepositoryCharacterId character,
                                                                                   SaveRepositoryAccountCut progression,
                                                                                   SaveRepositoryAccountCut realm);

    /** @brief Establishes the account-wide progression row before the first split-partition update. Never replaces an existing row. */
    [[nodiscard]] Result<SaveRepositoryTicket> CreateSaveRepositoryAccount(ISaveRepository &repository,
                                                                           const ISaveRepositoryAccountHost &host,
                                                                           const SaveRepositoryAccountBinding &binding,
                                                                           SaveRepositoryAccountCut progression,
                                                                           SaveRepositoryMutationId mutation);

    /**
     * @brief One atomic write, or an explicitly compensating account-first sequence.
     *
     * The server serializes both authorities through settlement, retains the account binding lease
     * and journals each step and its ticket. Other callers must not observe provisional progression.
     * Only the corresponding trusted terminal replies may be supplied. An ambiguous result must be
     * reconciled before continuing. A conflicting compensation requires operator reconciliation.
     */
    class SaveRepositoryAccountPlan final {
    public:
        /** @brief Validate ownership, lifecycle and both pinned cuts before constructing any repository work. */
        [[nodiscard]] static Result<SaveRepositoryAccountPlan> Prepare(const ISaveRepositoryAccountHost &host,
                                                                       const SaveRepositoryCharacterRequest &request,
                                                                       SaveRepositoryAccountCut progression,
                                                                       SaveRepositoryAccountCut realm);

        /** @brief Submit the single atomic batch or the first compensating step to the mapped account authority. */
        [[nodiscard]] Result<SaveRepositoryTicket> SubmitFirst(ISaveRepository &repository, const ISaveRepositoryAccountHost &host) const;
        /** @brief Submit the character mutation only after the account authority acknowledges the first write. */
        [[nodiscard]] Result<SaveRepositoryTicket> SubmitCharacter(ISaveRepository &repository, const ISaveRepository &progression,
                                                                   const ISaveRepositoryAccountHost &host,
                                                                   SaveRepositoryAccountReceipt first) const;
        /** @brief Restore exact prior progression only after a definitive second-step failure, pinned to the first receipt. */
        [[nodiscard]] Result<SaveRepositoryTicket> Compensate(ISaveRepository &repository, const ISaveRepository &realm,
                                                              const ISaveRepositoryAccountHost &host, SaveRepositoryAccountReceipt first,
                                                              SaveRepositoryAccountReceipt second) const;

    private:
        SaveRepositoryAccountPlan() = default;
        SaveRepositoryAccountBinding binding_;
        SaveRepositoryHead progression_;
        SaveRepositoryHead realm_;
        SaveRepositoryTransaction first_;
        SaveRepositoryTransaction second_;
        SaveRepositoryTransaction compensate_;
    };
}  // namespace Horo::Runtime
