/**
 * @file database_test.cpp
 * @author OpenAI Codex
 * @brief Implementation-independent Database concurrency tests.
 *
 * @details Every test here creates threads. Single-threaded tests live in
 * tests/unit/core/db/database_test.cpp; the shared fixture lives in
 * tests/common/core/db/database_test_fixture.h.
 *
 * @copyright GamesCrafters research and development group
 * SPDX-License-Identifier: GPL-3.0-or-later
 * (see root COPYING file or accompanying source file)
 */

#include <gtest/gtest.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

#include "common/core/db/database_test_fixture.h"

namespace {

using namespace database_test;

// One event describes one atomic public operation on a seeded position.
// Workers exclusively own their event slots; inspect histories only after join.
enum class ConcurrentRecordOperation {
    kSetValue,
    kSetRemoteness,
    kSetPair,
    kMaximize,
    kDecrement,
    kClear,
    kGetValue,
    kGetRemoteness,
    kGetCount,
};

struct ConcurrentRecordCall {
    ConcurrentRecordOperation operation;
    Position position;
    ExpectedRecord candidate = {kUndecided, 0};
    int result = 0;
    uint64_t begin = 0;
    uint64_t end = 0;
};

void PrintTo(const ConcurrentRecordCall &call, std::ostream *output) {
    constexpr const char *names[] = {
        "SetValue", "SetRemoteness", "SetValueRemoteness",
        "Maximize", "Decrement",     "Clear",
        "GetValue", "GetRemoteness", "GetCount"};
    *output << names[static_cast<size_t>(call.operation)] << '('
            << call.position << ", ";
    PrintTo(call.candidate, output);
    *output << ") returned " << call.result << " during [" << call.begin << ", "
            << call.end << ']';
}

// Maximize calls use ComparePairs. Their oracle uses a direct strict order,
// rather than calling the callback or deriving expectations from DB reads.
bool ApplyConcurrentRecordCall(const ConcurrentRecordCall &call,
                               ExpectedRecord &record) {
    int result = 0;
    switch (call.operation) {
        case ConcurrentRecordOperation::kSetValue:
            result = kSuccess;
            record.value = call.candidate.value;
            break;
        case ConcurrentRecordOperation::kSetRemoteness:
            result = kSuccess;
            record.remoteness = call.candidate.remoteness;
            break;
        case ConcurrentRecordOperation::kSetPair:
            result = kSuccess;
            record = call.candidate;
            break;
        case ConcurrentRecordOperation::kMaximize:
            result = call.candidate.value > record.value ||
                     (call.candidate.value == record.value &&
                      call.candidate.remoteness > record.remoteness);
            if (result != 0) {
                record = call.candidate;
            }
            break;
        case ConcurrentRecordOperation::kDecrement:
            result = record.value == kUndecided ? record.remoteness : 0;
            if (result > 0) {
                --record.remoteness;
            }
            break;
        case ConcurrentRecordOperation::kClear:
            result = record.value == kUndecided ? record.remoteness : 0;
            if (record.value == kUndecided) {
                record.remoteness = 0;
            }
            break;
        case ConcurrentRecordOperation::kGetValue:
            result = static_cast<int>(record.value);
            break;
        case ConcurrentRecordOperation::kGetRemoteness:
            result = record.remoteness;
            break;
        case ConcurrentRecordOperation::kGetCount:
            result = record.value == kUndecided ? record.remoteness : 0;
            break;
    }
    return result == call.result;
}

// Tiny histories permit exhaustive legal serialization. Returning false for an
// oversized/malformed history avoids silently weakening the oracle.
bool HasLegalConcurrentRecordSerialization(
    const std::vector<ExpectedRecord> &initial,
    const std::vector<ConcurrentRecordCall> &calls,
    const std::vector<ExpectedRecord> &final) {
    constexpr size_t kMaxCalls = 8;
    if (calls.size() > kMaxCalls || initial.size() != final.size()) {
        return false;
    }
    std::vector<unsigned> predecessors(calls.size(), 0);
    for (size_t i = 0; i < calls.size(); ++i) {
        if (calls[i].begin >= calls[i].end || calls[i].position < 0 ||
            static_cast<uint64_t>(calls[i].position) >= initial.size()) {
            return false;
        }
        for (size_t j = 0; j < calls.size(); ++j) {
            if (calls[j].end < calls[i].begin) {
                predecessors[i] |= 1u << j;
            }
        }
    }
    const unsigned all = (1u << calls.size()) - 1;
    const auto search = [&](const auto &self, unsigned used,
                            const std::vector<ExpectedRecord> &state) -> bool {
        if (used == all) {
            for (size_t i = 0; i < state.size(); ++i) {
                if (state[i].value != final[i].value ||
                    state[i].remoteness != final[i].remoteness) {
                    return false;
                }
            }
            return true;
        }
        for (size_t i = 0; i < calls.size(); ++i) {
            const unsigned bit = 1u << i;
            if ((used & bit) != 0 || (predecessors[i] & ~used) != 0) {
                continue;
            }
            auto next = state;
            if (ApplyConcurrentRecordCall(calls[i], next[calls[i].position]) &&
                self(self, used | bit, next)) {
                return true;
            }
        }
        return false;
    };
    return search(search, 0, initial);
}

// Adds the helpers that run database operations on several threads.
class DatabaseConcurrencyTest : public DatabaseTest {
   protected:
    // Serialize the script and its reference state with the same external lock.
    // Even a fatal worker assertion joins all threads before returning.
    void RunExternallySynchronizedWorkers(
        const std::function<void(int, int)> &operation) {
        constexpr int kWorkerCount = 4;
        constexpr int kStepsPerWorker = 32;
        std::mutex mutex;
        std::condition_variable ready;
        bool started = false;
        bool stopped = false;
        std::string creation_error;
        std::vector<std::thread> workers;
        workers.reserve(kWorkerCount);
        try {
            for (int worker = 0; worker < kWorkerCount; ++worker) {
                workers.emplace_back([&, worker] {
                    {
                        std::unique_lock<std::mutex> lock(mutex);
                        ready.wait(lock, [&] { return started; });
                    }
                    for (int step = 0; step < kStepsPerWorker; ++step) {
                        std::lock_guard<std::mutex> lock(mutex);
                        if (stopped) {
                            return;
                        }
                        SCOPED_TRACE(::testing::Message() << "Worker " << worker
                                                          << ", step " << step);
                        operation(worker, step);
                        if (HasFailure()) {
                            stopped = true;
                            return;
                        }
                    }
                });
            }
        } catch (const std::system_error &error) {
            creation_error = error.what();
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopped = !creation_error.empty();
            started = true;
        }
        ready.notify_all();
        for (auto &worker : workers) {
            worker.join();
        }
        ASSERT_TRUE(creation_error.empty()) << creation_error;
        ASSERT_FALSE(HasFailure())
            << "An externally synchronized worker failed.";
    }

