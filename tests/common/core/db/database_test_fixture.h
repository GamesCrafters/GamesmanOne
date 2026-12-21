/**
 * @file database_test_fixture.h
 * @author OpenAI Codex
 * @brief Shared fixture for the implementation-independent Database tests.
 *
 * @details Used by tests/unit/core/db/database_test.cpp (single-threaded
 * tests) and tests/concurrency/core/db/database_test.cpp (tests that create
 * threads). Thread-only helpers live in the concurrency test file.
 *
 * @copyright GamesCrafters research and development group
 * SPDX-License-Identifier: GPL-3.0-or-later
 * (see root COPYING file or accompanying source file)
 */

#ifndef GAMESMANONE_TESTS_COMMON_CORE_DB_DATABASE_TEST_FIXTURE_H_
#define GAMESMANONE_TESTS_COMMON_CORE_DB_DATABASE_TEST_FIXTURE_H_

#include <gtest/gtest.h>
#include <sys/resource.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <ostream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "core/gamesman_memory_internal.h"

extern "C" {
#include "core/constants.h"
#include "core/db/arraydb/arraydb.h"
#include "core/db/naivedb/naivedb.h"
#include "core/types/database/database.h"
#include "core/types/gamesman_status.h"
}

namespace database_test {

inline constexpr char kChildRootVariable[] = "GAMESMAN_DATABASE_TEST_TEMP_ROOT";
inline constexpr int kSkippedChildExitCode = 77;
inline constexpr Tier kStoredTier = 11;
inline constexpr Tier kMissingTier = 29;
inline constexpr int kSegmentBufferBudget = 16;
inline constexpr int kSegmentSize = 17;
inline constexpr int64_t kImpracticalTierSize = int64_t{1} << 28;
inline constexpr size_t kCreateAllocationLimit = size_t{128} << 20;
inline constexpr size_t kLoadAllocationLimit = size_t{1} << 20;
inline constexpr Value kLegalValues[] = {kUndecided, kLose, kDraw, kTie, kWin};
inline constexpr int kRepresentativeRemotenesses[] = {0, 1, kRemotenessMax / 2,
                                                      kRemotenessMax};
inline constexpr int kBoundaryRemotenesses[] = {0, kRemotenessMax};

using CreateTierFunc = int (*)(Tier, int64_t);
using RecordCompare = int (*)(Value, int, Value, int);

struct DatabaseImplementation {
    const Database *database;
    const char *label;
};

inline void PrintTo(const DatabaseImplementation &implementation,
                    std::ostream *output) {
    *output << implementation.label;
}

struct ExpectedRecord {
    Value value;
    int remoteness;
};

inline void PrintTo(const ExpectedRecord &record, std::ostream *output) {
    *output << '(' << record.value << ", " << record.remoteness << ')';
}

// Supplies a valid callback without depending on a database's file layout.
inline int GetTestTierName(Tier tier, char name[kDbFileNameLengthMax + 1]) {
    const int length =
        std::snprintf(name, kDbFileNameLengthMax + 1, "tier_%" PRITier, tier);
    return length >= 0 && length <= kDbFileNameLengthMax ? kSuccess
                                                         : kRuntimeError;
}

inline std::vector<ExpectedRecord> AllRecords() {
    std::vector<ExpectedRecord> records;
    records.reserve(kNumValues * (kRemotenessMax + 1));
    for (Value value : kLegalValues) {
        for (int remoteness = 0; remoteness <= kRemotenessMax; ++remoteness) {
            records.push_back({value, remoteness});
        }
    }
    return records;
}

// A global-position oracle does not depend on segment or buffer assignment.
inline std::vector<ExpectedRecord> SegmentationWorkflowRecords(
    size_t size, unsigned variant = 0) {
    std::vector<ExpectedRecord> records;
    records.reserve(size);
    for (size_t i = 0; i < size; ++i) {
        const int remoteness = i == 0 ? 0
                               : i + 1 == size
                                   ? kRemotenessMax
                                   : static_cast<int>((i * 37 + variant * 101) %
                                                      (kRemotenessMax + 1));
        records.push_back(
            {kLegalValues[(i + variant) % kNumValues], remoteness});
    }
    return records;
}

inline std::vector<ExpectedRecord> UndecidedRecords(int first_count) {
    std::vector<ExpectedRecord> records;
    for (int count = first_count; count <= kRemotenessMax; ++count) {
        records.push_back({kUndecided, count});
    }
    return records;
}

inline std::vector<ExpectedRecord> DecidedRecords() {
    std::vector<ExpectedRecord> records;
    for (const auto &record : AllRecords()) {
        if (record.value != kUndecided) {
            records.push_back(record);
        }
    }
    return records;
}

// These callbacks define public orderings without accessing the database.
inline int ComparePairs(Value v1, int r1, Value v2, int r2) {
    if (v1 != v2) {
        return v1 < v2 ? -1 : 1;
    }
    return (r1 > r2) - (r1 < r2);
}

inline int CompareValuesOnly(Value v1, int, Value v2, int) {
    return (v1 > v2) - (v1 < v2);
}

inline int CompareRemotenessesOnly(Value, int r1, Value, int r2) {
    return (r1 > r2) - (r1 < r2);
}

inline int CompareReversedValues(Value v1, int r1, Value v2, int r2) {
    return v1 == v2 ? CompareRemotenessesOnly(v1, r1, v2, r2)
                    : (v1 < v2 ? 1 : -1);
}

inline int CompareSmallerRemotenessFirst(Value v1, int r1, Value v2, int r2) {
    return r1 == r2 ? CompareValuesOnly(v1, r1, v2, r2) : (r1 < r2 ? 1 : -1);
}

inline int CompareNonUnitSigns(Value v1, int r1, Value v2, int r2) {
    const int order = ComparePairs(v1, r1, v2, r2);
    return order == 0 ? 0 : (order < 0 ? -17 : 23);
}

inline int CompareExtremeSigns(Value v1, int r1, Value v2, int r2) {
    const int order = ComparePairs(v1, r1, v2, r2);
    return order == 0 ? 0 : (order < 0 ? INT_MIN : INT_MAX);
}

class ScopedEnvironmentVariable {
   public:
    ScopedEnvironmentVariable(const char *name, const std::string &value)
        : name_(name) {
        if (const char *previous = std::getenv(name_)) {
            previous_ = previous;
        }
        error_ = setenv(name_, value.c_str(), 1);
    }

