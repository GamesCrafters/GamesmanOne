/**
 * @file database_component_test.cpp
 * @author OpenAI Codex
 * @brief Implementation-independent Database tests: multi-step workflows:
 * lifecycle, serial record use, and counters.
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

// Initialization and finalization work with optional path observations only.
TEST_P(DatabaseTest, ComponentBasicLifecycle) {
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
        Finalize();
        ASSERT_NO_FATAL_FAILURE(ExpectFinalizedPath());
    }));
}

// The explicit solved declaration survives a complete database restart.
TEST_P(DatabaseTest, ComponentGameSolvedDeclarationPersists) {
    REQUIRE_DATABASE_MEMBER(SetGameSolved);
    REQUIRE_DATABASE_MEMBER(GameStatus);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().GameStatus(), kDbGameStatusIncomplete);
        ASSERT_EQ(Db().SetGameSolved(), kSuccess);
        ASSERT_EQ(Db().GameStatus(), kDbGameStatusSolved);
        Finalize();
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_EQ(Db().GameStatus(), kDbGameStatusSolved);
    }));
}

// Ordinary residency is independent of the archive's solved status.
TEST_P(DatabaseTest, ComponentTierSolvedStatusLifecycle) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0}, {kUndecided, kRemotenessMax},
            {kLose, 0},      {kLose, kRemotenessMax},
            {kDraw, 0},      {kDraw, kRemotenessMax},
            {kTie, 0},       {kTie, kRemotenessMax},
            {kWin, 0},       {kWin, kRemotenessMax}};
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Concurrent-mode allocation follows the same serial status lifecycle.
TEST_P(DatabaseTest, ComponentTierSolvedStatusLifecycleConcurrent) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const std::vector<ExpectedRecord> records = {
                {kUndecided, 0}, {kUndecided, kRemotenessMax},
                {kLose, 0},      {kLose, kRemotenessMax},
                {kDraw, 0},      {kDraw, kRemotenessMax},
                {kTie, 0},       {kTie, kRemotenessMax},
                {kWin, 0},       {kWin, kRemotenessMax}};
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, records));
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
            }
            ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            if (Db().IsTierLoaded != nullptr) {
                ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
            }
        }));
}

// Restart clears actual resident tiers while preserving the saved archive.
TEST_P(DatabaseTest, ComponentLifecycleRestartsWithFreshResidency) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(IsTierLoaded);
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, 0},
            {kLose, 1},
            {kDraw, kRemotenessMax / 2},
            {kTie, kRemotenessMax},
            {kWin, 7}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, records));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        if (Db().LoadTier != nullptr) {
            ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
                kStoredTier, static_cast<int64_t>(records.size())));
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(
            kMissingTier, {{kLose, 17}, {kUndecided, kRemotenessMax}}));
        ASSERT_TRUE(Db().IsTierLoaded(kMissingTier));
        Finalize();
        ASSERT_NO_FATAL_FAILURE(ExpectFinalizedPath());
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_FALSE(Db().IsTierLoaded(kStoredTier));
        ASSERT_FALSE(Db().IsTierLoaded(kMissingTier));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
    }));
}

// Default tier naming preserves distinct tiers within the same sandbox.
TEST_P(DatabaseTest, ComponentFallbackTierNamesRoundTrip) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize(nullptr));
        const std::vector<ExpectedRecord> first = {{kUndecided, 0},
                                                   {kLose, 1},
                                                   {kDraw, kRemotenessMax / 2},
                                                   {kTie, kRemotenessMax},
                                                   {kWin, 7}};
        const std::vector<ExpectedRecord> second = {{kWin, kRemotenessMax},
                                                    {kTie, 0},
                                                    {kLose, 17},
                                                    {kDraw, 1},
                                                    {kUndecided, 3}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kMissingTier, second));
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusSolved);
        }
    }));
}

// Reusing a deterministic custom tier namer preserves both archives on restart.
TEST_P(DatabaseTest, ComponentCustomTierNamesRoundTrip) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize(GetTestTierName));
        const std::vector<ExpectedRecord> first = {{kUndecided, 0},
                                                   {kLose, 1},
                                                   {kDraw, kRemotenessMax / 2},
                                                   {kTie, kRemotenessMax},
                                                   {kWin, 7}};
        const std::vector<ExpectedRecord> second = {{kWin, kRemotenessMax},
                                                    {kTie, 0},
                                                    {kLose, 17},
                                                    {kDraw, 1},
                                                    {kUndecided, 3}};
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, second));
        Finalize();
        ASSERT_NO_FATAL_FAILURE(Initialize(GetTestTierName));
        ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kMissingTier, second));
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, first));
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusSolved);
        }
    }));
}

// Independent sandboxes preserve contrasting records and distinct tier status.
TEST_P(DatabaseTest, ComponentSandboxIsolation) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(TierStatus);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        std::filesystem::path first_path;
        std::filesystem::path second_path;
        ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(first_path));
        ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(second_path));
        const std::vector<ExpectedRecord> first = {{kUndecided, 0},
                                                   {kLose, 1},
                                                   {kDraw, kRemotenessMax / 2},
                                                   {kTie, kRemotenessMax},
                                                   {kWin, 7}};
        const std::vector<ExpectedRecord> second = {{kWin, kRemotenessMax},
                                                    {kTie, 0},
                                                    {kLose, 17},
                                                    {kDraw, 1},
                                                    {kUndecided, 3}};
        const std::vector<ExpectedRecord> first_only = {{kDraw, 0}};

        ASSERT_NO_FATAL_FAILURE(InitializeAt(first_path));
        ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(SaveTier(kMissingTier, first_only));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusSolved);
        Finalize();

        ASSERT_NO_FATAL_FAILURE(InitializeAt(second_path));
        ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(SaveTier(kStoredTier, second));
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusMissing);
        Finalize();

        ASSERT_NO_FATAL_FAILURE(InitializeAt(first_path));
        ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusSolved);
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, first));
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kMissingTier, first_only));
        Finalize();

        ASSERT_NO_FATAL_FAILURE(InitializeAt(second_path));
        ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
        ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        ASSERT_EQ(Db().TierStatus(kMissingTier), kDbTierStatusMissing);
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, second));
        Finalize();
        ASSERT_NO_FATAL_FAILURE(ExpectFinalizedPath());
    }));
}

// Value-only solving preserves independently seeded remotenesses throughout.
TEST_P(DatabaseTest, ComponentSerialSetterFamiliesValueOnly) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected(17);
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(static_cast<int64_t>(expected.size())));
        for (size_t i = 0; i < expected.size(); ++i) {
            expected[i].remoteness = kRepresentativeRemotenesses[i % 4];
            ASSERT_EQ(Db().SetRemoteness(static_cast<Position>(i),
                                         expected[i].remoteness),
                      kSuccess);
        }
        // Do not observe any value until every value has been initialized.
        for (size_t i = 0; i < expected.size(); ++i) {
            expected[i].value = kLegalValues[i % kNumValues];
            ASSERT_EQ(
                Db().SetValue(static_cast<Position>(i), expected[i].value),
                kSuccess);
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        for (int pass = 1; pass <= kNumValues; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t step = 0; step < expected.size(); ++step) {
                const size_t i = (step * 5) % expected.size();
                SCOPED_TRACE(i);
                const Value value = kLegalValues[(i + pass) % kNumValues];
                ASSERT_EQ(Db().SetValue(static_cast<Position>(i), value),
                          kSuccess);
                expected[i].value = value;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            }
        }
    }));
}

// Remoteness-only solving preserves each explicitly seeded value across passes.
TEST_P(DatabaseTest, ComponentSerialSetterFamiliesRemotenessOnly) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected(17);
        ASSERT_NO_FATAL_FAILURE(
            CreateTier(static_cast<int64_t>(expected.size())));
        for (size_t i = 0; i < expected.size(); ++i) {
            expected[i].value = kLegalValues[i % kNumValues];
            ASSERT_EQ(
                Db().SetValue(static_cast<Position>(i), expected[i].value),
                kSuccess);
        }
        // Do not observe a remoteness until it has been explicitly initialized.
        for (size_t i = 0; i < expected.size(); ++i) {
            expected[i].remoteness = kRepresentativeRemotenesses[i % 4];
            ASSERT_EQ(Db().SetRemoteness(static_cast<Position>(i),
                                         expected[i].remoteness),
                      kSuccess);
        }
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        for (int pass = 1; pass <= 4; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t step = 0; step < expected.size(); ++step) {
                const size_t i = expected.size() - 1 - step;
                SCOPED_TRACE(i);
                const int remoteness =
                    kRepresentativeRemotenesses[(i + pass) % 4];
                ASSERT_EQ(
                    Db().SetRemoteness(static_cast<Position>(i), remoteness),
                    kSuccess);
                expected[i].remoteness = remoteness;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            }
        }
    }));
}

// A combined-writer-only workflow needs neither individual field setter.
TEST_P(DatabaseTest, ComponentSerialSetterFamiliesCombined) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected(17);
        for (size_t i = 0; i < expected.size(); ++i) {
            expected[i] = {kLegalValues[i % kNumValues],
                           kRepresentativeRemotenesses[i % 4]};
        }
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        for (int pass = 1; pass <= kNumValues; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t step = 0; step < expected.size(); ++step) {
                const size_t i = (step * 5) % expected.size();
                SCOPED_TRACE(i);
                const ExpectedRecord replacement = {
                    kLegalValues[(i + pass) % kNumValues],
                    kRepresentativeRemotenesses[(i + pass) % 4]};
                ASSERT_EQ(Db().SetValueRemoteness(static_cast<Position>(i),
                                                  replacement.value,
                                                  replacement.remoteness),
                          kSuccess);
                expected[i] = replacement;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            }
        }
    }));
}

// Setter families can alternate on each record without losing either field.
TEST_P(DatabaseTest, ComponentSerialSetterInteroperability) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected(17, {kDraw, 19});
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (int pass = 0; pass < kNumValues; ++pass) {
            SCOPED_TRACE(pass);
            for (size_t step = 0; step < expected.size(); ++step) {
                const size_t i = (step * 5) % expected.size();
                const Position position = static_cast<Position>(i);
                SCOPED_TRACE(position);
                ExpectedRecord replacement = {
                    kLegalValues[(i + pass) % kNumValues],
                    kRepresentativeRemotenesses[(i + pass) % 4]};
                ASSERT_EQ(Db().SetValueRemoteness(position, replacement.value,
                                                  replacement.remoteness),
                          kSuccess);
                expected[i] = replacement;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

                const Value value = kLegalValues[(i + pass + 1) % kNumValues];
                ASSERT_EQ(Db().SetValue(position, value), kSuccess);
                expected[i].value = value;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

                const int remoteness =
                    kRepresentativeRemotenesses[(i + pass + 1) % 4];
                ASSERT_EQ(Db().SetRemoteness(position, remoteness), kSuccess);
                expected[i].remoteness = remoteness;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

                replacement = {kLegalValues[(i + pass + 2) % kNumValues],
                               kRepresentativeRemotenesses[(i + pass + 2) % 4]};
                ASSERT_EQ(Db().SetValueRemoteness(position, replacement.value,
                                                  replacement.remoteness),
                          kSuccess);
                expected[i] = replacement;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            }
        }
    }));
}

// Independent scalar ranks model strict improvement and retention on equality.
TEST_P(DatabaseTest, ComponentSerialMaximizeReferenceFold) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        const auto pair_rank = [](const ExpectedRecord &record) {
            return static_cast<int>(record.value) * (kRemotenessMax + 1) +
                   record.remoteness;
        };
        const struct {
            const char *name;
            RecordCompare compare;
            int (*rank)(const ExpectedRecord &);
        } orderings[] = {
            {"pairs", ComparePairs, pair_rank},
            {"reversed values", CompareReversedValues,
             [](const ExpectedRecord &record) {
                 return -static_cast<int>(record.value) * (kRemotenessMax + 1) +
                        record.remoteness;
             }},
            {"values only", CompareValuesOnly,
             [](const ExpectedRecord &record) {
                 return static_cast<int>(record.value);
             }},
            {"remotenesses only", CompareRemotenessesOnly,
             [](const ExpectedRecord &record) { return record.remoteness; }},
            {"smaller remoteness", CompareSmallerRemotenessFirst,
             [](const ExpectedRecord &record) {
                 return -record.remoteness * kNumValues +
                        static_cast<int>(record.value);
             }},
            {"non-unit signs", CompareNonUnitSigns, pair_rank},
            {"extreme signs", CompareExtremeSigns, pair_rank}};
        std::vector<ExpectedRecord> expected(17, {kDraw, 19});
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (const auto &ordering : orderings) {
            SCOPED_TRACE(ordering.name);
            std::vector<ExpectedRecord> ascending;
            for (Value value : kLegalValues) {
                for (int remoteness : kRepresentativeRemotenesses) {
                    ascending.push_back({value, remoteness});
                }
            }
            std::stable_sort(
                ascending.begin(), ascending.end(),
                [&](const ExpectedRecord &left, const ExpectedRecord &right) {
                    return ordering.rank(left) < ordering.rank(right);
                });
            auto descending = ascending;
            std::reverse(descending.begin(), descending.end());
            auto shuffled = ascending;
            std::mt19937 generator(0x5EED);
            std::shuffle(shuffled.begin(), shuffled.end(), generator);
            std::vector<ExpectedRecord> duplicates;
            for (const auto &candidate : shuffled) {
                duplicates.push_back(candidate);
                duplicates.push_back(candidate);
            }
            const struct {
                const char *name;
                const std::vector<ExpectedRecord> *candidates;
            } sequences[] = {{"ascending", &ascending},
                             {"descending", &descending},
                             {"shuffled", &shuffled},
                             {"duplicates", &duplicates}};
            for (const auto &sequence : sequences) {
                SCOPED_TRACE(sequence.name);
                for (Position position : {0, 8, 16}) {
                    SCOPED_TRACE(position);
                    expected[position] = ascending.front();
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(position, expected[position]));
                    for (size_t i = 0; i < sequence.candidates->size(); ++i) {
                        SCOPED_TRACE(i);
                        const ExpectedRecord &candidate =
                            (*sequence.candidates)[i];
                        const bool should_replace =
                            ordering.rank(candidate) >
                            ordering.rank(expected[position]);
                        ASSERT_EQ(Db().MaximizeValueRemoteness(
                                      position, candidate.value,
                                      candidate.remoteness, ordering.compare),
                                  should_replace);
                        if (should_replace) {
                            expected[position] = candidate;
                        }
                        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                    }
                }
            }
        }
    }));
}

// A complete countdown returns each preceding count and then stays at zero.
TEST_P(DatabaseTest, ComponentCounterCountdownThroughZero) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kWin, 37}, {kUndecided, kRemotenessMax}, {kTie, 71}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (int count = kRemotenessMax; count > 0; --count) {
            SCOPED_TRACE(count);
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), count);
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), count);
            expected[1].remoteness = count - 1;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), count - 1);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
        for (int repetition = 0; repetition < 3; ++repetition) {
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Clearing a partially consumed count leaves subsequent decrements at zero.
TEST_P(DatabaseTest, ComponentCounterCountdownAndClear) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kDraw, 13}, {kUndecided, 7}, {kLose, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (int count : {7, 6, 5}) {
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), count);
            expected[1].remoteness = count - 1;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), count - 1);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
        ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 4);
        expected[1].remoteness = 0;
        ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        for (int repetition = 0; repetition < 3; ++repetition) {
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
            ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 0);
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Value-only transitions retain the field that alternates count/remoteness
// roles.
TEST_P(DatabaseTest, ComponentCounterValueStateTransitions) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kDraw, 13}, {kUndecided, 7}, {kWin, 71}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (Value decided : kLegalValues) {
            if (decided == kUndecided) {
                continue;
            }
            SCOPED_TRACE(decided);
            expected[1] = {kUndecided, 7};
            ASSERT_NO_FATAL_FAILURE(WriteRecord(1, expected[1]));
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 7);
            expected[1].remoteness = 6;
            ASSERT_EQ(Db().SetValue(1, decided), kSuccess);
            expected[1].value = decided;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

            ASSERT_EQ(Db().SetValue(1, kUndecided), kSuccess);
            expected[1].value = kUndecided;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 6);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 6);
            expected[1].remoteness = 5;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 5);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 5);
            expected[1].remoteness = 0;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Separate remoteness writes change counters only while the value is undecided.
TEST_P(DatabaseTest, ComponentCounterValueStateTransitionsSeparateSetters) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kDraw, 13}, {kUndecided, 7}, {kWin, 71}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (Value decided : kLegalValues) {
            if (decided == kUndecided) {
                continue;
            }
            SCOPED_TRACE(decided);
            for (int count : {0, 1, static_cast<int>(kRemotenessMax)}) {
                SCOPED_TRACE(count);
                ASSERT_EQ(Db().SetValue(1, kUndecided), kSuccess);
                expected[1].value = kUndecided;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().SetRemoteness(1, count), kSuccess);
                expected[1].remoteness = count;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), count);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), count);
                expected[1].remoteness = count > 0 ? count - 1 : 0;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1),
                          expected[1].remoteness);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

                ASSERT_EQ(Db().SetValue(1, decided), kSuccess);
                expected[1].value = decided;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().SetRemoteness(1, count), kSuccess);
                expected[1].remoteness = count;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

                ASSERT_EQ(Db().SetValue(1, kUndecided), kSuccess);
                expected[1].value = kUndecided;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), count);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().ClearNumUndecidedChildren(1), count);
                expected[1].remoteness = 0;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            }
        }
    }));
}

// Combined writes replace the stored count/remoteness when changing value
// state.
TEST_P(DatabaseTest, ComponentCounterValueStateTransitionsCombined) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kLose, 13}, {kUndecided, 7}, {kTie, 71}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (Value decided : kLegalValues) {
            if (decided == kUndecided) {
                continue;
            }
            SCOPED_TRACE(decided);
            for (int remoteness : kRepresentativeRemotenesses) {
                SCOPED_TRACE(remoteness);
                ASSERT_EQ(Db().SetValueRemoteness(1, decided, remoteness),
                          kSuccess);
                expected[1] = {decided, remoteness};
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
                ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

                ASSERT_EQ(
                    Db().SetValueRemoteness(1, kUndecided, kRemotenessMax),
                    kSuccess);
                expected[1] = {kUndecided, kRemotenessMax};
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), kRemotenessMax);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().DecrementNumUndecidedChildren(1),
                          kRemotenessMax);
                expected[1].remoteness = kRemotenessMax - 1;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), kRemotenessMax - 1);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                ASSERT_EQ(Db().ClearNumUndecidedChildren(1),
                          kRemotenessMax - 1);
                expected[1].remoteness = 0;
                ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            }
        }
    }));
}

// Comparator-driven transitions use the same counter interpretation rules.
TEST_P(DatabaseTest, ComponentCounterValueStateTransitionsMaximize) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kWin, 13}, {kUndecided, 7}, {kDraw, 71}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        for (Value decided : kLegalValues) {
            if (decided == kUndecided) {
                continue;
            }
            SCOPED_TRACE(decided);
            expected[1] = {kUndecided, 7};
            ASSERT_NO_FATAL_FAILURE(WriteRecord(1, expected[1]));
            ASSERT_TRUE(Db().MaximizeValueRemoteness(1, decided, kRemotenessMax,
                                                     ComparePairs));
            expected[1] = {decided, kRemotenessMax};
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));

            ASSERT_TRUE(Db().MaximizeValueRemoteness(1, kUndecided, 3,
                                                     CompareReversedValues));
            expected[1] = {kUndecided, 3};
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 3);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(1), 3);
            expected[1].remoteness = 2;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 2);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().ClearNumUndecidedChildren(1), 2);
            expected[1].remoteness = 0;
            ASSERT_EQ(Db().GetNumUndecidedChildren(1), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Interleaved counter calls follow an independent model at every position.
TEST_P(DatabaseTest, ComponentCounterMultiplePositions) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected;
        for (int i = 0; i < 17; ++i) {
            expected.push_back({kLegalValues[i % kNumValues],
                                (i * 53 + 17) % (kRemotenessMax + 1)});
        }
        expected[0] = {kUndecided, 7};
        expected[8] = {kUndecided, kRemotenessMax};
        expected[16] = {kUndecided, 1};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        enum class Action { kQuery, kDecrement, kClear };
        const struct {
            Position position;
            Action action;
        } steps[] = {{0, Action::kDecrement},  {8, Action::kDecrement},
                     {16, Action::kQuery},     {0, Action::kQuery},
                     {16, Action::kDecrement}, {8, Action::kDecrement},
                     {0, Action::kClear},      {16, Action::kDecrement},
                     {8, Action::kQuery},      {0, Action::kDecrement},
                     {4, Action::kDecrement},  {8, Action::kClear},
                     {16, Action::kClear},     {4, Action::kClear},
                     {0, Action::kClear},      {8, Action::kDecrement},
                     {4, Action::kQuery},      {16, Action::kQuery}};
        for (const auto &step : steps) {
            SCOPED_TRACE(step.position);
            SCOPED_TRACE(static_cast<int>(step.action));
            auto &record = expected[step.position];
            const int preceding =
                record.value == kUndecided ? record.remoteness : 0;
            switch (step.action) {
                case Action::kQuery:
                    ASSERT_EQ(Db().GetNumUndecidedChildren(step.position),
                              preceding);
                    break;
                case Action::kDecrement:
                    ASSERT_EQ(Db().DecrementNumUndecidedChildren(step.position),
                              preceding);
                    if (preceding > 0) {
                        --record.remoteness;
                    }
                    break;
                case Action::kClear:
                    ASSERT_EQ(Db().ClearNumUndecidedChildren(step.position),
                              preceding);
                    if (record.value == kUndecided) {
                        record.remoteness = 0;
                    }
                    break;
            }
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            for (size_t i = 0; i < expected.size(); ++i) {
                SCOPED_TRACE(i);
                const auto &current = expected[i];
                ASSERT_EQ(
                    Db().GetNumUndecidedChildren(static_cast<Position>(i)),
                    current.value == kUndecided ? current.remoteness : 0);
            }
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }
    }));
}

// Mixed record operations retain their exact results in a normal tier archive.
TEST_P(DatabaseTest, ComponentSerialRecordsPersistAfterFlush) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {{kUndecided, kRemotenessMax},
                                                {kLose, 0},
                                                {kDraw, 1},
                                                {kTie, kRemotenessMax},
                                                {kWin, kRemotenessMax / 2},
                                                {kUndecided, 3},
                                                {kUndecided, 0}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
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

        ASSERT_EQ(Db().SetValue(1, kWin), kSuccess);
        expected[1].value = kWin;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(2, kRemotenessMax), kSuccess);
        expected[2].remoteness = kRemotenessMax;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(3, kLose, 7), kSuccess);
        expected[3] = {kLose, 7};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_TRUE(Db().MaximizeValueRemoteness(4, kWin, kRemotenessMax,
                                                 ComparePairs));
        expected[4] = {kWin, kRemotenessMax};
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_FALSE(Db().MaximizeValueRemoteness(4, kWin, 0, ComparePairs));
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_FALSE(Db().MaximizeValueRemoteness(4, kWin, kRemotenessMax,
                                                  ComparePairs));
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(0), kRemotenessMax);
        expected[0].remoteness = kRemotenessMax - 1;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(5), 3);
        expected[5].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(5), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(6), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().DecrementNumUndecidedChildren(3), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().ClearNumUndecidedChildren(3), 0);
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValue(0, kTie), kSuccess);
        expected[0].value = kTie;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetRemoteness(0, 0), kSuccess);
        expected[0].remoteness = 0;
        ASSERT_NO_FATAL_FAILURE(check());
        ASSERT_EQ(Db().SetValueRemoteness(5, kUndecided, kRemotenessMax),
                  kSuccess);
        expected[5] = {kUndecided, kRemotenessMax};
        ASSERT_NO_FATAL_FAILURE(check());

        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, expected));
    }));
}

// Both allocation modes execute the same serial script in independent
// sandboxes.
TEST_P(DatabaseTest, ComponentConcurrentSequentialParity) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        std::filesystem::path paths[2];
        ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(paths[0]));
        ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(paths[1]));
        const CreateTierFunc modes[] = {Db().CreateSolvingTier,
                                        Db().CreateConcurrentSolvingTier};
        std::vector<ExpectedRecord> snapshots[2];
        for (int mode = 0; mode < 2; ++mode) {
            SCOPED_TRACE(mode);
            ASSERT_NO_FATAL_FAILURE(InitializeAt(paths[mode]));
            std::vector<ExpectedRecord> expected = {{kUndecided, 7},
                                                    {kLose, 0},
                                                    {kDraw, 1},
                                                    {kTie, kRemotenessMax},
                                                    {kWin, 7}};
            ASSERT_NO_FATAL_FAILURE(
                CreateAndPopulate(kStoredTier, expected, modes[mode]));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().SetValue(1, kTie), kSuccess);
            expected[1].value = kTie;
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().SetRemoteness(1, kRemotenessMax), kSuccess);
            expected[1].remoteness = kRemotenessMax;
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().SetValueRemoteness(2, kUndecided, 3), kSuccess);
            expected[2] = {kUndecided, 3};
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_TRUE(Db().MaximizeValueRemoteness(3, kWin, 0, ComparePairs));
            expected[3] = {kWin, 0};
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_FALSE(Db().MaximizeValueRemoteness(3, kTie, kRemotenessMax,
                                                      ComparePairs));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().GetNumUndecidedChildren(0), 7);
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(0), 7);
            expected[0].remoteness = 6;
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().ClearNumUndecidedChildren(0), 6);
            expected[0].remoteness = 0;
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(0), 0);
            ASSERT_EQ(Db().GetNumUndecidedChildren(0), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().DecrementNumUndecidedChildren(4), 0);
            ASSERT_EQ(Db().ClearNumUndecidedChildren(4), 0);
            ASSERT_EQ(Db().GetNumUndecidedChildren(4), 0);
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            snapshots[mode].resize(expected.size());
            ASSERT_NO_FATAL_FAILURE(ReadSolvingRecords(snapshots[mode]));
            Finalize();
        }
        ASSERT_EQ(snapshots[0].size(), snapshots[1].size());
        for (size_t i = 0; i < snapshots[0].size(); ++i) {
            SCOPED_TRACE(i);
            EXPECT_EQ(snapshots[0][i].value, snapshots[1][i].value);
            EXPECT_EQ(snapshots[0][i].remoteness, snapshots[1][i].remoteness);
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