    // The start gate joins workers only at launch; record calls remain
    // unlocked. Never leave joinable threads behind after an assertion or
    // launch failure.
    void RunConcurrentRecordWorkers(
        int worker_count, int steps,
        const std::function<void(int, int)> &operation) {
        ASSERT_GT(worker_count, 0);
        ASSERT_GT(steps, 0);
        std::mutex gate;
        std::condition_variable ready;
        bool started = false;
        std::atomic<bool> stopped{false};
        std::string creation_error;
        std::vector<std::thread> workers;
        workers.reserve(worker_count);
        try {
            for (int worker = 0; worker < worker_count; ++worker) {
                workers.emplace_back([&, worker] {
                    {
                        std::unique_lock<std::mutex> lock(gate);
                        ready.wait(lock, [&] { return started; });
                    }
                    for (int step = 0; step < steps; ++step) {
                        if (stopped.load()) {
                            return;
                        }
                        SCOPED_TRACE(::testing::Message() << "Worker " << worker
                                                          << ", step " << step);
                        operation(worker, step);
                        if (HasFailure()) {
                            stopped.store(true);
                            return;
                        }
                    }
                });
            }
        } catch (const std::system_error &error) {
            creation_error = error.what();
            stopped.store(true);
        }
        {
            std::lock_guard<std::mutex> lock(gate);
            started = true;
        }
        ready.notify_all();
        for (auto &worker : workers) {
            worker.join();
        }
        ASSERT_TRUE(creation_error.empty()) << creation_error;
        ASSERT_FALSE(HasFailure()) << "A concurrent record worker failed.";
    }

    void AssertConcurrentRecordHistory(
        const std::vector<ExpectedRecord> &initial,
        const std::vector<ConcurrentRecordCall> &calls,
        const std::vector<ExpectedRecord> &final) {
        ASSERT_TRUE(
            HasLegalConcurrentRecordSerialization(initial, calls, final))
            << "Initial records: " << ::testing::PrintToString(initial)
            << "\nCalls: " << ::testing::PrintToString(calls)
            << "\nFinal records: " << ::testing::PrintToString(final);
    }

    // Sequence stamps constrain the oracle without serializing database calls.
    void RunConcurrentRecordHistory(std::vector<ConcurrentRecordCall> &calls,
                                    int worker_count, int steps) {
        ASSERT_EQ(calls.size(), static_cast<size_t>(worker_count * steps));
        std::atomic<uint64_t> sequence{0};
        ASSERT_NO_FATAL_FAILURE(RunConcurrentRecordWorkers(
            worker_count, steps, [&](int worker, int step) {
                auto &call = calls[worker * steps + step];
                const auto &candidate = call.candidate;
                // Validate optional capabilities before stamping the call.
                switch (call.operation) {
                    case ConcurrentRecordOperation::kSetValue:
                        ASSERT_NE(Db().SetValue, nullptr);
                        break;
                    case ConcurrentRecordOperation::kSetRemoteness:
                        ASSERT_NE(Db().SetRemoteness, nullptr);
                        break;
                    case ConcurrentRecordOperation::kSetPair:
                        ASSERT_NE(Db().SetValueRemoteness, nullptr);
                        break;
                    case ConcurrentRecordOperation::kMaximize:
                        ASSERT_NE(Db().MaximizeValueRemoteness, nullptr);
                        break;
                    case ConcurrentRecordOperation::kDecrement:
                        ASSERT_NE(Db().DecrementNumUndecidedChildren, nullptr);
                        break;
                    case ConcurrentRecordOperation::kClear:
                        ASSERT_NE(Db().ClearNumUndecidedChildren, nullptr);
                        break;
                    case ConcurrentRecordOperation::kGetValue:
                        ASSERT_NE(Db().GetValue, nullptr);
                        break;
                    case ConcurrentRecordOperation::kGetRemoteness:
                        ASSERT_NE(Db().GetRemoteness, nullptr);
                        break;
                    case ConcurrentRecordOperation::kGetCount:
                        ASSERT_NE(Db().GetNumUndecidedChildren, nullptr);
                        break;
                }
                call.begin = sequence.fetch_add(1);
                switch (call.operation) {
                    case ConcurrentRecordOperation::kSetValue:
                        call.result =
                            Db().SetValue(call.position, candidate.value);
                        break;
                    case ConcurrentRecordOperation::kSetRemoteness:
                        call.result = Db().SetRemoteness(call.position,
                                                         candidate.remoteness);
                        break;
                    case ConcurrentRecordOperation::kSetPair:
                        call.result = Db().SetValueRemoteness(
                            call.position, candidate.value,
                            candidate.remoteness);
                        break;
                    case ConcurrentRecordOperation::kMaximize:
                        call.result = Db().MaximizeValueRemoteness(
                            call.position, candidate.value,
                            candidate.remoteness, ComparePairs);
                        break;
                    case ConcurrentRecordOperation::kDecrement:
                        call.result =
                            Db().DecrementNumUndecidedChildren(call.position);
                        break;
                    case ConcurrentRecordOperation::kClear:
                        call.result =
                            Db().ClearNumUndecidedChildren(call.position);
                        break;
                    case ConcurrentRecordOperation::kGetValue:
                        call.result = Db().GetValue(call.position);
                        break;
                    case ConcurrentRecordOperation::kGetRemoteness:
                        call.result = Db().GetRemoteness(call.position);
                        break;
                    case ConcurrentRecordOperation::kGetCount:
                        call.result =
                            Db().GetNumUndecidedChildren(call.position);
                        break;
                }
                call.end = sequence.fetch_add(1);
                switch (call.operation) {
                    case ConcurrentRecordOperation::kSetValue:
                    case ConcurrentRecordOperation::kSetRemoteness:
                    case ConcurrentRecordOperation::kSetPair:
                        ASSERT_EQ(call.result, kSuccess);
                        break;
                    case ConcurrentRecordOperation::kGetValue:
                        ASSERT_NE(call.result, kErrorValue);
                        break;
                    case ConcurrentRecordOperation::kGetRemoteness:
                        ASSERT_NE(call.result, kErrorRemoteness);
                        break;
                    default:
                        break;
                }
            }));
    }
};

// A shared external lock protects separate setters, both getters, and the
// model.
TEST_P(DatabaseConcurrencyTest, ComponentExternallySynchronizedSetterWorkers) {
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunWithSolvingMode(Db().CreateSolvingTier, [&] {
        std::vector<ExpectedRecord> expected = {
            {kUndecided, 0}, {kLose, 1}, {kDraw, kRemotenessMax},
            {kTie, 0},       {kWin, 1},  {kUndecided, kRemotenessMax},
            {kLose, 0},      {kDraw, 1}, {kTie, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        ASSERT_NO_FATAL_FAILURE(RunExternallySynchronizedWorkers([&](int worker,
                                                                     int step) {
            const size_t index = (worker + step) % expected.size();
            const Position position = static_cast<Position>(index);
            if ((worker + step) % 2 == 0) {
                const Value value =
                    kLegalValues[(worker * 3 + step) % kNumValues];
                ASSERT_EQ(Db().SetValue(position, value), kSuccess);
                expected[index].value = value;
            } else {
                const int remoteness =
                    (worker * 97 + step * 31) % (kRemotenessMax + 1);
                ASSERT_EQ(Db().SetRemoteness(position, remoteness), kSuccess);
                expected[index].remoteness = remoteness;
            }
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }));
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
    }));
}

// Every ordinary-tier record method shares one lock; workers finish before I/O.
TEST_P(DatabaseConcurrencyTest, ComponentExternallySynchronizedWorkers) {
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
                                                {kWin, 7},
                                                {kUndecided, 3},
                                                {kUndecided, 0}};
        ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
        ASSERT_NO_FATAL_FAILURE(RunExternallySynchronizedWorkers([&](int worker,
                                                                     int step) {
            const size_t index = (worker + step) % expected.size();
            const Position position = static_cast<Position>(index);
            ExpectedRecord &record = expected[index];
            const ExpectedRecord candidate = {
                kLegalValues[(worker * 3 + step) % kNumValues],
                (worker * 97 + step * 31) % (kRemotenessMax + 1)};
            switch ((worker * 3 + step) % 7) {
                case 0:
                    ASSERT_EQ(Db().SetValue(position, candidate.value),
                              kSuccess);
                    record.value = candidate.value;
                    break;
                case 1:
                    ASSERT_EQ(
                        Db().SetRemoteness(position, candidate.remoteness),
                        kSuccess);
                    record.remoteness = candidate.remoteness;
                    break;
                case 2:
                    ASSERT_EQ(Db().SetValueRemoteness(position, candidate.value,
                                                      candidate.remoteness),
                              kSuccess);
                    record = candidate;
                    break;
                case 3: {
                    const bool improves =
                        candidate.value > record.value ||
                        (candidate.value == record.value &&
                         candidate.remoteness > record.remoteness);
                    ASSERT_EQ(Db().MaximizeValueRemoteness(
                                  position, candidate.value,
                                  candidate.remoteness, ComparePairs),
                              improves);
                    if (improves) {
                        record = candidate;
                    }
                    break;
                }
                case 4: {
                    const int previous =
                        record.value == kUndecided ? record.remoteness : 0;
                    ASSERT_EQ(Db().DecrementNumUndecidedChildren(position),
                              previous);
                    if (previous > 0) {
                        --record.remoteness;
                    }
                    break;
                }
                case 5: {
                    const int previous =
                        record.value == kUndecided ? record.remoteness : 0;
                    ASSERT_EQ(Db().ClearNumUndecidedChildren(position),
                              previous);
                    if (record.value == kUndecided) {
                        record.remoteness = 0;
                    }
                    break;
                }
                case 6:
                    // A read-only step observes the same serialized model.
                    break;
            }
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            for (size_t i = 0; i < expected.size(); ++i) {
                SCOPED_TRACE(i);
                ASSERT_EQ(
                    Db().GetNumUndecidedChildren(static_cast<Position>(i)),
                    expected[i].value == kUndecided ? expected[i].remoteness
                                                    : 0);
            }
        }));
        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
        ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, expected));
    }));
}

