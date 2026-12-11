/**
 * @file database_test.cpp
 * @author OpenAI Codex
 * @brief Implementation-independent Database tests: lifecycle, tier creation,
 * and record operations.
 *
 * @details Single-threaded tests. The tests are split across
 * database_*_test.cpp files so they compile in parallel; all of them
 * use the fixture in tests/common/core/db/database_test_fixture.h and
 * are instantiated once, in database_test.cpp. Tests that create
 * threads live in tests/concurrency/core/db/database_test.cpp.
 *
 * @copyright GamesCrafters research and development group
 * SPDX-License-Identifier: GPL-3.0-or-later
 * (see root COPYING file or accompanying source file)
 */

#include <gtest/gtest.h>

#include "common/core/db/database_test_fixture.h"

namespace {

using namespace database_test;

// Verifies bounded termination, nonempty content, and whitespace exclusion.
TEST_P(DatabaseTest, UnitDescriptorHasValidInternalName) {
    const char *end = static_cast<const char *>(
        std::memchr(Db().name, '\0', sizeof(Db().name)));
    ASSERT_NE(end, nullptr) << "Internal name must be NUL-terminated.";
    EXPECT_GT(end - Db().name, 0);
    EXPECT_LE(end - Db().name, kDbNameLengthMax);
    for (const char *character = Db().name; character != end; ++character) {
        EXPECT_FALSE(std::isspace(static_cast<unsigned char>(*character)))
            << "Whitespace at index " << character - Db().name;
    }
}

// Verifies the formal name is terminated and nonempty; spaces are allowed.
TEST_P(DatabaseTest, UnitDescriptorHasValidFormalName) {
    const char *end = static_cast<const char *>(
        std::memchr(Db().formal_name, '\0', sizeof(Db().formal_name)));
    ASSERT_NE(end, nullptr) << "Formal name must be NUL-terminated.";
    EXPECT_GT(end - Db().formal_name, 0);
    EXPECT_LE(end - Db().formal_name, kDbFormalNameLengthMax);
}

// Requires only the two mandatory lifecycle function pointers.
TEST_P(DatabaseTest, UnitDescriptorProvidesRequiredLifecycleMembers) {
    EXPECT_NE(Db().Init, nullptr);
    EXPECT_NE(Db().Finalize, nullptr);
}

// Initializes with a valid tier namer and the default auxiliary settings.
TEST_P(DatabaseTest, UnitInitSucceedsWithTierNamer) {
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize(GetTestTierName));
        ExpectSandboxPath();
    }));
}

// Accepts a null tier namer to select the implementation's fallback.
TEST_P(DatabaseTest, UnitInitAcceptsNullTierNamer) {
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ExpectSandboxPath();
    }));
}

// Queries an actually uninitialized database in a fresh process.
TEST_P(DatabaseTest, UnitGetPathBeforeInitialization) {
    REQUIRE_DATABASE_MEMBER(GetPath);
    ASSERT_NO_FATAL_FAILURE(
        RunIsolated([&] { EXPECT_EQ(Db().GetPath(), nullptr); }));
}

// Checks directory identity without requiring a particular path spelling.
TEST_P(DatabaseTest, UnitGetPathAfterInitialization) {
    REQUIRE_DATABASE_MEMBER(GetPath);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ExpectSandboxPath();
    }));
}

// Finalization makes the path unavailable without dereferencing old pointers.
TEST_P(DatabaseTest, UnitGetPathAfterFinalization) {
    REQUIRE_DATABASE_MEMBER(GetPath);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        Finalize();
        ExpectFinalizedPath();
    }));
}

// Finalization owns an ordinary solving tier without a preceding free call.
TEST_P(DatabaseTest, UnitFinalizeWithOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().CreateSolvingTier(kStoredTier, 17), kSuccess);
        solving_tier_active_ = true;
        Finalize();
        ExpectFinalizedPath();
    }));
}

// Finalization also owns concurrent solving-tier allocations.
TEST_P(DatabaseTest, UnitFinalizeWithConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().CreateConcurrentSolvingTier(kStoredTier, 17), kSuccess);
        solving_tier_active_ = true;
        Finalize();
        ExpectFinalizedPath();
    }));
}

// A loaded tier remains owned by Finalize rather than an explicit unload.
TEST_P(DatabaseTest, UnitFinalizeWithLoadedTier) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(kStoredTier, 1));
        Finalize();
        ExpectFinalizedPath();
    }));
}

