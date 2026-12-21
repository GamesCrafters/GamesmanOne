/**
 * @file database_storage_test.cpp
 * @author OpenAI Codex
 * @brief Implementation-independent Database tests: checkpoints, loading,
 * unloading, and probes.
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

// A new sandbox has no checkpoint for an otherwise valid tier.
TEST_P(DatabaseTest, UnitCheckpointExistsAbsent) {
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        EXPECT_FALSE(Db().CheckpointExists(kStoredTier));
    }));
}

// Existence queries distinguish a saved tier from a different missing tier.
TEST_P(DatabaseTest, UnitCheckpointExistsPresent) {
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_CHECKPOINT();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, {{kWin, 7}}, {0x19, 0x00, 0xe3}));
        EXPECT_TRUE(Db().CheckpointExists(kStoredTier));
        EXPECT_FALSE(Db().CheckpointExists(kMissingTier));
    }));
}

// Saving preserves the input bytes and every legal record in the snapshot.
TEST_P(DatabaseTest, UnitCheckpointSaveRecordsAndStatus) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const auto records = AllRecords();
        std::vector<unsigned char> status = {0x00, 0x91, 0xff, 0x00, 0x37};
        const auto original_status = status;
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        ASSERT_EQ(status, original_status);
        std::vector<unsigned char> restored_status(status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(
            LoadCheckpoint(kStoredTier, static_cast<int64_t>(records.size()),
                           restored_status));
        ASSERT_EQ(restored_status, original_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
    }));
}

// A later save replaces old records and a shorter status with a longer one.
TEST_P(DatabaseTest, UnitCheckpointSaveOverwritesShortStatusWithLongStatus) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> before = {
            {kUndecided, 9}, {kLose, 0}, {kWin, kRemotenessMax}};
        const std::vector<ExpectedRecord> after = {
            {kTie, kRemotenessMax}, {kDraw, 1}, {kUndecided, 0}};
        const std::vector<unsigned char> old_status = {0x19, 0x00, 0x7f};
        std::vector<unsigned char> new_status(33);
        for (size_t i = 0; i < new_status.size(); ++i) {
            new_status[i] = static_cast<unsigned char>(3 * i);
        }
        const auto original_status = new_status;
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, before));
        ASSERT_EQ(Db().CheckpointSave(old_status.data(), old_status.size()),
                  kSuccess);
        for (size_t i = 0; i < after.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(
                WriteRecord(static_cast<Position>(i), after[i]));
        }
        ASSERT_EQ(Db().CheckpointSave(new_status.data(), new_status.size()),
                  kSuccess);
        ASSERT_EQ(new_status, original_status);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        std::vector<unsigned char> restored_status(new_status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(after.size()), restored_status));
        ASSERT_EQ(restored_status, original_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(after));
    }));
}

// Shortening status exposes only the newest logical payload after restoration.
TEST_P(DatabaseTest, UnitCheckpointSaveOverwritesLongStatusWithShortStatus) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> before = {
            {kUndecided, 9}, {kLose, 0}, {kWin, kRemotenessMax}};
        const std::vector<ExpectedRecord> after = {
            {kTie, kRemotenessMax}, {kDraw, 1}, {kUndecided, 0}};
        const std::vector<unsigned char> old_status(33, 0xc7);
        std::vector<unsigned char> new_status = {0xd2, 0x00, 0x7f};
        const auto original_status = new_status;
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, before));
        ASSERT_EQ(Db().CheckpointSave(old_status.data(), old_status.size()),
                  kSuccess);
        for (size_t i = 0; i < after.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(
                WriteRecord(static_cast<Position>(i), after[i]));
        }
        ASSERT_EQ(Db().CheckpointSave(new_status.data(), new_status.size()),
                  kSuccess);
        ASSERT_EQ(new_status, original_status);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        std::vector<unsigned char> restored_status(new_status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(after.size()), restored_status));
        ASSERT_EQ(restored_status, original_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(after));
    }));
}

// Status is binary data, including NULs, all byte values, and odd lengths.
TEST_P(DatabaseTest, UnitCheckpointSaveBinaryStatus) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 7}, {kDraw, 0}, {kWin, kRemotenessMax}};
        std::vector<std::vector<unsigned char>> statuses = {
            {0x00},
            std::vector<unsigned char>(5, 0x00),
            std::vector<unsigned char>(7, 0xff),
            {0x12, 0x00, 0x34, 0x56, 0x00, 0x78, 0x9a, 0x00}};
        std::vector<unsigned char> all_bytes;
        for (int value = 0; value < 256; ++value) {
            all_bytes.push_back(static_cast<unsigned char>(value));
        }
        statuses.push_back(all_bytes);
        for (const auto &status : statuses) {
            SCOPED_TRACE(status.size());
            const auto original_status = status;
            ASSERT_NO_FATAL_FAILURE(
                SaveCheckpoint(kStoredTier, records, status));
            ASSERT_EQ(status, original_status);
            std::vector<unsigned char> restored_status(status.size(), 0x5a);
            ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
                kStoredTier, static_cast<int64_t>(records.size()),
                restored_status));
            ASSERT_EQ(restored_status, original_status);
            if (Db().GetValue != nullptr && Db().GetRemoteness != nullptr) {
                ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        }
    }));
}

// Loading creates a readable solving tier and restores the exact status.
TEST_P(DatabaseTest, UnitCheckpointLoadRestoresFixture) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 6}, {kWin, kRemotenessMax}, {kDraw, 0}};
        const std::vector<unsigned char> status = {0x00, 0xff, 0x31};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored_status(status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(
            LoadCheckpoint(kStoredTier, static_cast<int64_t>(records.size()),
                           restored_status));
        ASSERT_EQ(restored_status, status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Constrain only the restoring child so the fixture has the original size.
TEST_P(DatabaseTest, UnitCheckpointLoadAllocationFailure) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    constexpr int64_t kSize = int64_t{1} << 21;
    const auto path = SandboxSharedByChildren();
    const std::array<unsigned char, 3> status = {0x00, 0xff, 0x31};
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(InitializeAt(path));
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, kSize));
        for (Position pos = 0; pos < kSize; ++pos) {
            ASSERT_NO_FATAL_FAILURE(WriteRecord(pos, {kWin, 7}));
        }
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        Finalize();
    }));
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(InitializeAt(path));
        if (Db().CheckpointExists != nullptr) {
            ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        }
        auto restored = status;
        ExpectAllocationFailure(kLoadAllocationLimit, [&] {
            return Db().CheckpointLoad(kStoredTier, kSize, restored.data(),
                                       restored.size());
        });
    }));
}

// Missing-checkpoint loading explicitly preserves status and residency.
TEST_P(DatabaseTest, UnitCheckpointLoadMissingDoesNothing) {
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        std::vector<unsigned char> status(13, 0x5a);
        const auto original_status = status;
        const bool was_loaded =
            Db().IsTierLoaded != nullptr && Db().IsTierLoaded(kMissingTier);
        StopAfterError();
        ASSERT_NE(
            Db().CheckpointLoad(kMissingTier, 1, status.data(), status.size()),
            kSuccess);
        ASSERT_EQ(status, original_status);
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_EQ(Db().IsTierLoaded(kMissingTier), was_loaded);
        }
    }));
}

// Loading writes the status payload without touching either guard region.
TEST_P(DatabaseTest, UnitCheckpointLoadOutputBounds) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> records = {{kWin, 7}};
        const std::vector<unsigned char> status = {0x01, 0x00, 0x99, 0xff,
                                                   0x42};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        constexpr size_t kGuardSize = 8;
        std::vector<unsigned char> restored_status(
            2 * kGuardSize + status.size(), 0xa7);
        auto expected = restored_status;
        for (size_t i = 0; i < status.size(); ++i) {
            expected[kGuardSize + i] = status[i];
        }
        ASSERT_EQ(Db().CheckpointLoad(kStoredTier, 1,
                                      restored_status.data() + kGuardSize,
                                      status.size()),
                  kSuccess);
        solving_tier_active_ = true;
        ASSERT_EQ(restored_status, expected);
    }));
}

// Removing an existing checkpoint makes its existence query false.
TEST_P(DatabaseTest, UnitCheckpointRemoveExisting) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointRemove);
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, {{kWin, 7}}, {0x19}));
        ASSERT_EQ(Db().CheckpointRemove(kStoredTier), kSuccess);
        EXPECT_FALSE(Db().CheckpointExists(kStoredTier));
    }));
}

// Removing a checkpoint absent from a fresh sandbox has the specified error.
TEST_P(DatabaseTest, UnitCheckpointRemoveAbsent) {
    REQUIRE_DATABASE_MEMBER(CheckpointRemove);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().CheckpointRemove(kStoredTier), kFileSystemError);
    }));
}

// Successful removal is followed by the same absent-checkpoint error.
TEST_P(DatabaseTest, UnitCheckpointRemoveAlreadyRemoved) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointRemove);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, {{kWin, 7}}, {0x19}));
        ASSERT_EQ(Db().CheckpointRemove(kStoredTier), kSuccess);
        StopAfterError();
        ASSERT_EQ(Db().CheckpointRemove(kStoredTier), kFileSystemError);
    }));
}

// Removing one tier leaves another tier's records and status intact.
TEST_P(DatabaseTest, UnitCheckpointRemovePreservesOtherTiers) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointRemove);
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> other_records = {
            {kUndecided, 5}, {kTie, kRemotenessMax}, {kDraw, 0}};
        const std::vector<unsigned char> other_status = {0x73, 0x00, 0x91,
                                                         0xff};
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, {{kWin, 7}}, {0x19}));
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kMissingTier, other_records, other_status));
        ASSERT_EQ(Db().CheckpointRemove(kStoredTier), kSuccess);
        ASSERT_FALSE(Db().CheckpointExists(kStoredTier));
        ASSERT_TRUE(Db().CheckpointExists(kMissingTier));
        std::vector<unsigned char> restored_status(other_status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kMissingTier, static_cast<int64_t>(other_records.size()),
            restored_status));
        ASSERT_EQ(restored_status, other_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(other_records));
    }));
}

// A null, zero-length save is permitted without promising success.
TEST_P(DatabaseTest, UnitCheckpointSaveZeroStatus) {
    REQUIRE_DATABASE_CHECKPOINT();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(
            CreateAndPopulate(kStoredTier, {{kUndecided, 7}}));
        if (Db().CheckpointSave(nullptr, 0) != kSuccess) {
            StopAfterError();
        }
    }));
}

// A zero-status load uses a matching checkpoint when its preparation succeeds.
TEST_P(DatabaseTest, UnitCheckpointLoadZeroStatus) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(
                CreateAndPopulate(kStoredTier, {{kUndecided, 7}}));
            if (Db().CheckpointSave(nullptr, 0) != kSuccess) {
                StopAfterError();
                GTEST_SKIP() << "Could not prepare a zero-status checkpoint.";
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
            if (Db().CheckpointLoad(kStoredTier, 1, nullptr, 0) == kSuccess) {
                solving_tier_active_ = true;
            } else {
                StopAfterError();
            }
        },
        "Could not prepare a zero-status checkpoint."));
}

// A non-null pointer is permitted for an empty status, without promising
// success.
TEST_P(DatabaseTest, UnitCheckpointSaveZeroSizeWithBuffer) {
    REQUIRE_DATABASE_CHECKPOINT();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, {{kWin, 7}}));
        unsigned char status = 0x5a;
        if (Db().CheckpointSave(&status, 0) != kSuccess) {
            StopAfterError();
        }
    }));
}

// A non-null load status with zero length is a checked argument error.
TEST_P(DatabaseTest, UnitCheckpointLoadZeroSizeWithBuffer) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, {{kWin, 7}}, {0x19}));
        unsigned char status = 0x5a;
        StopAfterError();
        ASSERT_EQ(Db().CheckpointLoad(kStoredTier, 1, &status, 0),
                  kIllegalArgumentError);
    }));
}

// Saving rejects a null status pointer with positive length.
TEST_P(DatabaseTest, UnitCheckpointSaveNullStatusWithPositiveSize) {
    REQUIRE_DATABASE_CHECKPOINT();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, {{kWin, 7}}));
        StopAfterError();
        ASSERT_EQ(Db().CheckpointSave(nullptr, 1), kIllegalArgumentError);
    }));
}

// Loading rejects a null status pointer with an otherwise matching length.
TEST_P(DatabaseTest, UnitCheckpointLoadNullStatusWithPositiveSize) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, {{kWin, 7}}, {0x19}));
        StopAfterError();
        ASSERT_EQ(Db().CheckpointLoad(kStoredTier, 1, nullptr, 1),
                  kIllegalArgumentError);
    }));
}

// Any normal API return is accepted; crashes and sanitizer exits still fail.
TEST_P(DatabaseTest, UnitCheckpointSaveWithoutSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CheckpointSave);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        (void)Db().CheckpointSave(nullptr, 0);
    }));
}

// A valid saved tier becomes resident and exposes an available public view.
TEST_P(DatabaseTest, UnitLoadTierValidArchive) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(records.size())));
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        if (Db().GetValueFromLoaded != nullptr) {
            EXPECT_EQ(Db().GetValueFromLoaded(kStoredTier, 1),
                      records[1].value);
        } else if (Db().GetRemotenessFromLoaded != nullptr) {
            EXPECT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, 1),
                      records[1].remoteness);
        }
    }));
}

// Load the saved tier at its original size with only the loader constrained.
TEST_P(DatabaseTest, UnitLoadTierAllocationFailure) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    constexpr int64_t kSize = int64_t{1} << 21;
    const auto path = SandboxSharedByChildren();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(InitializeAt(path));
        ASSERT_NO_FATAL_FAILURE(CreateTier(kSize));
        for (Position pos = 0; pos < kSize; ++pos) {
            ASSERT_NO_FATAL_FAILURE(WriteRecord(pos, {kWin, 7}));
        }
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        Finalize();
    }));
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(InitializeAt(path));
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ExpectAllocationFailure(kLoadAllocationLimit, [&] {
            return Db().LoadTier(kStoredTier, kSize);
        });
    }));
}

// Unloading a previously loaded archive removes its in-memory residency.
TEST_P(DatabaseTest, UnitUnloadTierPreviouslyLoaded) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(kStoredTier, 1));
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        if (Db().IsTierLoaded != nullptr) {
            EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// UnloadTier rejects an ordinary solving tier.
TEST_P(DatabaseTest, UnitUnloadTierRejectsOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        StopAfterError();
        ASSERT_EQ(Db().UnloadTier(kStoredTier), kIllegalArgumentError);
    }));
}

// UnloadTier rejects a concurrent solving tier.
TEST_P(DatabaseTest, UnitUnloadTierRejectsConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 17));
        StopAfterError();
        ASSERT_EQ(Db().UnloadTier(kStoredTier), kIllegalArgumentError);
    }));
}

// Checkpoint restoration still creates a solving tier, not an unloadable tier.
TEST_P(DatabaseTest, UnitUnloadTierRejectsCheckpointSolvingTier) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        const std::vector<unsigned char> status = {0x52, 0x00, 0xff};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored(status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(records.size()), restored));
        StopAfterError();
        ASSERT_EQ(Db().UnloadTier(kStoredTier), kIllegalArgumentError);
    }));
}

// Fresh tiers are not resident, without requiring any storage-writing method.
TEST_P(DatabaseTest, UnitIsTierLoadedAbsent) {
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        EXPECT_FALSE(Db().IsTierLoaded(kMissingTier));
    }));
}

// A saved archive does not by itself establish in-memory residency.
TEST_P(DatabaseTest, UnitIsTierLoadedArchiveOnly) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
        EXPECT_FALSE(Db().IsTierLoaded(kMissingTier));
    }));
}

// Loading an archive is one documented route to in-memory residency.
TEST_P(DatabaseTest, UnitIsTierLoadedLoadedArchive) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(kStoredTier, 1));
        EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
    }));
}

// An ordinary solving tier is resident before any record is read.
TEST_P(DatabaseTest, UnitIsTierLoadedOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
    }));
}

// A concurrent solving tier is resident before any record is read.
TEST_P(DatabaseTest, UnitIsTierLoadedConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 17));
        EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
    }));
}

// A checkpoint-restored solving tier is included in residency queries.
TEST_P(DatabaseTest, UnitIsTierLoadedCheckpointSolvingTier) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        const std::vector<unsigned char> status = {0x52, 0x00, 0xff};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored(status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(records.size()), restored));
        EXPECT_TRUE(Db().IsTierLoaded(kStoredTier));
    }));
}

// A successfully unloaded archive is no longer resident.
TEST_P(DatabaseTest, UnitIsTierLoadedAfterUnload) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(kStoredTier, 1));
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
    }));
}

// Freeing a ordinary solving tier removes its residency.
TEST_P(DatabaseTest, UnitIsTierLoadedAfterOrdinaryFree) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
    }));
}

// Freeing a concurrent solving tier removes its residency.
TEST_P(DatabaseTest, UnitIsTierLoadedAfterConcurrentFree) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 17));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
    }));
}

// The proper solving-tier release removes a checkpoint-restored tier.
TEST_P(DatabaseTest, UnitIsTierLoadedAfterCheckpointFree) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        const std::vector<unsigned char> status = {0x52, 0x00, 0xff};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored(status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(records.size()), restored));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
    }));
}

// Loaded value reads cover all legal value/remoteness pairs.
TEST_P(DatabaseTest, UnitGetValueFromLoadedMatrix) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(records.size())));
        for (int pass = 0; pass < 2; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(i);
                const Position position = static_cast<Position>(i);
                ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                          records[i].value);
                if (Db().GetRemotenessFromLoaded != nullptr) {
                    ASSERT_EQ(
                        Db().GetRemotenessFromLoaded(kStoredTier, position),
                        records[i].remoteness);
                }
            }
        }
    }));
}

// The loaded value view reads current ordinary solving records.
TEST_P(DatabaseTest, UnitGetValueFromLoadedOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    if (Db().SetValueRemoteness == nullptr && Db().SetValue == nullptr) {
        GTEST_SKIP() << "No value writer is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        const bool complete_pairs = MissingRecordDependency() == nullptr;
        ASSERT_NO_FATAL_FAILURE(CreateTier(
            Db().CreateSolvingTier, static_cast<int64_t>(records.size())));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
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
                ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                          records[i].value);
                if (complete_pairs && Db().GetRemotenessFromLoaded != nullptr) {
                    ASSERT_EQ(
                        Db().GetRemotenessFromLoaded(kStoredTier, position),
                        records[i].remoteness);
                }
            }
        }
    }));
}

// The loaded value view reads current concurrent solving records.
TEST_P(DatabaseTest, UnitGetValueFromLoadedConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    if (Db().SetValueRemoteness == nullptr && Db().SetValue == nullptr) {
        GTEST_SKIP() << "No value writer is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        const bool complete_pairs = MissingRecordDependency() == nullptr;
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier,
                       static_cast<int64_t>(records.size())));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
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
                ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                          records[i].value);
                if (complete_pairs && Db().GetRemotenessFromLoaded != nullptr) {
                    ASSERT_EQ(
                        Db().GetRemotenessFromLoaded(kStoredTier, position),
                        records[i].remoteness);
                }
            }
        }
    }));
}

// The loaded value view includes every checkpoint-restored pair.
TEST_P(DatabaseTest, UnitGetValueFromLoadedCheckpointSolvingTier) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        const std::vector<unsigned char> status = {0x52, 0x00, 0xff};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored(status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(records.size()), restored));
        for (int pass = 0; pass < 2; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(i);
                const Position position = static_cast<Position>(i);
                ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                          records[i].value);
                if (Db().GetRemotenessFromLoaded != nullptr) {
                    ASSERT_EQ(
                        Db().GetRemotenessFromLoaded(kStoredTier, position),
                        records[i].remoteness);
                }
            }
        }
    }));
}

// A nonresident missing tier returns the loaded-value error sentinel.
TEST_P(DatabaseTest, UnitGetValueFromLoadedNonresidentTier) {
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, 0), kErrorValue);
    }));
}

// An archive alone does not enable the loaded-value accessor.
TEST_P(DatabaseTest, UnitGetValueFromLoadedArchiveOnlyTier) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        StopAfterError();
        ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, 0), kErrorValue);
    }));
}

// Loaded value queries distinguish resident tiers at identical positions.
TEST_P(DatabaseTest, UnitGetValueFromLoadedDistinguishesTiers) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> first = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        const std::vector<ExpectedRecord> second = {
            {kTie, 19}, {kLose, 0}, {kDraw, kRemotenessMax - 1}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(
            LoadResidentTier(kStoredTier, static_cast<int64_t>(first.size())));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kMissingTier, static_cast<int64_t>(second.size())));
        for (size_t i = 0; i < first.size(); ++i) {
            SCOPED_TRACE(i);
            const Position position = static_cast<Position>(i);
            ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                      first[i].value);
            ASSERT_EQ(Db().GetValueFromLoaded(kMissingTier, position),
                      second[i].value);
            ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                      first[i].value);
        }
    }));
}

// Loaded remoteness reads cover all legal value/remoteness pairs.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedMatrix) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(records.size())));
        for (int pass = 0; pass < 2; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(i);
                const Position position = static_cast<Position>(i);
                ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                          records[i].remoteness);
                if (Db().GetValueFromLoaded != nullptr) {
                    ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                              records[i].value);
                }
            }
        }
    }));
}

// The loaded remoteness view reads current ordinary solving records.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    if (Db().SetValueRemoteness == nullptr && Db().SetRemoteness == nullptr) {
        GTEST_SKIP() << "No remoteness writer is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        const bool complete_pairs = MissingRecordDependency() == nullptr;
        ASSERT_NO_FATAL_FAILURE(CreateTier(
            Db().CreateSolvingTier, static_cast<int64_t>(records.size())));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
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
                ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                          records[i].remoteness);
                if (complete_pairs && Db().GetValueFromLoaded != nullptr) {
                    ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                              records[i].value);
                }
            }
        }
    }));
}

// The loaded remoteness view reads current concurrent solving records.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    if (Db().SetValueRemoteness == nullptr && Db().SetRemoteness == nullptr) {
        GTEST_SKIP() << "No remoteness writer is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        const bool complete_pairs = MissingRecordDependency() == nullptr;
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier,
                       static_cast<int64_t>(records.size())));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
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
                ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                          records[i].remoteness);
                if (complete_pairs && Db().GetValueFromLoaded != nullptr) {
                    ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                              records[i].value);
                }
            }
        }
    }));
}

// The loaded remoteness view includes every checkpoint-restored pair.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedCheckpointSolvingTier) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        const std::vector<unsigned char> status = {0x52, 0x00, 0xff};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored(status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(records.size()), restored));
        for (int pass = 0; pass < 2; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(i);
                const Position position = static_cast<Position>(i);
                ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                          records[i].remoteness);
                if (Db().GetValueFromLoaded != nullptr) {
                    ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                              records[i].value);
                }
            }
        }
    }));
}

// A nonresident missing tier returns the loaded-remoteness error sentinel.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedNonresidentTier) {
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, 0),
                  kErrorRemoteness);
    }));
}

// An archive alone does not enable the loaded-remoteness accessor.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedArchiveOnlyTier) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        StopAfterError();
        ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, 0),
                  kErrorRemoteness);
    }));
}

// Loaded remoteness queries distinguish resident tiers at identical positions.
TEST_P(DatabaseTest, UnitGetRemotenessFromLoadedDistinguishesTiers) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> first = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        const std::vector<ExpectedRecord> second = {
            {kTie, 19}, {kLose, 0}, {kDraw, kRemotenessMax - 1}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(
            LoadResidentTier(kStoredTier, static_cast<int64_t>(first.size())));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kMissingTier, static_cast<int64_t>(second.size())));
        for (size_t i = 0; i < first.size(); ++i) {
            SCOPED_TRACE(i);
            const Position position = static_cast<Position>(i);
            ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                      first[i].remoteness);
            ASSERT_EQ(Db().GetRemotenessFromLoaded(kMissingTier, position),
                      second[i].remoteness);
            ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                      first[i].remoteness);
        }
    }));
}

// A missing normal archive has its explicit runtime-error result.
TEST_P(DatabaseTest, UnitLoadTierMissingArchive) {
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().LoadTier(kStoredTier, 1), kRuntimeError);
    }));
}

// A negative size is rejected even when the requested archive is absent.
TEST_P(DatabaseTest, UnitLoadTierRejectsNegativeSize) {
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().LoadTier(kStoredTier, -1), kIllegalArgumentError);
    }));
}

// The signed minimum is rejected before allocation or archive access.
TEST_P(DatabaseTest, UnitLoadTierRejectsMinimumSize) {
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().LoadTier(kStoredTier, INT64_MIN), kIllegalArgumentError);
    }));
}

// LoadTier rejects the current ordinary solving tier.
TEST_P(DatabaseTest, UnitLoadTierRejectsOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateTier(Db().CreateSolvingTier, 17));
        StopAfterError();
        ASSERT_EQ(Db().LoadTier(kStoredTier, 17), kIllegalArgumentError);
    }));
}

// LoadTier rejects the current concurrent solving tier.
TEST_P(DatabaseTest, UnitLoadTierRejectsConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(Db().CreateConcurrentSolvingTier, 17));
        StopAfterError();
        ASSERT_EQ(Db().LoadTier(kStoredTier, 17), kIllegalArgumentError);
    }));
}

// LoadTier also rejects a checkpoint-restored solving tier.
TEST_P(DatabaseTest, UnitLoadTierRejectsCheckpointSolvingTier) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(LoadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0}, {kWin, 17}, {kLose, kRemotenessMax}};
        const std::vector<unsigned char> status = {0x52, 0x00, 0xff};
        ASSERT_NO_FATAL_FAILURE(SaveCheckpoint(kStoredTier, records, status));
        std::vector<unsigned char> restored(status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(records.size()), restored));
        StopAfterError();
        ASSERT_EQ(
            Db().LoadTier(kStoredTier, static_cast<int64_t>(records.size())),
            kIllegalArgumentError);
    }));
}

// UnloadTier rejects a tier that has never been resident.
TEST_P(DatabaseTest, UnitUnloadTierRejectsNonresidentTier) {
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().UnloadTier(kStoredTier), kIllegalArgumentError);
    }));
}

// A saved archive still cannot be unloaded before it is resident.
TEST_P(DatabaseTest, UnitUnloadTierRejectsArchiveOnlyTier) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, {{kWin, 7}}));
        StopAfterError();
        ASSERT_EQ(Db().UnloadTier(kStoredTier), kIllegalArgumentError);
    }));
}

// Successful initialization produces a usable probe through an available view.
TEST_P(DatabaseTest, UnitProbeInitValidStorage) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_PROBE_READER();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {{kWin, 7}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        ASSERT_NO_FATAL_FAILURE(
            AssertProbeRecord({kStoredTier, 0}, records[0]));
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Initialization rejects null storage without creating a real probe.
TEST_P(DatabaseTest, UnitProbeInitNull) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().ProbeInit(nullptr), kIllegalArgumentError);
    }));
}

// Null destruction succeeds without requiring the initialization operation.
TEST_P(DatabaseTest, UnitProbeDestroyNull) {
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().ProbeDestroy(nullptr), kSuccess);
    }));
}

// A successfully initialized probe can be destroyed before its first read.
TEST_P(DatabaseTest, UnitProbeDestroyUnused) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Destruction releases a probe after successful reads from permanent storage.
TEST_P(DatabaseTest, UnitProbeDestroyAfterReads) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_PROBE_READER();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {{kWin, 7},
                                                     {kLose, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        ASSERT_NO_FATAL_FAILURE(
            AssertProbeRecord({kStoredTier, 0}, records[0]));
        ASSERT_NO_FATAL_FAILURE(
            AssertProbeRecord({kStoredTier, 1}, records[1]));
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Value probing returns every legal fixture value in either access direction.
TEST_P(DatabaseTest, UnitProbeValueMatrix) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        for (const bool reverse : {false, true}) {
            SCOPED_TRACE(reverse ? "reverse" : "forward");
            for (size_t offset = 0; offset < records.size(); ++offset) {
                const size_t index =
                    reverse ? records.size() - 1 - offset : offset;
                SCOPED_TRACE(index);
                const TierPosition position = {kStoredTier,
                                               static_cast<Position>(index)};
                ASSERT_EQ(Db().ProbeValue(Probe(), position),
                          records[index].value);
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Remoteness probing preserves every legal pair's independent expected field.
TEST_P(DatabaseTest, UnitProbeRemotenessMatrix) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        for (const bool reverse : {false, true}) {
            SCOPED_TRACE(reverse ? "reverse" : "forward");
            for (size_t offset = 0; offset < records.size(); ++offset) {
                const size_t index =
                    reverse ? records.size() - 1 - offset : offset;
                SCOPED_TRACE(index);
                const TierPosition position = {kStoredTier,
                                               static_cast<Position>(index)};
                ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                          records[index].remoteness);
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// A missing tier produces the value error sentinel, then permits destruction.
TEST_P(DatabaseTest, UnitProbeValueNotFound) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        StopAfterError();
        ASSERT_EQ(Db().ProbeValue(Probe(), {kMissingTier, 0}), kErrorValue);
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// A missing tier produces the remoteness error sentinel without further reads.
TEST_P(DatabaseTest, UnitProbeRemotenessNotFound) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        StopAfterError();
        ASSERT_EQ(Db().ProbeRemoteness(Probe(), {kMissingTier, 0}),
                  kErrorRemoteness);
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Destroying the same successfully released object again remains a no-op.
TEST_P(DatabaseTest, UnitProbeDestroyRepeated) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// A value read error leaves destruction available for mandatory cleanup.
TEST_P(DatabaseTest, UnitProbeDestroyAfterFailedValueRead) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        StopAfterError();
        ASSERT_EQ(Db().ProbeValue(Probe(), {kMissingTier, 0}), kErrorValue);
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// A remoteness read error also requires successful destruction before finalize.
TEST_P(DatabaseTest, UnitProbeDestroyAfterFailedRemotenessRead) {
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        StopAfterError();
        ASSERT_EQ(Db().ProbeRemoteness(Probe(), {kMissingTier, 0}),
                  kErrorRemoteness);
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

#undef REQUIRE_DATABASE_PROBE_READER
#undef REQUIRE_DATABASE_CHECKPOINT
#undef REQUIRE_DATABASE_CREATION
#undef REQUIRE_DATABASE_RECORD_READERS
#undef REQUIRE_DATABASE_RECORDS
#undef REQUIRE_DATABASE_ARCHIVE
#undef REQUIRE_DATABASE_MEMBER

}  // namespace