// Independent workers alternate individual setters on their own positions.
TEST_P(DatabaseConcurrencyTest,
       ComponentConcurrentDisjointPositionsSeparateSetters) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(16, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    const Position position = worker * 4 + step % 4;
                    const Value value =
                        kLegalValues[(worker + step) % kNumValues];
                    ASSERT_EQ(Db().SetValue(position, value), kSuccess);
                    expected[position].value = value;
                    ASSERT_NO_FATAL_FAILURE(
                        AssertRecord(position, expected[position]));
                    const int remoteness =
                        kRepresentativeRemotenesses[(worker + step / 4) % 4];
                    ASSERT_EQ(Db().SetRemoteness(position, remoteness),
                              kSuccess);
                    expected[position].remoteness = remoteness;
                    ASSERT_NO_FATAL_FAILURE(
                        AssertRecord(position, expected[position]));
                }));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }));
}

// Combined writes on distinct records cannot interfere with another worker.
TEST_P(DatabaseConcurrencyTest,
       ComponentConcurrentDisjointPositionsCombinedSetter) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(16, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    const Position position = worker * 4 + step % 4;
                    const ExpectedRecord replacement = {
                        kLegalValues[(worker + step) % kNumValues],
                        kRepresentativeRemotenesses[(worker + step / 4) % 4]};
                    ASSERT_EQ(
                        Db().SetValueRemoteness(position, replacement.value,
                                                replacement.remoteness),
                        kSuccess);
                    expected[position] = replacement;
                    ASSERT_NO_FATAL_FAILURE(
                        AssertRecord(position, expected[position]));
                }));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }));
}

// Disjoint maximize calls have exact per-position folds independent of
// scheduling.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentDisjointPositionsMaximize) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(16, {kUndecided, 0});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    const Position position = worker * 4 + step % 4;
                    const ExpectedRecord candidate = {
                        kLegalValues[(worker + step) % kNumValues],
                        (step * 17 + worker) % (kRemotenessMax + 1)};
                    const auto &old = expected[position];
                    const bool should_replace =
                        candidate.value > old.value ||
                        (candidate.value == old.value &&
                         candidate.remoteness > old.remoteness);
                    ASSERT_EQ(Db().MaximizeValueRemoteness(
                                  position, candidate.value,
                                  candidate.remoteness, ComparePairs),
                              should_replace);
                    if (should_replace) {
                        expected[position] = candidate;
                    }
                    ASSERT_NO_FATAL_FAILURE(
                        AssertRecord(position, expected[position]));
                }));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }));
}

// Counter scripts touch disjoint records and preserve each independent model.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentDisjointPositionsCounters) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected;
            for (int i = 0; i < 16; ++i) {
                expected.push_back(
                    {kUndecided, kRepresentativeRemotenesses[i % 4]});
            }
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    const Position position = worker * 4 + step % 4;
                    const int before = expected[position].remoteness;
                    switch ((step / 4) % 3) {
                        case 0:
                            ASSERT_EQ(Db().GetNumUndecidedChildren(position),
                                      before);
                            break;
                        case 1:
                            ASSERT_EQ(
                                Db().DecrementNumUndecidedChildren(position),
                                before);
                            if (before > 0) {
                                --expected[position].remoteness;
                            }
                            break;
                        case 2:
                            ASSERT_EQ(Db().ClearNumUndecidedChildren(position),
                                      before);
                            expected[position].remoteness = 0;
                            break;
                    }
                    ASSERT_EQ(Db().GetNumUndecidedChildren(position),
                              expected[position].remoteness);
                    ASSERT_NO_FATAL_FAILURE(
                        AssertRecord(position, expected[position]));
                }));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }));
}

// A value-only workflow observes only the explicitly initialized value field.
TEST_P(DatabaseConcurrencyTest,
       ComponentConcurrentSamePositionValueReadersAndWriters) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(GetValue);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            ASSERT_NO_FATAL_FAILURE(CreateTier(1));
            ASSERT_EQ(Db().SetValue(0, kLose), kSuccess);
            const Value allowed[] = {kLose, kTie, kWin};
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    if (worker % 2 == 0) {
                        ASSERT_EQ(
                            Db().SetValue(0, allowed[(worker + step) % 3]),
                            kSuccess);
                    } else {
                        const Value value = Db().GetValue(0);
                        ASSERT_TRUE(std::find(allowed, allowed + 3, value) !=
                                    allowed + 3);
                        if (Db().GetValueFromLoaded != nullptr) {
                            const Value loaded =
                                Db().GetValueFromLoaded(kStoredTier, 0);
                            ASSERT_TRUE(std::find(allowed, allowed + 3,
                                                  loaded) != allowed + 3);
                        }
                    }
                }));
            const Value value = Db().GetValue(0);
            ASSERT_TRUE(std::find(allowed, allowed + 3, value) != allowed + 3);
        }));
}

// A remoteness-only workflow does not inspect the unwritten value field.
TEST_P(DatabaseConcurrencyTest,
       ComponentConcurrentSamePositionRemotenessReadersAndWriters) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_MEMBER(GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            ASSERT_NO_FATAL_FAILURE(CreateTier(1));
            ASSERT_EQ(Db().SetRemoteness(0, 0), kSuccess);
            const int allowed[] = {0, kRemotenessMax / 2, kRemotenessMax};
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    if (worker % 2 == 0) {
                        ASSERT_EQ(
                            Db().SetRemoteness(0, allowed[(worker + step) % 3]),
                            kSuccess);
                    } else {
                        const int remoteness = Db().GetRemoteness(0);
                        ASSERT_TRUE(std::find(allowed, allowed + 3,
                                              remoteness) != allowed + 3);
                        if (Db().GetRemotenessFromLoaded != nullptr) {
                            const int loaded =
                                Db().GetRemotenessFromLoaded(kStoredTier, 0);
                            ASSERT_TRUE(std::find(allowed, allowed + 3,
                                                  loaded) != allowed + 3);
                        }
                    }
                }));
            const int remoteness = Db().GetRemoteness(0);
            ASSERT_TRUE(std::find(allowed, allowed + 3, remoteness) !=
                        allowed + 3);
        }));
}