    ~ScopedEnvironmentVariable() {
        if (error_ == 0) {
            const int result = previous_ ? setenv(name_, previous_->c_str(), 1)
                                         : unsetenv(name_);
            EXPECT_EQ(result, 0) << "Could not restore " << name_;
        }
    }

    int Error() const { return error_; }

   private:
    const char *name_;
    std::optional<std::string> previous_;
    int error_;
};

class DatabaseTest : public ::testing::TestWithParam<DatabaseImplementation> {
   protected:
    void SetUp() override {
        ASSERT_NE(GetParam().database, nullptr);
        std::error_code error;
        const char *parent_root = std::getenv(kChildRootVariable);
        const std::filesystem::path root =
            parent_root ? std::filesystem::path(parent_root)
                        : std::filesystem::temp_directory_path(error);
        ASSERT_FALSE(error) << error.message();

        const std::string pattern =
            (root / "gamesman-database-XXXXXX").string();
        std::vector<char> buffer(pattern.begin(), pattern.end());
        buffer.push_back('\0');
        char *directory = mkdtemp(buffer.data());
        ASSERT_NE(directory, nullptr) << std::strerror(errno);
        sandbox_ = directory;
    }

    void TearDown() override {
        if (!sandbox_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(sandbox_, error);
            EXPECT_FALSE(error) << error.message();
        }
    }

    const Database &Db() const { return *GetParam().database; }

