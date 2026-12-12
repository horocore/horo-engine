#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Save/SaveTelemetry.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>
#include <vector>

namespace Horo::Runtime {
    namespace {
        constexpr std::array<std::string_view, 9> Stages{"capture", "encode", "migrate",  "commit",     "restore",
                                                         "sync",    "queue",  "recovery", "participant"};
        constexpr std::array<std::string_view, 4> Outcomes{"succeeded", "failed", "cancelled", "interrupted"};
        constexpr std::array<std::string_view, 5> Evidence{"duration_ns", "bytes", "retries", "dropped_work", "queue_depth"};

        constexpr auto FailureCategories = std::to_array<std::string_view>(
            {"validation", "compatibility", "storage", "cancellation", "quota", "corruption", "participant", "lifecycle", "unclassified"});
        static_assert(FailureCategories.size() == static_cast<std::size_t>(SaveFailureCategory::Count) + 1);

        constexpr std::size_t MaximumSources = 32;
        constexpr std::size_t MaximumRows = 2048;
        constexpr std::size_t MaximumRowBytes = 4096;
        constexpr std::size_t MaximumBytes = 8U * 1024U * 1024U;
        constexpr int MaximumJsonDepth = 64;

        struct Summary {
            std::array<std::uint64_t, FailureCategories.size()> failures{};
            std::array<std::array<std::uint64_t, 4>, 9> counts{};
            std::array<std::array<std::uint64_t, 5>, 9> evidence{};
            std::uint64_t rows{};
            std::uint64_t invalid{};
            std::uint64_t missing{};
            std::uint64_t inspected{};
            std::size_t bytes{};
            bool truncated{};

            /** @brief Checks whether the shared row or byte budget is exhausted across all sources. */
            [[nodiscard]] bool Exhausted() const noexcept {
                return inspected >= MaximumRows || bytes >= MaximumBytes;
            }
        };

        /** @brief Saturates aggregate evidence rather than allowing retained inputs to wrap counters. */
        void Add(std::uint64_t &total, const std::uint64_t value) noexcept {
            total += std::min(value, std::numeric_limits<std::uint64_t>::max() - total);
        }

        /** @brief Admits only known Save failure categories; older or malformed observations remain unclassified. */
        std::size_t FailureIndex(const nlohmann::json &fields) {
            const auto unclassified = static_cast<std::size_t>(SaveFailureCategory::Count);
            const auto field = fields.find("failure_category");
            if (field == fields.end() || !field->is_number_unsigned())
                return unclassified;
            return static_cast<std::size_t>(std::min(field->get<std::uint64_t>(), static_cast<std::uint64_t>(unclassified)));
        }

        /** @brief Rejects ambiguous keys and excessive nesting before selecting any retained evidence. */
        nlohmann::json ParseRetainedRow(const std::string &row) {
            using Json = nlohmann::json;
            if (row.find('\0') != std::string::npos)
                return {};

            struct InvalidStructure final {};

            std::vector<std::set<std::string>> objects;
            const auto validate = [&objects](const int depth, const Json::parse_event_t event, Json &value) {
                if (depth > MaximumJsonDepth)
                    throw InvalidStructure{};
                if (event == Json::parse_event_t::object_start)
                    objects.emplace_back();
                else if (event == Json::parse_event_t::object_end)
                    objects.pop_back();
                else if (event == Json::parse_event_t::key && !objects.back().insert(value.get_ref<const std::string &>()).second)
                    throw InvalidStructure{};
                return true;
            };
            try {
                return Json::parse(row, validate, false);
            } catch (const InvalidStructure &) {
                return {};
            }
        }