// While pairs change, separate getters each return a permitted field value.
TEST_P(DatabaseConcurrencyTest,
       ComponentConcurrentSamePositionPairReadersAndWriters) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const ExpectedRecord allowed[] = {
                {kLose, 1}, {kTie, kRemotenessMax / 2}, {kWin, kRemotenessMax}};
            ASSERT_NO_FATAL_FAILURE(
                CreateAndPopulate(kStoredTier, {allowed[0]}));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    if (worker % 2 == 0) {
                        const auto &replacement = allowed[(worker + step) % 3];
                        ASSERT_EQ(
                            Db().SetValueRemoteness(0, replacement.value,
                                                    replacement.remoteness),
                            kSuccess);
                    } else {
                        const Value value = Db().GetValue(0);
                        ASSERT_TRUE(value == kLose || value == kTie ||
                                    value == kWin);
                        const int remoteness = Db().GetRemoteness(0);
                        ASSERT_TRUE(remoteness == 1 ||
                                    remoteness == kRemotenessMax / 2 ||
                                    remoteness == kRemotenessMax);
                        if (Db().GetValueFromLoaded != nullptr) {
                            const Value loaded =
                                Db().GetValueFromLoaded(kStoredTier, 0);
                            ASSERT_TRUE(loaded == kLose || loaded == kTie ||
                                        loaded == kWin);
                        }
                        if (Db().GetRemotenessFromLoaded != nullptr) {
                            const int loaded =
                                Db().GetRemotenessFromLoaded(kStoredTier, 0);
                            ASSERT_TRUE(loaded == 1 ||
                                        loaded == kRemotenessMax / 2 ||
                                        loaded == kRemotenessMax);
                        }
                    }
                }));
            const Value value = Db().GetValue(0);
            ASSERT_NE(value, kErrorValue);
            const int remoteness = Db().GetRemoteness(0);
            ASSERT_TRUE((value == allowed[0].value &&
                         remoteness == allowed[0].remoteness) ||
                        (value == allowed[1].value &&
                         remoteness == allowed[1].remoteness) ||
                        (value == allowed[2].value &&
                         remoteness == allowed[2].remoteness));
        }));
}

// Pure comparison and individual reads remain safe during shared-position
// maxima.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentMaximizeSafety) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            ASSERT_NO_FATAL_FAILURE(
                CreateAndPopulate(kStoredTier, {{kLose, 0}}));
            const Value allowed[] = {kLose, kTie, kWin};
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    if (worker % 2 == 0) {
                        Db().MaximizeValueRemoteness(
                            0, allowed[(worker + step) % 3], step,
                            ComparePairs);
                    } else {
                        const Value value = Db().GetValue(0);
                        ASSERT_TRUE(std::find(allowed, allowed + 3, value) !=
                                    allowed + 3);
                        const int remoteness = Db().GetRemoteness(0);
                        ASSERT_GE(remoteness, 0);
                        ASSERT_LE(remoteness, 63);
                    }
                }));
            const Value value = Db().GetValue(0);
            ASSERT_TRUE(std::find(allowed, allowed + 3, value) != allowed + 3);
            const int remoteness = Db().GetRemoteness(0);
            ASSERT_GE(remoteness, 0);
            ASSERT_LE(remoteness, 63);
        }));
}

// No reseeding occurs while decrement, clear, and reads overlap on one counter.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentUndecidedCounterSafety) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            ASSERT_NO_FATAL_FAILURE(
                CreateAndPopulate(kStoredTier, {{kUndecided, kRemotenessMax}}));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int) {
                    const int result =
                        worker < 2    ? Db().DecrementNumUndecidedChildren(0)
                        : worker == 2 ? Db().ClearNumUndecidedChildren(0)
                                      : Db().GetNumUndecidedChildren(0);
                    ASSERT_GE(result, 0);
                    ASSERT_LE(result, kRemotenessMax);
                    const int count = Db().GetNumUndecidedChildren(0);
                    ASSERT_GE(count, 0);
                    ASSERT_LE(count, kRemotenessMax);
                }));
            ASSERT_EQ(Db().GetNumUndecidedChildren(0), 0);
            if (Db().GetValue != nullptr) {
                ASSERT_EQ(Db().GetValue(0), kUndecided);
            }
            if (Db().GetRemoteness != nullptr) {
                ASSERT_EQ(Db().GetRemoteness(0), 0);
            }
        }));
}

// Multiple readers see exact fully seeded records with no concurrent writes.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentReadOnlyRecords) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const auto expected = AllRecords();
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    const Position position = static_cast<Position>(
                        (step % kNumValues) * (kRemotenessMax + 1) +
                        (worker * 17 + step * 53) % (kRemotenessMax + 1));
                    const auto &record = expected[position];
                    ASSERT_NO_FATAL_FAILURE(AssertRecord(position, record));
                    if (Db().GetValueFromLoaded != nullptr) {
                        ASSERT_EQ(
                            Db().GetValueFromLoaded(kStoredTier, position),
                            record.value);
                    }
                    if (Db().GetRemotenessFromLoaded != nullptr) {
                        ASSERT_EQ(
                            Db().GetRemotenessFromLoaded(kStoredTier, position),
                            record.remoteness);
                    }
                    if (Db().GetNumUndecidedChildren != nullptr) {
                        ASSERT_EQ(
                            Db().GetNumUndecidedChildren(position),
                            record.value == kUndecided ? record.remoteness : 0);
                    }
                }));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
        }));
}

// Pair writes and independent getter calls admit a legal whole-call ordering.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentPairWriterContention) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValueRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const std::vector<ExpectedRecord> initial = {
                {kDraw, 19}, {kUndecided, 0}, {kTie, 71}};
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, initial));
            for (int round = 0; round < 16; ++round) {
                SCOPED_TRACE(round);
                for (size_t i = 0; i < initial.size(); ++i) {
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(static_cast<Position>(i), initial[i]));
                }
                const ExpectedRecord first = {
                    kLegalValues[round % kNumValues],
                    kRepresentativeRemotenesses[round % 4]};
                const ExpectedRecord second = {
                    kLegalValues[(round + 1) % kNumValues],
                    kRepresentativeRemotenesses[(round + 1) % 4]};
                std::vector<ConcurrentRecordCall> calls = {
                    {ConcurrentRecordOperation::kSetPair, 1, first},
                    {ConcurrentRecordOperation::kGetValue, 1},
                    {ConcurrentRecordOperation::kGetRemoteness, 1},
                    {ConcurrentRecordOperation::kSetPair, 1, second},
                    {ConcurrentRecordOperation::kGetValue, 1},
                    {ConcurrentRecordOperation::kGetRemoteness, 1}};
                ASSERT_NO_FATAL_FAILURE(
                    RunConcurrentRecordHistory(calls, 2, 3));
                std::vector<ExpectedRecord> final(initial.size());
                ASSERT_NO_FATAL_FAILURE(ReadSolvingRecords(final));
                ASSERT_TRUE((final[1].value == first.value &&
                             final[1].remoteness == first.remoteness) ||
                            (final[1].value == second.value &&
                             final[1].remoteness == second.remoteness));
                ASSERT_NO_FATAL_FAILURE(
                    AssertConcurrentRecordHistory(initial, calls, final));
            }
        }));
}