    // Fresh processes also isolate implementations whose finalizers crash.
    // Re-execution avoids inheriting OpenMP runtime threads across fork.
    void RunIsolated(const std::function<void()> &body,
                     const char *skip_reason = "Runtime capability missing.") {
        ASSERT_NE(Db().Init, nullptr) << "Init is required.";
        ASSERT_NE(Db().Finalize, nullptr) << "Finalize is required.";
        // Keep re-executed children below a directory the parent can remove.
        const ScopedEnvironmentVariable root(kChildRootVariable, sandbox_);
        ASSERT_EQ(root.Error(), 0) << std::strerror(errno);
        GTEST_FLAG_SET(death_test_style, "threadsafe");

        bool skipped = false;
        const auto completed = [&skipped](int status) {
            skipped = ::testing::ExitedWithCode(kSkippedChildExitCode)(status);
            return skipped || ::testing::ExitedWithCode(EXIT_SUCCESS)(status);
        };
        ASSERT_EXIT(
            {
                const struct rlimit core_limit = {};
                if (setrlimit(RLIMIT_CORE, &core_limit) != 0) {
                    std::perror("setrlimit");
                    std::exit(EXIT_FAILURE);
                }
                body();
                const auto *result = ::testing::UnitTest::GetInstance()
                                         ->current_test_info()
                                         ->result();
                const int parts_before_cleanup = result->total_part_count();
                ReportFailures(0);
                CleanupDatabase();
                ReportFailures(parts_before_cleanup);
                std::exit(HasFailure()  ? EXIT_FAILURE
                          : IsSkipped() ? kSkippedChildExitCode
                                        : EXIT_SUCCESS);
            },
            completed, "");
        if (skipped) {
            GTEST_SKIP() << skip_reason;
        }
    }

    void ExpectAllocationFailure(size_t max_bytes,
                                 const std::function<int()> &allocate) {
        GamesmanSetAllocationLimitForTesting(max_bytes);
        const int result = allocate();
        const bool rejected = GamesmanResetAllocationLimitForTesting();
        StopAfterError();
        EXPECT_TRUE(rejected) << "No allocation exceeded the test limit.";
        EXPECT_EQ(result, kMallocFailureError);
    }

    void Initialize(GetTierNameFunc get_tier_name = nullptr) {
        ASSERT_NO_FATAL_FAILURE(InitializeAt(sandbox_, get_tier_name));
    }

    // Capture before RunIsolated so both children can use the parent's root.
    std::filesystem::path SandboxSharedByChildren() const {
        const char *parent_root = std::getenv(kChildRootVariable);
        return parent_root ? parent_root : sandbox_;
    }

    void InitializeAt(const std::filesystem::path &path,
                      GetTierNameFunc get_tier_name = nullptr) {
        initialization_path_ = path.string();
        initialization_tier_namer_ = get_tier_name;
        initialization_attempted_ = true;
        ASSERT_EQ(Db().Init("database_test", 0, initialization_path_.c_str(),
                            get_tier_name, nullptr),
                  kSuccess);
    }

    // Every additional session sandbox remains below the parent-owned root.
    void CreatePrivateSandbox(std::filesystem::path &path) {
        const std::string pattern =
            (std::filesystem::path(sandbox_) / "session-XXXXXX").string();
        std::vector<char> buffer(pattern.begin(), pattern.end());
        buffer.push_back('\0');
        char *directory = mkdtemp(buffer.data());
        ASSERT_NE(directory, nullptr) << std::strerror(errno);
        path = directory;
    }

    void ExpectSandboxPath() const {
        if (Db().GetPath == nullptr) {
            return;
        }
        const char *path = Db().GetPath();
        ASSERT_NE(path, nullptr);
        std::error_code error;
        const bool equivalent =
            std::filesystem::equivalent(path, initialization_path_, error);
        ASSERT_FALSE(error) << error.message();
        EXPECT_TRUE(equivalent)
            << "GetPath should identify the initialized sandbox directory.";
    }

    void ExpectFinalizedPath() const {
        if (Db().GetPath != nullptr) {
            EXPECT_EQ(Db().GetPath(), nullptr);
        }
    }

    void Finalize() {
        initialization_attempted_ = false;
        solving_tier_active_ = false;
        loaded_tiers_.clear();
        buffers_active_ = false;
        finalize_only_ = false;
        Db().Finalize();
    }

    void RestartDatabase() {
        const std::filesystem::path path = initialization_path_;
        const GetTierNameFunc get_tier_name = initialization_tier_namer_;
        Finalize();
        ASSERT_NO_FATAL_FAILURE(InitializeAt(path, get_tier_name));
    }

