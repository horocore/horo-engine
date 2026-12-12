#pragma once

/** @file RepositorySql.h
 * @brief Scoped statements for the private reference repository database. */

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <sqlite3.h>

namespace Horo::Application::RepositorySql {
    inline bool Execute(sqlite3 *db, const char *sql) noexcept {
        return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
    }

    class Statement final {
    public:
        Statement(sqlite3 *db, const char *sql) noexcept {
            if (sqlite3_prepare_v2(db, sql, -1, &statement_, nullptr) != SQLITE_OK)
                statement_ = nullptr;
        }

        Statement(const Statement &) = delete;
        Statement &operator=(const Statement &) = delete;

        ~Statement() {
            sqlite3_finalize(statement_);
        }

        bool Bind(int index, std::uint64_t value) noexcept {
            return statement_ && value <= INT64_MAX &&
                   sqlite3_bind_int64(statement_, index, static_cast<sqlite3_int64>(value)) == SQLITE_OK;
        }

        template <class Range> bool Blob(int index, const Range &range) noexcept {
            auto bytes = std::as_bytes(std::span{range});
            return statement_ && sqlite3_bind_blob64(statement_, index, bytes.data(), bytes.size(), SQLITE_TRANSIENT) == SQLITE_OK;
        }

        int Step() noexcept {
            return statement_ ? sqlite3_step(statement_) : SQLITE_ERROR;
        }

        bool Run() noexcept {
            return Step() == SQLITE_DONE;
        }

        std::uint64_t Number(int column) const noexcept {
            if (sqlite3_column_type(statement_, column) != SQLITE_INTEGER)
                return UINT64_MAX;
            auto n = sqlite3_column_int64(statement_, column);
            return n < 0 ? UINT64_MAX : static_cast<std::uint64_t>(n);
        }

        std::span<const std::byte> Bytes(int column) const noexcept {
            if (sqlite3_column_type(statement_, column) != SQLITE_BLOB)
                return {};
            auto data = static_cast<const std::byte *>(sqlite3_column_blob(statement_, column));
            return data ? std::span<const std::byte>{data, static_cast<std::size_t>(sqlite3_column_bytes(statement_, column))}
                        : std::span<const std::byte>{};
        }

        template <std::size_t N> bool Copy(int column, std::array<std::uint8_t, N> &out) const noexcept {
            auto bytes = Bytes(column);
            if (bytes.size() != N)
                return false;
            std::ranges::copy(bytes, std::as_writable_bytes(std::span{out}).begin());
            return true;
        }

    private:
        sqlite3_stmt *statement_{};
    };

    /** @brief No partial transaction survives an early return, including cancellation during a batch. */
    class Transaction final {
    public:
        explicit Transaction(sqlite3 *db) noexcept : db_(Execute(db, "BEGIN EXCLUSIVE") ? db : nullptr) {}

        Transaction(const Transaction &) = delete;
        Transaction &operator=(const Transaction &) = delete;

        ~Transaction() {
            if (db_)
                Execute(db_, "ROLLBACK");
        }

        explicit operator bool() const noexcept {
            return db_ != nullptr;
        }

        bool Commit() noexcept {
            if (!db_ || !Execute(db_, "COMMIT"))
                return false;
            db_ = nullptr;
            return true;
        }

    private:
        sqlite3 *db_;
    };
}  // namespace Horo::Application::RepositorySql
