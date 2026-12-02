/**
 * @file it.c
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Immediate transition tier worker algorithm implementation.
 * @version 1.1.3
 * @date 2025-05-11
 *
 * @copyright This file is part of GAMESMAN, The Finite, Two-person
 * Perfect-Information Game Generator released under the GPL:
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "core/solvers/tier_solver/tier_worker/it.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "core/concurrency.h"
#include "core/constants.h"
#include "core/data_structures/bitset.h"
#include "core/db/db_manager.h"
#include "core/misc.h"
#include "core/solvers/tier_solver/tier_solver.h"
#include "core/types/base.h"
#include "core/types/database/database.h"
#include "core/types/gamesman_status.h"
#include "core/types/tier_array.h"
#include "core/types/tier_hash_set.h"

// Include and use OpenMP if the _OPENMP flag is set.
#ifdef _OPENMP
#include <omp.h>
#endif  // _OPENMP

// Note on multithreading:
//   Be careful that "if (!condition) success = false;" is not equivalent to
//   "success &= condition" or "success = condition". The former creates a race
//   condition whereas the latter may overwrite an already failing result.

// Reference to the set of tier solver API functions for the current game.
static const TierSolverApi *api_internal;

static size_t mem;              // Heap memory remaining for loading tiers.
static Tier this_tier;          // The tier being solved.
static int64_t this_tier_size;  // Size of the tier being solved.

// Canonical child tiers of the tier being solved.
static TierArray canonical_child_tiers;

// ------------------------------ Step0Initialize ------------------------------

static int TierSizeComp(const void *t1, const void *t2) {
    int64_t size1 = api_internal->GetTierSize(*(const Tier *)t1);
    int64_t size2 = api_internal->GetTierSize(*(const Tier *)t2);

    return (size1 > size2) - (size1 < size2);
}

static bool Step0_0SetupChildTiers(void) {
    Tier child_tiers[kTierSolverNumChildTiersMax];
    int num_child_tiers = api_internal->GetChildTiers(this_tier, child_tiers);
    TierHashSet dedup;
    TierHashSetInit(&dedup, 0.5);
    TierArrayInit(&canonical_child_tiers);
    for (int i = 0; i < num_child_tiers; ++i) {
        Tier canonical = api_internal->GetCanonicalTier(child_tiers[i]);
        if (TierHashSetAdd(&dedup, canonical)) {
            TierArrayAppend(&canonical_child_tiers, canonical);
        }
    }

    // Sort the array of canonical child tiers in ascending size order.
    TierArraySortExplicit(&canonical_child_tiers, TierSizeComp);
    TierHashSetDestroy(&dedup);

    return true;
}

static bool Step0Initialize(const TierSolverApi *api, Tier tier,
                            size_t memlimit) {
    api_internal = api;
    mem = memlimit;
    this_tier = tier;
    this_tier_size = api_internal->GetTierSize(tier);

    // Setup the canonical child tiers array.
    if (!Step0_0SetupChildTiers()) return false;

    // Setup the solving tier.
    mem -= DbManagerTierMemUsage(this_tier, this_tier_size);
    int error = DbManagerCreateSolvingTier(this_tier, this_tier_size);
    if (error != kSuccess) return false;

    if (canonical_child_tiers.size > 0) {
        // Make sure that there is enough memory to load the largest child tier.
        Tier largest_child_tier =
            canonical_child_tiers.array[canonical_child_tiers.size - 1];
        int64_t size = api_internal->GetTierSize(largest_child_tier);
        size_t largest_child_mem =
            DbManagerTierMemUsage(largest_child_tier, size);
        if (largest_child_mem > mem) return false;
    }

    return true;
}

// ------------------------------- Step1Iterate -------------------------------

static bool Step1_0LoadChildTiers(Bitset *processed) {
    // Assuming canonical_child_tiers have been sorted in ascending size order.
    for (int64_t i = canonical_child_tiers.size - 1; i >= 0; --i) {
        // Skip if already processed.
        if (BitsetTest(processed, i)) continue;

        // Check if the tier can be loaded.
        Tier child_tier = canonical_child_tiers.array[i];
        int64_t size = api_internal->GetTierSize(child_tier);
        size_t required =
            DbManagerTierMemUsage(canonical_child_tiers.array[i], size);
        if (required > mem) continue;  // Not enough memory to load this tier.

        // The tier can be loaded. Proceed to loading.
        mem -= required;
        BitsetSet(processed, i);
        int error = DbManagerLoadTier(child_tier, size);
        if (error != kSuccess) return false;
    }

    return true;
}

static bool IsCanonicalPosition(Position position) {
    TierPosition tier_position = {.tier = this_tier, .position = position};
    return api_internal->GetCanonicalPosition(tier_position) == position;
}

static Value GetParentValue(Value child_value) {
    switch (child_value) {
        case kWin:
            return kLose;

        case kTie:
            return kTie;

        case kDraw:
            return kDraw;

        case kLose:
            return kWin;

        // This may happen if the weak IsLegalPosition check fails to
        // identify the parent position as illegal but correctly identifies
        // one of its children as illegal.
        case kUndecided:
            return kUndecided;
        default:
            NotReached("GetParentValue: unknown value");
    }

    return kUndecided;
}

// The score of a move ranks the outcome it leads to from the perspective of the
// player making the move. The best move is the one with the highest score. Note
// that it is not always the move to the child that is worst for the opponent.
// Win and lose are opposites, but both players prefer a tie to a draw, and a
// shorter tie to a longer one.

enum {
    kScoreShift = 24,                // Leaves room for all values in 32 bits.
    kScoreScale = 1 << kScoreShift,  // Gap between scores of adjacent values.
};

static_assert(kUndecided < kLose && kLose < kDraw && kDraw < kTie &&
                  kTie < kWin && kWin < kNumValues,
              "Scores rely on this order of values");
static_assert(kRemotenessMax < kScoreScale / 2,
              "Scores of adjacent values must not overlap");

/**
 * Scores of the moves to a child position, indexed by child value + 1. The
 * score of a move is linear in the remoteness of the child.
 */