// Finalization releases active segment buffers without calling FreeBuffers.
TEST_P(DatabaseTest, UnitFinalizeWithOwnedBuffers) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_EQ(Db().segmentation.CreateBuffers(kStoredTier, 1, 17),
                      kSuccess);
            buffers_active_ = true;
            Finalize();
            ExpectFinalizedPath();
        },
        "No positive segment-buffer capacity."));
}

// Every legal value/remoteness pair survives flushing and memory release.
TEST_P(DatabaseTest, UnitFlushSolvingTierWritesCurrentContents) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// A fresh tier with no saved data reports missing.
TEST_P(DatabaseTest, UnitTierStatusReportsMissing) {
    REQUIRE_DATABASE_MEMBER(TierStatus);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        EXPECT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusMissing);
    }));
}

// A successfully generated normal archive reports solved.
TEST_P(DatabaseTest, UnitTierStatusReportsSolved) {
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_ARCHIVE();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        EXPECT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
    }));
}

// Status queries distinguish stored and missing tiers in either query order.
TEST_P(DatabaseTest, UnitTierStatusSelectsRequestedTier) {
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_ARCHIVE();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusMissing);
        EXPECT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
    }));
}

// A fresh game has not yet been declared solved.
TEST_P(DatabaseTest, UnitGameStatusReportsIncomplete) {
    REQUIRE_DATABASE_MEMBER(GameStatus);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        EXPECT_EQ(Db().GameStatus(), kDbGameStatusIncomplete);
    }));
}

// GameStatus recognizes a solved declaration used only as checked setup.
TEST_P(DatabaseTest, UnitGameStatusReportsSolved) {
    REQUIRE_DATABASE_MEMBER(GameStatus);
    REQUIRE_DATABASE_MEMBER(SetGameSolved);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().SetGameSolved(), kSuccess);
        EXPECT_EQ(Db().GameStatus(), kDbGameStatusSolved);
    }));
}

// Declaring completion changes the public game status to solved.
TEST_P(DatabaseTest, UnitSetGameSolvedRecordsDeclaration) {
    REQUIRE_DATABASE_MEMBER(SetGameSolved);
    REQUIRE_DATABASE_MEMBER(GameStatus);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().SetGameSolved(), kSuccess);
        EXPECT_EQ(Db().GameStatus(), kDbGameStatusSolved);
    }));
}

// Finalization before any initialization is a successful no-op.
TEST_P(DatabaseTest, UnitFinalizeBeforeInitialization) {
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        Finalize();
        ExpectFinalizedPath();
    }));
}

// Repeated successful finalization leaves the database uninitialized.
TEST_P(DatabaseTest, UnitFinalizeRepeated) {
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        Finalize();
        Finalize();
        ExpectFinalizedPath();
    }));
}

// Repeated flushes preserve logical contents across the entire legal domain.
TEST_P(DatabaseTest, UnitFlushSolvingTierRepeated) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// Repeated solved declarations succeed without requiring a status observer.
TEST_P(DatabaseTest, UnitSetGameSolvedRepeated) {
    REQUIRE_DATABASE_MEMBER(SetGameSolved);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().SetGameSolved(), kSuccess);
        ASSERT_EQ(Db().SetGameSolved(), kSuccess);
        if (Db().GameStatus != nullptr) {
            EXPECT_EQ(Db().GameStatus(), kDbGameStatusSolved);
        }
    }));
}

// Ordinary creation supports small single, even, and non-power-of-two tiers.
TEST_P(DatabaseTest, UnitCreateSolvingTierSupportedSizes) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    for (const int64_t size : {int64_t{1}, int64_t{2}, int64_t{17}}) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, size));
            if (Db().IsTierLoaded != nullptr) {
                EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
            }
        }));
    }
}

// Concurrent creation exposes the same supported size partitions.
TEST_P(DatabaseTest, UnitCreateConcurrentSolvingTierSupportedSizes) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    for (const int64_t size : {int64_t{1}, int64_t{2}, int64_t{17}}) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(
                CreateTier(Db().CreateConcurrentSolvingTier, size));
            if (Db().IsTierLoaded != nullptr) {
                EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
            }
        }));
    }
}