    // Expected errors also end normal use of the initialized database.
    void StopAfterError() { finalize_only_ = true; }

    const char *MissingCreationDependency() const {
        if (Db().CreateSolvingTier == nullptr &&
            Db().CreateConcurrentSolvingTier == nullptr) {
            return "No solving-tier creation method is supported.";
        }
        return nullptr;
    }

    const char *MissingRecordDependency() const {
        if (const char *missing = MissingCreationDependency()) {
            return missing;
        }
        if (Db().SetValueRemoteness == nullptr &&
            (Db().SetValue == nullptr || Db().SetRemoteness == nullptr)) {
            return "No complete value/remoteness writer is supported.";
        }
        return nullptr;
    }

    const char *MissingArchiveDependency() const {
        if (const char *missing = MissingRecordDependency()) {
            return missing;
        }
        return Db().FlushSolvingTier == nullptr
                   ? "FlushSolvingTier is not supported."
                   : nullptr;
    }

    const char *MissingCheckpointDependency() const {
        if (Db().CreateSolvingTier == nullptr) {
            return "Regular solving-tier creation is not supported.";
        }
        if (const char *missing = MissingRecordDependency()) {
            return missing;
        }
        return Db().CheckpointSave == nullptr
                   ? "CheckpointSave is not supported."
                   : nullptr;
    }

    void CreateTier(CreateTierFunc create, int64_t size) {
        ASSERT_NE(create, nullptr);
        ASSERT_EQ(create(kStoredTier, size), kSuccess);
        solving_tier_active_ = true;
    }

    void CreateTier(int64_t size) {
        const auto create = record_create_ ? record_create_
                            : Db().CreateSolvingTier
                                ? Db().CreateSolvingTier
                                : Db().CreateConcurrentSolvingTier;
        ASSERT_NO_FATAL_FAILURE(CreateTier(create, size));
    }

