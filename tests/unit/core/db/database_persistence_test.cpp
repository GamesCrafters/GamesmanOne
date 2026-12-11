/**
 * @file database_persistence_test.cpp
 * @author OpenAI Codex
 * @brief Implementation-independent Database tests: multi-step workflows:
 * checkpoints, loading, probes, and segmentation.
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

// A regular solving tier and its binary progress restore through the full API.
TEST_P(DatabaseTest, ComponentCheckpointOrdinaryRoundTrip) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> expected = {
            {kUndecided, 0},        {kLose, 0}, {kDraw, 1},
            {kTie, kRemotenessMax}, {kWin, 7},  {kUndecided, kRemotenessMax},
            {kUndecided, 3}};
        const std::vector<unsigned char> expected_status = {
            0x00, 0xff, 0x19, 0x7f, 0x00, 0x80, 0xa5};
        auto status = expected_status;
        ASSERT_FALSE(Db().CheckpointExists(kStoredTier));
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_EQ(status, expected_status);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        std::vector<unsigned char> restored_status(expected_status.size(),
                                                   0x5a);
        ASSERT_NO_FATAL_FAILURE(
            LoadCheckpoint(kStoredTier, static_cast<int64_t>(expected.size()),
                           restored_status));
        ASSERT_EQ(restored_status, expected_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        for (size_t i = 0; i < expected.size(); ++i) {
            SCOPED_TRACE(i);
            const Position position = static_cast<Position>(i);
            const auto &record = expected[i];
            if (Db().GetValueFromLoaded != nullptr) {
                ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                          record.value);
            }
            if (Db().GetRemotenessFromLoaded != nullptr) {
                ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                          record.remoteness);
            }
            if (Db().GetNumUndecidedChildren != nullptr) {
                ASSERT_EQ(Db().GetNumUndecidedChildren(position),
                          record.value == kUndecided ? record.remoteness : 0);
            }
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// A regular checkpoint can be restored after releasing a concurrent tier.
TEST_P(DatabaseTest, ComponentCheckpointLoadAfterConcurrentTierRelease) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> expected = {{kWin, 7}};
        const std::vector<unsigned char> saved_status = {42};
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, expected, saved_status));

        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(
            kMissingTier, {{kLose, 3}}, Db().CreateConcurrentSolvingTier));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());

        std::vector<unsigned char> restored_status(saved_status.size(), 0);
        ASSERT_NO_FATAL_FAILURE(
            LoadCheckpoint(kStoredTier, 1, restored_status));
        EXPECT_EQ(restored_status, saved_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
    }));
}

// Unsaved changes to records and the caller's status buffer cannot alter A.
TEST_P(DatabaseTest, ComponentCheckpointRestoresSavedSnapshot) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> saved = {
            {kUndecided, 7},        {kLose, 0}, {kDraw, 1},
            {kTie, kRemotenessMax}, {kWin, 7},  {kUndecided, kRemotenessMax},
            {kUndecided, 0}};
        const std::vector<ExpectedRecord> unsaved = {{kWin, kRemotenessMax},
                                                     {kUndecided, 2},
                                                     {kTie, 7},
                                                     {kLose, 3},
                                                     {kDraw, 0},
                                                     {kUndecided, 1},
                                                     {kWin, 1}};
        const std::vector<unsigned char> saved_status = {0x00, 0xff, 0x19, 0x7f,
                                                         0x00, 0x80, 0xa5};
        auto status = saved_status;
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, saved));
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_EQ(status, saved_status);
        ASSERT_EQ(unsaved.size(), saved.size());
        for (size_t i = 0; i < unsaved.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(
                WriteRecord(static_cast<Position>(i), unsaved[i]));
        }
        for (auto &byte : status) {
            byte = static_cast<unsigned char>(byte ^ 0x5a);
        }
        ASSERT_NE(status, saved_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(unsaved));
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        std::vector<unsigned char> restored_status(saved_status.size(), 0xc7);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(saved.size()), restored_status));
        ASSERT_EQ(restored_status, saved_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(saved));
        if (Db().GetNumUndecidedChildren != nullptr) {
            for (size_t i = 0; i < saved.size(); ++i) {
                SCOPED_TRACE(i);
                ASSERT_EQ(
                    Db().GetNumUndecidedChildren(static_cast<Position>(i)),
                    saved[i].value == kUndecided ? saved[i].remoteness : 0);
            }
        }
    }));
}

// Saving B supersedes A's complete records and differently sized binary status.
TEST_P(DatabaseTest, ComponentCheckpointLatestSaveWins) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> first = {
            {kUndecided, 7},        {kLose, 0}, {kDraw, 1},
            {kTie, kRemotenessMax}, {kWin, 7},  {kUndecided, kRemotenessMax},
            {kUndecided, 0}};
        const std::vector<ExpectedRecord> latest = {{kWin, kRemotenessMax},
                                                    {kUndecided, 2},
                                                    {kTie, 7},
                                                    {kLose, 3},
                                                    {kDraw, 0},
                                                    {kUndecided, 1},
                                                    {kWin, 1}};
        const std::vector<unsigned char> expected_first_status = {
            0x00, 0xff, 0x19, 0x7f, 0x00, 0x80, 0xa5};
        const std::vector<unsigned char> expected_latest_status = {
            0xff, 0x00, 0x80, 0x01, 0x7f, 0xc7, 0x00, 0x91, 0x00,
            0xa5, 0xfe, 0x03, 0x10, 0x00, 0x7e, 0x81, 0x37};
        auto first_status = expected_first_status;
        auto latest_status = expected_latest_status;
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, first));
        ASSERT_EQ(Db().CheckpointSave(first_status.data(), first_status.size()),
                  kSuccess);
        ASSERT_EQ(first_status, expected_first_status);
        ASSERT_EQ(latest.size(), first.size());
        for (size_t i = 0; i < latest.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(
                WriteRecord(static_cast<Position>(i), latest[i]));
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(latest));
        ASSERT_EQ(
            Db().CheckpointSave(latest_status.data(), latest_status.size()),
            kSuccess);
        ASSERT_EQ(latest_status, expected_latest_status);
        ASSERT_EQ(first_status, expected_first_status);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        std::vector<unsigned char> restored_status(
            expected_latest_status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(latest.size()), restored_status));
        ASSERT_EQ(restored_status, expected_latest_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(latest));
        if (Db().GetNumUndecidedChildren != nullptr) {
            for (size_t i = 0; i < latest.size(); ++i) {
                SCOPED_TRACE(i);
                ASSERT_EQ(
                    Db().GetNumUndecidedChildren(static_cast<Position>(i)),
                    latest[i].value == kUndecided ? latest[i].remoteness : 0);
            }
        }
    }));
}

// A regular checkpoint restores its exact progress after a complete restart.
TEST_P(DatabaseTest, ComponentCheckpointSurvivesReinitialization) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize(GetTestTierName));
        const std::vector<ExpectedRecord> records = {
            {kUndecided, kRemotenessMax},
            {kLose, 0},
            {kDraw, 1},
            {kTie, kRemotenessMax},
            {kWin, 7},
            {kUndecided, 3},
            {kUndecided, 0}};
        std::vector<unsigned char> status = {0x13, 0x00, 0xff, 0x47, 0x80};
        const auto saved_status = status;
        ASSERT_NO_FATAL_FAILURE(
            CreateAndPopulate(kStoredTier, records, Db().CreateSolvingTier));
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_EQ(status, saved_status);
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        // Finalize releases the still-active tier; no explicit free is needed.
        Finalize();
        ASSERT_NO_FATAL_FAILURE(Initialize(GetTestTierName));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        std::vector<unsigned char> restored_status(saved_status.size(), 0xa5);
        ASSERT_NO_FATAL_FAILURE(
            LoadCheckpoint(kStoredTier, static_cast<int64_t>(records.size()),
                           restored_status));
        ASSERT_EQ(restored_status, saved_status);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            const Position position = static_cast<Position>(i);
            const auto &record = records[i];
            if (Db().GetValueFromLoaded != nullptr) {
                ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, position),
                          record.value);
            }
            if (Db().GetRemotenessFromLoaded != nullptr) {
                ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, position),
                          record.remoteness);
            }
            if (Db().GetNumUndecidedChildren != nullptr) {
                ASSERT_EQ(Db().GetNumUndecidedChildren(position),
                          record.value == kUndecided ? record.remoteness : 0);
            }
        }
    }));
}

// A removed checkpoint cannot initialize a tier or overwrite the output status.
TEST_P(DatabaseTest, ComponentCheckpointRemoveThenLoad) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointRemove);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 7}, {kLose, 0}, {kWin, kRemotenessMax}};
        const std::vector<unsigned char> saved_status = {0x13, 0x00, 0xff, 0x47,
                                                         0x80};
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, records, saved_status));
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        ASSERT_EQ(Db().CheckpointRemove(kStoredTier), kSuccess);
        ASSERT_FALSE(Db().CheckpointExists(kStoredTier));
        std::vector<unsigned char> output(saved_status.size(), 0xa5);
        const auto sentinel = output;
        // Missing-load failure explicitly promises no state changes.
        StopAfterError();
        ASSERT_NE(Db().CheckpointLoad(kStoredTier,
                                      static_cast<int64_t>(records.size()),
                                      output.data(), output.size()),
                  kSuccess);
        EXPECT_EQ(output, sentinel);
        EXPECT_FALSE(Db().IsTierLoaded(kStoredTier));
    }));
}

// Saving progress alone leaves a fresh tier without a completed archive.
TEST_P(DatabaseTest, ComponentCheckpointDoesNotMarkSolvedFreshTier) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(TierStatus);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> records = {
            {kUndecided, kRemotenessMax},
            {kLose, 0},
            {kDraw, 1},
            {kTie, kRemotenessMax},
            {kWin, 7}};
        std::vector<unsigned char> status = {0x13, 0x00, 0xff, 0x47, 0x80};
        const auto saved_status = status;
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_EQ(status, saved_status);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        if (Db().CheckpointExists != nullptr) {
            ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        }
    }));
}

// Saving different progress preserves an existing completed archive and status.
TEST_P(DatabaseTest, ComponentCheckpointDoesNotMarkSolvedExistingArchive) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> archive = {
            {kUndecided, 0},
            {kLose, 1},
            {kDraw, kRemotenessMax / 2},
            {kTie, kRemotenessMax},
            {kWin, 7}};
        const std::vector<ExpectedRecord> progress = {{kWin, kRemotenessMax},
                                                      {kUndecided, 7},
                                                      {kTie, 0},
                                                      {kLose, 3},
                                                      {kDraw, 1}};
        ASSERT_EQ(archive.size(), progress.size());
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, archive));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, progress));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        std::vector<unsigned char> status = {0x13, 0x00, 0xff, 0x47, 0x80};
        const auto saved_status = status;
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_EQ(status, saved_status);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().CheckpointExists != nullptr) {
            ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().ProbeInit != nullptr && Db().ProbeDestroy != nullptr &&
            (Db().ProbeValue != nullptr || Db().ProbeRemoteness != nullptr)) {
            ASSERT_NO_FATAL_FAILURE(InitializeProbe());
            for (size_t i = 0; i < archive.size(); ++i) {
                SCOPED_TRACE(i);
                const TierPosition position = {kStoredTier,
                                               static_cast<Position>(i)};
                if (Db().ProbeValue != nullptr) {
                    ASSERT_EQ(Db().ProbeValue(Probe(), position),
                              archive[i].value);
                }
                if (Db().ProbeRemoteness != nullptr) {
                    ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                              archive[i].remoteness);
                }
            }
            ASSERT_NO_FATAL_FAILURE(DestroyProbe());
        }
    }));
}

// Distinct tiers retain their own checkpoint data through varied release order.
TEST_P(DatabaseTest, ComponentCheckpointIndependentTiers) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(CheckpointRemove);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const Tier tiers[] = {kStoredTier, kMissingTier, 47};
        const std::vector<std::vector<ExpectedRecord>> records = {
            {{kUndecided, 7},
             {kLose, 0},
             {kDraw, kRemotenessMax / 2},
             {kTie, kRemotenessMax},
             {kWin, 1}},
            {{kWin, kRemotenessMax}, {kUndecided, 1}, {kLose, 5}},
            {{kTie, 0},
             {kDraw, kRemotenessMax},
             {kUndecided, kRemotenessMax},
             {kLose, 23},
             {kWin, 3},
             {kUndecided, 0},
             {kTie, 7}}};
        const std::vector<std::vector<unsigned char>> statuses = {
            {0x00, 0xa1, 0x00, 0xff},
            {0xe2, 0x00, 0x33, 0x55, 0xff, 0x81, 0x00},
            {0xff}};
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(tiers[i]);
            ASSERT_FALSE(Db().CheckpointExists(tiers[i]));
            auto input_status = statuses[i];
            ASSERT_NO_FATAL_FAILURE(
                SaveCheckpoint(tiers[i], records[i], input_status));
            ASSERT_EQ(input_status, statuses[i]);
        }
        bool exists[] = {true, true, true};
        // Restore and remove B, C, A, rather than the A, B, C save order.
        for (size_t index : {1u, 2u, 0u}) {
            const Tier tier = tiers[index];
            SCOPED_TRACE(tier);
            for (size_t i = 0; i < records.size(); ++i) {
                ASSERT_EQ(Db().CheckpointExists(tiers[i]), exists[i]);
                if (Db().IsTierLoaded != nullptr) {
                    ASSERT_FALSE(Db().IsTierLoaded(tiers[i]));
                }
            }
            ASSERT_TRUE(Db().CheckpointExists(tier));
            std::vector<unsigned char> restored(statuses[index].size(), 0x5a);
            ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
                tier, static_cast<int64_t>(records[index].size()), restored));
            ASSERT_EQ(restored, statuses[index]);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(records[index]));
            if (Db().IsTierLoaded != nullptr) {
                for (size_t i = 0; i < records.size(); ++i) {
                    ASSERT_EQ(Db().IsTierLoaded(tiers[i]), i == index);
                }
            }
            for (size_t i = 0; i < records[index].size(); ++i) {
                const Position position = static_cast<Position>(i);
                SCOPED_TRACE(position);
                if (Db().GetValueFromLoaded != nullptr) {
                    ASSERT_EQ(Db().GetValueFromLoaded(tier, position),
                              records[index][i].value);
                }
                if (Db().GetRemotenessFromLoaded != nullptr) {
                    ASSERT_EQ(Db().GetRemotenessFromLoaded(tier, position),
                              records[index][i].remoteness);
                }
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_FALSE(Db().IsTierLoaded(tier));
            }
            ASSERT_EQ(Db().CheckpointRemove(tier), kSuccess);
            exists[index] = false;
            for (size_t i = 0; i < records.size(); ++i) {
                ASSERT_EQ(Db().CheckpointExists(tiers[i]), exists[i]);
            }
        }
    }));
}

// Restored progress supports normal record operations and a permanent archive.
TEST_P(DatabaseTest, ComponentCheckpointResumeAndFinish) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kUndecided, 7}, {kUndecided, kRemotenessMax},
            {kUndecided, 0}, {kLose, 0},
            {kDraw, 1},      {kTie, kRemotenessMax},
            {kWin, 7}};
        const std::vector<unsigned char> status = {0x00, 0x01, 0xff, 0x42,
                                                   0x80, 0x00, 0x93};
        auto input_status = status;
        ASSERT_NO_FATAL_FAILURE(
            SaveCheckpoint(kStoredTier, expected, input_status));
        ASSERT_EQ(input_status, status);
        ASSERT_TRUE(Db().CheckpointExists(kStoredTier));
        std::vector<unsigned char> restored(status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kStoredTier, static_cast<int64_t>(expected.size()), restored));
        ASSERT_EQ(restored, status);
        const auto check = [&] {
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            for (size_t i = 0; i < expected.size(); ++i) {
                SCOPED_TRACE(i);
                ASSERT_EQ(
                    Db().GetNumUndecidedChildren(static_cast<Position>(i)),
                    expected[i].value == kUndecided ? expected[i].remoteness
                                                    : 0);
            }
        };
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);

        ASSERT_EQ(Db().DecrementNumUndecidedChildren(0), 7);
        expected[0].remoteness = 6;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(1), kRemotenessMax);
        expected[1].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(2), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(0, kLose), kSuccess);
        expected[0].value = kLose;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(0, 0), kSuccess);
        expected[0].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(1, kWin, kRemotenessMax), kSuccess);
        expected[1] = {kWin, kRemotenessMax};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_TRUE(Db().MaximizeValueRemoteness(4, kTie, 3, ComparePairs));
        expected[4] = {kTie, 3};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_FALSE(Db().MaximizeValueRemoteness(4, kDraw, kRemotenessMax,
                                                  ComparePairs));
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(2, kWin), kSuccess);
        expected[2].value = kWin;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(3, kRemotenessMax), kSuccess);
        expected[3].remoteness = kRemotenessMax;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(5, kUndecided, 3), kSuccess);
        expected[5] = {kUndecided, 3};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(5), 3);
        expected[5].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(5, 1), kSuccess);
        expected[5].remoteness = 1;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(5), 1);
        expected[5].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(5, kTie), kSuccess);
        expected[5].value = kTie;
        ASSERT_NO_FATAL_FAILURE(check());
        // Explicitly retain an unreachable undecided record in the archive.
        ASSERT_EQ(Db().SetValueRemoteness(2, kUndecided, 0), kSuccess);
        expected[2] = {kUndecided, 0};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_TRUE(Db().MaximizeValueRemoteness(6, kWin, kRemotenessMax,
                                                 ComparePairs));
        expected[6] = {kWin, kRemotenessMax};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(6), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(6), 0);
        ASSERT_NO_FATAL_FAILURE(check());

        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, expected));
    }));
}

// Loading exposes exact values; unloading ends with the documented error read.
TEST_P(DatabaseTest, ComponentLoadReadUnloadValue) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0},
            {kLose, 1},
            {kDraw, kRemotenessMax / 2},
            {kTie, kRemotenessMax},
            {kWin, 7},
            {kUndecided, kRemotenessMax},
            {kWin, 0}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(records.size())));
        ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(
                Db().GetValueFromLoaded(kStoredTier, static_cast<Position>(i)),
                records[i].value);
        }
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        StopAfterError();
        ASSERT_EQ(Db().GetValueFromLoaded(kStoredTier, 0), kErrorValue);
    }));
}

// The remoteness path has its own terminal unloaded-tier error observation.
TEST_P(DatabaseTest, ComponentLoadReadUnloadRemoteness) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0},
            {kLose, 1},
            {kDraw, kRemotenessMax / 2},
            {kTie, kRemotenessMax},
            {kWin, 7},
            {kUndecided, kRemotenessMax},
            {kWin, 0}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(records.size())));
        ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(i);
            ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier,
                                                   static_cast<Position>(i)),
                      records[i].remoteness);
        }
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        StopAfterError();
        ASSERT_EQ(Db().GetRemotenessFromLoaded(kStoredTier, 0),
                  kErrorRemoteness);
    }));
}

// Read-only archives remain distinct while either solving mode is modified.
TEST_P(DatabaseTest, ComponentLoadedTiersAndSolvingTier) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingModes([&] {
        constexpr Tier kSolvingTier = 47;
        const std::vector<ExpectedRecord> first = {{kUndecided, 0},
                                                   {kLose, 1},
                                                   {kDraw, kRemotenessMax / 2},
                                                   {kTie, kRemotenessMax},
                                                   {kWin, 7}};
        const std::vector<ExpectedRecord> second = {
            {kWin, kRemotenessMax}, {kUndecided, 3}, {kLose, 0}};
        std::vector<ExpectedRecord> solving = {{kDraw, 13},
                                               {kUndecided, kRemotenessMax},
                                               {kLose, 0},
                                               {kWin, 7},
                                               {kTie, 1},
                                               {kUndecided, 0},
                                               {kWin, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kMissingTier, static_cast<int64_t>(second.size())));
        ASSERT_NO_FATAL_FAILURE(
            LoadResidentTier(kStoredTier, static_cast<int64_t>(first.size())));
        ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        ASSERT_TRUE(Db().IsTierLoaded(kMissingTier));
        ASSERT_FALSE(Db().IsTierLoaded(kSolvingTier));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kMissingTier, second));

        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kSolvingTier, solving));
        const auto check = [&] {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
            ASSERT_TRUE(Db().IsTierLoaded(kMissingTier));
            ASSERT_TRUE(Db().IsTierLoaded(kSolvingTier));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(solving));
            ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kSolvingTier, solving));
            ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kStoredTier, first));
            ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kMissingTier, second));
        };
        ASSERT_NO_FATAL_FAILURE(check());
        for (int pass = 0; pass < kNumValues; ++pass) {
            SCOPED_TRACE(pass);
            for (Position position : {0, 3, 6}) {
                SCOPED_TRACE(position);
                const ExpectedRecord replacement = {
                    kLegalValues[(static_cast<int>(position) + pass) %
                                 kNumValues],
                    kRepresentativeRemotenesses[(position + pass) % 4]};
                ASSERT_NO_FATAL_FAILURE(WriteRecord(position, replacement));
                solving[position] = replacement;
                ASSERT_NO_FATAL_FAILURE(check());
            }
        }

        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_FALSE(Db().IsTierLoaded(kSolvingTier));
        ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        ASSERT_TRUE(Db().IsTierLoaded(kMissingTier));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        ASSERT_TRUE(Db().IsTierLoaded(kMissingTier));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kMissingTier));
        ASSERT_FALSE(Db().IsTierLoaded(kMissingTier));
        ASSERT_FALSE(Db().IsTierLoaded(kSolvingTier));
    }));
}

// Unloading varied tier sizes preserves every remaining resident archive.
TEST_P(DatabaseTest, ComponentUnloadPreservesOtherTiers) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const Tier tiers[] = {kStoredTier, kMissingTier, 47};
        const std::vector<std::vector<ExpectedRecord>> records = {
            {{kUndecided, 0},
             {kLose, 1},
             {kDraw, kRemotenessMax / 2},
             {kTie, kRemotenessMax},
             {kWin, 7}},
            {{kWin, kRemotenessMax}, {kUndecided, 3}, {kLose, 0}},
            {{kTie, 0},
             {kDraw, kRemotenessMax},
             {kUndecided, kRemotenessMax},
             {kLose, 23},
             {kWin, 3},
             {kUndecided, 0},
             {kTie, 7}}};
        for (size_t i = 0; i < records.size(); ++i) {
            SCOPED_TRACE(tiers[i]);
            ASSERT_NO_FATAL_FAILURE(SaveTier(tiers[i], records[i]));
            ASSERT_FALSE(Db().IsTierLoaded(tiers[i]));
        }
        // Load C, A, B and release B, C, A to exercise independent residency.
        bool resident[] = {false, false, false};
        const auto check = [&] {
            for (size_t i = 0; i < records.size(); ++i) {
                SCOPED_TRACE(tiers[i]);
                ASSERT_EQ(Db().IsTierLoaded(tiers[i]), resident[i]);
                if (resident[i]) {
                    ASSERT_NO_FATAL_FAILURE(
                        AssertLoadedRecords(tiers[i], records[i]));
                }
                if (Db().TierStatus != nullptr) {
                    ASSERT_EQ(Db().TierStatus(tiers[i]), kDbTierStatusSolved);
                }
            }
        };
        for (size_t index : {2u, 0u, 1u}) {
            SCOPED_TRACE(index);
            ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
                tiers[index], static_cast<int64_t>(records[index].size())));
            resident[index] = true;
            ASSERT_NO_FATAL_FAILURE(check());
        }
        for (size_t index : {1u, 2u, 0u}) {
            SCOPED_TRACE(index);
            ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(tiers[index]));
            resident[index] = false;
            ASSERT_NO_FATAL_FAILURE(check());
        }
    }));
}

// All three public record views match the same explicitly seeded archive.
TEST_P(DatabaseTest, ComponentFlushLoadAndProbeAgree) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto records = AllRecords();
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(records.size())));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
    }));
}

// One probe reads every seeded pair in several public request orders.
TEST_P(DatabaseTest, ComponentProbeReadOrders) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_PROBE_READER();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const auto expected = AllRecords();
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, expected));
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        const auto read = [&](Position position) {
            SCOPED_TRACE(position);
            const TierPosition target = {kStoredTier, position};
            if (Db().ProbeValue != nullptr) {
                ASSERT_EQ(Db().ProbeValue(Probe(), target),
                          expected[position].value);
            }
            if (Db().ProbeRemoteness != nullptr) {
                ASSERT_EQ(Db().ProbeRemoteness(Probe(), target),
                          expected[position].remoteness);
            }
        };
        std::vector<Position> positions;
        positions.reserve(expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            positions.push_back(static_cast<Position>(i));
        }
        {
            SCOPED_TRACE("Forward");
            for (Position position : positions) {
                ASSERT_NO_FATAL_FAILURE(read(position));
            }
        }
        {
            SCOPED_TRACE("Reverse");
            for (auto position = positions.rbegin();
                 position != positions.rend(); ++position) {
                ASSERT_NO_FATAL_FAILURE(read(*position));
            }
        }
        {
            SCOPED_TRACE("Repeated");
            for (Position position : positions) {
                ASSERT_NO_FATAL_FAILURE(read(position));
                ASSERT_NO_FATAL_FAILURE(read(position));
            }
        }
        {
            constexpr unsigned kShuffleSeed = 0x4C0FFEEu;
            SCOPED_TRACE(::testing::Message()
                         << "Shuffle seed " << kShuffleSeed);
            std::mt19937 generator(kShuffleSeed);
            std::shuffle(positions.begin(), positions.end(), generator);
            for (Position position : positions) {
                ASSERT_NO_FATAL_FAILURE(read(position));
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Getter order and tier changes must not reuse another logical record's fields.
TEST_P(DatabaseTest, ComponentProbeTierAndGetterSwitching) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const Tier tiers[] = {kStoredTier, kMissingTier, 47};
        std::vector<std::vector<ExpectedRecord>> expected(3);
        for (int i = 0; i < 17; ++i) {
            expected[0].push_back({kLegalValues[i % kNumValues],
                                   (i * 97) % (kRemotenessMax + 1)});
        }
        for (int i = 0; i < 5; ++i) {
            expected[1].push_back(
                {kLegalValues[(i + 2) % kNumValues], kRemotenessMax - i});
        }
        for (int i = 0; i < 33; ++i) {
            expected[2].push_back({kLegalValues[(i + 4) % kNumValues],
                                   (i * 53 + 17) % (kRemotenessMax + 1)});
        }
        for (size_t i = 0; i < expected.size(); ++i) {
            SCOPED_TRACE(tiers[i]);
            ASSERT_NO_FATAL_FAILURE(SaveTier(tiers[i], expected[i]));
        }
        ASSERT_NO_FATAL_FAILURE(InitializeProbe());
        // Adjacent calls also change getters and their target tier or position.
        for (int repeat = 0; repeat < 2; ++repeat) {
            ASSERT_EQ(Db().ProbeValue(Probe(), {tiers[0], 0}),
                      expected[0][0].value);
        }
        ASSERT_EQ(Db().ProbeRemoteness(Probe(), {tiers[1], 4}),
                  expected[1][4].remoteness);
        ASSERT_EQ(Db().ProbeValue(Probe(), {tiers[1], 0}),
                  expected[1][0].value);
        ASSERT_EQ(Db().ProbeRemoteness(Probe(), {tiers[1], 1}),
                  expected[1][1].remoteness);
        ASSERT_EQ(Db().ProbeRemoteness(Probe(), {tiers[2], 32}),
                  expected[2][32].remoteness);
        ASSERT_EQ(Db().ProbeValue(Probe(), {tiers[0], 16}),
                  expected[0][16].value);
        const struct {
            size_t tier_index;
            Position position;
        } requests[] = {{0, 0},  {1, 0}, {2, 0},  {0, 8}, {2, 32}, {1, 4},
                        {2, 16}, {1, 2}, {0, 16}, {1, 1}, {2, 1},  {0, 1},
                        {2, 0},  {1, 0}, {0, 0},  {1, 4}, {0, 16}, {2, 32}};
        for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); ++i) {
            SCOPED_TRACE(i);
            const auto &request = requests[i];
            const TierPosition target = {tiers[request.tier_index],
                                         request.position};
            const auto &record = expected[request.tier_index][request.position];
            if (i % 2 == 0) {
                ASSERT_EQ(Db().ProbeValue(Probe(), target), record.value);
                ASSERT_EQ(Db().ProbeRemoteness(Probe(), target),
                          record.remoteness);
            } else {
                ASSERT_EQ(Db().ProbeRemoteness(Probe(), target),
                          record.remoteness);
                ASSERT_EQ(Db().ProbeValue(Probe(), target), record.value);
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe());
    }));
}

// Independent probe objects retain their own state across sequential reads.
TEST_P(DatabaseTest, ComponentIndependentProbes) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_PROBE_READER();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const Tier tiers[] = {kStoredTier, kMissingTier, 47};
        const size_t sizes[] = {5, 17, 31};
        std::vector<std::vector<ExpectedRecord>> records(3);
        for (size_t tier = 0; tier < records.size(); ++tier) {
            for (size_t i = 0; i < sizes[tier]; ++i) {
                records[tier].push_back(
                    {kLegalValues[(i + tier + 1) % kNumValues],
                     static_cast<int>((i * 53 + tier * 211 + 7) %
                                      (kRemotenessMax + 1))});
            }
            ASSERT_NO_FATAL_FAILURE(SaveTier(tiers[tier], records[tier]));
        }
        for (size_t probe = 0; probe < 3; ++probe) {
            ASSERT_NO_FATAL_FAILURE(InitializeProbe(probe));
        }
        const auto read = [&](size_t probe, size_t tier, size_t index) {
            SCOPED_TRACE(::testing::Message()
                         << "Probe " << probe << ", tier " << tiers[tier]
                         << ", index " << index);
            const TierPosition position = {tiers[tier],
                                           static_cast<Position>(index)};
            if (Db().ProbeValue != nullptr) {
                ASSERT_EQ(Db().ProbeValue(Probe(probe), position),
                          records[tier][index].value);
            }
            if (Db().ProbeRemoteness != nullptr) {
                ASSERT_EQ(Db().ProbeRemoteness(Probe(probe), position),
                          records[tier][index].remoteness);
            }
        };
        // Populate distinct probe state, then switch tiers independently.
        for (size_t probe = 0; probe < 3; ++probe) {
            ASSERT_NO_FATAL_FAILURE(
                read(probe, probe, records[probe].size() - 1));
        }
        for (size_t step = 0; step < 18; ++step) {
            for (size_t probe = 0; probe < 3; ++probe) {
                const size_t tier = (step + probe) % records.size();
                const size_t index = (step * 7 + probe) % records[tier].size();
                ASSERT_NO_FATAL_FAILURE(read(probe, tier, index));
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe(1));
        for (size_t step = 0; step < 32; ++step) {
            for (size_t probe : {0u, 2u}) {
                const size_t tier = (step + probe) % records.size();
                const size_t size = records[tier].size();
                const size_t index = step % 3 == 0 ? 0
                                     : step % 3 == 1
                                         ? size - 1
                                         : (step * 11 + probe) % size;
                ASSERT_NO_FATAL_FAILURE(read(probe, tier, index));
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe(0));
        // The last surviving probe still reads every record in every tier.
        for (size_t tier = 0; tier < records.size(); ++tier) {
            for (size_t i = records[tier].size(); i > 0; --i) {
                ASSERT_NO_FATAL_FAILURE(read(2, tier, i - 1));
            }
        }
        ASSERT_NO_FATAL_FAILURE(DestroyProbe(2));
    }));
}

// Repeated probe lifetimes require only permanent data after solving memory
// frees.
TEST_P(DatabaseTest, ComponentProbeAfterMemoryRelease) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_PROBE_READER();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        std::vector<ExpectedRecord> records;
        for (int i = 0; i < 17; ++i) {
            records.push_back({kLegalValues[i % kNumValues],
                               kRepresentativeRemotenesses[i % 4]});
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        for (size_t cycle = 0; cycle < 8; ++cycle) {
            SCOPED_TRACE(cycle);
            ASSERT_NO_FATAL_FAILURE(InitializeProbe());
            for (size_t step = 0; step < records.size(); ++step) {
                // Five is coprime with seventeen, so each cycle visits every
                // record.
                const size_t index = (cycle + step * 5) % records.size();
                SCOPED_TRACE(index);
                const TierPosition position = {kStoredTier,
                                               static_cast<Position>(index)};
                if (Db().ProbeValue != nullptr) {
                    ASSERT_EQ(Db().ProbeValue(Probe(), position),
                              records[index].value);
                }
                if (Db().ProbeRemoteness != nullptr) {
                    ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                              records[index].remoteness);
                }
            }
            ASSERT_NO_FATAL_FAILURE(DestroyProbe());
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
            }
        }
    }));
}

// One buffer produces a normal archive before the segment context is released.
TEST_P(DatabaseTest, ComponentSegmentationMinimalLifecycle) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        const auto records = SegmentStorageRecords(0);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(records.size()), 1),
                  kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// Reusing one buffer preserves each separately saved segment in index order.
TEST_P(DatabaseTest, ComponentSegmentationReusesOneBufferForManySegments) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        constexpr int kNumSegments = 7;
        std::vector<ExpectedRecord> expected;
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
        for (int segment = 0; segment < kNumSegments; ++segment) {
            SCOPED_TRACE(segment);
            const auto records = SegmentStorageRecords(segment + 1);
            expected.insert(expected.end(), records.begin(), records.end());
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            if (Db().segmentation.GetValue != nullptr &&
                Db().segmentation.GetRemoteness != nullptr) {
                ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, records));
            }
            ASSERT_EQ(Db().segmentation.Flush(0, segment), kSuccess);
        }
        // Unflushed reuse must not replace any of the seven saved segments.
        ASSERT_NO_FATAL_FAILURE(
            WriteSegmentBuffer(0, SegmentStorageRecords(99)));
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(expected.size()), kNumSegments),
                  kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, expected));
    }));
}

// The normal solved status changes only after successful consolidation.
TEST_P(DatabaseTest, ComponentSegmentationTracksTierStatus) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        const auto records = SegmentStorageRecords(1);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(records.size()), 1),
                  kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
    }));
}

// Incomplete and complete saved segment sets remain unsolved until
// consolidation.
TEST_P(DatabaseTest, ComponentSegmentationIntermediateStatus) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        constexpr int kNumSegments = 3;
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
        // Save the interior segment first, then complete the consecutive set.
        for (int segment : {1, 0, 2}) {
            SCOPED_TRACE(segment);
            ASSERT_NO_FATAL_FAILURE(
                WriteSegmentBuffer(0, SegmentStorageRecords(segment + 1)));
            ASSERT_EQ(Db().segmentation.Flush(0, segment), kSuccess);
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        }
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(kNumSegments) * kSegmentSize,
                      kNumSegments),
                  kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
    }));
}

// Alternating buffer updates preserve every other buffer and each saved
// segment.
TEST_P(DatabaseTest, ComponentSegmentationKeepsMultipleBuffersIndependent) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(2, [&](int maximum) {
        const int count = std::min(maximum, 3);
        const int num_segments = 2 * count;
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
        std::vector<std::vector<ExpectedRecord>> buffers;
        for (int buffer = 0; buffer < count; ++buffer) {
            buffers.push_back(SegmentStorageRecords(buffer + 1));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(buffer, buffers.back()));
        }
        const auto check = [&] {
            for (int buffer = 0; buffer < count; ++buffer) {
                SCOPED_TRACE(buffer);
                ASSERT_NO_FATAL_FAILURE(
                    AssertSegmentBuffer(buffer, buffers[buffer]));
            }
        };
        ASSERT_NO_FATAL_FAILURE(check());
        std::vector<ExpectedRecord> archive;
        for (int segment = 0; segment < num_segments; ++segment) {
            SCOPED_TRACE(segment);
            const int source = (segment + 1) % count;
            const auto next = SegmentStorageRecords(segment + 10);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(source, next));
            buffers[source] = next;
            ASSERT_NO_FATAL_FAILURE(check());
            ASSERT_EQ(Db().segmentation.Flush(source, segment), kSuccess);
            archive.insert(archive.end(), next.begin(), next.end());
            ASSERT_NO_FATAL_FAILURE(check());
        }
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(archive.size()), num_segments),
                  kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, archive));
    }));
}

// A saved segment can be restored, changed, and saved under another index.
TEST_P(DatabaseTest, ComponentSegmentationLoadModifyAndResave) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
        const auto original = SegmentStorageRecords(1);
        const auto overwritten = SegmentStorageRecords(2);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, original));
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, overwritten));
        ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, overwritten));
        ASSERT_EQ(Db().segmentation.Load(0, 0), kSuccess);
        ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, original));
        auto modified = original;
        const struct {
            int64_t offset;
            ExpectedRecord record;
        } changes[] = {{0, {kWin, 0}},
                       {kSegmentSize / 2, {kUndecided, kRemotenessMax}},
                       {kSegmentSize - 1, {kLose, 17}}};
        for (const auto &change : changes) {
            SCOPED_TRACE(change.offset);
            Db().segmentation.SetValueRemoteness(0, change.offset,
                                                 change.record.value,
                                                 change.record.remoteness);
            modified[change.offset] = change.record;
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, modified));
        }
        ASSERT_EQ(Db().segmentation.Flush(0, 1), kSuccess);
        ASSERT_NO_FATAL_FAILURE(
            WriteSegmentBuffer(0, SegmentStorageRecords(3)));
        ASSERT_EQ(Db().segmentation.Load(0, 0), kSuccess);
        ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, original));
        ASSERT_EQ(Db().segmentation.Load(0, 1), kSuccess);
        ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, modified));
        std::vector<ExpectedRecord> archive = original;
        archive.insert(archive.end(), modified.begin(), modified.end());
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(archive.size()), 2),
                  kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, archive));
    }));
}

// Replacing segment zero preserves segment one without increasing the count.
TEST_P(DatabaseTest, ComponentSegmentationOverwriteThenConsolidate) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
        const auto first = SegmentStorageRecords(1);
        const auto second = SegmentStorageRecords(2);
        const auto replacement = SegmentStorageRecords(3);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, first));
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, second));
        ASSERT_EQ(Db().segmentation.Flush(0, 1), kSuccess);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, replacement));
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
        std::vector<ExpectedRecord> archive = replacement;
        archive.insert(archive.end(), second.begin(), second.end());
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(archive.size()), 2),
                  kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, archive));
    }));
}

// Saved segment identity is independent of its source and destination buffer.
TEST_P(DatabaseTest, ComponentSegmentationLoadsIntoDifferentBuffers) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(2, [&](int) {
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(2, kSegmentSize));
        const auto zero = SegmentStorageRecords(1);
        const auto one = SegmentStorageRecords(2);
        const auto two = SegmentStorageRecords(3);
        // All three indices belong to the intended three-segment tier.
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, two));
        ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, zero));
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, one));
        ASSERT_EQ(Db().segmentation.Flush(0, 1), kSuccess);
        std::vector<std::vector<ExpectedRecord>> buffers = {
            SegmentStorageRecords(4), SegmentStorageRecords(5)};
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, buffers[0]));
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(1, buffers[1]));
        const auto check = [&] {
            for (int buffer = 0; buffer < 2; ++buffer) {
                SCOPED_TRACE(buffer);
                ASSERT_NO_FATAL_FAILURE(
                    AssertSegmentBuffer(buffer, buffers[buffer]));
            }
        };
        ASSERT_NO_FATAL_FAILURE(check());
        const std::vector<std::vector<ExpectedRecord>> segments = {zero, one,
                                                                   two};
        const struct {
            int buffer;
            int segment;
        } loads[] = {{1, 2}, {0, 0}, {1, 1}, {0, 2}, {1, 0}, {0, 1}};
        for (const auto &load : loads) {
            SCOPED_TRACE(::testing::Message() << "Buffer " << load.buffer
                                              << ", segment " << load.segment);
            ASSERT_EQ(Db().segmentation.Load(load.buffer, load.segment),
                      kSuccess);
            buffers[load.buffer] = segments[load.segment];
            ASSERT_NO_FATAL_FAILURE(check());
        }
        std::vector<ExpectedRecord> archive;
        for (const auto &segment : segments) {
            archive.insert(archive.end(), segment.begin(), segment.end());
        }
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(archive.size()), 3),
                  kSuccess);
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, archive));
    }));
}

// The complete segment index set is independent of its fixed-seed flush order.
TEST_P(DatabaseTest, ComponentSegmentationConsolidatesOutOfOrderFlushes) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        constexpr int kSize = 7;
        constexpr int kNumSegments = 8;
        constexpr unsigned kSeed = 0x5E670D3u;
        SCOPED_TRACE(::testing::Message() << "Flush shuffle seed " << kSeed);
        const auto records =
            SegmentationWorkflowRecords(kSize * kNumSegments, 3);
        std::vector<int> order;
        for (int segment = 0; segment < kNumSegments; ++segment) {
            order.push_back(segment);
        }
        std::mt19937 generator(kSeed);
        std::shuffle(order.begin(), order.end(), generator);
        if (std::is_sorted(order.begin(), order.end())) {
            std::reverse(order.begin(), order.end());
        }
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSize));
        for (int segment : order) {
            SCOPED_TRACE(segment);
            const auto first = records.begin() + segment * kSize;
            const std::vector<ExpectedRecord> contents(first, first + kSize);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, contents));
            if (Db().segmentation.GetValue != nullptr &&
                Db().segmentation.GetRemoteness != nullptr) {
                ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, contents));
            }
            ASSERT_EQ(Db().segmentation.Flush(0, segment), kSuccess);
        }
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(records.size()), kNumSegments),
                  kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// Only the logical prefix of the final segment is written or observed.
TEST_P(DatabaseTest, ComponentSegmentationHandlesPartialFinalSegment) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        constexpr int kSize = 4;
        const auto records = SegmentationWorkflowRecords(10);
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSize));
        // Save the partial segment first, while its tail has never been
        // written.
        const std::vector<ExpectedRecord> last(records.begin() + 8,
                                               records.end());
        ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, last));
        if (Db().segmentation.GetValue != nullptr &&
            Db().segmentation.GetRemoteness != nullptr) {
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, last));
        }
        ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
        for (int segment = 0; segment < 2; ++segment) {
            SCOPED_TRACE(segment);
            const auto first = records.begin() + segment * kSize;
            const std::vector<ExpectedRecord> contents(first, first + kSize);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, contents));
            ASSERT_EQ(Db().segmentation.Flush(0, segment), kSuccess);
        }
        ASSERT_EQ(Db().segmentation.Consolidate(10, 3), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// Separate sandboxes produce the same logical records through both write APIs.
TEST_P(DatabaseTest, ComponentSegmentationMatchesNormalTierArchive) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            std::filesystem::path normal_path;
            std::filesystem::path segmented_path;
            ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(normal_path));
            ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(segmented_path));
            constexpr int kNumSegments = 3;
            const auto records =
                SegmentationWorkflowRecords(kSegmentSize * kNumSegments);
            ASSERT_NO_FATAL_FAILURE(InitializeAt(normal_path, GetTestTierName));
            ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
            ASSERT_NO_FATAL_FAILURE(
                VerifySupportedLoadedArchive(kStoredTier, records));
            Finalize();

            ASSERT_NO_FATAL_FAILURE(
                InitializeAt(segmented_path, GetTestTierName));
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            for (int segment = 0; segment < kNumSegments; ++segment) {
                SCOPED_TRACE(segment);
                const auto first = records.begin() + segment * kSegmentSize;
                const std::vector<ExpectedRecord> contents(
                    first, first + kSegmentSize);
                ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, contents));
                ASSERT_EQ(Db().segmentation.Flush(0, segment), kSuccess);
            }
            ASSERT_EQ(Db().segmentation.Consolidate(
                          static_cast<int64_t>(records.size()), kNumSegments),
                      kSuccess);
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
            ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
            ASSERT_NO_FATAL_FAILURE(
                VerifySupportedLoadedArchive(kStoredTier, records));
        },
        "No positive segment-buffer capacity."));
}

// A finished normal archive survives restarting after segment context release.
TEST_P(DatabaseTest, ComponentSegmentationPersistsAcrossDatabaseSessions) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int) {
        constexpr int kSize = 11;
        constexpr int kNumSegments = 3;
        const auto records =
            SegmentationWorkflowRecords(kSize * kNumSegments, 2);
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSize));
        for (int segment = 0; segment < kNumSegments; ++segment) {
            SCOPED_TRACE(segment);
            const auto first = records.begin() + segment * kSize;
            const std::vector<ExpectedRecord> contents(first, first + kSize);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, contents));
            ASSERT_EQ(Db().segmentation.Flush(0, segment), kSuccess);
        }
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(records.size()), kNumSegments),
                  kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        Finalize();
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
        ASSERT_NO_FATAL_FAILURE(
            VerifySupportedLoadedArchive(kStoredTier, records));
    }));
}

// Many saved segments stream through a bounded number of reused buffers.
TEST_P(DatabaseTest, ComponentSegmentationStreamingStress) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSegmentationCapacity(1, [&](int maximum) {
        constexpr int kNumSegments = 64;
        constexpr unsigned kSeed = 0x51E6E17u;
        SCOPED_TRACE(::testing::Message()
                     << "Streaming shuffle seed " << kSeed);
        const int count = std::min(maximum, 3);
        const auto records =
            SegmentationWorkflowRecords(kNumSegments * kSegmentSize, 4);
        std::vector<std::vector<ExpectedRecord>> segments;
        std::vector<int> order;
        for (int segment = 0; segment < kNumSegments; ++segment) {
            const auto first = records.begin() + segment * kSegmentSize;
            segments.emplace_back(first, first + kSegmentSize);
            order.push_back(segment);
        }
        std::mt19937 generator(kSeed);
        std::shuffle(order.begin(), order.end(), generator);
        if (std::is_sorted(order.begin(), order.end())) {
            std::reverse(order.begin(), order.end());
        }
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
        std::vector<int> buffer_segments(count, -1);
        const auto check = [&] {
            for (int buffer = 0; buffer < count; ++buffer) {
                const int segment = buffer_segments[buffer];
                if (segment >= 0) {
                    ASSERT_NO_FATAL_FAILURE(
                        AssertSegmentBuffer(buffer, segments[segment]));
                }
            }
        };
        for (int step = 0; step < kNumSegments; ++step) {
            const int segment = order[step];
            const int buffer = (step + 1) % count;
            SCOPED_TRACE(::testing::Message()
                         << "Flush step " << step << ", buffer " << buffer
                         << ", segment " << segment);
            ASSERT_NO_FATAL_FAILURE(
                WriteSegmentBuffer(buffer, segments[segment]));
            buffer_segments[buffer] = segment;
            ASSERT_NO_FATAL_FAILURE(check());
            ASSERT_EQ(Db().segmentation.Flush(buffer, segment), kSuccess);
            ASSERT_NO_FATAL_FAILURE(check());
            if (step % 7 == 6) {
                // This index was saved earlier in the same permutation.
                const int earlier = order[step / 2];
                const int destination = (buffer + 1) % count;
                ASSERT_EQ(Db().segmentation.Load(destination, earlier),
                          kSuccess);
                buffer_segments[destination] = earlier;
                ASSERT_NO_FATAL_FAILURE(check());
            }
        }
        // Every saved segment can be restored after all buffer reuse.
        for (int step = kNumSegments - 1; step >= 0; --step) {
            const int segment = order[step];
            const int buffer = step % count;
            SCOPED_TRACE(::testing::Message() << "Reload buffer " << buffer
                                              << ", segment " << segment);
            ASSERT_EQ(Db().segmentation.Load(buffer, segment), kSuccess);
            buffer_segments[buffer] = segment;
            ASSERT_NO_FATAL_FAILURE(check());
        }
        ASSERT_EQ(Db().segmentation.Consolidate(
                      static_cast<int64_t>(records.size()), kNumSegments),
                  kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// Releasing absent segment buffers leaves the ordinary solving context intact.
TEST_P(DatabaseTest,
       ComponentSegmentationFreeBuffersPreservesOrdinarySolvingTier) {
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> records = {
            {kUndecided, kRemotenessMax},
            {kLose, 0},
            {kDraw, 1},
            {kTie, kRemotenessMax / 2},
            {kWin, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        for (int repetition = 0; repetition < 2; ++repetition) {
            SCOPED_TRACE(repetition);
            ASSERT_EQ(Db().segmentation.FreeBuffers(), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
            }
        }
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// The same no-op must preserve a concurrent solving context and archive
// identity.
TEST_P(DatabaseTest,
       ComponentSegmentationFreeBuffersPreservesConcurrentSolvingTier) {
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const std::vector<ExpectedRecord> records = {
                {kUndecided, kRemotenessMax},
                {kLose, 0},
                {kDraw, 1},
                {kTie, kRemotenessMax / 2},
                {kWin, kRemotenessMax}};
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
            for (int repetition = 0; repetition < 2; ++repetition) {
                SCOPED_TRACE(repetition);
                ASSERT_EQ(Db().segmentation.FreeBuffers(), kSuccess);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
                if (Db().IsTierLoaded != nullptr) {
                    ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
                }
            }
            ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
            if (Db().TierStatus != nullptr) {
                ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
            ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
        }));
}

// A recovered regular parent preserves resident children and feeds every
// reader.
TEST_P(DatabaseTest, ComponentRecoveredSolveFeedsAllReaders) {
    REQUIRE_DATABASE_CHECKPOINT();
    REQUIRE_DATABASE_MEMBER(CheckpointExists);
    REQUIRE_DATABASE_MEMBER(CheckpointLoad);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(LoadTier);
    REQUIRE_DATABASE_MEMBER(UnloadTier);
    REQUIRE_DATABASE_MEMBER(GetValueFromLoaded);
    REQUIRE_DATABASE_MEMBER(GetRemotenessFromLoaded);
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        constexpr Tier kParent = 47;
        const std::vector<ExpectedRecord> first_child = {{kUndecided, 0},
                                                         {kLose, 0},
                                                         {kDraw, 1},
                                                         {kTie, kRemotenessMax},
                                                         {kWin, 7}};
        const std::vector<ExpectedRecord> second_child = {
            {kWin, kRemotenessMax}, {kUndecided, 7}, {kLose, 0}};
        std::vector<ExpectedRecord> expected = {
            {kUndecided, 7}, {kUndecided, kRemotenessMax}, {kLose, 0},
            {kDraw, 1},      {kTie, kRemotenessMax},       {kWin, 7},
            {kUndecided, 0}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first_child));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, second_child));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kMissingTier, static_cast<int64_t>(second_child.size())));
        ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
            kStoredTier, static_cast<int64_t>(first_child.size())));
        const auto check_children = [&] {
            ASSERT_NO_FATAL_FAILURE(
                AssertLoadedRecords(kStoredTier, first_child));
            ASSERT_NO_FATAL_FAILURE(
                AssertLoadedRecords(kMissingTier, second_child));
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
                ASSERT_TRUE(Db().IsTierLoaded(kMissingTier));
            }
        };
        ASSERT_NO_FATAL_FAILURE(check_children());
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kParent, expected));
        const auto check = [&] {
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kParent, expected));
            ASSERT_NO_FATAL_FAILURE(check_children());
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_TRUE(Db().IsTierLoaded(kParent));
            }
            for (size_t i = 0; i < expected.size(); ++i) {
                SCOPED_TRACE(i);
                ASSERT_EQ(
                    Db().GetNumUndecidedChildren(static_cast<Position>(i)),
                    expected[i].value == kUndecided ? expected[i].remoteness
                                                    : 0);
            }
        };
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(0), 7);
        expected[0].remoteness = 6;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(1), kRemotenessMax);
        expected[1].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(1, 3), kSuccess);
        expected[1].remoteness = 3;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(2, kWin), kSuccess);
        expected[2].value = kWin;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(3, 31), kSuccess);
        expected[3].remoteness = 31;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(4, kTie, 5), kSuccess);
        expected[4] = {kTie, 5};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_TRUE(Db().MaximizeValueRemoteness(5, kWin, 9, ComparePairs));
        expected[5] = {kWin, 9};
        ASSERT_NO_FATAL_FAILURE(check());

        const std::vector<unsigned char> saved_status = {
            0x00, 0xff, 0x13, 0x7f, 0x00, 0x80, 0xa5, 0x91, 0x02};
        auto status = saved_status;
        ASSERT_EQ(Db().CheckpointSave(status.data(), status.size()), kSuccess);
        ASSERT_EQ(status, saved_status);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kParent), kDbTierStatusMissing);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(check_children());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kParent));
        }
        ASSERT_TRUE(Db().CheckpointExists(kParent));
        std::vector<unsigned char> restored(saved_status.size(), 0x5a);
        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
            kParent, static_cast<int64_t>(expected.size()), restored));
        ASSERT_EQ(restored, saved_status);
        ASSERT_NO_FATAL_FAILURE(check());

        ASSERT_EQ(Db().DecrementNumUndecidedChildren(0), 6);
        expected[0].remoteness = 5;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 3);
        expected[1].remoteness = 2;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 2);
        expected[1].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(0, kLose), kSuccess);
        expected[0].value = kLose;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(0, 0), kSuccess);
        expected[0].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_TRUE(Db().MaximizeValueRemoteness(3, kWin, 1, ComparePairs));
        expected[3] = {kWin, 1};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_FALSE(Db().MaximizeValueRemoteness(3, kTie, kRemotenessMax,
                                                  ComparePairs));
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(1, kTie, 0), kSuccess);
        expected[1] = {kTie, 0};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(4, kLose), kSuccess);
        expected[4].value = kLose;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(4, kRemotenessMax), kSuccess);
        expected[4].remoteness = kRemotenessMax;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(2, kRemotenessMax), kSuccess);
        expected[2].remoteness = kRemotenessMax;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(5), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(5), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(5, kDraw, 0), kSuccess);
        expected[5] = {kDraw, 0};
        ASSERT_NO_FATAL_FAILURE(check());
        // Position 6 remains an explicitly seeded, unreachable undecided
        // record.
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kParent), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(check_children());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kParent));
        }
        ASSERT_NO_FATAL_FAILURE(
            LoadResidentTier(kParent, static_cast<int64_t>(expected.size())));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kParent, expected));
        ASSERT_NO_FATAL_FAILURE(check_children());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kParent));
        }

        if (Db().ProbeInit != nullptr && Db().ProbeDestroy != nullptr &&
            (Db().ProbeValue != nullptr || Db().ProbeRemoteness != nullptr)) {
            ASSERT_NO_FATAL_FAILURE(InitializeProbe());
            const auto probe_record = [&](Tier tier, size_t index,
                                          const ExpectedRecord &record) {
                SCOPED_TRACE(::testing::Message()
                             << "Tier " << tier << ", position " << index);
                const TierPosition position = {tier,
                                               static_cast<Position>(index)};
                if (Db().ProbeValue != nullptr) {
                    ASSERT_EQ(Db().ProbeValue(Probe(), position), record.value);
                }
                if (Db().ProbeRemoteness != nullptr) {
                    ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                              record.remoteness);
                }
            };
            for (size_t i = 0; i < expected.size(); ++i) {
                ASSERT_NO_FATAL_FAILURE(probe_record(kParent, i, expected[i]));
                const size_t first = i % first_child.size();
                ASSERT_NO_FATAL_FAILURE(
                    probe_record(kStoredTier, first, first_child[first]));
                const size_t second = i % second_child.size();
                ASSERT_NO_FATAL_FAILURE(
                    probe_record(kMissingTier, second, second_child[second]));
            }
            ASSERT_NO_FATAL_FAILURE(DestroyProbe());
        }
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kParent));
        ASSERT_NO_FATAL_FAILURE(check_children());
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kParent));
        }
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kMissingTier));
        ASSERT_NO_FATAL_FAILURE(AssertLoadedRecords(kStoredTier, first_child));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kMissingTier));
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(kStoredTier));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kParent));
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
            ASSERT_FALSE(Db().IsTierLoaded(kMissingTier));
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

}  // namespace