static const struct {
    int32_t base;   // Score if the remoteness of the child is 0.
    int32_t slope;  // Change in score per unit of child remoteness.
} kMoveScores[] = {
    // The tier of the child is not loaded. Scores lower than any other move.
    [kErrorValue + 1] = {0, 0},

    // The child is illegal, and therefore so is the parent (see
    // GetParentValue). Scores higher than any other move so that the parent
    // becomes undecided too.
    [kUndecided + 1] = {kNumValues * kScoreScale, 0},

    // Win sooner, tie sooner, lose later. Draws have no remoteness.
    [kLose + 1] = {kWin * kScoreScale - 1, -1},
    [kTie + 1] = {kTie * kScoreScale - 1, -1},
    [kDraw + 1] = {kDraw * kScoreScale, 0},
    [kWin + 1] = {kLose * kScoreScale + 1, 1},
};

static int32_t GetMoveScore(int child_value, int child_remoteness) {
    assert(child_value >= kErrorValue && child_value < kNumValues);

    return kMoveScores[child_value + 1].base +
           kMoveScores[child_value + 1].slope * child_remoteness;
}

/**
 * @brief Returns the score of the best move found at `parent` in all previous
 * passes.
 */
static int32_t GetInitialScore(Position parent, bool first_pass) {
    // The record of this position is not written until the end of the first
    // pass. Begin with the worst possible outcome: lose in 1.
    if (first_pass) {
        return GetMoveScore(kWin, 0);
    }

    // The outcome saved by the previous pass is equivalent to a move to a child
    // that gives the parent this outcome. GetParentValue is its own inverse.
    Value child_value = GetParentValue(DbManagerGetValue(parent));

    // This is -1 for undecided and draw, which are saved with remoteness 0. It
    // does not affect their scores because their slopes are 0.
    int child_remoteness = DbManagerGetRemoteness(parent) - 1;

    return GetMoveScore(child_value, child_remoteness);
}

static void SetOutcomeFromScore(Position parent, int32_t score) {
    // The nearest multiple of kScoreScale gives the value, and the distance to
    // it is the remoteness.
    int32_t value = (score + kScoreScale / 2) >> kScoreShift;
    int32_t remoteness = abs(score - value * kScoreScale);
    if (value == kNumValues) {
        value = kUndecided;
    }
    DbManagerSetValueRemoteness(parent, (Value)value, remoteness);
}

/**
 * @brief Sets the value and remoteness of `parent` to the best outcome of all
 * moves to the `children` in loaded tiers, or the outcome found in previous
 * passes if it is better.
 *
 * @details Database lookups dominate the running time. Each child needs two of
 * them. There is no need to also check if its tier is loaded because
 * `DbManagerGetValueFromLoaded` returns `kErrorValue` if not. All values are
 * read first in a tight loop, because only the first lookup of each child may
 * miss the cache and this allows the CPU to overlap more misses. No branch
 * depends on the records read, because the CPU cannot detect a misprediction
 * and recover from it until the record arrives from memory.
 */
static void MaximizeParent(
    Position parent,
    const TierPosition children[static kTierSolverNumChildPositionsMax],
    int num_children, bool first_pass) {
    //
    int8_t values[kTierSolverNumChildPositionsMax];
    for (int i = 0; i < num_children; ++i) {
        values[i] = (int8_t)DbManagerGetValueFromLoaded(children[i].tier,
                                                        children[i].position);
    }

    int32_t best_score = GetInitialScore(parent, first_pass);
    for (int i = 0; i < num_children; ++i) {
        int remoteness = DbManagerGetRemotenessFromLoaded(children[i].tier,
                                                          children[i].position);
        int32_t score = GetMoveScore(values[i], remoteness);
        best_score = score > best_score ? score : best_score;
    }
    SetOutcomeFromScore(parent, best_score);
}