// All requested ordinary records are distinct and accessible after seeding.
TEST_P(DatabaseTest, UnitCreateSolvingTierProvidesRequestedExtent) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(GetValue);
    REQUIRE_DATABASE_MEMBER(GetRemoteness);
    if (const char *missing = MissingRecordDependency()) {
        GTEST_SKIP() << missing;
    }
    for (const int64_t size : {int64_t{1}, int64_t{2}, int64_t{17}}) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, size));
            const Value values[] = {kWin, kLose, kDraw, kTie, kUndecided};
            std::vector<ExpectedRecord> records;
            for (Position position = 0; position < size; ++position) {
                const ExpectedRecord record = {
                    values[position % kNumValues],
                    static_cast<int>((position * 11 + 3) %
                                     (kRemotenessMax + 1))};
                records.push_back(record);
                ASSERT_NO_FATAL_FAILURE(WriteRecord(position, record));
            }
            ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
        }));
    }
}

// Concurrent storage also provides every requested record without aliasing.
TEST_P(DatabaseTest, UnitCreateConcurrentSolvingTierProvidesRequestedExtent) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(GetValue);
    REQUIRE_DATABASE_MEMBER(GetRemoteness);
    if (const char *missing = MissingRecordDependency()) {
        GTEST_SKIP() << missing;
    }
    for (const int64_t size : {int64_t{1}, int64_t{2}, int64_t{17}}) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(
                CreateTier(Db().CreateConcurrentSolvingTier, size));
            const Value values[] = {kWin, kLose, kDraw, kTie, kUndecided};
            std::vector<ExpectedRecord> records;
            for (Position position = 0; position < size; ++position) {
                const ExpectedRecord record = {
                    values[position % kNumValues],
                    static_cast<int>((position * 11 + 3) %
                                     (kRemotenessMax + 1))};
                records.push_back(record);
                ASSERT_NO_FATAL_FAILURE(WriteRecord(position, record));
            }
            ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
        }));
    }
}

// Empty ordinary tiers can be created and freed without accessing a record.
TEST_P(DatabaseTest, UnitCreateSolvingTierZeroSize) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 0));
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Empty concurrent tiers have the same creation and release contract.
TEST_P(DatabaseTest, UnitCreateConcurrentSolvingTierZeroSize) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 0));
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// A negative ordinary size has its documented checked error.
TEST_P(DatabaseTest, UnitCreateSolvingTierNegativeSize) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().CreateSolvingTier(kStoredTier, -1),
                  kIllegalArgumentError);
    }));
}

// The signed minimum is a separate checked case and isolated lifetime.
TEST_P(DatabaseTest, UnitCreateSolvingTierMinimumSize) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().CreateSolvingTier(kStoredTier, INT64_MIN),
                  kIllegalArgumentError);
    }));
}

// Negative concurrent sizes return the same explicit argument error.
TEST_P(DatabaseTest, UnitCreateConcurrentSolvingTierNegativeSize) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().CreateConcurrentSolvingTier(kStoredTier, -1),
                  kIllegalArgumentError);
    }));
}

// Concurrent signed-minimum rejection is independent of the minus-one case.
TEST_P(DatabaseTest, UnitCreateConcurrentSolvingTierMinimumSize) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().CreateConcurrentSolvingTier(kStoredTier, INT64_MIN),
                  kIllegalArgumentError);
    }));
}

// A valid but impractically large ordinary tier exhausts the allocation budget.
TEST_P(DatabaseTest, UnitCreateSolvingTierAllocationFailure) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ExpectAllocationFailure(kCreateAllocationLimit, [&] {
            return Db().CreateSolvingTier(kStoredTier, kImpracticalTierSize);
        });
    }));
}

// Concurrent creation reports allocation failure under the same budget.
TEST_P(DatabaseTest, UnitCreateConcurrentSolvingTierAllocationFailure) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ExpectAllocationFailure(kCreateAllocationLimit, [&] {
            return Db().CreateConcurrentSolvingTier(kStoredTier,
                                                    kImpracticalTierSize);
        });
    }));
}