// Independent field writers retain both completed updates under contention.
TEST_P(DatabaseConcurrencyTest,
       ComponentConcurrentIndependentFieldWriterContention) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(SetValue);
    REQUIRE_DATABASE_MEMBER(SetRemoteness);
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const std::vector<ExpectedRecord> initial = {
                {kDraw, 19}, {kLose, 7}, {kTie, 71}};
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, initial));
            for (int round = 0; round < 16; ++round) {
                SCOPED_TRACE(round);
                for (size_t i = 0; i < initial.size(); ++i) {
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(static_cast<Position>(i), initial[i]));
                }
                const ExpectedRecord desired = {
                    kLegalValues[round % kNumValues],
                    kRepresentativeRemotenesses[round % 4]};
                std::vector<ConcurrentRecordCall> calls = {
                    {ConcurrentRecordOperation::kSetValue, 1, desired},
                    {ConcurrentRecordOperation::kGetRemoteness, 1},
                    {ConcurrentRecordOperation::kGetValue, 1},
                    {ConcurrentRecordOperation::kSetRemoteness, 1, desired},
                    {ConcurrentRecordOperation::kGetValue, 1},
                    {ConcurrentRecordOperation::kGetRemoteness, 1}};
                ASSERT_NO_FATAL_FAILURE(
                    RunConcurrentRecordHistory(calls, 2, 3));
                auto expected = initial;
                expected[1] = desired;
                ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                std::vector<ExpectedRecord> final(initial.size());
                ASSERT_NO_FATAL_FAILURE(ReadSolvingRecords(final));
                ASSERT_NO_FATAL_FAILURE(
                    AssertConcurrentRecordHistory(initial, calls, final));
            }
        }));
}

// One atomic replacement wins when both callers offer the same better pair.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentMaximizeSameCandidate) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(17, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            for (Position position : {0, 8, 16}) {
                SCOPED_TRACE(position);
                for (int round = 0; round < 8; ++round) {
                    SCOPED_TRACE(round);
                    expected[position] = {kLose, 0};
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(position, expected[position]));
                    std::vector<int> replacements(2, -1);
                    ASSERT_NO_FATAL_FAILURE(
                        RunConcurrentRecordWorkers(2, 1, [&](int worker, int) {
                            replacements[worker] = Db().MaximizeValueRemoteness(
                                position, kWin, 7, ComparePairs);
                        }));
                    for (int result : replacements) {
                        ASSERT_TRUE(result == 0 || result == 1);
                    }
                    ASSERT_EQ(replacements[0] + replacements[1], 1);
                    expected[position] = {kWin, 7};
                    ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                }
            }
        }));
}

// The larger offer wins regardless of which overlapping call linearizes first.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentMaximizeDistinctCandidates) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(MaximizeValueRemoteness);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(17, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            const ExpectedRecord candidates[] = {{kTie, 3}, {kWin, 7}};
            for (Position position : {0, 8, 16}) {
                SCOPED_TRACE(position);
                for (int round = 0; round < 8; ++round) {
                    SCOPED_TRACE(round);
                    expected[position] = {kLose, 0};
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(position, expected[position]));
                    std::vector<int> replacements(2, -1);
                    ASSERT_NO_FATAL_FAILURE(
                        RunConcurrentRecordWorkers(2, 1, [&](int worker, int) {
                            const auto &candidate = candidates[worker];
                            replacements[worker] = Db().MaximizeValueRemoteness(
                                position, candidate.value, candidate.remoteness,
                                ComparePairs);
                        }));
                    // Tie may replace Lose first or observe the already-set
                    // Win.
                    ASSERT_TRUE(replacements[0] == 0 || replacements[0] == 1);
                    ASSERT_EQ(replacements[1], 1);
                    expected[position] = {kWin, 7};
                    ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                }
            }
        }));
}

// Concurrent decrements consume every positive preceding count exactly once.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentDecrementExactReturns) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(17, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            constexpr int kWorkers = 4;
            for (Position position : {0, 8, 16}) {
                SCOPED_TRACE(position);
                for (int count : {0, 1, 7, static_cast<int>(kRemotenessMax)}) {
                    SCOPED_TRACE(count);
                    expected[position] = {kUndecided, count};
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(position, expected[position]));
                    const int steps = count / kWorkers + 2;
                    std::vector<std::vector<int>> returns(
                        kWorkers, std::vector<int>(steps, -1));
                    ASSERT_NO_FATAL_FAILURE(RunConcurrentRecordWorkers(
                        kWorkers, steps, [&](int worker, int step) {
                            returns[worker][step] =
                                Db().DecrementNumUndecidedChildren(position);
                        }));
                    std::vector<int> frequencies(count + 1, 0);
                    for (const auto &worker_returns : returns) {
                        for (int result : worker_returns) {
                            ASSERT_GE(result, 0);
                            ASSERT_LE(result, count);
                            ++frequencies[result];
                        }
                    }
                    ASSERT_EQ(frequencies[0], kWorkers * steps - count);
                    for (int previous = 1; previous <= count; ++previous) {
                        SCOPED_TRACE(previous);
                        ASSERT_EQ(frequencies[previous], 1);
                    }
                    expected[position].remoteness = 0;
                    ASSERT_EQ(Db().GetNumUndecidedChildren(position), 0);
                    ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                }
            }
        }));
}

// Exactly one clear consumes the original positive count under contention.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentClearExactReturns) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(17, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            constexpr int kWorkers = 4;
            constexpr int kSteps = 8;
            const int counts[] = {1, 7, kRemotenessMax};
            for (Position position : {0, 8, 16}) {
                SCOPED_TRACE(position);
                for (int round = 0; round < 8; ++round) {
                    SCOPED_TRACE(round);
                    const int count = counts[round % 3];
                    SCOPED_TRACE(count);
                    expected[position] = {kUndecided, count};
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(position, expected[position]));
                    std::vector<std::vector<int>> returns(
                        kWorkers, std::vector<int>(kSteps, -1));
                    ASSERT_NO_FATAL_FAILURE(RunConcurrentRecordWorkers(
                        kWorkers, kSteps, [&](int worker, int step) {
                            returns[worker][step] =
                                Db().ClearNumUndecidedChildren(position);
                        }));
                    int original_count_returns = 0;
                    for (const auto &worker_returns : returns) {
                        for (int result : worker_returns) {
                            ASSERT_TRUE(result == 0 || result == count);
                            original_count_returns += result == count;
                        }
                    }
                    ASSERT_EQ(original_count_returns, 1);
                    expected[position].remoteness = 0;
                    ASSERT_EQ(Db().GetNumUndecidedChildren(position), 0);
                    ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                }
            }
        }));
}