static bool Step1_1IterateOnePass(bool first_pass) {
    ConcurrentBool success;
    ConcurrentBoolInit(&success, true);
    PRAGMA_OMP(parallel for schedule(dynamic, 1024))
    for (Position pos = 0; pos < this_tier_size; ++pos) {
        if (!success) continue;  // Fail fast.
        TierPosition tier_position = {.tier = this_tier, .position = pos};

        // Skip if illegal or non-canonical.
        if (!api_internal->IsLegalPosition(tier_position) ||
            !IsCanonicalPosition(pos)) {
            continue;
        }

        Value primitive_value = api_internal->Primitive(tier_position);
        if (primitive_value != kUndecided) {  // If primitive...
            // Set value immediately and continue to the next position.
            DbManagerSetValueRemoteness(pos, primitive_value, 0);
            continue;
        }

        // tier_position is not primitive, generate child positions and minimax.
        TierPosition child_positions[kTierSolverNumChildPositionsMax];
        int num_child_positions = api_internal->GetCanonicalChildPositions(
            tier_position, child_positions);

        MaximizeParent(pos, child_positions, num_child_positions, first_pass);
    }

    return ConcurrentBoolLoad(&success);
}

static void Step1_2UnloadChildTiers(void) {
    for (int64_t i = 0; i < canonical_child_tiers.size; ++i) {
        Tier child_tier = canonical_child_tiers.array[i];
        if (DbManagerIsTierLoaded(child_tier)) {
            DbManagerUnloadTier(child_tier);
            int64_t child_tier_size = api_internal->GetTierSize(child_tier);
            mem += DbManagerTierMemUsage(child_tier, child_tier_size);
        }
    }
}

static bool Step1Iterate(void) {
    bool success = false;
    bool first_pass = true;
    Bitset *processed = BitsetCreate(canonical_child_tiers.size);
    do {
        // Load as many child tiers as possible in each iteration.
        if (!Step1_0LoadChildTiers(processed)) goto _bailout;

        // Do one pass of scanning.
        if (!Step1_1IterateOnePass(first_pass)) goto _bailout;
        first_pass = false;

        // Unload all child tiers.
        Step1_2UnloadChildTiers();
    } while (BitsetCount(processed) < canonical_child_tiers.size);
    success = true;

_bailout:
    Step1_2UnloadChildTiers();
    BitsetDestroy(processed);

    return success;
}

// ------------------------------- Step2FlushDb -------------------------------

static void Step2FlushDb(void) {
    if (DbManagerFlushSolvingTier(NULL) != 0) {
        fprintf(stderr,
                "Step2FlushDb: an error has occurred while flushing of the "
                "current tier. The database file for tier %" PRITier
                " may be corrupt.\n",
                this_tier);
    }
    if (DbManagerFreeSolvingTier() != 0) {
        fprintf(stderr,
                "Step2FlushDb: an error has occurred while freeing of the "
                "current tier's in-memory database. Tier: %" PRITier "\n",
                this_tier);
    }
}

// ------------------------------- Step3Cleanup -------------------------------

static void Step3Cleanup(void) {
    this_tier = kIllegalTier;
    this_tier_size = kIllegalSize;
    for (int64_t i = 0; i < canonical_child_tiers.size; ++i) {
        Tier child_tier = canonical_child_tiers.array[i];
        if (DbManagerIsTierLoaded(child_tier)) DbManagerUnloadTier(child_tier);
    }
    TierArrayDestroy(&canonical_child_tiers);
    DbManagerFreeSolvingTier();
}

// -----------------------------------------------------------------------------
// ------------------------- TierWorkerSolveItInternal -------------------------
// -----------------------------------------------------------------------------

int TierWorkerSolveITInternal(const TierSolverApi *api, Tier tier,
                              const TierSolverSolveOptions *options,
                              bool *solved) {
    if (solved != NULL) *solved = false;
    int ret = kRuntimeError;
    if (!options->force && DbManagerTierStatus(tier) == kDbTierStatusSolved) {
        goto _done;
    }

    /* Immediate transition main algorithm. */
    if (!Step0Initialize(api, tier, options->memlimit)) goto _bailout;
    if (!Step1Iterate()) goto _bailout;
    Step2FlushDb();
    if (solved != NULL) *solved = true;

_done:
    ret = kSuccess;  // Success.

_bailout:
    Step3Cleanup();
    return ret;
}