// Freeing with no active tier succeeds without requiring any creation API.
TEST_P(DatabaseTest, UnitFreeSolvingTierWithoutTier) {
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Explicit release removes an ordinary tier's in-memory residency.
TEST_P(DatabaseTest, UnitFreeSolvingTierOrdinaryTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Explicit release also removes a concurrently created tier's residency.
TEST_P(DatabaseTest, UnitFreeSolvingTierConcurrentTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 17));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Releasing an already freed ordinary tier remains a successful no-op.
TEST_P(DatabaseTest, UnitFreeSolvingTierRepeatedOrdinaryTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Repeated release is also guaranteed after concurrent creation.
TEST_P(DatabaseTest, UnitFreeSolvingTierRepeatedConcurrentTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 17));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Setting any legal value preserves every legal remoteness.
TEST_P(DatabaseTest, UnitSetValueEveryLegalValue) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValue);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto desired = AllRecords();
        auto expected = desired;
        for (auto &record : expected) {
            record.value = record.value == kWin ? kLose : kWin;
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (size_t i = 0; i < desired.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(Db().SetValue(static_cast<Position>(i), desired[i].value),
                      kSuccess);
            expected[i] = desired[i];
            ASSERT_NO_FATAL_FAILURE(AssertNeighborhood(expected, i));
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(desired));
    }));
}

// Includes all 25 old/new transitions, unchanged values, and remoteness edges.
TEST_P(DatabaseTest, UnitSetValueEveryValueTransition) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValue);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        std::vector<ExpectedRecord> before;
        std::vector<ExpectedRecord> after;
        for (Value old : kLegalValues) {
            for (Value next : kLegalValues) {
                for (int remoteness : kRepresentativeRemotenesses) {
                    before.push_back({old, remoteness});
                    after.push_back({next, remoteness});
                }
            }
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, before));
        auto expected = before;
        for (size_t i = 0; i < after.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(Db().SetValue(static_cast<Position>(i), after[i].value),
                      kSuccess);
            expected[i] = after[i];
            ASSERT_NO_FATAL_FAILURE(AssertNeighborhood(expected, i));
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(after));
    }));
}

// Every remoteness can replace a different one while preserving each value.
TEST_P(DatabaseTest, UnitSetRemotenessEveryLegalRemoteness) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto desired = AllRecords();
        auto expected = desired;
        for (auto &record : expected) {
            record.remoteness = (record.remoteness + 1) % (kRemotenessMax + 1);
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (size_t i = 0; i < desired.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(Db().SetRemoteness(static_cast<Position>(i),
                                         desired[i].remoteness),
                      kSuccess);
            expected[i] = desired[i];
            ASSERT_NO_FATAL_FAILURE(AssertNeighborhood(expected, i));
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(desired));
    }));
}

// Replacements and repeated writes preserve neighbors at all address edges.
TEST_P(DatabaseTest, UnitSetRemotenessRepeatedAndReplacementWrites) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        std::vector<ExpectedRecord> expected(17, {kDraw, 19});
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (Position position : {0, 8, 16}) {
            SCOPED_TRACE(position);
            for (Value value : kLegalValues) {
                for (int old : kRepresentativeRemotenesses) {
                    for (int next : kRepresentativeRemotenesses) {
                        expected[position] = {value, old};
                        ASSERT_NO_FATAL_FAILURE(
                            WriteRecord(position, expected[position]));
                        ASSERT_EQ(Db().SetRemoteness(position, next), kSuccess);
                        expected[position].remoteness = next;
                        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                        ASSERT_EQ(Db().SetRemoteness(position, next), kSuccess);
                        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                    }
                }
            }
        }
    }));
}

// Combined writes replace both fields across the complete supported domain.
TEST_P(DatabaseTest, UnitSetValueRemotenessEveryLegalPair) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto desired = AllRecords();
        auto expected = desired;
        for (auto &record : expected) {
            record.value = record.value == kWin ? kLose : kWin;
            record.remoteness = (record.remoteness + 1) % (kRemotenessMax + 1);
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (size_t i = 0; i < desired.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(Db().SetValueRemoteness(static_cast<Position>(i),
                                              desired[i].value,
                                              desired[i].remoteness),
                      kSuccess);
            expected[i] = desired[i];
            ASSERT_NO_FATAL_FAILURE(AssertNeighborhood(expected, i));
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(desired));
    }));
}

// Writing each identical pair twice remains successful and changes no records.
TEST_P(DatabaseTest, UnitSetValueRemotenessRepeatedPair) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            for (int repetition = 0; repetition < 2; ++repetition) {
                ASSERT_EQ(Db().SetValueRemoteness(static_cast<Position>(i),
                                                  records[i].value,
                                                  records[i].remoteness),
                          kSuccess);
                ASSERT_NO_FATAL_FAILURE(AssertNeighborhood(records, i));
            }
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
    }));
}