// Decrements and clears consume exactly the initial count across any ordering.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentDecrementClearConservation) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(17, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            constexpr int kWorkers = 4;
            constexpr int kSteps = 32;
            struct CounterReturn {
                bool clear;
                int previous;
            };
            for (Position position : {0, 8, 16}) {
                SCOPED_TRACE(position);
                for (int count : {0, 1, 7, static_cast<int>(kRemotenessMax)}) {
                    SCOPED_TRACE(count);
                    expected[position] = {kUndecided, count};
                    ASSERT_NO_FATAL_FAILURE(
                        WriteRecord(position, expected[position]));
                    std::vector<std::vector<CounterReturn>> returns(
                        kWorkers, std::vector<CounterReturn>(
                                      kSteps, CounterReturn{false, -1}));
                    ASSERT_NO_FATAL_FAILURE(RunConcurrentRecordWorkers(
                        kWorkers, kSteps, [&](int worker, int step) {
                            auto &result = returns[worker][step];
                            result.clear = (worker + step) % 3 == 0;
                            result.previous =
                                result.clear
                                    ? Db().ClearNumUndecidedChildren(position)
                                    : Db().DecrementNumUndecidedChildren(
                                          position);
                        }));
                    int consumed = 0;
                    for (const auto &worker_returns : returns) {
                        for (const auto &result : worker_returns) {
                            ASSERT_GE(result.previous, 0);
                            ASSERT_LE(result.previous, count);
                            consumed += result.clear ? result.previous
                                                     : result.previous > 0;
                        }
                    }
                    ASSERT_LE(consumed, count);
                    // Include a quiescent drain in the same conservation law.
                    const int drained =
                        Db().ClearNumUndecidedChildren(position);
                    ASSERT_GE(drained, 0);
                    ASSERT_LE(drained, count);
                    ASSERT_EQ(consumed + drained, count);
                    expected[position].remoteness = 0;
                    ASSERT_EQ(Db().GetNumUndecidedChildren(position), 0);
                    ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                }
            }
        }));
}

// Counter contention on fixed decided records leaves both fields unchanged.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentDecidedCounterContention) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    REQUIRE_DATABASE_MEMBER(DecrementNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(ClearNumUndecidedChildren);
    REQUIRE_DATABASE_MEMBER(GetNumUndecidedChildren);
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected(17, {kDraw, 19});
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            constexpr int kWorkers = 4;
            constexpr int kSteps = 24;
            for (Position position : {0, 8, 16}) {
                SCOPED_TRACE(position);
                for (Value value : kLegalValues) {
                    if (value == kUndecided) {
                        continue;
                    }
                    SCOPED_TRACE(value);
                    for (int remoteness : kRepresentativeRemotenesses) {
                        SCOPED_TRACE(remoteness);
                        expected[position] = {value, remoteness};
                        ASSERT_NO_FATAL_FAILURE(
                            WriteRecord(position, expected[position]));
                        std::vector<std::vector<int>> returns(
                            kWorkers, std::vector<int>(kSteps, -1));
                        ASSERT_NO_FATAL_FAILURE(RunConcurrentRecordWorkers(
                            kWorkers, kSteps, [&](int worker, int step) {
                                int &result = returns[worker][step];
                                switch ((worker + step) % 3) {
                                    case 0:
                                        result =
                                            Db().DecrementNumUndecidedChildren(
                                                position);
                                        break;
                                    case 1:
                                        result = Db().ClearNumUndecidedChildren(
                                            position);
                                        break;
                                    case 2:
                                        result = Db().GetNumUndecidedChildren(
                                            position);
                                        break;
                                }
                            }));
                        for (const auto &worker_returns : returns) {
                            for (int result : worker_returns) {
                                ASSERT_EQ(result, 0);
                            }
                        }
                        ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                    }
                }
            }
        }));
}

// Mixed disjoint scripts have exact models; only joined workers precede I/O.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentFinalPersistenceAndStatus) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_MEMBER(FlushSolvingTier);
    REQUIRE_DATABASE_MEMBER(TierStatus);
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
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            std::vector<ExpectedRecord> expected;
            for (int i = 0; i < 20; ++i) {
                expected.push_back({kLegalValues[i % kNumValues],
                                    kRepresentativeRemotenesses[i % 4]});
            }
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, expected));
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
            ASSERT_NO_FATAL_FAILURE(
                RunConcurrentRecordWorkers(4, 64, [&](int worker, int step) {
                    const Position position = worker * 5 + step % 5;
                    auto &record = expected[position];
                    const ExpectedRecord candidate = {
                        kLegalValues[(worker + step) % kNumValues],
                        (worker * 97 + step * 31) % (kRemotenessMax + 1)};
                    switch (step % 7) {
                        case 0:
                            ASSERT_EQ(Db().SetValue(position, candidate.value),
                                      kSuccess);
                            record.value = candidate.value;
                            break;
                        case 1:
                            ASSERT_EQ(Db().SetRemoteness(position,
                                                         candidate.remoteness),
                                      kSuccess);
                            record.remoteness = candidate.remoteness;
                            break;
                        case 2:
                            ASSERT_EQ(Db().SetValueRemoteness(
                                          position, candidate.value,
                                          candidate.remoteness),
                                      kSuccess);
                            record = candidate;
                            break;
                        case 3: {
                            const bool improves =
                                candidate.value > record.value ||
                                (candidate.value == record.value &&
                                 candidate.remoteness > record.remoteness);
                            ASSERT_EQ(Db().MaximizeValueRemoteness(
                                          position, candidate.value,
                                          candidate.remoteness, ComparePairs),
                                      improves);
                            if (improves) {
                                record = candidate;
                            }
                            break;
                        }
                        case 4: {
                            const int previous = record.value == kUndecided
                                                     ? record.remoteness
                                                     : 0;
                            ASSERT_EQ(
                                Db().DecrementNumUndecidedChildren(position),
                                previous);
                            if (previous > 0) {
                                --record.remoteness;
                            }
                            break;
                        }
                        case 5: {
                            const int previous = record.value == kUndecided
                                                     ? record.remoteness
                                                     : 0;
                            ASSERT_EQ(Db().ClearNumUndecidedChildren(position),
                                      previous);
                            if (record.value == kUndecided) {
                                record.remoteness = 0;
                            }
                            break;
                        }
                        case 6:
                            break;
                    }
                    ASSERT_NO_FATAL_FAILURE(AssertRecord(position, record));
                    ASSERT_EQ(
                        Db().GetNumUndecidedChildren(position),
                        record.value == kUndecided ? record.remoteness : 0);
                }));
            ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
            ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, expected));
        }));
}

// Fixed inputs explore mixed contended/disjoint histories without fixing order.
TEST_P(DatabaseConcurrencyTest, ComponentConcurrentDeterministicStress) {
    REQUIRE_DATABASE_MEMBER(CreateConcurrentSolvingTier);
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
    ASSERT_NO_FATAL_FAILURE(
        RunWithSolvingMode(Db().CreateConcurrentSolvingTier, [&] {
            const ConcurrentRecordOperation operations[] = {
                ConcurrentRecordOperation::kSetValue,
                ConcurrentRecordOperation::kSetRemoteness,
                ConcurrentRecordOperation::kSetPair,
                ConcurrentRecordOperation::kMaximize,
                ConcurrentRecordOperation::kDecrement,
                ConcurrentRecordOperation::kClear,
                ConcurrentRecordOperation::kGetValue,
                ConcurrentRecordOperation::kGetRemoteness,
                ConcurrentRecordOperation::kGetCount};
            const unsigned seeds[] = {0x5EEDu, 0xC0FFEEu, 0x12345678u};
            std::vector<ExpectedRecord> initial(7, {kDraw, 19});
            std::vector<ExpectedRecord> final(initial.size());
            ASSERT_NO_FATAL_FAILURE(CreateAndPopulate(kStoredTier, initial));
            for (unsigned seed : seeds) {
                SCOPED_TRACE(::testing::Message() << "Seed " << seed);
                std::mt19937 generator(seed);
                for (int round = 0; round < 9; ++round) {
                    SCOPED_TRACE(round);
                    for (size_t i = 0; i < initial.size(); ++i) {
                        initial[i] = {
                            kLegalValues[generator() % kNumValues],
                            kRepresentativeRemotenesses[generator() % 4]};
                        ASSERT_NO_FATAL_FAILURE(
                            WriteRecord(static_cast<Position>(i), initial[i]));
                    }
                    std::vector<ConcurrentRecordCall> calls;
                    for (int worker = 0; worker < 4; ++worker) {
                        for (int step = 0; step < 2; ++step) {
                            // Alternate contention on 0/1 and
                            // worker-owned 1..4.
                            const Position position = round % 2 == 0
                                                          ? (worker < 2 ? 0 : 1)
                                                          : worker + 1;
                            calls.push_back(
                                {operations[(round * 8 + worker * 2 + step) %
                                            9],
                                 position,
                                 {kLegalValues[generator() % kNumValues],
                                  kRepresentativeRemotenesses[generator() %
                                                              4]}});
                        }
                    }
                    ASSERT_NO_FATAL_FAILURE(
                        RunConcurrentRecordHistory(calls, 4, 2));
                    ASSERT_NO_FATAL_FAILURE(ReadSolvingRecords(final));
                    ASSERT_NO_FATAL_FAILURE(
                        AssertConcurrentRecordHistory(initial, calls, final));
                }
            }
            ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
            if (Db().TierStatus != nullptr) {
                ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
            ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, final));
        }));
}

