#include "Horo/Runtime/Save/SaveRepositoryAccount.h"

#include "Horo/Foundation/Logging/LogContext.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <array>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Ticket = Result<SaveRepositoryTicket>;
        using Binding = SaveRepositoryAccountBinding;
        using Cut = SaveRepositoryAccountCut;
        using Host = ISaveRepositoryAccountHost;
        using Kind = SaveRepositoryKind;
        using Mode = SaveRepositoryAccountMode;
        using Action = SaveRepositoryCharacterAction;
        using Bytes = std::span<const std::byte>;
        constexpr auto Maximum = std::numeric_limits<std::uint64_t>::max();
        constexpr SaveRepositoryLimits Limits{};
        constexpr std::size_t HeaderBytes = 5 + 8 * SaveIdentityDetail::Bytes{}.size();
        constexpr std::size_t DigestBytes = Sha256Digest{}.bytes.size();
        constexpr std::size_t Overhead = HeaderBytes + 9 + DigestBytes;

        /** @brief An approved binding can span realms but cannot bridge unrelated products, tenants or timelines of one partition. */
        bool Authorized(const Host &host, const Binding &binding) noexcept {
            const auto &a = binding.progression;
            const auto &b = binding.realm;
            const Log::ScopedDiagnosticSuppression suppress;
            return binding.account.IsValid() && binding.revision != 0 && a.IsValid() && b.IsValid() && a.product == b.product &&
                   a.environment == b.environment && a.owner == b.owner &&
                   (a.partition != b.partition || a.world != b.world || a.timeline == b.timeline) && host.Current() == binding;
        }

        /** @brief Validate a bounded, ordered first page. Never treat a partial scan as absence. */
        bool Complete(Cut cut, const SaveRepositoryScope &scope) noexcept {
            const auto &page = cut.page;
            if (cut.query.cursor || cut.query.maximumRecords == 0 || cut.query.maximumRecords > Limits.records ||
                page.records.size() > cut.query.maximumRecords)
                return false;
            if (!cut.expected.IsValid() || cut.expected.scope != scope || cut.expected != page.head || page.next ||
                page.status != SaveRepositoryStatus::Page || page.commit != SaveOperationCommitOutcome::NotCommitted)
                return false;
            auto remaining = Limits.payloadBytes;
            const SaveRepositoryKey *last = nullptr;
            for (const auto &row : page.records) {
                if (!row.key.id.IsValid() || row.key.kind > Kind::Checkpoint || !row.schema.IsValid() || row.bytes.empty() ||
                    row.bytes.size() > remaining || (last && *last >= row.key))
                    return false;
                remaining -= row.bytes.size();
                last = &row.key;
            }
            return true;
        }

        /** @brief Record keys are opaque server IDs. The full persistent authority also travels inside the binding digest. */
        auto Header(const Binding &binding, SaveRepositoryKey key) noexcept {
            const auto &scope = key.kind == Kind::Account ? binding.progression : binding.realm;
            std::array<std::byte, HeaderBytes> header{std::byte{'H'}, std::byte{'S'}, std::byte{'A'}, std::byte{1},
                                                      static_cast<std::byte>(key.kind)};
            auto cursor = header.begin() + 5;
            auto append = [&cursor](const auto &id) {
                cursor = std::ranges::copy(std::as_bytes(std::span{id.Bytes()}), cursor).out;
            };
            append(scope.product);
            append(scope.environment);
            append(scope.owner);
            append(scope.world);
            append(scope.partition);
            append(scope.timeline);
            append(binding.account);
            append(key.id);
            return header;
        }

        struct Row final {
            const SaveRepositoryRecord *record{};
            std::uint64_t generation{};
            bool deleted{};
            Bytes payload;
        };

        /** @brief Expose a product payload only after exact owner, schema, lifecycle and integrity checks. */
        Result<Row> Read(const Binding &binding, Cut cut, SaveRepositoryKey key) {
            const auto &records = cut.page.records;
            const auto found = std::ranges::lower_bound(records, key, {}, &SaveRepositoryRecord::key);
            if (found == records.end() || found->key != key)
                return Result<Row>::Success({});
            const Bytes bytes{found->bytes};
            if (found->schema.Value() != 1 || bytes.size() <= Overhead ||
                !std::ranges::equal(bytes.first(HeaderBytes), Header(binding, key)))
                return Result<Row>::Failure(MakeError(SaveErrors::IdentityInvalid));
            const auto digest = ComputeSha256(bytes.first(bytes.size() - DigestBytes));
            if (!std::ranges::equal(bytes.last(DigestBytes), std::as_bytes(std::span{digest.bytes})))
                return Result<Row>::Failure(MakeError(SaveErrors::ArchiveContentHashMismatch));
            std::uint64_t generation{};
            for (unsigned i = 0; i < 8; ++i)
                generation |= std::to_integer<std::uint64_t>(bytes[HeaderBytes + i]) << (8U * i);
            const auto flag = bytes[HeaderBytes + 8];
            if (flag > std::byte{1} || (key.kind == Kind::Account ? generation != 0 || flag != std::byte{} : generation == 0))
                return Result<Row>::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
            return Result<Row>::Success(
                {&*found, generation, flag != std::byte{}, bytes.subspan(HeaderBytes + 9, bytes.size() - Overhead)});
        }

        SaveRepositoryRecord Frame(const Binding &binding, SaveRepositoryKey key, Bytes payload, std::uint64_t generation = 0,
                                   bool deleted = false) {
            const auto header = Header(binding, key);
            SaveRepositoryRecord record{key, SaveSchemaVersion::Create(1).Value(), {}};
            auto &bytes = record.bytes;
            bytes.reserve(Overhead + payload.size());
            bytes.insert(bytes.end(), header.begin(), header.end());
            for (unsigned i = 0; i < 8; ++i)
                bytes.push_back(static_cast<std::byte>(generation >> (8U * i)));
            bytes.push_back(static_cast<std::byte>(deleted));
            bytes.insert(bytes.end(), payload.begin(), payload.end());
            const auto digest = ComputeSha256(bytes);
            const auto hash = std::as_bytes(std::span{digest.bytes});
            bytes.insert(bytes.end(), hash.begin(), hash.end());
            return record;
        }

        SaveRepositoryKey AccountKey(const Binding &binding) {
            return {Kind::Account, SaveRecordId::FromBytes(binding.account.Bytes()).Value()};
        }

        SaveRepositoryKey CharacterKey(SaveRepositoryCharacterId id) {
            return {Kind::Character, SaveRecordId::FromBytes(id.Bytes()).Value()};
        }

        struct Pair final {
            Row account;
            Row character;
        };

        Result<Pair> Lookup(const Host &host, const Binding &binding, SaveRepositoryCharacterId character, Cut progression, Cut realm) {
            if (!Authorized(host, binding) || !character.IsValid())
                return Result<Pair>::Failure(MakeError(SaveErrors::IdentityInvalid));
            if (!Complete(progression, binding.progression) || !Complete(realm, binding.realm) ||
                (binding.progression == binding.realm && progression.expected != realm.expected))
                return Result<Pair>::Failure(MakeError(SaveErrors::GenerationStale));
            auto shared = Read(binding, progression, AccountKey(binding));
            if (shared.HasError())
                return Result<Pair>::Failure(shared.ErrorValue());
            auto owned = Read(binding, realm, CharacterKey(character));
            if (owned.HasError())
                return Result<Pair>::Failure(owned.ErrorValue());
            if (!shared.Value().record && owned.Value().record)
                return Result<Pair>::Failure(MakeError(SaveErrors::IdentityInvalid));
            return Result<Pair>::Success({shared.Value(), owned.Value()});
        }

        bool ValidMode(const SaveRepositoryCharacterRequest &request) noexcept {
            if (!request.first.IsValid())
                return false;
            if (request.binding.progression == request.binding.realm)
                return request.mode == Mode::Atomic && !request.second.IsValid() && !request.compensate.IsValid();
            return request.mode == Mode::Compensating && request.second.IsValid() && request.compensate.IsValid() &&
                   request.first != request.second && request.second != request.compensate && request.first != request.compensate;
        }

        bool CanApply(const SaveRepositoryCharacterRequest &request, const Row &character) noexcept {
            if (request.expectedGeneration != character.generation)
                return false;
            switch (request.action) {
                case Action::Create:
                    return !character.record;
                case Action::Update:
                case Action::Delete:
                    return character.record && !character.deleted;
                case Action::Restore:
                    return character.deleted && character.generation != Maximum;
                default:
                    return false;
            }
        }

        /** @brief Call only after all request and binding checks. The host owns the borrowed product data. */
        SaveRepositoryAccountCapture Capture(const Host &host, std::optional<SaveRepositoryCharacterId> character) noexcept {
            const Log::ScopedDiagnosticSuppression suppress;
            return host.Capture(character);
        }

        Ticket Submit(ISaveRepository &repository, const Host &host, const Binding &binding, const SaveRepositoryHead &expected,
                      const SaveRepositoryTransaction &transaction) {
            if (!Authorized(host, binding) || repository.Health().head.scope != expected.scope || transaction.records.empty())
                return Ticket::Failure(MakeError(SaveErrors::GenerationStale));
            try {
                return repository.Submit(expected, transaction);
            } catch (const std::bad_alloc &) {
                return Ticket::Failure(MakeError(SaveErrors::OperationAllocationFailed));
            }
        }

        bool Confirmed(SaveRepositoryAccountReceipt receipt, SaveRepositoryMutationId mutation, SaveRepositoryHead expected) noexcept {
            ++expected.revision;
            return receipt.mutation == mutation && receipt.reply.head == expected &&
                   receipt.reply.status == SaveRepositoryStatus::Published && receipt.reply.commit == SaveOperationCommitOutcome::Committed;
        }
    }  // namespace

    /** @copydoc ReadSaveRepositoryCharacter */
    Result<SaveRepositoryCharacterState> ReadSaveRepositoryCharacter(const Host &host, const Binding &binding,
                                                                     SaveRepositoryCharacterId character, Cut progression, Cut realm) {
        using State = Result<SaveRepositoryCharacterState>;
        const auto rows = Lookup(host, binding, character, progression, realm);
        if (rows.HasError())
            return State::Failure(rows.ErrorValue());
        const auto &[account, owned] = rows.Value();
        if (!owned.record || owned.deleted)
            return State::Failure(MakeError(SaveErrors::GenerationStale));
        try {
            return State::Success(
                {owned.generation, {account.payload.begin(), account.payload.end()}, {owned.payload.begin(), owned.payload.end()}});
        } catch (const std::bad_alloc &) {
            return State::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc CreateSaveRepositoryAccount */
    Result<SaveRepositoryTicket> CreateSaveRepositoryAccount(ISaveRepository &repository, const Host &host, const Binding &binding,
                                                             Cut progression, SaveRepositoryMutationId mutation) {
        if (!Authorized(host, binding) || !mutation.IsValid() || !Complete(progression, binding.progression))
            return Ticket::Failure(MakeError(SaveErrors::IdentityInvalid));
        const auto key = AccountKey(binding);
        if (std::ranges::binary_search(progression.page.records, key, {}, &SaveRepositoryRecord::key))
            return Ticket::Failure(MakeError(SaveErrors::IdentityDuplicate));
        const auto captured = Capture(host, {});
        if (captured.source != SaveRepositoryStateSource::ServerSimulation || captured.progression.empty() ||
            captured.progression.size() > Limits.payloadBytes - Overhead)
            return Ticket::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
        try {
            SaveRepositoryTransaction write{mutation, {}};
            write.records.push_back(Frame(binding, key, captured.progression));
            return Submit(repository, host, binding, progression.expected, write);
        } catch (const std::bad_alloc &) {
            return Ticket::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc SaveRepositoryAccountPlan::Prepare */
    Result<SaveRepositoryAccountPlan> SaveRepositoryAccountPlan::Prepare(const Host &host, const SaveRepositoryCharacterRequest &request,
                                                                         Cut progression, Cut realm) {
        using Plan = Result<SaveRepositoryAccountPlan>;
        if (!ValidMode(request) || progression.expected.revision == Maximum || realm.expected.revision == Maximum)
            return Plan::Failure(MakeError(SaveErrors::OperationInvalid));
        const auto rows = Lookup(host, request.binding, request.character, progression, realm);
        if (rows.HasError())
            return Plan::Failure(rows.ErrorValue());
        const auto &[account, prior] = rows.Value();
        const bool split = request.mode == Mode::Compensating;
        if (!CanApply(request, prior) || (split && (!account.record || progression.expected.revision == Maximum - 1)))
            return Plan::Failure(MakeError(SaveErrors::GenerationStale));

        const bool captureCharacter = request.action == Action::Create || request.action == Action::Update;
        const auto captured = Capture(host, captureCharacter ? std::optional{request.character} : std::nullopt);
        const auto character = captureCharacter ? captured.characterAndInventory : prior.payload;
        if (captured.source != SaveRepositoryStateSource::ServerSimulation || captured.progression.empty() || character.empty() ||
            captured.progression.size() > Limits.payloadBytes - 2 * Overhead ||
            character.size() > Limits.payloadBytes - 2 * Overhead - captured.progression.size())
            return Plan::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
        try {
            SaveRepositoryAccountPlan plan;
            plan.binding_ = request.binding;
            plan.progression_ = progression.expected;
            plan.realm_ = realm.expected;
            plan.first_.mutation = request.first;
            plan.first_.records.push_back(Frame(plan.binding_, AccountKey(plan.binding_), captured.progression));
            if (split) {
                plan.second_.mutation = request.second;
                plan.compensate_.mutation = request.compensate;
                plan.compensate_.records.push_back(*account.record);
            }
            const auto next = prior.generation + (request.action == Action::Create || request.action == Action::Restore ? 1U : 0U);
            auto &target = split ? plan.second_ : plan.first_;
            target.records.push_back(
                Frame(plan.binding_, CharacterKey(request.character), character, next, request.action == Action::Delete));
            return Plan::Success(std::move(plan));
        } catch (const std::bad_alloc &) {
            return Plan::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc SaveRepositoryAccountPlan::SubmitFirst */
    Result<SaveRepositoryTicket> SaveRepositoryAccountPlan::SubmitFirst(ISaveRepository &repository, const Host &host) const {
        return Submit(repository, host, binding_, progression_, first_);
    }

    /** @copydoc SaveRepositoryAccountPlan::SubmitCharacter */
    Result<SaveRepositoryTicket> SaveRepositoryAccountPlan::SubmitCharacter(ISaveRepository &repository, const ISaveRepository &progression,
                                                                            const Host &host, SaveRepositoryAccountReceipt first) const {
        if (second_.records.empty() || !Confirmed(first, first_.mutation, progression_))
            return Ticket::Failure(MakeError(SaveErrors::CompletionInvalid));
        // An old first-step acknowledgement remains valid as a receipt after compensation.
        // It must never authorize a character write against the now-restored progression.
        const auto current = progression.Health();
        if (!current.accepting || current.outstanding != 0 || current.head != first.reply.head)
            return Ticket::Failure(MakeError(SaveErrors::GenerationStale));
        return Submit(repository, host, binding_, realm_, second_);
    }

    /** @copydoc SaveRepositoryAccountPlan::Compensate */
    Result<SaveRepositoryTicket> SaveRepositoryAccountPlan::Compensate(ISaveRepository &repository, const ISaveRepository &realm,
                                                                       const Host &host, SaveRepositoryAccountReceipt first,
                                                                       SaveRepositoryAccountReceipt second) const {
        using enum SaveRepositoryStatus;
        const auto &reply = second.reply;
        if (compensate_.records.empty() || !Confirmed(first, first_.mutation, progression_) || second.mutation != second_.mutation ||
            reply.head != realm_ || reply.commit != SaveOperationCommitOutcome::NotCommitted ||
            (reply.status != Capacity && reply.status != Cancelled && reply.status != AllocationFailed && reply.status != StorageFailed))
            return Ticket::Failure(MakeError(SaveErrors::CompletionInvalid));
        const auto current = realm.Health();
        if (current.outstanding != 0 || current.head != reply.head)
            return Ticket::Failure(MakeError(SaveErrors::GenerationStale));
        return Submit(repository, host, binding_, first.reply.head, compensate_);
    }
}  // namespace Horo::Runtime