// Repeated reads return every legal value; the other getter is optional.
TEST_P(DatabaseTest, UnitGetValueEveryLegalResult) {
    REQUIRE_DATABASE_CREATION();
    REQUIRE_DATABASE_MEMBER(GetValue);
    if (Db().SetValueRemoteness == nullptr && Db().SetValue == nullptr) {
        GTEST_SKIP() << "No value writer is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = AllRecords();
        const bool complete_pairs = MissingRecordDependency() == nullptr;
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(static_cast<int64_t>(records.size())));
        for (size_t i = 0; i < records.size(); ++i) {
            const Position position = static_cast<Position>(i);
            if (complete_pairs) {
                ASSERT_NO_FATAL_FAILURE(WriteRecord(position, records[i]));
            } else {
                ASSERT_EQ(Db().SetValue(position, records[i].value), kSuccess);
            }
        }
        for (int pass = 0; pass < 2; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(i);
                const Position position = static_cast<Position>(i);
                ASSERT_EQ(Db().GetValue(position), records[i].value);
                if (complete_pairs && Db().GetRemoteness != nullptr) {
                    ASSERT_EQ(Db().GetRemoteness(position),
                              records[i].remoteness);
                }
            }
        }
    }));
}

// Remoteness reads include undecided records and do not change their fields.
TEST_P(DatabaseTest, UnitGetRemotenessEveryLegalResult) {
    REQUIRE_DATABASE_CREATION();
    REQUIRE_DATABASE_MEMBER(GetRemoteness);
    if (Db().SetValueRemoteness == nullptr && Db().SetRemoteness == nullptr) {
        GTEST_SKIP() << "No remoteness writer is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = AllRecords();
        const bool complete_pairs = MissingRecordDependency() == nullptr;
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(static_cast<int64_t>(records.size())));
        for (size_t i = 0; i < records.size(); ++i) {
            const Position position = static_cast<Position>(i);
            if (complete_pairs) {
                ASSERT_NO_FATAL_FAILURE(WriteRecord(position, records[i]));
            } else {
                ASSERT_EQ(Db().SetRemoteness(position, records[i].remoteness),
                          kSuccess);
            }
        }
        for (int pass = 0; pass < 2; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(i);
                const Position position = static_cast<Position>(i);
                ASSERT_EQ(Db().GetRemoteness(position), records[i].remoteness);
                if (complete_pairs && Db().GetValue != nullptr) {
                    ASSERT_EQ(Db().GetValue(position), records[i].value);
                }
            }
        }
    }));
}

// A greater candidate replaces both fields without changing neighboring pairs.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessGreaterCandidate) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (Position position : {0, 1, 2}) {
            ASSERT_NO_FATAL_FAILURE(CheckMaximize(
                {kLose, 79}, {kWin, 2}, ComparePairs, true, position));
        }
    }));
}

// A lower-ranked candidate leaves both original fields intact.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessSmallerCandidate) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (Position position : {0, 1, 2}) {
            ASSERT_NO_FATAL_FAILURE(CheckMaximize(
                {kWin, 2}, {kLose, 79}, ComparePairs, false, position));
        }
    }));
}

// Equality is not a replacement, including either remoteness boundary.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessEqualCandidate) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (Value value : kLegalValues) {
            for (int remoteness : kBoundaryRemotenesses) {
                const ExpectedRecord pair = {value, remoteness};
                ASSERT_NO_FATAL_FAILURE(
                    CheckMaximize(pair, pair, ComparePairs, false));
            }
        }
    }));
}

// Every ordered value pair is compared at an equal, initialized remoteness.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessComparesValues) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (Value old : kLegalValues) {
            for (Value candidate : kLegalValues) {
                ASSERT_NO_FATAL_FAILURE(CheckMaximize(
                    {old, 17}, {candidate, 17}, ComparePairs, candidate > old));
            }
        }
    }));
}

// Equal values let lesser, equal, and greater remotenesses determine the
// result.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessComparesRemotenesses) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (Value value : kLegalValues) {
            for (int old : kRepresentativeRemotenesses) {
                for (int candidate : kRepresentativeRemotenesses) {
                    ASSERT_NO_FATAL_FAILURE(
                        CheckMaximize({value, old}, {value, candidate},
                                      ComparePairs, candidate > old));
                }
            }
        }
    }));
}