    // A mode-specific case reports independently from the other creation mode.
    void RunWithSolvingMode(CreateTierFunc create,
                            const std::function<void()> &body) {
        if (create == nullptr) {
            GTEST_SKIP() << "Requested solving-tier creation mode is not "
                            "supported.";
        }
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            record_create_ = create;
            ASSERT_NO_FATAL_FAILURE(Initialize());
            body();
        }));
    }

    // Each mode gets an independent initialized lifetime, without workers.
    void RunWithSolvingModes(const std::function<void()> &body) {
        const struct {
            CreateTierFunc create;
            const char *name;
        } modes[] = {{Db().CreateSolvingTier, "ordinary"},
                     {Db().CreateConcurrentSolvingTier, "concurrent"}};
        for (const auto &mode : modes) {
            if (mode.create == nullptr) {
                continue;
            }
            SCOPED_TRACE(mode.name);
            ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
                record_create_ = mode.create;
                ASSERT_NO_FATAL_FAILURE(Initialize());
                body();
            }));
        }
    }

    void WriteRecord(Position position, const ExpectedRecord &record) {
        if (Db().SetValueRemoteness != nullptr) {
            ASSERT_EQ(Db().SetValueRemoteness(position, record.value,
                                              record.remoteness),
                      kSuccess);
        } else {
            ASSERT_NE(Db().SetValue, nullptr);
            ASSERT_NE(Db().SetRemoteness, nullptr);
            ASSERT_EQ(Db().SetValue(position, record.value), kSuccess);
            ASSERT_EQ(Db().SetRemoteness(position, record.remoteness),
                      kSuccess);
        }
    }

    void CreateAndPopulate(Tier tier,
                           const std::vector<ExpectedRecord> &records,
                           CreateTierFunc create = nullptr) {
        if (create == nullptr) {
            create = record_create_ ? record_create_
                     : Db().CreateSolvingTier
                         ? Db().CreateSolvingTier
                         : Db().CreateConcurrentSolvingTier;
        }
        ASSERT_NE(create, nullptr);
        ASSERT_EQ(create(tier, static_cast<int64_t>(records.size())), kSuccess);
        solving_tier_active_ = true;
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            const Position position = static_cast<Position>(i);
            ASSERT_NO_FATAL_FAILURE(WriteRecord(position, records[i]));
        }
    }

    void AssertRecord(Position position, const ExpectedRecord &expected) {
        SCOPED_TRACE(position);
        ASSERT_EQ(Db().GetValue(position), expected.value);
        ASSERT_EQ(Db().GetRemoteness(position), expected.remoteness);
    }

    void AssertRecords(const std::vector<ExpectedRecord> &expected) {
        for (size_t i = 0; i < expected.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(
                AssertRecord(static_cast<Position>(i), expected[i]));
        }
    }

    void AssertNeighborhood(const std::vector<ExpectedRecord> &expected,
                            size_t position) {
        const size_t first = position == 0 ? 0 : position - 1;
        const size_t last =
            position + 1 < expected.size() ? position + 1 : position;
        for (size_t i = first; i <= last; ++i) {
            ASSERT_NO_FATAL_FAILURE(
                AssertRecord(static_cast<Position>(i), expected[i]));
        }
    }

    void ReadSolvingRecords(std::vector<ExpectedRecord> &records) {
        ASSERT_NE(Db().GetValue, nullptr);
        ASSERT_NE(Db().GetRemoteness, nullptr);
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            records[i].value = Db().GetValue(static_cast<Position>(i));
            ASSERT_NE(records[i].value, kErrorValue);
            records[i].remoteness =
                Db().GetRemoteness(static_cast<Position>(i));
            ASSERT_NE(records[i].remoteness, kErrorRemoteness);
        }
    }

    // Explicit expected results keep the oracle separate from DB storage.
    void CheckMaximize(const ExpectedRecord &old,
                       const ExpectedRecord &candidate, RecordCompare compare,
                       bool should_replace, Position position = 1) {
        SCOPED_TRACE(::testing::Message()
                     << "Old (" << old.value << ", " << old.remoteness
                     << "), candidate (" << candidate.value << ", "
                     << candidate.remoteness << ")");
        SCOPED_TRACE(position);
        std::vector<ExpectedRecord> expected = {
            {kDraw, 23}, {kUndecided, 47}, {kLose, 71}};
        expected[position] = old;
        for (size_t i = 0; i < expected.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(
                WriteRecord(static_cast<Position>(i), expected[i]));
        }
        ASSERT_EQ(Db().MaximizeValueRemoteness(position, candidate.value,
                                               candidate.remoteness, compare),
                  should_replace);
        if (should_replace) {
            expected[position] = candidate;
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
    }

    void CheckCounters(int (*operation)(Position),
                       const std::vector<ExpectedRecord> &before,
                       const std::vector<int> &results,
                       const std::vector<ExpectedRecord> &after) {
        ASSERT_EQ(before.size(), results.size());
        ASSERT_EQ(before.size(), after.size());
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, before));
        auto expected = before;
        for (size_t i = 0; i < before.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(operation(static_cast<Position>(i)), results[i]);
            expected[i] = after[i];
            ASSERT_NO_FATAL_FAILURE(AssertNeighborhood(expected, i));
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(after));
    }

    void ReleaseSolvingTier() {
        if (Db().FreeSolvingTier != nullptr) {
            const int error = Db().FreeSolvingTier();
            cleanup_failed_ = error != kSuccess;
            ASSERT_EQ(error, kSuccess);
            solving_tier_active_ = false;
        } else {
            // Mandatory lifecycle methods can release optional solving state.
            ASSERT_NO_FATAL_FAILURE(RestartDatabase());
        }
    }

    void SaveTier(Tier tier, const std::vector<ExpectedRecord> &records) {
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(tier, records));
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
    }

    // A zero capacity is valid; skip before any buffer context is created.
    void RunWithSegmentationCapacity(int minimum,
                                     const std::function<void(int)> &body) {
        ASSERT_NE(Db().segmentation.MaxNumBuffers, nullptr);
        ASSERT_GT(minimum, 0);
        ASSERT_NO_FATAL_FAILURE(RunIsolated(
            [&] {
                ASSERT_NO_FATAL_FAILURE(Initialize());
                const int maximum = Db().segmentation.MaxNumBuffers();
                ASSERT_GE(maximum, 0);
                if (maximum < minimum) {
                    GTEST_SKIP() << "Requires at least " << minimum
                                 << " segment buffers; maximum is " << maximum;
                }
                body(maximum);
            },
            "Fewer segment buffers than this workflow requires."));
    }

    void CreateSegmentBuffers(int count, int64_t size) {
        ASSERT_NE(Db().segmentation.CreateBuffers, nullptr);
        ASSERT_EQ(Db().segmentation.CreateBuffers(kStoredTier, count, size),
                  kSuccess);
        buffers_active_ = true;
    }

    void ReleaseSegmentBuffers() {
        if (Db().segmentation.FreeBuffers != nullptr) {
            const int error = Db().segmentation.FreeBuffers();
            cleanup_failed_ = error != kSuccess;
            ASSERT_EQ(error, kSuccess);
            buffers_active_ = false;
        } else {
            ASSERT_NO_FATAL_FAILURE(RestartDatabase());
        }
    }

    void WriteSegmentBuffer(int buffer,
                            const std::vector<ExpectedRecord> &records) {
        ASSERT_NE(Db().segmentation.SetValueRemoteness, nullptr);
        SCOPED_TRACE(buffer);
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            Db().segmentation.SetValueRemoteness(
                buffer, static_cast<int64_t>(i), records[i].value,
                records[i].remoteness);
        }
    }

    void AssertSegmentBuffer(int buffer,
                             const std::vector<ExpectedRecord> &records) {
        ASSERT_NE(Db().segmentation.GetValue, nullptr);
        ASSERT_NE(Db().segmentation.GetRemoteness, nullptr);
        SCOPED_TRACE(buffer);
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(
                Db().segmentation.GetValue(buffer, static_cast<int64_t>(i)),
                records[i].value);
            ASSERT_EQ(Db().segmentation.GetRemoteness(buffer,
                                                      static_cast<int64_t>(i)),
                      records[i].remoteness);
        }
    }

    void SaveCheckpoint(Tier tier, const std::vector<ExpectedRecord> &records,
                        const std::vector<unsigned char> &status) {
        ASSERT_NE(Db().CreateSolvingTier, nullptr);
        ASSERT_NE(Db().CheckpointSave, nullptr);
        ASSERT_FALSE(status.empty());
        ASSERT_NO_FATAL_FAILURE(
            CreateAndPopulate(tier, records, Db().CreateSolvingTier));
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
    }

    void LoadCheckpoint(Tier tier, int64_t size,
                        std::vector<unsigned char> &status) {
        ASSERT_NE(Db().CheckpointLoad, nullptr);
        ASSERT_FALSE(status.empty());
        ASSERT_EQ(Db().CheckpointLoad(tier, size, status.data(), status.size()),
                  kSuccess);
        solving_tier_active_ = true;
    }

    void LoadResidentTier(Tier tier, int64_t size) {
        ASSERT_NE(Db().LoadTier, nullptr);
        ASSERT_EQ(Db().LoadTier(tier, size), kSuccess);
        loaded_tiers_.push_back(tier);
    }

    void UnloadResidentTier(Tier tier) {
        ASSERT_NE(Db().UnloadTier, nullptr);
        const int error = Db().UnloadTier(tier);
        cleanup_failed_ = error != kSuccess;
        ASSERT_EQ(error, kSuccess);
        const auto found =
            std::find(loaded_tiers_.begin(), loaded_tiers_.end(), tier);
        ASSERT_NE(found, loaded_tiers_.end());
        loaded_tiers_.erase(found);
    }

    void AssertLoadedRecords(Tier tier,
                             const std::vector<ExpectedRecord> &records) {
        ASSERT_NE(Db().GetValueFromLoaded, nullptr);
        ASSERT_NE(Db().GetRemotenessFromLoaded, nullptr);
        SCOPED_TRACE(tier);
        for (size_t i = 0; i < records.size(); ++i) {
            const Position position = static_cast<Position>(i);
            SCOPED_TRACE(position);
            ASSERT_EQ(Db().GetValueFromLoaded(tier, position),
                      records[i].value);
            ASSERT_EQ(Db().GetRemotenessFromLoaded(tier, position),
                      records[i].remoteness);
        }
    }

    // Observe each supported loaded field; Finalize can release a tier when
    // UnloadTier is absent. Callers use this at the end of their session.
    void VerifySupportedLoadedArchive(
        Tier tier, const std::vector<ExpectedRecord> &records) {
        if (Db().LoadTier == nullptr ||
            (Db().GetValueFromLoaded == nullptr &&
             Db().GetRemotenessFromLoaded == nullptr)) {
            return;
        }
        ASSERT_NO_FATAL_FAILURE(
            LoadResidentTier(tier, static_cast<int64_t>(records.size())));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(tier));
        }
        for (size_t i = 0; i < records.size(); ++i) {
            const Position position = static_cast<Position>(i);
            SCOPED_TRACE(position);
            if (Db().GetValueFromLoaded != nullptr) {
                ASSERT_EQ(Db().GetValueFromLoaded(tier, position),
                          records[i].value);
            }
            if (Db().GetRemotenessFromLoaded != nullptr) {
                ASSERT_EQ(Db().GetRemotenessFromLoaded(tier, position),
                          records[i].remoteness);
            }
        }
        if (Db().UnloadTier != nullptr) {
            ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(tier));
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_FALSE(Db().IsTierLoaded(tier));
            }
        }
    }

    DbProbe *Probe(size_t index = 0) { return &probes_[index]; }

    void InitializeProbe(size_t index = 0) {
        ASSERT_LT(index, probes_.size());
        ASSERT_NE(Db().ProbeInit, nullptr);
        ASSERT_FALSE(probe_initialized_[index]);
        const int error = Db().ProbeInit(Probe(index));
        // A failed initialization leaves probe ownership unspecified.
        // End the isolated process rather than retrying cleanup or finalizing
        // with a potentially live probe.
        cleanup_failed_ = error != kSuccess;
        ASSERT_EQ(error, kSuccess);
        probe_initialized_[index] = true;
    }

    void DestroyProbe(size_t index = 0) {
        ASSERT_LT(index, probes_.size());
        ASSERT_NE(Db().ProbeDestroy, nullptr);
        const int error = Db().ProbeDestroy(Probe(index));
        cleanup_failed_ = error != kSuccess;
        ASSERT_EQ(error, kSuccess);
        probe_initialized_[index] = false;
    }

    // One available reader suffices to observe a probe lifecycle operation.
    void AssertProbeRecord(TierPosition position,
                           const ExpectedRecord &expected) {
        if (Db().ProbeValue != nullptr) {
            ASSERT_EQ(Db().ProbeValue(Probe(), position), expected.value);
        } else {
            ASSERT_NE(Db().ProbeRemoteness, nullptr);
            ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                      expected.remoteness);
        }
    }

    void VerifyArchive(Tier tier, const std::vector<ExpectedRecord> &records) {
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            const TierPosition position = {tier, static_cast<Position>(i)};
            ASSERT_EQ(Db().ProbeValue(Probe(), position), records[i].value);
            ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                      records[i].remoteness);
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }

   private:
    void ReportFailures(int first_part) const {
        const auto *result =
            ::testing::UnitTest::GetInstance()->current_test_info()->result();
        for (int i = first_part; i < result->total_part_count(); ++i) {
            const auto &part = result->GetTestPartResult(i);
            if (part.failed()) {
                std::fprintf(stderr, "%s:%d: %s\n",
                             part.file_name() ? part.file_name() : "<test>",
                             part.line_number(), part.message());
            }
        }
    }

    void CleanupDatabase() {
        if (cleanup_failed_) {
            return;
        }
        for (size_t i = 0; i < probes_.size(); ++i) {
            if (!probe_initialized_[i]) {
                continue;
            }
            const int error = Db().ProbeDestroy(Probe(i));
            EXPECT_EQ(error, kSuccess);
            if (error != kSuccess) {
                return;
            }
            probe_initialized_[i] = false;
        }
        if (HasFailure() || finalize_only_) {
            // After an operation fails, only documented cleanup is permitted.
            if (initialization_attempted_) {
                Finalize();
            }
            return;
        }
        if (solving_tier_active_ && Db().FreeSolvingTier != nullptr) {
            const int error = Db().FreeSolvingTier();
            EXPECT_EQ(error, kSuccess);
            if (error != kSuccess) {
                return;
            }
            solving_tier_active_ = false;
        }
        while (!loaded_tiers_.empty() && Db().UnloadTier != nullptr) {
            const int error = Db().UnloadTier(loaded_tiers_.back());
            EXPECT_EQ(error, kSuccess);
            if (error != kSuccess) {
                return;
            }
            loaded_tiers_.pop_back();
        }
        if (buffers_active_ && Db().segmentation.FreeBuffers != nullptr) {
            const int error = Db().segmentation.FreeBuffers();
            EXPECT_EQ(error, kSuccess);
            if (error != kSuccess) {
                return;
            }
            buffers_active_ = false;
        }
        if (initialization_attempted_) {
            Finalize();
        }
    }

   protected:
    bool solving_tier_active_ = false;
    bool buffers_active_ = false;

   private:
    std::string sandbox_;
    std::string initialization_path_;
    GetTierNameFunc initialization_tier_namer_ = nullptr;
    bool initialization_attempted_ = false;
    // Stable storage remains alive if a fatal read assertion exits its caller.
    std::array<DbProbe, 3> probes_ = {};
    std::array<bool, 3> probe_initialized_ = {};
    bool cleanup_failed_ = false;
    bool finalize_only_ = false;
    std::vector<Tier> loaded_tiers_;
    CreateTierFunc record_create_ = nullptr;
};