        /** @brief Accepts only fixed Save event names and unsigned scalar evidence; ignores all other fields. */
        void Include(Summary &summary, const std::string &row) {
            const auto record = ParseRetainedRow(row);
            if (record.is_discarded() || !record.is_object()) {
                ++summary.invalid;
                return;
            }
            if (const auto category = record.find("category"); category == record.end() || *category != "runtime.save.stage")
                return;
            const auto fields = record.find("fields");
            if (fields == record.end() || !fields->is_object()) {
                ++summary.invalid;
                return;
            }
            const auto stage = fields->find("stage");
            const auto outcome = fields->find("outcome");
            if (stage == fields->end() || outcome == fields->end() || !stage->is_string() || !outcome->is_string()) {
                ++summary.invalid;
                return;
            }
            const auto stageIndex = std::ranges::find(Stages, stage->get_ref<const std::string &>());
            const auto outcomeIndex = std::ranges::find(Outcomes, outcome->get_ref<const std::string &>());
            std::array<std::uint64_t, 5> values{};
            for (std::size_t index = 0; index < Evidence.size(); ++index) {
                const auto value = fields->find(Evidence[index]);
                if (value == fields->end() || !value->is_number_unsigned()) {
                    ++summary.invalid;
                    return;
                }
                values[index] = value->get<std::uint64_t>();
            }
            if (stageIndex == Stages.end() || outcomeIndex == Outcomes.end()) {
                ++summary.invalid;
                return;
            }
            const auto index = static_cast<std::size_t>(stageIndex - Stages.begin());
            ++summary.counts[index][static_cast<std::size_t>(outcomeIndex - Outcomes.begin())];
            ++summary.rows;
            if (*outcomeIndex == "failed" || *outcomeIndex == "cancelled")
                ++summary.failures[FailureIndex(*fields)];
            for (std::size_t field = 0; field < 4; ++field)
                Add(summary.evidence[index][field], values[field]);
            summary.evidence[index][4] = std::max(summary.evidence[index][4], values[4]);
        }

        /** @brief Reads bounded rows and bytes only during explicit diagnostic export. */
        void Inspect(Summary &summary, const std::filesystem::path &path) {
            std::ifstream input{path, std::ios::binary};
            if (!input) {
                ++summary.missing;
                return;
            }
            std::string row;
            row.reserve(MaximumRowBytes);
            bool oversized{};
            char value{};
            while (!summary.Exhausted() && input.get(value)) {
                ++summary.bytes;
                if (value == '\n') {
                    ++summary.inspected;
                    if (!oversized)
                        Include(summary, row);
                    row.clear();
                    oversized = false;
                } else if (row.size() < MaximumRowBytes) {
                    row.push_back(value);
                } else {
                    // Drain only the offending record, charging every discarded byte against the shared budget.
                    summary.truncated = true;
                    oversized = true;
                }
            }
            if (summary.Exhausted() && input.peek() != std::char_traits<char>::eof())
                summary.truncated = true;
            else if (!row.empty() && !oversized)
                ++summary.invalid;  // Unflushed partial rows are never authoritative observations.
            if (input.bad())
                summary.truncated = true;
        }

        /** @brief Serializes only canonical closed names and validated numeric aggregates. */
        std::string Serialize(const Summary &summary) {
            nlohmann::json output{{"version", 1},
                                  {"scope", "retained_logs"},
                                  {"observations", summary.rows},
                                  {"inspected_rows", summary.inspected},
                                  {"invalid_rows", summary.invalid},
                                  {"missing_sources", summary.missing},
                                  {"truncated", summary.truncated}};
            output["data_categories"] = {
                {"included", SaveBundleIncludedCategories},
                {"excluded", SaveBundleExcludedCategories},
            };
            for (std::size_t category = 0; category < FailureCategories.size(); ++category)
                output["failure_categories"][FailureCategories[category]] = summary.failures[category];
            for (std::size_t stage = 0; stage < Stages.size(); ++stage) {
                auto &entry = output["stages"][Stages[stage]];
                for (std::size_t outcome = 0; outcome < Outcomes.size(); ++outcome)
                    entry["outcomes"][Outcomes[outcome]] = summary.counts[stage][outcome];
                for (std::size_t field = 0; field < Evidence.size(); ++field)
                    entry[Evidence[field]] = summary.evidence[stage][field];
            }
            return output.dump();
        }
    }  // namespace

    /** @copydoc SummarizeSaveTelemetry */
    Result<std::pair<std::string, std::string>> SummarizeSaveTelemetry(const std::span<const std::filesystem::path> retainedLogs) {
        try {
            Summary summary;
            summary.truncated = retainedLogs.size() > MaximumSources;
            for (const auto &path : retainedLogs.first(std::min(retainedLogs.size(), MaximumSources))) {
                if (summary.Exhausted()) {
                    summary.truncated = true;
                    break;
                }
                Inspect(summary, path);
            }
            return Result<std::pair<std::string, std::string>>::Success({"save.summary", Serialize(summary)});
        } catch (const std::bad_alloc &) {
            return Result<std::pair<std::string, std::string>>::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }
}  // namespace Horo::Runtime