// Comparator preferences override natural value and remoteness ordering.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessHonorsAlternateOrdering) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        ASSERT_NO_FATAL_FAILURE(CheckMaximize(
            {kWin, 0}, {kLose, kRemotenessMax}, CompareReversedValues, true));
        ASSERT_NO_FATAL_FAILURE(CheckMaximize(
            {kLose, kRemotenessMax}, {kWin, 0}, CompareReversedValues, false));
        ASSERT_NO_FATAL_FAILURE(CheckMaximize(
            {kTie, 7}, {kTie, 3}, CompareSmallerRemotenessFirst, true));
        ASSERT_NO_FATAL_FAILURE(CheckMaximize(
            {kWin, 7}, {kLose, 3}, CompareSmallerRemotenessFirst, true));
        ASSERT_NO_FATAL_FAILURE(CheckMaximize(
            {kLose, 3}, {kWin, 7}, CompareSmallerRemotenessFirst, false));
        ASSERT_NO_FATAL_FAILURE(CheckMaximize(
            {kWin, 0}, {kLose, kRemotenessMax}, CompareRemotenessesOnly, true));
    }));
}

// Sign, rather than magnitude or subtraction, controls comparisons.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessUsesComparisonSign) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (RecordCompare compare :
             {CompareNonUnitSigns, CompareExtremeSigns}) {
            ASSERT_NO_FATAL_FAILURE(
                CheckMaximize({kLose, 7}, {kWin, 3}, compare, true));
            ASSERT_NO_FATAL_FAILURE(
                CheckMaximize({kWin, 3}, {kLose, 7}, compare, false));
            ASSERT_NO_FATAL_FAILURE(
                CheckMaximize({kTie, 0}, {kTie, 0}, compare, false));
        }
    }));
}

// Exhaust candidates against every old value and representative remotenesses.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessDomainBoundaries) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        const auto candidates = AllRecords();
        for (Value old_value : kLegalValues) {
            for (int old_remoteness : kRepresentativeRemotenesses) {
                for (const auto &candidate : candidates) {
                    const bool replace =
                        candidate.value > old_value ||
                        (candidate.value == old_value &&
                         candidate.remoteness > old_remoteness);
                    ASSERT_NO_FATAL_FAILURE(
                        CheckMaximize({old_value, old_remoteness}, candidate,
                                      ComparePairs, replace));
                }
            }
        }
    }));
}

// Equivalent ranks retain distinct original fields instead of copying them.
TEST_P(DatabaseTest, UnitMaximizeValueRemotenessEquivalentRanks) {
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        ASSERT_NO_FATAL_FAILURE(CreateTier(3));
        for (Value value : kLegalValues) {
            ASSERT_NO_FATAL_FAILURE(CheckMaximize(
                {value, 0}, {value, kRemotenessMax}, CompareValuesOnly, false));
            ASSERT_NO_FATAL_FAILURE(CheckMaximize(
                {value, kRemotenessMax}, {value, 0}, CompareValuesOnly, false));
        }
        for (Value old : kLegalValues) {
            for (Value candidate : kLegalValues) {
                if (old == candidate) {
                    continue;
                }
                ASSERT_NO_FATAL_FAILURE(
                    CheckMaximize({old, 19}, {candidate, 19},
                                  CompareRemotenessesOnly, false));
            }
        }
    }));
}

// Returns each preceding positive count and subtracts exactly one.
TEST_P(DatabaseTest, UnitDecrementNumUndecidedChildrenPositive) {
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto before = UndecidedRecords(1);
        auto after = before;
        std::vector<int> results;
        results.reserve(before.size());
        for (size_t i = 0; i < before.size(); ++i) {
            results.push_back(before[i].remoteness);
            --after[i].remoteness;
        }
        ASSERT_NO_FATAL_FAILURE(CheckCounters(
            Db().DecrementNumUndecidedChildren, before, results, after));
    }));
}

// A zero counter remains zero rather than underflowing.
TEST_P(DatabaseTest, UnitDecrementNumUndecidedChildrenZero) {
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const std::vector<ExpectedRecord> records = {{kUndecided, 0}};
        ASSERT_NO_FATAL_FAILURE(CheckCounters(
            Db().DecrementNumUndecidedChildren, records, {0}, records));
    }));
}

// Decided values preserve their remoteness across the entire legal domain.
TEST_P(DatabaseTest, UnitDecrementNumUndecidedChildrenDecidedValues) {
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = DecidedRecords();
        const std::vector<int> results(records.size(), 0);
        ASSERT_NO_FATAL_FAILURE(CheckCounters(
            Db().DecrementNumUndecidedChildren, records, results, records));
    }));
}

