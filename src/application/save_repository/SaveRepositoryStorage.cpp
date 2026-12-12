#include "Horo/Application/SaveRepositoryStorage.h"

#include "RepositorySql.h"
#include "runtime/save/SaveRepositoryJournal.h"

#include <limits>
#include <new>
#include <string>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using namespace RepositorySql;
        using Outcome = RepositoryDetail::WriteOutcome;
        using Layout = SaveRepositoryLayout;
        using OpenResult = Result<std::unique_ptr<ISaveRepository>>;

        constexpr char schema[] = R"sql(
CREATE TABLE authority(singleton INTEGER PRIMARY KEY CHECK(singleton=1), head_hash BLOB NOT NULL,
 layout INTEGER NOT NULL, epoch INTEGER NOT NULL, revision INTEGER NOT NULL) STRICT;
CREATE TABLE receipts(revision INTEGER PRIMARY KEY,epoch INTEGER NOT NULL,mutation BLOB UNIQUE NOT NULL,digest BLOB NOT NULL) STRICT;
CREATE TABLE records(revision INTEGER NOT NULL REFERENCES receipts(revision),kind INTEGER NOT NULL,
 id BLOB NOT NULL,schema_version INTEGER NOT NULL,content BLOB NOT NULL,PRIMARY KEY(revision,kind,id)) STRICT, WITHOUT ROWID;
