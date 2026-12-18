/**
 * @file database_segmentation_test.cpp
 * @author OpenAI Codex
 * @brief Implementation-independent Database tests: segmentation buffers.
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

// The reported capacity is nonnegative; zero is a supported result.
TEST_P(DatabaseTest, UnitSegmentationMaxNumBuffersReportsCapacity) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        EXPECT_GE(Db().segmentation.MaxNumBuffers(), 0);
    }));
}

// One explicitly initialized position is usable in a supported buffer.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersSinglePosition) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, 1));
            const std::vector<ExpectedRecord> records = {
                {kUndecided, kRemotenessMax}};
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, records));
        },
        "No positive segment-buffer capacity."));
}

// Distinct buffers expose all requested positions without aliasing.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersMultipleBuffers) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum < 2) {
                GTEST_SKIP() << "Fewer than two segment buffers are supported.";
            }
            const int count = maximum < 3 ? maximum : 3;
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
            std::vector<std::vector<ExpectedRecord>> expected(count);
            for (int buffer = 0; buffer < count; ++buffer) {
                for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                    expected[buffer].push_back(
                        {kLegalValues[(buffer + offset) % kNumValues],
                         static_cast<int>((buffer * 53 + offset * 11 + 3) %
                                          (kRemotenessMax + 1))});
                }
                ASSERT_NO_FATAL_FAILURE(
                    WriteSegmentBuffer(buffer, expected[buffer]));
            }
            for (int buffer = 0; buffer < count; ++buffer) {
                SCOPED_TRACE(buffer);
                ASSERT_NO_FATAL_FAILURE(
                    AssertSegmentBuffer(buffer, expected[buffer]));
            }
        },
        "Fewer than two segment buffers are supported."));
}

// The maximum count is accepted when it fits the bounded fixture budget.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersAtMaximum) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum > kSegmentBufferBudget) {
                GTEST_SKIP() << "Reported capacity exceeds the test budget.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(maximum, 3));
            if (Db().segmentation.SetValueRemoteness == nullptr ||
                Db().segmentation.GetValue == nullptr ||
                Db().segmentation.GetRemoteness == nullptr) {
                return;
            }
            std::vector<std::vector<ExpectedRecord>> expected(maximum);
            for (int buffer = 0; buffer < maximum; ++buffer) {
                for (int offset = 0; offset < 3; ++offset) {
                    expected[buffer].push_back(
                        {kLegalValues[(buffer + offset) % kNumValues],
                         (buffer * 53 + offset * 11 + 3) %
                             (kRemotenessMax + 1)});
                }
                ASSERT_NO_FATAL_FAILURE(
                    WriteSegmentBuffer(buffer, expected[buffer]));
            }
            for (int buffer = 0; buffer < maximum; ++buffer) {
                SCOPED_TRACE(buffer);
                ASSERT_NO_FATAL_FAILURE(
                    AssertSegmentBuffer(buffer, expected[buffer]));
            }
        },
        "Reported segment-buffer capacity exceeds the test budget."));
}

// Zero buffers establish a valid context without any record accesses.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersZeroCount) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, kSegmentSize));
    }));
}

// Zero-sized buffers are valid even when only a zero-buffer context is
// possible.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersZeroSize) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        int count = 0;
        if (Db().segmentation.MaxNumBuffers != nullptr) {
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            count = maximum == 0 ? 0 : 1;
        }
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, 0));
    }));
}

// The all-zero buffer count and segment size are independently valid.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersZeroCountAndSize) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, 0));
    }));
}

// A negative buffer count has its specified checked argument error.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersNegativeCount) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(
            Db().segmentation.CreateBuffers(kStoredTier, -1, kSegmentSize),
            kIllegalArgumentError);
    }));
}

// The minimum int buffer count is rejected without requesting storage.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersMinimumCount) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(
            Db().segmentation.CreateBuffers(kStoredTier, INT_MIN, kSegmentSize),
            kIllegalArgumentError);
    }));
}

// Negative size is rejected even with an otherwise valid zero count.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersNegativeSize) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().segmentation.CreateBuffers(kStoredTier, 0, -1),
                  kIllegalArgumentError);
    }));
}

// The minimum int64_t segment size has the same checked argument error.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersMinimumSize) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().segmentation.CreateBuffers(kStoredTier, 0, INT64_MIN),
                  kIllegalArgumentError);
    }));
}

// An allowed buffer count with a huge segment size fails during allocation.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersAllocationFailure) {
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
            ExpectAllocationFailure(kCreateAllocationLimit, [&] {
                return Db().segmentation.CreateBuffers(kStoredTier, 1,
                                                       kImpracticalTierSize);
            });
        },
        "No positive segment-buffer capacity."));
}

// A representable request above capacity is rejected within a safe budget.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersAboveCapacityZeroSize) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == INT_MAX || maximum >= kSegmentBufferBudget) {
                GTEST_SKIP()
                    << "Cannot exceed capacity within the test budget.";
            }
            const int count = maximum + 1;
            StopAfterError();
            ASSERT_EQ(Db().segmentation.CreateBuffers(kStoredTier, count, 0),
                      kIllegalArgumentError);
        },
        "Cannot exceed segment-buffer capacity within the safe test budget."));
}

// A representable request above capacity is rejected within a safe budget.
TEST_P(DatabaseTest, UnitSegmentationCreateBuffersAboveCapacitySinglePosition) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == INT_MAX || maximum >= kSegmentBufferBudget) {
                GTEST_SKIP()
                    << "Cannot exceed capacity within the test budget.";
            }
            const int count = maximum + 1;
            StopAfterError();
            ASSERT_EQ(Db().segmentation.CreateBuffers(kStoredTier, count, 1),
                      kIllegalArgumentError);
        },
        "Cannot exceed segment-buffer capacity within the safe test budget."));
}

// Successful release accepts either positive or zero-count buffer contexts.
TEST_P(DatabaseTest, UnitSegmentationFreeBuffersSucceeds) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        int count = 0;
        if (Db().segmentation.MaxNumBuffers != nullptr) {
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            count = maximum == 0 ? 0 : 1;
        }
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
    }));
}

// A formerly active index is rejected after successful buffer release.
TEST_P(DatabaseTest, UnitSegmentationFreeBuffersMakesIndicesInactive) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            std::vector<ExpectedRecord> records;
            for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                records.push_back({kLegalValues[offset % kNumValues],
                                   static_cast<int>((offset * 11 + 3) %
                                                    (kRemotenessMax + 1))});
            }
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
            StopAfterError();
            ASSERT_EQ(Db().segmentation.Load(0, 0), kIllegalArgumentError);
        },
        "No positive segment-buffer capacity."));
}

// Releasing buffers with no context is a successful no-op.
TEST_P(DatabaseTest, UnitSegmentationFreeBuffersWithoutContext) {
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
    }));
}

// Repeated successful buffer release remains valid after the context is gone.
TEST_P(DatabaseTest, UnitSegmentationFreeBuffersRepeated) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        int count = 0;
        if (Db().segmentation.MaxNumBuffers != nullptr) {
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            count = maximum == 0 ? 0 : 1;
        }
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
    }));
}

// Even a zero-buffer context releases its tier identity before normal solving.
TEST_P(DatabaseTest, UnitSegmentationFreeBuffersClearsZeroBufferContext) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(CreateSolvingTier);
    REQUIRE_DATABASE_RECORDS();
    REQUIRE_DATABASE_RECORD_READERS();
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        // Zero buffers are supported regardless of the reported capacity.
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, kSegmentSize));
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        const std::vector<ExpectedRecord> records = {
            {kUndecided, kRemotenessMax},
            {kLose, 0},
            {kDraw, 1},
            {kTie, kRemotenessMax / 2},
            {kWin, kRemotenessMax}};
        ASSERT_NO_FATAL_FAILURE(
            CreateAndPopulate(kStoredTier, records, Db().CreateSolvingTier));
        ASSERT_NO_FATAL_FAILURE(AssertRecords(records));
        if (Db().IsTierLoaded != nullptr) {
            ASSERT_TRUE(Db().IsTierLoaded(kStoredTier));
        }
    }));
}

// Segment value reads cover every legal pair without another getter dependency.
TEST_P(DatabaseTest, UnitSegmentationGetValueAllLegalValues) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            const auto records = AllRecords();
            ASSERT_NO_FATAL_FAILURE(
                CreateSegmentBuffers(1, static_cast<int64_t>(records.size())));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            for (size_t index = 0; index < records.size(); ++index) {
                SCOPED_TRACE(index);
                ASSERT_EQ(
                    Db().segmentation.GetValue(0, static_cast<int64_t>(index)),
                    records[index].value);
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "No positive segment-buffer capacity."));
}

// Successive base-five patterns distinguish every buffer/offset using values.
TEST_P(DatabaseTest, UnitSegmentationGetValueSelectsBufferAndOffset) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum < 2) {
                GTEST_SKIP() << "Fewer than two segment buffers supported.";
            }
            const int count = std::min(maximum, 3);
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
            const size_t addresses = static_cast<size_t>(count * kSegmentSize);
            for (size_t place = 1; place < addresses; place *= kNumValues) {
                SCOPED_TRACE(place);
                std::vector<std::vector<ExpectedRecord>> expected(count);
                for (int buffer = 0; buffer < count; ++buffer) {
                    for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                        const size_t address =
                            static_cast<size_t>(buffer * kSegmentSize + offset);
                        expected[buffer].push_back(
                            {kLegalValues[(address / place) % kNumValues],
                             static_cast<int>(address % (kRemotenessMax + 1))});
                    }
                    ASSERT_NO_FATAL_FAILURE(
                        WriteSegmentBuffer(buffer, expected[buffer]));
                }
                for (int buffer = count - 1; buffer >= 0; --buffer) {
                    SCOPED_TRACE(buffer);
                    for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                        SCOPED_TRACE(offset);
                        ASSERT_EQ(Db().segmentation.GetValue(buffer, offset),
                                  expected[buffer][offset].value);
                    }
                }
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "Fewer than two segment buffers supported."));
}

// Remoteness reads cover all values without requiring the segment value getter.
TEST_P(DatabaseTest, UnitSegmentationGetRemotenessLegalDomain) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            const auto records = AllRecords();
            ASSERT_NO_FATAL_FAILURE(
                CreateSegmentBuffers(1, static_cast<int64_t>(records.size())));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            for (size_t index = 0; index < records.size(); ++index) {
                SCOPED_TRACE(index);
                ASSERT_EQ(Db().segmentation.GetRemoteness(
                              0, static_cast<int64_t>(index)),
                          records[index].remoteness);
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "No positive segment-buffer capacity."));
}

// Distinct remotenesses identify every initialized buffer and valid offset.
TEST_P(DatabaseTest, UnitSegmentationGetRemotenessSelectsBufferAndOffset) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum < 2) {
                GTEST_SKIP() << "Fewer than two segment buffers supported.";
            }
            const int count = std::min(maximum, 3);
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
            std::vector<std::vector<ExpectedRecord>> expected(count);
            for (int buffer = 0; buffer < count; ++buffer) {
                for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                    const int address =
                        static_cast<int>(buffer * kSegmentSize + offset);
                    expected[buffer].push_back(
                        {kLegalValues[address % kNumValues], address});
                }
                ASSERT_NO_FATAL_FAILURE(
                    WriteSegmentBuffer(buffer, expected[buffer]));
            }
            for (int buffer = count - 1; buffer >= 0; --buffer) {
                SCOPED_TRACE(buffer);
                for (int64_t offset = kSegmentSize - 1; offset >= 0; --offset) {
                    SCOPED_TRACE(offset);
                    ASSERT_EQ(Db().segmentation.GetRemoteness(buffer, offset),
                              expected[buffer][offset].remoteness);
                }
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "Fewer than two segment buffers supported."));
}

// The void segment setter preserves every independently expected legal pair.
TEST_P(DatabaseTest, UnitSegmentationSetValueRemotenessLegalPairs) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            const auto records = AllRecords();
            ASSERT_NO_FATAL_FAILURE(
                CreateSegmentBuffers(1, static_cast<int64_t>(records.size())));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, records));
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "No positive segment-buffer capacity."));
}

// All value transitions and remoteness edges replace a previously seeded pair.
TEST_P(DatabaseTest, UnitSegmentationSetValueRemotenessOverwritesPair) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            std::vector<ExpectedRecord> expected;
            for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                expected.push_back({kLegalValues[offset % kNumValues],
                                    static_cast<int>(offset)});
            }
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, expected));
            const int remotenesses[] = {0, kRemotenessMax};
            const int64_t target = kSegmentSize / 2;
            for (const Value old_value : kLegalValues) {
                for (const Value new_value : kLegalValues) {
                    for (const int old_remoteness : remotenesses) {
                        for (const int new_remoteness : remotenesses) {
                            SCOPED_TRACE(::testing::Message()
                                         << old_value << ',' << old_remoteness
                                         << " -> " << new_value << ','
                                         << new_remoteness);
                            Db().segmentation.SetValueRemoteness(
                                0, target, old_value, old_remoteness);
                            expected[target] = {old_value, old_remoteness};
                            ASSERT_NO_FATAL_FAILURE(
                                AssertSegmentBuffer(0, expected));
                            Db().segmentation.SetValueRemoteness(
                                0, target, new_value, new_remoteness);
                            expected[target] = {new_value, new_remoteness};
                            ASSERT_NO_FATAL_FAILURE(
                                AssertSegmentBuffer(0, expected));
                        }
                    }
                }
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "No positive segment-buffer capacity."));
}

// A target write preserves initialized neighbors and every other active buffer.
TEST_P(DatabaseTest, UnitSegmentationSetValueRemotenessPreservesOtherRecords) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum < 2) {
                GTEST_SKIP() << "Fewer than two segment buffers supported.";
            }
            const int count = std::min(maximum, 3);
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(count, kSegmentSize));
            std::vector<std::vector<ExpectedRecord>> expected(count);
            for (int buffer = 0; buffer < count; ++buffer) {
                for (int64_t offset = 0; offset < kSegmentSize; ++offset) {
                    const int address =
                        static_cast<int>(buffer * kSegmentSize + offset);
                    expected[buffer].push_back(
                        {kLegalValues[address % kNumValues], address});
                }
                ASSERT_NO_FATAL_FAILURE(
                    WriteSegmentBuffer(buffer, expected[buffer]));
            }
            const int64_t offsets[] = {0, kSegmentSize / 2, kSegmentSize - 1};
            for (int buffer = 0; buffer < count; ++buffer) {
                SCOPED_TRACE(buffer);
                for (const int64_t offset : offsets) {
                    SCOPED_TRACE(offset);
                    auto &target = expected[buffer][offset];
                    target = {kLegalValues[(target.value + 1) % kNumValues],
                              kRemotenessMax - target.remoteness};
                    Db().segmentation.SetValueRemoteness(
                        buffer, offset, target.value, target.remoteness);
                    for (int observed = 0; observed < count; ++observed) {
                        SCOPED_TRACE(observed);
                        ASSERT_NO_FATAL_FAILURE(
                            AssertSegmentBuffer(observed, expected[observed]));
                    }
                }
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
        },
        "Fewer than two segment buffers supported."));
}

// Loading replaces overwritten memory with the explicitly saved records.
TEST_P(DatabaseTest, UnitSegmentationLoadRestoresSavedSegment) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            const auto saved = SegmentStorageRecords(1);
            const auto replacement = SegmentStorageRecords(2);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, saved));
            // Intended tier: three full segments, with disk indices 0..2.
            ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, replacement));
            ASSERT_EQ(Db().segmentation.Load(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, saved));
        },
        "No positive segment-buffer capacity."));
}

// Loading into either buffer preserves the other buffer's initialized data.
TEST_P(DatabaseTest, UnitSegmentationLoadSelectsDestinationBuffer) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum < 2) {
                GTEST_SKIP() << "Fewer than two segment buffers are supported.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(2, kSegmentSize));
            const auto saved = SegmentStorageRecords(1);
            const auto second = SegmentStorageRecords(2);
            const auto replacement = SegmentStorageRecords(3);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, saved));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(1, second));
            // Disk index 2 is independent of both active buffer indices.
            ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, replacement));
            ASSERT_EQ(Db().segmentation.Load(1, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, replacement));
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(1, saved));
            ASSERT_EQ(Db().segmentation.Load(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, saved));
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(1, saved));
        },
        "Fewer than two segment buffers are supported."));
}

// Inactive destinations are checked with an otherwise valid saved segment.
TEST_P(DatabaseTest, UnitSegmentationLoadRejectsInactiveBuffer) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    for (const int buffer : {-1, 1}) {
        SCOPED_TRACE(buffer);
        ASSERT_NO_FATAL_FAILURE(RunIsolated(
            [&] {
                ASSERT_NO_FATAL_FAILURE(Initialize());
                const int maximum = Db().segmentation.MaxNumBuffers();
                ASSERT_GE(maximum, 0);
                if (maximum == 0) {
                    GTEST_SKIP() << "No positive segment-buffer capacity.";
                }
                ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
                ASSERT_NO_FATAL_FAILURE(
                    WriteSegmentBuffer(0, SegmentStorageRecords(1)));
                ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
                StopAfterError();
                ASSERT_EQ(Db().segmentation.Load(buffer, 2),
                          kIllegalArgumentError);
            },
            "No positive segment-buffer capacity."));
        if (IsSkipped()) {
            return;
        }
    }
}

// Inactive-buffer validation does not require a tier or segment context.
TEST_P(DatabaseTest, UnitSegmentationLoadRejectsBufferBeforeCreation) {
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().segmentation.Load(0, 0), kIllegalArgumentError);
    }));
}

// An unsaved index inside the intended tier range reports a filesystem error.
TEST_P(DatabaseTest, UnitSegmentationLoadMissingSegment) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            // Intended tier: three full segments; index 1 has not been saved.
            StopAfterError();
            ASSERT_EQ(Db().segmentation.Load(0, 1), kFileSystemError);
        },
        "No positive segment-buffer capacity."));
}

// Flushed records survive replacement of their source memory buffer.
TEST_P(DatabaseTest, UnitSegmentationFlushSavesBufferContents) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            const auto saved = SegmentStorageRecords(1);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, saved));
            ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(
                WriteSegmentBuffer(0, SegmentStorageRecords(3)));
            ASSERT_EQ(Db().segmentation.Load(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, saved));
        },
        "No positive segment-buffer capacity."));
}

// Selected source buffers determine disk records regardless of disk index.
TEST_P(DatabaseTest, UnitSegmentationFlushSelectsSourceBuffer) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum < 2) {
                GTEST_SKIP() << "Fewer than two segment buffers are supported.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(2, kSegmentSize));
            const auto first = SegmentStorageRecords(1);
            const auto second = SegmentStorageRecords(2);
            const auto replacement = SegmentStorageRecords(3);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, first));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(1, second));
            ASSERT_EQ(Db().segmentation.Flush(1, 0), kSuccess);
            ASSERT_EQ(Db().segmentation.Flush(0, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, replacement));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(1, replacement));
            ASSERT_EQ(Db().segmentation.Load(0, 0), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, second));
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(1, replacement));
            ASSERT_EQ(Db().segmentation.Load(1, 2), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, second));
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(1, first));
        },
        "Fewer than two segment buffers are supported."));
}

// An inactive source is an argument error without requiring record accessors.
TEST_P(DatabaseTest, UnitSegmentationFlushRejectsInactiveBuffer) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    for (const int buffer : {-1, 1}) {
        SCOPED_TRACE(buffer);
        ASSERT_NO_FATAL_FAILURE(RunIsolated(
            [&] {
                ASSERT_NO_FATAL_FAILURE(Initialize());
                const int maximum = Db().segmentation.MaxNumBuffers();
                ASSERT_GE(maximum, 0);
                if (maximum == 0) {
                    GTEST_SKIP() << "No positive segment-buffer capacity.";
                }
                ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
                StopAfterError();
                ASSERT_EQ(Db().segmentation.Flush(buffer, 2),
                          kIllegalArgumentError);
            },
            "No positive segment-buffer capacity."));
        if (IsSkipped()) {
            return;
        }
    }
}

// An inactive flush is checked before any buffer context is established.
TEST_P(DatabaseTest, UnitSegmentationFlushRejectsBufferBeforeCreation) {
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        StopAfterError();
        ASSERT_EQ(Db().segmentation.Flush(0, 0), kIllegalArgumentError);
    }));
}

// Releasing buffers makes their former source indices inactive.
TEST_P(DatabaseTest, UnitSegmentationFlushRejectsBufferAfterFree) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.FreeBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
            StopAfterError();
            ASSERT_EQ(Db().segmentation.Flush(0, 0), kIllegalArgumentError);
        },
        "No positive segment-buffer capacity."));
}

// Negative load indices are checked independently in fresh active contexts.
TEST_P(DatabaseTest, UnitSegmentationLoadRejectsNegativeDiskIndices) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    for (const int segment : {-1, INT_MIN}) {
        SCOPED_TRACE(segment);
        ASSERT_NO_FATAL_FAILURE(RunIsolated(
            [&] {
                ASSERT_NO_FATAL_FAILURE(Initialize());
                const int maximum = Db().segmentation.MaxNumBuffers();
                ASSERT_GE(maximum, 0);
                if (maximum == 0) {
                    GTEST_SKIP() << "No positive segment-buffer capacity.";
                }
                ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
                StopAfterError();
                ASSERT_EQ(Db().segmentation.Load(0, segment),
                          kIllegalArgumentError);
            },
            "No positive segment-buffer capacity."));
        if (IsSkipped()) {
            return;
        }
    }
}

// A valid, initialized flush source still rejects every tested negative index.
TEST_P(DatabaseTest, UnitSegmentationFlushRejectsNegativeDiskIndices) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    for (const int segment : {-1, INT_MIN}) {
        SCOPED_TRACE(segment);
        ASSERT_NO_FATAL_FAILURE(RunIsolated(
            [&] {
                ASSERT_NO_FATAL_FAILURE(Initialize());
                const int maximum = Db().segmentation.MaxNumBuffers();
                ASSERT_GE(maximum, 0);
                if (maximum == 0) {
                    GTEST_SKIP() << "No positive segment-buffer capacity.";
                }
                ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
                ASSERT_NO_FATAL_FAILURE(
                    WriteSegmentBuffer(0, SegmentStorageRecords(1)));
                StopAfterError();
                ASSERT_EQ(Db().segmentation.Flush(0, segment),
                          kIllegalArgumentError);
            },
            "No positive segment-buffer capacity."));
        if (IsSkipped()) {
            return;
        }
    }
}

// Replacing one saved index restores its newest records after memory changes.
TEST_P(DatabaseTest, UnitSegmentationFlushOverwritesExistingIndex) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Load);
    REQUIRE_DATABASE_MEMBER(segmentation.GetValue);
    REQUIRE_DATABASE_MEMBER(segmentation.GetRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            const auto old = SegmentStorageRecords(1);
            const auto replacement = SegmentStorageRecords(2);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, old));
            ASSERT_EQ(Db().segmentation.Flush(0, 1), kSuccess);
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, replacement));
            ASSERT_EQ(Db().segmentation.Flush(0, 1), kSuccess);
            ASSERT_NO_FATAL_FAILURE(
                WriteSegmentBuffer(0, SegmentStorageRecords(3)));
            ASSERT_EQ(Db().segmentation.Load(0, 1), kSuccess);
            ASSERT_NO_FATAL_FAILURE(AssertSegmentBuffer(0, replacement));
        },
        "No positive segment-buffer capacity."));
}

// A single saved segment consolidates every legal pair into a normal archive.
TEST_P(DatabaseTest, UnitSegmentationConsolidateSingleSegment) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            const auto records = AllRecords();
            ASSERT_NO_FATAL_FAILURE(
                CreateSegmentBuffers(1, static_cast<int64_t>(records.size())));
            ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, records));
            ASSERT_EQ(Db().segmentation.Flush(0, 0), kSuccess);
            if (Db().TierStatus != nullptr) {
                ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
            }
            ASSERT_EQ(Db().segmentation.Consolidate(
                          static_cast<int64_t>(records.size()), 1),
                      kSuccess);
            if (Db().TierStatus != nullptr) {
                ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
            }
            ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
            ASSERT_NO_FATAL_FAILURE(VerifyArchive(kStoredTier, records));
        },
        "No positive segment-buffer capacity."));
}

// Concatenation follows disk segment order when one buffer saves all segments.
TEST_P(DatabaseTest, UnitSegmentationConsolidateMultipleSegments) {
    REQUIRE_DATABASE_MEMBER(segmentation.MaxNumBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.SetValueRemoteness);
    REQUIRE_DATABASE_MEMBER(segmentation.Flush);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    REQUIRE_DATABASE_MEMBER(ProbeInit);
    REQUIRE_DATABASE_MEMBER(ProbeDestroy);
    REQUIRE_DATABASE_MEMBER(ProbeValue);
    REQUIRE_DATABASE_MEMBER(ProbeRemoteness);
    ASSERT_NO_FATAL_FAILURE(RunIsolated(
        [&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            const int maximum = Db().segmentation.MaxNumBuffers();
            ASSERT_GE(maximum, 0);
            if (maximum == 0) {
                GTEST_SKIP() << "No positive segment-buffer capacity.";
            }
            constexpr int kNumSegments = 3;
            std::vector<ExpectedRecord> records;
            for (int i = 0; i < kNumSegments * kSegmentSize; ++i) {
                records.push_back({kLegalValues[i % kNumValues],
                                   (19 * i) % (kRemotenessMax + 1)});
            }
            records.front().remoteness = 0;
            records.back().remoteness = kRemotenessMax;
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(1, kSegmentSize));
            for (int segment = 0; segment < kNumSegments; ++segment) {
                SCOPED_TRACE(segment);
                const auto first = records.begin() + segment * kSegmentSize;
                const std::vector<ExpectedRecord> part(first,
                                                       first + kSegmentSize);
                ASSERT_NO_FATAL_FAILURE(WriteSegmentBuffer(0, part));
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
        },
        "No positive segment-buffer capacity."));
}

// Empty consolidation requires no buffers, saved segments, or probe positions.
TEST_P(DatabaseTest, UnitSegmentationConsolidateEmptyTier) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
        ASSERT_NO_FATAL_FAILURE(Initialize());
        ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, 0));
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusMissing);
        }
        ASSERT_EQ(Db().segmentation.Consolidate(0, 0), kSuccess);
        if (Db().TierStatus != nullptr) {
            ASSERT_EQ(Db().TierStatus(kStoredTier), kDbTierStatusSolved);
        }
        ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
    }));
}

// All nonnegative empty-tier shapes are valid without physical segment files.
TEST_P(DatabaseTest, UnitSegmentationConsolidateEmptyTierShapes) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    for (int count : {0, 1, 3}) {
        for (int size : {0, 1, kSegmentSize}) {
            SCOPED_TRACE(::testing::Message()
                         << "Segment count " << count << ", capacity " << size);
            ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
                ASSERT_NO_FATAL_FAILURE(Initialize());
                ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, size));
                ASSERT_EQ(Db().segmentation.Consolidate(0, count), kSuccess);
                if (Db().TierStatus != nullptr) {
                    ASSERT_EQ(Db().TierStatus(kStoredTier),
                              kDbTierStatusSolved);
                }
                ASSERT_NO_FATAL_FAILURE(ReleaseSegmentBuffers());
            }));
        }
    }
}

// Negative tier sizes are checked in independent zero-buffer contexts.
TEST_P(DatabaseTest, UnitSegmentationConsolidateRejectsNegativeTierSize) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    const int64_t sizes[] = {-1, INT64_MIN};
    for (int64_t size : sizes) {
        SCOPED_TRACE(size);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, 0));
            StopAfterError();
            ASSERT_EQ(Db().segmentation.Consolidate(size, 0),
                      kIllegalArgumentError);
        }));
    }
}

// Negative segment counts are checked independently of the valid tier size.
TEST_P(DatabaseTest, UnitSegmentationConsolidateRejectsNegativeSegmentCount) {
    REQUIRE_DATABASE_MEMBER(segmentation.CreateBuffers);
    REQUIRE_DATABASE_MEMBER(segmentation.Consolidate);
    for (int count : {-1, INT_MIN}) {
        SCOPED_TRACE(count);
        ASSERT_NO_FATAL_FAILURE(RunIsolated([&] {
            ASSERT_NO_FATAL_FAILURE(Initialize());
            ASSERT_NO_FATAL_FAILURE(CreateSegmentBuffers(0, 0));
            StopAfterError();
            ASSERT_EQ(Db().segmentation.Consolidate(0, count),
                      kIllegalArgumentError);
        }));
    }
}

#undef REQUIRE_DATABASE_PROBE_READER
#undef REQUIRE_DATABASE_CHECKPOINT
#undef REQUIRE_DATABASE_CREATION
#undef REQUIRE_DATABASE_RECORD_READERS
#undef REQUIRE_DATABASE_RECORDS
#undef REQUIRE_DATABASE_ARCHIVE
#undef REQUIRE_DATABASE_MEMBER

}  // namespace