// Clearing returns the old positive count and writes exactly zero.
TEST_P(DatabaseTest, UnitClearNumUndecidedChildrenPositive) {
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto before = UndecidedRecords(1);
        auto after = before;
        std::vector<int> results;
        results.reserve(before.size());
        for (size_t i = 0; i < before.size(); ++i) {
            results.push_back(before[i].remoteness);
            after[i].remoteness = 0;
        }
        ASSERT_NO_FATAL_FAILURE(CheckCounters(Db().ClearNumUndecidedChildren,
                                              before, results, after));
    }));
}

// An already-zero undecided counter returns zero without changing the record.
TEST_P(DatabaseTest, UnitClearNumUndecidedChildrenZero) {
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const std::vector<ExpectedRecord> records = {{kUndecided, 0}};
        ASSERT_NO_FATAL_FAILURE(CheckCounters(Db().ClearNumUndecidedChildren,
                                              records, {0}, records));
    }));
}

// Clearing decided positions preserves both fields for every legal remoteness.
TEST_P(DatabaseTest, UnitClearNumUndecidedChildrenDecidedValues) {
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = DecidedRecords();
        const std::vector<int> results(records.size(), 0);
        ASSERT_NO_FATAL_FAILURE(CheckCounters(Db().ClearNumUndecidedChildren,
                                              records, results, records));
    }));
}

// Every supported count is readable without changing its underlying record.
TEST_P(DatabaseTest, UnitGetNumUndecidedChildrenUndecidedCounts) {
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = UndecidedRecords(0);
        std::vector<int> results;
        results.reserve(records.size());
        for (const auto &record : records) {
            results.push_back(record.remoteness);
        }
        ASSERT_NO_FATAL_FAILURE(CheckCounters(Db().GetNumUndecidedChildren,
                                              records, results, records));
    }));
}

// Decided positions report zero even when their remoteness is positive.
TEST_P(DatabaseTest, UnitGetNumUndecidedChildrenDecidedValues) {
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        const auto records = DecidedRecords();
        const std::vector<int> results(records.size(), 0);
        ASSERT_NO_FATAL_FAILURE(CheckCounters(Db().GetNumUndecidedChildren,
                                              records, results, records));
    }));
}

// Boundary and interior decrements affect only the selected position.
TEST_P(DatabaseTest, UnitDecrementNumUndecidedChildrenPositionIsolation) {
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        std::vector<ExpectedRecord> expected;
        for (int i = 0; i < 17; ++i) {
            expected.push_back({kLegalValues[i % kNumValues],
                                (i * 53 + 17) % (kRemotenessMax + 1)});
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (const Position position :
             {Position{0}, Position{8}, Position{16}}) {
            SCOPED_TRACE(position);
            const int count = static_cast<int>(position) + 1;
            expected[position] = {kUndecided, count};
            ASSERT_NO_FATAL_FAILURE(WriteRecord(position, expected[position]));
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(position), count);
            --expected[position].remoteness;
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Clearing a first, interior, or last record leaves all other records intact.
TEST_P(DatabaseTest, UnitClearNumUndecidedChildrenPositionIsolation) {
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        std::vector<ExpectedRecord> expected;
        for (int i = 0; i < 17; ++i) {
            expected.push_back({kLegalValues[i % kNumValues],
                                (i * 53 + 17) % (kRemotenessMax + 1)});
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (const Position position :
             {Position{0}, Position{8}, Position{16}}) {
            SCOPED_TRACE(position);
            const int count = static_cast<int>(position) + 1;
            expected[position] = {kUndecided, count};
            ASSERT_NO_FATAL_FAILURE(WriteRecord(position, expected[position]));
            ASSERT_EQ(Db().ClearNumUndecidedChildren(position), count);
            expected[position].remoteness = 0;
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Counter reads select the requested position and never mutate any record.
TEST_P(DatabaseTest, UnitGetNumUndecidedChildrenPositionIsolation) {
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        std::vector<ExpectedRecord> expected;
        for (int i = 0; i < 17; ++i) {
            expected.push_back({kLegalValues[i % kNumValues],
                                (i * 53 + 17) % (kRemotenessMax + 1)});
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (const Position position :
             {Position{0}, Position{8}, Position{16}}) {
            SCOPED_TRACE(position);
            const int count = static_cast<int>(position) + 1;
            expected[position] = {kUndecided, count};
            ASSERT_NO_FATAL_FAILURE(WriteRecord(position, expected[position]));
            ASSERT_EQ(Db().GetNumUndecidedChildren(position), count);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Valid requests yield usable estimates without prescribing storage geometry.
TEST_P(DatabaseTest, UnitTierMemUsageValidRequests) {
    REQUIRE_DATABASE_MEMBER(TierMemUsage);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const Tier tiers[] = {0, kStoredTier, kMissingTier};
        const int64_t sizes[] = {0, 1, 2, 17};
        for (const Tier tier : tiers) {
            for (const int64_t size : sizes) {
                SCOPED_TRACE(::testing::Message()
                             << "Tier " << tier << ", size " << size);
                ASSERT_NE(Db().TierMemUsage(tier, size), SIZE_MAX);
            }
        }
    }));
}

// Concurrent estimates support the same valid identifier and size partitions.
TEST_P(DatabaseTest, UnitConcurrentTierMemUsageValidRequests) {
    REQUIRE_DATABASE_MEMBER(ConcurrentTierMemUsage);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const Tier tiers[] = {0, kStoredTier, kMissingTier};
        const int64_t sizes[] = {0, 1, 2, 17};
        for (const Tier tier : tiers) {
            for (const int64_t size : sizes) {
                SCOPED_TRACE(::testing::Message()
                             << "Tier " << tier << ", size " << size);
                ASSERT_NE(Db().ConcurrentTierMemUsage(tier, size), SIZE_MAX);
            }
        }
    }));
}

// Each negative ordinary tier is rejected in its own initialized lifetime.
TEST_P(DatabaseTest, UnitTierMemUsageRejectsNegativeTiers) {
    REQUIRE_DATABASE_MEMBER(TierMemUsage);
    const Tier tiers[] = {kIllegalTier, -2, INT64_MIN};
    for (const Tier tier : tiers) {
        SCOPED_TRACE(tier);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_EQ(Db().TierMemUsage(tier, 17), SIZE_MAX);
        }));
    }
}