CREATE TABLE objects(digest BLOB PRIMARY KEY,content BLOB NOT NULL) STRICT, WITHOUT ROWID;
PRAGMA user_version=1;
)sql";

        Sha256Digest HeadHash(const SaveRepositoryHead &head, Layout layout) noexcept {
            const auto &scope = head.scope;
            Sha256Builder hash;
            for (const auto &id : {scope.product.Bytes(), scope.environment.Bytes(), scope.owner.Bytes(), scope.world.Bytes(),
                                   scope.partition.Bytes(), scope.timeline.Bytes()})
                (void)hash.Update(std::as_bytes(std::span{id}));
            std::array<std::byte, 17> version{static_cast<std::byte>(layout)};
            for (unsigned i = 0; i < 8; ++i) {
                version[i + 1] = static_cast<std::byte>(head.epoch >> (8 * i));
                version[i + 9] = static_cast<std::byte>(head.revision >> (8 * i));
            }
            (void)hash.Update(version);
            return hash.Finalize();
        }

        bool Initialize(sqlite3 *db, SaveRepositoryHead &head, Layout layout) {
            Statement version(db, "PRAGMA user_version");
            if (version.Step() != SQLITE_ROW)
                return false;
            auto format = version.Number(0);
            if (!version.Run())
                return false;
            if (format == 0) {
                Statement empty(db, "SELECT count(*) FROM sqlite_schema");
                if (empty.Step() != SQLITE_ROW || empty.Number(0) != 0 || !empty.Run() || !Execute(db, schema))
                    return false;
                Statement insert(db, "INSERT INTO authority VALUES(1,?,?,1,1)");
                return insert.Blob(1, HeadHash(head, layout).bytes) && insert.Bind(2, static_cast<unsigned>(layout)) && insert.Run();
            }
            if (format != 1)
                return false;
            Statement current(db,
                              "SELECT head_hash,layout,epoch,revision,(SELECT count(*) FROM receipts) FROM authority WHERE singleton=1");
            Sha256Digest stored;
            if (current.Step() != SQLITE_ROW || !current.Copy(0, stored.bytes) || current.Number(1) != static_cast<unsigned>(layout))
                return false;
            head.epoch = current.Number(2);
            head.revision = current.Number(3);
            return stored == HeadHash(head, layout) && head.epoch <= INT64_MAX && head.revision <= INT64_MAX &&
                   current.Number(4) == head.revision - 1 && current.Run();
        }

        bool PutObject(sqlite3 *db, const Sha256Digest &digest, std::span<const std::byte> bytes) noexcept {
            Statement put(db, "INSERT INTO objects VALUES(?,?) ON CONFLICT(digest) DO NOTHING");
            if (!put.Blob(1, digest.bytes) || !put.Blob(2, bytes) || !put.Run())
                return false;
            if (sqlite3_changes(db) == 1)
                return true;
            Statement existing(db, "SELECT content FROM objects WHERE digest=?");
            return existing.Blob(1, digest.bytes) && existing.Step() == SQLITE_ROW && std::ranges::equal(existing.Bytes(0), bytes);
        }

        bool StoreRow(sqlite3 *db, Layout layout, std::uint64_t revision, const SaveRepositoryRecord &row) noexcept {
            Statement insert(db, "INSERT INTO records VALUES(?,?,?,?,?)");
            if (!insert.Bind(1, revision) || !insert.Bind(2, static_cast<unsigned>(row.key.kind)) || !insert.Blob(3, row.key.id.Bytes()) ||
                !insert.Bind(4, row.schema.Value()))
                return false;
            if (layout == Layout::TransactionalRecords)
                return insert.Blob(5, row.bytes) && insert.Run();
            const auto digest = ComputeSha256(row.bytes);
            return PutObject(db, digest, row.bytes) && insert.Blob(5, digest.bytes) && insert.Run();
        }

        bool DecodeRow(const Statement &row, SaveRepositoryRecord &out, std::size_t &remaining, Layout layout) {
            SaveIdentityDetail::Bytes raw;
            auto kind = row.Number(0), version = row.Number(2);
            auto bytes = row.Bytes(3);
            if (kind > static_cast<unsigned>(SaveRepositoryKind::Checkpoint) || !row.Copy(1, raw) || version == 0 || version > UINT32_MAX ||
                bytes.empty() || bytes.size() > remaining)
                return false;
            if (layout == Layout::ImmutableBlobs) {
                Sha256Digest digest;
                if (!row.Copy(4, digest.bytes) || ComputeSha256(bytes) != digest)
                    return false;
            }
            auto id = SaveRecordId::FromBytes(raw);
            auto schemaVersion = SaveSchemaVersion::Create(static_cast<std::uint32_t>(version));
            if (!id.HasValue() || !schemaVersion.HasValue())
                return false;
            remaining -= bytes.size();
            out = {{static_cast<SaveRepositoryKind>(kind), id.Value()}, schemaVersion.Value(), {bytes.begin(), bytes.end()}};
            return true;
        }

        /** @brief A single locked database owns either complete indexed rows or manifests over immutable objects. */
        class LocalJournal final : public RepositoryDetail::Journal {
        public:
            explicit LocalJournal(const SaveRepositoryStorage &storage)
                : file_(storage.file.u8string()), layout_(storage.layout), remaining_(storage.historyBytes) {}

            ~LocalJournal() override {
                if (db_)
                    sqlite3_close_v2(db_);
            }

            LocalJournal(const LocalJournal &) = delete;
            LocalJournal &operator=(const LocalJournal &) = delete;

            bool Open(SaveRepositoryHead &head, SaveRepositoryLimits limits) override {
                limits_ = limits;
                if (file_.find(u8'\0') != std::u8string::npos ||
                    sqlite3_open_v2(reinterpret_cast<const char *>(file_.c_str()), &db_,
                                    SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOFOLLOW, nullptr) != SQLITE_OK)
                    return false;
                sqlite3_limit(db_, SQLITE_LIMIT_LENGTH, static_cast<int>(limits.payloadBytes + 4096));
                if (!Execute(db_, "PRAGMA locking_mode=EXCLUSIVE; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;"))
                    return false;
                Transaction create(db_);
                return create && Initialize(db_, head, layout_) && create.Commit();
            }

            bool Read(SaveRepositoryHead &prior, SaveRepositoryTransaction &batch, Sha256Digest &digest) override {
                Statement receipt(db_, "SELECT epoch,mutation,digest FROM receipts WHERE revision=?");
                SaveIdentityDetail::Bytes raw;
                if (!receipt.Bind(1, prior.revision) || receipt.Step() != SQLITE_ROW || !receipt.Copy(1, raw) ||
                    !receipt.Copy(2, digest.bytes))
                    return false;
                prior.epoch = receipt.Number(0);
                auto id = SaveRepositoryMutationId::FromBytes(raw);
                if (!id.HasValue())
                    return false;
                batch.mutation = id.Value();
                Statement rows(db_, layout_ == Layout::TransactionalRecords
                                        ? "SELECT kind,id,schema_version,content FROM records WHERE revision=? ORDER BY kind,id"
                                        : "SELECT kind,id,schema_version,o.content,r.content FROM records r LEFT JOIN objects o ON "
                                          "r.content=o.digest WHERE revision=? ORDER BY kind,id");
                if (!rows.Bind(1, prior.revision))
                    return false;
                auto budget = std::min(limits_.payloadBytes, remaining_);
                const auto initial = budget;
                int result;
                while ((result = rows.Step()) == SQLITE_ROW) {
                    if (batch.records.size() >= limits_.batchRecords || !DecodeRow(rows, batch.records.emplace_back(), budget, layout_))
                        return false;
                }
                remaining_ -= initial - budget;
                return result == SQLITE_DONE;
            }

            Outcome Append(const SaveRepositoryHead &prior, const SaveRepositoryTransaction &batch, const Sha256Digest &digest,
                           const CancellationToken &stop) noexcept override {
                auto remaining = remaining_;
                for (const auto &row : batch.records) {
                    if (row.bytes.size() > remaining)
                        return Outcome::Capacity;
                    remaining -= row.bytes.size();
                }
                Transaction write(db_);
                if (!write)
                    return Outcome::Failed;
                Statement insert(db_, "INSERT INTO receipts VALUES(?,?,?,?)");
                if (!insert.Bind(1, prior.revision) || !insert.Bind(2, prior.epoch) || !insert.Blob(3, batch.mutation.Bytes()) ||
                    !insert.Blob(4, digest.bytes) || !insert.Run())
                    return Outcome::Failed;
                for (const auto &row : batch.records) {
                    if (stop.IsCancellationRequested())
                        return Outcome::Cancelled;
                    if (!StoreRow(db_, layout_, prior.revision, row))
                        return Outcome::Failed;
                }
                if (!Advance(prior, false))
                    return Outcome::Failed;
                if (stop.IsCancellationRequested())
                    return Outcome::Cancelled;
                if (!write.Commit())
                    return Outcome::Unknown;
                remaining_ = remaining;
                return Outcome::Committed;
            }

            bool Fence(const SaveRepositoryHead &prior) noexcept override {
                Transaction write(db_);
                return write && Advance(prior, true) && write.Commit();
            }

        private:
            bool Advance(const SaveRepositoryHead &prior, bool fence) noexcept {
                auto next = prior;
                if (fence)
                    ++next.epoch;
                else
                    ++next.revision;
                Statement update(db_, "UPDATE authority SET epoch=?,revision=?,head_hash=? WHERE singleton=1 AND epoch=? AND revision=?");
                return update.Bind(1, next.epoch) && update.Bind(2, next.revision) && update.Blob(3, HeadHash(next, layout_).bytes) &&
                       update.Bind(4, prior.epoch) && update.Bind(5, prior.revision) && update.Run() && sqlite3_changes(db_) == 1;
            }

            std::u8string file_;
            Layout layout_;
            std::size_t remaining_;
            SaveRepositoryLimits limits_;
            sqlite3 *db_{};
        };
    }  // namespace

    OpenResult OpenSaveRepository(const SaveRepositoryStorage &storage, SaveRepositoryScope scope, SaveRepositoryLimits limits) {
        if (!storage.file.is_absolute() || storage.layout > Layout::ImmutableBlobs || storage.historyBytes == 0)
            return OpenResult::Failure(MakeError(SaveErrors::CompositionInvalid));
        try {
            return RepositoryDetail::Open(scope, limits, std::make_unique<LocalJournal>(storage));
        } catch (const std::bad_alloc &) {
            return OpenResult::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        } catch (const std::filesystem::filesystem_error &) {
            return OpenResult::Failure(MakeError(SaveErrors::CompositionInvalid));
        }
    }
}  // namespace Horo::Application