// Supported record families, recovery, concurrency, and disk readers share a
// bounded script; identical tier IDs stay isolated in two private sandboxes.
TEST_P(DatabaseConcurrencyTest, ComponentBoundedMixedStress) {
    REQUIRE_DATABASE_ARCHIVE();
    REQUIRE_DATABASE_MEMBER(FreeSolvingTier);
    REQUIRE_DATABASE_RECORD_READERS();
    const bool probe_readers =
        Db().ProbeInit != nullptr && Db().ProbeDestroy != nullptr &&
        (Db().ProbeValue != nullptr || Db().ProbeRemoteness != nullptr);
    const bool loaded_readers =
        Db().LoadTier != nullptr && (Db().GetValueFromLoaded != nullptr ||
                                     Db().GetRemotenessFromLoaded != nullptr);
    if (!probe_readers && !loaded_readers) {
        GTEST_SKIP() << "No permanent record reader is supported.";
    }
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        struct ExpectedArchive {
            Tier tier;
            std::vector<ExpectedRecord> records;
        };
        std::filesystem::path paths[2];
        std::vector<ExpectedArchive> archives[2];
        bool game_declared[2] = {false, false};
        ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(paths[0]));
        ASSERT_NO_FATAL_FAILURE(CreatePrivateSandbox(paths[1]));
        constexpr size_t kSize = 17;
        constexpr unsigned kSeeds[] = {0x5EEDu, 0xC0FFEEu, 0x12345678u};
        const auto make_records = [](size_t size, unsigned salt) {
            std::vector<ExpectedRecord> records;
            for (size_t i = 0; i < size; ++i) {
                const int remoteness =
                    i == 0          ? 0
                    : i + 1 == size ? kRemotenessMax
                                    : static_cast<int>((i * 73 + salt * 29u) %
                                                       (kRemotenessMax + 1));
                records.push_back(
                    {kLegalValues[(i + salt) % kNumValues], remoteness});
            }
            return records;
        };
        const auto check_loaded =
            [&](Tier tier, const std::vector<ExpectedRecord> &records) {
                SCOPED_TRACE(tier);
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
            };
        const auto read_archive = [&](const ExpectedArchive &archive) {
            SCOPED_TRACE(archive.tier);
            if (Db().TierStatus != nullptr) {
                ASSERT_EQ(Db().TierStatus(archive.tier), kDbTierStatusSolved);
            }
            if (probe_readers) {
                ASSERT_NO_FATAL_FAILURE(InitializeProbe());
                for (size_t i = 0; i < archive.records.size(); ++i) {
                    SCOPED_TRACE(i);
                    const TierPosition position = {archive.tier,
                                                   static_cast<Position>(i)};
                    if (Db().ProbeValue != nullptr) {
                        ASSERT_EQ(Db().ProbeValue(Probe(), position),
                                  archive.records[i].value);
                    }
                    if (Db().ProbeRemoteness != nullptr) {
                        ASSERT_EQ(Db().ProbeRemoteness(Probe(), position),
                                  archive.records[i].remoteness);
                    }
                }
                ASSERT_NO_FATAL_FAILURE(DestroyProbe());
            }
            ASSERT_NO_FATAL_FAILURE(
                VerifySupportedLoadedArchive(archive.tier, archive.records));
        };
        std::vector<ConcurrentRecordOperation> operations;
        if (Db().SetValue != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kSetValue);
        }
        if (Db().SetRemoteness != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kSetRemoteness);
        }
        if (Db().SetValueRemoteness != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kSetPair);
        }
        if (Db().MaximizeValueRemoteness != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kMaximize);
        }
        if (Db().DecrementNumUndecidedChildren != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kDecrement);
        }
        if (Db().ClearNumUndecidedChildren != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kClear);
        }
        if (Db().GetNumUndecidedChildren != nullptr) {
            operations.push_back(ConcurrentRecordOperation::kGetCount);
        }
        operations.push_back(ConcurrentRecordOperation::kGetValue);
        operations.push_back(ConcurrentRecordOperation::kGetRemoteness);
        const bool checkpoints = Db().CreateSolvingTier != nullptr &&
                                 Db().CheckpointSave != nullptr &&
                                 Db().CheckpointExists != nullptr &&
                                 Db().CheckpointLoad != nullptr;
        const CreateTierFunc serial_create =
            Db().CreateSolvingTier != nullptr
                ? Db().CreateSolvingTier
                : Db().CreateConcurrentSolvingTier;

        for (int session = 0; session < 2; ++session) {
            SCOPED_TRACE(::testing::Message() << "Sandbox " << session);
            ASSERT_NO_FATAL_FAILURE(
                InitializeAt(paths[session], GetTestTierName));
            ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
            if (Db().GameStatus != nullptr) {
                ASSERT_EQ(Db().GameStatus(), kDbGameStatusIncomplete);
            }
            const Tier children[] = {kStoredTier, kMissingTier};
            const std::vector<ExpectedRecord> child_records[] = {
                make_records(5, session + 1), make_records(9, session + 3)};
            for (size_t child = 0; child < 2; ++child) {
                ASSERT_NO_FATAL_FAILURE(
                    SaveTier(children[child], child_records[child]));
                archives[session].push_back(
                    {children[child], child_records[child]});
                if (loaded_readers) {
                    ASSERT_NO_FATAL_FAILURE(LoadResidentTier(
                        children[child],
                        static_cast<int64_t>(child_records[child].size())));
                }
            }
            const auto check_children = [&] {
                if (loaded_readers) {
                    for (size_t child = 0; child < 2; ++child) {
                        ASSERT_NO_FATAL_FAILURE(check_loaded(
                            children[child], child_records[child]));
                    }
                }
            };
            const auto check_solving =
                [&](Tier tier, const std::vector<ExpectedRecord> &expected) {
                    ASSERT_NO_FATAL_FAILURE(AssertRecords(expected));
                    ASSERT_NO_FATAL_FAILURE(check_loaded(tier, expected));
                    if (Db().GetNumUndecidedChildren != nullptr) {
                        for (size_t i = 0; i < expected.size(); ++i) {
                            SCOPED_TRACE(i);
                            ASSERT_EQ(Db().GetNumUndecidedChildren(
                                          static_cast<Position>(i)),
                                      expected[i].value == kUndecided
                                          ? expected[i].remoteness
                                          : 0);
                        }
                    }
                    ASSERT_NO_FATAL_FAILURE(check_children());
                };
            for (size_t seed_index = 0; seed_index < 3; ++seed_index) {
                const unsigned seed =
                    kSeeds[seed_index] ^ (session == 0 ? 0u : 0x9E3779B9u);
                SCOPED_TRACE(::testing::Message() << "Seed " << seed);
                std::mt19937 generator(seed);
                const Tier parent = 47 + static_cast<Tier>(seed_index);
                auto expected = make_records(kSize, seed);
                expected[0] = {kUndecided, kRemotenessMax};
                expected[kSize / 2] = {kUndecided, 1};
                ASSERT_NO_FATAL_FAILURE(
                    CreateAndPopulate(parent, expected, serial_create));
                ASSERT_NO_FATAL_FAILURE(check_solving(parent, expected));
                for (int phase = 0; phase < 2; ++phase) {
                    SCOPED_TRACE(::testing::Message()
                                 << "Serial phase " << phase);
                    std::vector<ConcurrentRecordCall> script;
                    for (size_t step = 0; step < 32; ++step) {
                        // The first prefix exercises every supported family.
                        const auto operation =
                            phase == 0 && step < operations.size()
                                ? operations[step]
                                : operations[generator() % operations.size()];
                        script.push_back(
                            {operation,
                             static_cast<Position>(generator() % kSize),
                             {kLegalValues[generator() % kNumValues],
                              static_cast<int>(generator() %
                                               (kRemotenessMax + 1))}});
                    }
                    // One worker executes a known serial order, then joins.
                    ASSERT_NO_FATAL_FAILURE(
                        RunConcurrentRecordHistory(script, 1, 32));
                    for (size_t step = 0; step < script.size(); ++step) {
                        SCOPED_TRACE(step);
                        ASSERT_TRUE(ApplyConcurrentRecordCall(
                            script[step], expected[script[step].position]))
                            << ::testing::PrintToString(script[step]);
                    }
                    ASSERT_NO_FATAL_FAILURE(check_solving(parent, expected));
                    if (phase == 0 && checkpoints) {
                        std::vector<unsigned char> status = {
                            0x00,
                            0xff,
                            static_cast<unsigned char>(seed),
                            static_cast<unsigned char>(seed >> 8),
                            0x00,
                            static_cast<unsigned char>(session),
                            0x80,
                            0x19};
                        const auto saved_status = status;
                        ASSERT_EQ(
                            Db().CheckpointSave(status.data(), status.size()),
                            kSuccess);
                        ASSERT_EQ(status, saved_status);
                        ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
                        ASSERT_NO_FATAL_FAILURE(check_children());
                        if (Db().IsTierLoaded != nullptr) {
                            ASSERT_FALSE(Db().IsTierLoaded(parent));
                        }
                        ASSERT_TRUE(Db().CheckpointExists(parent));
                        std::vector<unsigned char> restored(status.size(),
                                                            0x5a);
                        ASSERT_NO_FATAL_FAILURE(LoadCheckpoint(
                            parent, static_cast<int64_t>(expected.size()),
                            restored));
                        ASSERT_EQ(restored, saved_status);
                        ASSERT_NO_FATAL_FAILURE(
                            check_solving(parent, expected));
                    }
                }
                ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
                ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
                ASSERT_NO_FATAL_FAILURE(check_children());
                if (checkpoints && Db().CheckpointRemove != nullptr &&
                    Db().CheckpointExists(parent)) {
                    ASSERT_EQ(Db().CheckpointRemove(parent), kSuccess);
                    ASSERT_FALSE(Db().CheckpointExists(parent));
                }
                archives[session].push_back({parent, expected});
                ASSERT_NO_FATAL_FAILURE(read_archive(archives[session].back()));

                if (Db().CreateConcurrentSolvingTier != nullptr) {
                    SCOPED_TRACE("Concurrent phase");
                    const Tier concurrent = 83 + static_cast<Tier>(seed_index);
                    expected = make_records(kSize, seed ^ 0xA5A5u);
                    ASSERT_NO_FATAL_FAILURE(
                        CreateAndPopulate(concurrent, expected,
                                          Db().CreateConcurrentSolvingTier));
                    for (int round = 0; round < 9; ++round) {
                        SCOPED_TRACE(round);
                        const auto initial = expected;
                        std::vector<ConcurrentRecordCall> calls;
                        for (int worker = 0; worker < 4; ++worker) {
                            for (int step = 0; step < 2; ++step) {
                                const Position position =
                                    round % 2 == 0
                                        ? (worker % 2 == 0 ? 0 : kSize - 1)
                                        : worker + step * 4;
                                calls.push_back(
                                    {operations[(round * 8 + worker * 2 +
                                                 step) %
                                                operations.size()],
                                     position,
                                     {kLegalValues[generator() % kNumValues],
                                      static_cast<int>(generator() %
                                                       (kRemotenessMax + 1))}});
                            }
                        }
                        ASSERT_NO_FATAL_FAILURE(
                            RunConcurrentRecordHistory(calls, 4, 2));
                        std::vector<ExpectedRecord> actual(kSize);
                        ASSERT_NO_FATAL_FAILURE(ReadSolvingRecords(actual));
                        ASSERT_NO_FATAL_FAILURE(AssertConcurrentRecordHistory(
                            initial, calls, actual));
                        expected = actual;  // Already validated against the
                                            // history model.
                        ASSERT_NO_FATAL_FAILURE(
                            check_solving(concurrent, expected));
                    }
                    ASSERT_EQ(Db().FlushSolvingTier(nullptr), kSuccess);
                    ASSERT_NO_FATAL_FAILURE(ReleaseSolvingTier());
                    ASSERT_NO_FATAL_FAILURE(check_children());
                    archives[session].push_back({concurrent, expected});
                    ASSERT_NO_FATAL_FAILURE(
                        read_archive(archives[session].back()));
                }
            }
            if (loaded_readers && Db().UnloadTier != nullptr) {
                for (Tier tier : children) {
                    ASSERT_NO_FATAL_FAILURE(UnloadResidentTier(tier));
                }
            }
            if (Db().SetGameSolved != nullptr && Db().GameStatus != nullptr) {
                ASSERT_EQ(Db().SetGameSolved(), kSuccess);
                ASSERT_EQ(Db().GameStatus(), kDbGameStatusSolved);
                game_declared[session] = true;
            }
            Finalize();
            ASSERT_NO_FATAL_FAILURE(ExpectFinalizedPath());
        }
        // Reopen in reverse order using the same tier IDs but contrasting data.
        for (int session : {1, 0}) {
            SCOPED_TRACE(::testing::Message() << "Reopen sandbox " << session);
            ASSERT_NO_FATAL_FAILURE(
                InitializeAt(paths[session], GetTestTierName));
            ASSERT_NO_FATAL_FAILURE(ExpectSandboxPath());
            if (game_declared[session]) {
                ASSERT_EQ(Db().GameStatus(), kDbGameStatusSolved);
            }
            for (const auto &archive : archives[session]) {
                if (Db().IsTierLoaded != nullptr) {
                    ASSERT_FALSE(Db().IsTierLoaded(archive.tier));
                }
                ASSERT_NO_FATAL_FAILURE(read_archive(archive));
            }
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

INSTANTIATE_TEST_SUITE_P(Implementations, DatabaseConcurrencyTest,
                         kDatabaseImplementations, DatabaseImplementationName);

}  // namespace