// Each negative ordinary size is independently rejected with a valid tier.
TEST_P(DatabaseTest, UnitTierMemUsageRejectsNegativeSizes) {
    REQUIRE_DATABASE_MEMBER(TierMemUsage);
    const int64_t sizes[] = {-1, -2, INT64_MIN};
    for (const int64_t size : sizes) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_EQ(Db().TierMemUsage(kStoredTier, size), SIZE_MAX);
        }));
    }
}

// Concurrent estimates reject sampled negative tiers before tier creation.
TEST_P(DatabaseTest, UnitConcurrentTierMemUsageRejectsNegativeTiers) {
    REQUIRE_DATABASE_MEMBER(ConcurrentTierMemUsage);
    const Tier tiers[] = {kIllegalTier, -2, INT64_MIN};
    for (const Tier tier : tiers) {
        SCOPED_TRACE(tier);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_EQ(Db().ConcurrentTierMemUsage(tier, 17), SIZE_MAX);
        }));
    }
}

// Negative concurrent sizes have the same explicit sentinel return contract.
TEST_P(DatabaseTest, UnitConcurrentTierMemUsageRejectsNegativeSizes) {
    REQUIRE_DATABASE_MEMBER(ConcurrentTierMemUsage);
    const int64_t sizes[] = {-1, -2, INT64_MIN};
    for (const int64_t size : sizes) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_EQ(Db().ConcurrentTierMemUsage(kStoredTier, size), SIZE_MAX);
        }));
    }
}

// The ordinary estimate can be queried before allocating the solving tier.
TEST_P(DatabaseTest, UnitTierMemUsageBeforeOrdinaryCreation) {
    REQUIRE_DATABASE_MEMBER(TierMemUsage);
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NE(Db().TierMemUsage(kStoredTier, 17), SIZE_MAX);
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        if (Db().FreeSolvingTier != nullptr) {
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        } else {
            Finalize();
        }
    }));
}

#undef REQUIRE_DATABASE_PROBE_READER
#undef REQUIRE_DATABASE_CHECKPOINT
#undef REQUIRE_DATABASE_CREATION
#undef REQUIRE_DATABASE_RECORD_READERS
#undef REQUIRE_DATABASE_RECORDS
#undef REQUIRE_DATABASE_ARCHIVE
#undef REQUIRE_DATABASE_MEMBER

// Instantiates the DatabaseTest tests from every database_*_test.cpp
// file; there must be exactly one instantiation per executable.
INSTANTIATE_TEST_SUITE_P(Implementations, DatabaseTest,
                         kDatabaseImplementations, DatabaseImplementationName);

}  // namespace