#define REQUIRE_DATABASE_MEMBER(member)                      \
    do {                                                     \
        if (Db().member == nullptr) {                        \
            GTEST_SKIP() << #member << " is not supported."; \
        }                                                    \
    } while (false)

#define REQUIRE_DATABASE_ARCHIVE()                              \
    do {                                                        \
        if (const char *missing = MissingArchiveDependency()) { \
            GTEST_SKIP() << missing;                            \
        }                                                       \
    } while (false)

#define REQUIRE_DATABASE_RECORDS()                             \
    do {                                                       \
        if (const char *missing = MissingRecordDependency()) { \
            GTEST_SKIP() << missing;                           \
        }                                                      \
    } while (false)

#define REQUIRE_DATABASE_RECORD_READERS()       \
    do {                                        \
        REQUIRE_DATABASE_MEMBER(GetValue);      \
        REQUIRE_DATABASE_MEMBER(GetRemoteness); \
    } while (false)

#define REQUIRE_DATABASE_CREATION()                              \
    do {                                                         \
        if (const char *missing = MissingCreationDependency()) { \
            GTEST_SKIP() << missing;                             \
        }                                                        \
    } while (false)

#define REQUIRE_DATABASE_CHECKPOINT()                              \
    do {                                                           \
        if (const char *missing = MissingCheckpointDependency()) { \
            GTEST_SKIP() << missing;                               \
        }                                                          \
    } while (false)

#define REQUIRE_DATABASE_PROBE_READER()                                      \
    do {                                                                     \
        if (Db().ProbeValue == nullptr && Db().ProbeRemoteness == nullptr) { \
            GTEST_SKIP() << "No probe record reader is supported.";          \
        }                                                                    \
    } while (false)

// Distinct logical patterns expose both buffer aliasing and offset mistakes.
inline std::vector<ExpectedRecord> SegmentStorageRecords(int variant) {
    std::vector<ExpectedRecord> records;
    records.reserve(static_cast<size_t>(kSegmentSize));
    for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
        const int index = static_cast<int>(offset);
        const int remoteness =
            offset == 0 ? 0
            : offset + 1 == kSegmentSize
                ? kRemotenessMax
                : (37 * index + 83 * variant) % (kRemotenessMax + 1);
        records.push_back(
            {kLegalValues[(index + variant) % kNumValues], remoteness});
    }
    return records;
}

// Register further implementations here; assertions use only Database members.
inline const auto kDatabaseImplementations =
    ::testing::Values(DatabaseImplementation{&kArrayDb, "ArrayDb"},
                      DatabaseImplementation{&kNaiveDb, "NaiveDb"});

inline std::string DatabaseImplementationName(
    const ::testing::TestParamInfo<DatabaseImplementation> &info) {
    return info.param.label;
}

}  // namespace database_test

#endif  // GAMESMANONE_TESTS_COMMON_CORE_DB_DATABASE_TEST_FIXTURE_H_
