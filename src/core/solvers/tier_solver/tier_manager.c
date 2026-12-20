/**
 * @file tier_manager.c
 * @author Max Delgadillo: designed and implemented the original version
 * of tier solver (solveretrograde.c in GamesmanClassic.)
 * @author Robert Shi (robertyishi@berkeley.edu): Separated functions that
 * handle tier graph traversal and management into its own module, and
 * redesigned retrograde tier analysis process to enable concurrent solving
 * of multiple tiers.
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Implementation of the manager module of the Loopy Tier Solver.
 *
 * @details The tier manager module is responsible for scanning, validating, and
 * creating the tier graph in memory, keeping track of solvable and solved
 * tiers, and dispatching jobs to the tier worker module.
 * @version 2.0.0
 * @date 2026-06-04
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

#include "core/solvers/tier_solver/tier_manager.h"

#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "core/analysis/analysis.h"
#include "core/constants.h"
#include "core/db/db_manager.h"
#include "core/gamesman_memory.h"
#include "core/misc.h"
#include "core/solvers/tier_solver/reverse_tier_graph.h"
#include "core/solvers/tier_solver/tier_analyzer.h"
#include "core/solvers/tier_solver/tier_solver.h"
#include "core/solvers/tier_solver/tier_worker.h"
#include "core/solvers/tier_solver/tier_worker/test.h"
#include "core/types/base.h"
#include "core/types/database/database.h"
#include "core/types/gamesman_status.h"
#include "core/types/tier_array.h"
#include "core/types/tier_hash_map.h"
#include "core/types/tier_hash_set.h"
#include "core/types/tier_queue.h"
#include "core/types/tier_stack.h"

#ifdef USE_MPI
#include <mpi.h>

#include "core/solvers/tier_solver/tier_mpi.h"
#include "libs/mpi/xmpi.h"
#endif  // USE_MPI

enum TierManagementType {
    kTierSolving,
    kTierAnalyzing,
};

enum TierGraphNodeStatus {
    kStatusNotVisited,
    kStatusInProgress,
    kStatusClosed,
    kNumStatus
};

enum TierGraphErrorTypes {
    kTierGraphNoError,
    kTierGraphOutOfMemory,
    kTierGraphLoopDetected,
};

// Reference to the API functions from tier_solver.
static const TierSolverApi *api_internal;

// The tier graph that maps each tier to its value. The value of a tier contains
// information about its number of undecided children (or undiscovered parents
// if the graph is reversed) and discovery status. The discovery status is used
// to detect loops in the tier graph during topological sort.
static TierHashMap tier_graph;
static TierQueue pending_tiers;  // Tiers ready to be solved/analyzed.

// Size of the largest tier in number of positions.
static int64_t max_tier_size;

// Largest tier in the tier graph.
static Tier largest_tier;

// Size of the largest "group" of tiers. A group of tiers consists of a parent
// tier and either all of its tier children or its largest child tier, depending
// on the type of the parent tier. This is used to determine the least amount of
// memory needed to solve the game.
static int64_t max_tier_group_size;

// Parent of the largest tier group.
static Tier largest_tier_group_parent;

// Cached reverse tier graph of the game.
static ReverseTierGraph reverse_tier_graph;

// Counter for the number of positions waiting to be processed.
static int64_t total_size;

// Counter for the total number of tiers in the game.
static int64_t total_tiers;

// Counter for the total number of canonical tiers in the game.
static int64_t total_canonical_tiers;

// Counter for the number of positions processed so far.
static int64_t processed_size;

// Counter for the number of tiers processed so far.
static int64_t processed_tiers;

// Counter for the number of tiers skipped so far.
static int64_t skipped_tiers;

// Counter for the number of tiers failed to be processed so far.
static int64_t failed_tiers;

// Game-level statistics.
static Analysis game_analysis;

// Helper functions.

static int InitGlobalVariables(int type);
static TierArray PopParentTiers(Tier child);
static TierArray GetParentTiers(Tier child);
static void DestroyGlobalVariables(void);

static int BuildTierGraph(int type);
static int BuildTierGraphProcessChildren(Tier parent, TierStack *fringe,
                                         int type);
static void BuildTierGraphUpdateAnalysis(Tier parent);
static int EnqueuePrimitiveTiers(void);
static void CreateTierGraphPrintError(int error);

#ifndef USE_MPI
static int SolveTierGraph(const TierSolverSolveOptions *options);
#else   // USE_MPI
static int SolveTierGraphMpi(const TierSolverSolveOptions *options);
static void SolveTierGraphMpiTerminateWorkers(void);
static void SolveTierGraphMpiSolveAll(time_t begin_time,
                                      const TierSolverSolveOptions *options);
static void PrintDispatchMessage(Tier tier, int worker_rank);
#endif  // USE_MPI
static bool SolveUpdateTierGraph(Tier solved_tier);
static void SolveTierGraphPrintTime(Tier tier, double time_elapsed_seconds,
                                    bool solved, bool verbose);
static void PrintSolverResult(double time_elapsed);

static int64_t NumTiersAndStatusToValue(int num_tiers, int status);
static int ValueToStatus(int64_t value);
static int ValueToNumTiers(int64_t value);

static int64_t GetValue(Tier tier);
static int GetStatus(Tier tier);
static int GetNumTiers(Tier tier);

static bool TierGraphSetInitial(Tier tier);
static bool TierGraphSetStatus(Tier tier, int status);
static bool TierGraphSetNumTiers(Tier tier, int num_tiers);
static bool IncrementNumParentTiers(Tier tier);

static bool IsCanonicalTier(Tier tier);

static int DiscoverTierGraph(bool force, int verbose, size_t memlimit);
static void PrintAnalyzed(Tier tier, const Analysis *analysis, int verbose);
static void AnalyzeUpdateTierGraph(Tier analyzed_tier);
static void PrintAnalyzerResult(void);

static int TestTierGraph(long seed, int64_t test_size);
static void PrintTierGraphAnalysis(void);
static void PrintTestResult(double time_elapsed);

// -----------------------------------------------------------------------------

int TierManagerSolve(const TierSolverApi *api,
                     const TierSolverSolveOptions *options) {
    time_t begin = time(NULL);
    api_internal = api;
    int error = InitGlobalVariables(kTierSolving);
    if (error != 0) {
        fprintf(stderr,
                "TierManagerSolve: initialization failed with code %d.\n",
                error);
        return error;
    }

#ifndef USE_MPI  // If not using MPI
    int ret = SolveTierGraph(options);
#else   // Using MPI
    int ret = SolveTierGraphMpi(options);
#endif  // USE_MPI
    DestroyGlobalVariables();

    time_t end = time(NULL);
    if (options->verbose > 0) {
        printf("Time Elapsed: %d seconds\n", (int)difftime(end, begin));
    }

    return ret;
}

int TierManagerAnalyze(const TierSolverApi *api,
                       const TierSolverAnalyzeOptions *options) {
    api_internal = api;
    int error = InitGlobalVariables(kTierAnalyzing);
    if (error != 0) {
        fprintf(stderr,
                "TierManagerAnalyze: initialization failed with code %d.\n",
                error);
        return error;
    }

    int ret =
        DiscoverTierGraph(options->force, options->verbose, options->memlimit);
    DestroyGlobalVariables();

    return ret;
}

int TierManagerTest(const TierSolverApi *api,
                    const TierSolverTestOptions *options) {
    api_internal = api;
    int error = InitGlobalVariables(kTierSolving);
    if (error != 0) {
        fprintf(stderr,
                "TierManagerTest: initialization failed with code %d.\n",
                error);
        return kTierSolverTestDependencyError;
    }
    PrintTierGraphAnalysis();

    int ret = TestTierGraph(options->seed, options->test_size);
    DestroyGlobalVariables();

    return ret;
}

// -----------------------------------------------------------------------------

static int InitGlobalVariables(int type) {
    max_tier_size = -1;
    largest_tier = kIllegalTier;
    max_tier_group_size = -1;
    largest_tier_group_parent = kIllegalTier;

    total_size = 0;
    total_tiers = 0;
    total_canonical_tiers = 0;
    processed_size = 0;
    processed_tiers = 0;
    skipped_tiers = 0;
    failed_tiers = 0;
    TierQueueInit(&pending_tiers);
    TierHashMapInit(&tier_graph, 0.5);
    ReverseTierGraphInit(&reverse_tier_graph);
    if (type == kTierAnalyzing) {
        AnalysisInit(&game_analysis);
        AnalysisSetHashSize(&game_analysis, 0);
    }

    return BuildTierGraph(type);
}

static TierArray PopParentTiers(Tier child) {
    return ReverseTierGraphPopParentsOf(&reverse_tier_graph, child);
}

static TierArray GetParentTiers(Tier child) {
    return ReverseTierGraphGetParentsOf(&reverse_tier_graph, child);
}

static void DestroyGlobalVariables(void) {
    TierHashMapDestroy(&tier_graph);
    ReverseTierGraphDestroy(&reverse_tier_graph);
    TierQueueDestroy(&pending_tiers);
}

/**
 * @brief DFS from initial tier with loop detection.
 *
 * @details Iterative topological sort using DFS and node coloring (status
 * marking). Algorithm by Ctrl, stackoverflow.com.
 * https://stackoverflow.com/a/73210346
 */
static int BuildTierGraph(int type) {
    int ret = 1;
    TierStack fringe;
    TierStackInit(&fringe);
    Tier initial_tier = api_internal->GetInitialTier();
    initial_tier = api_internal->GetCanonicalTier(initial_tier);
    if (!TierStackPush(&fringe, initial_tier)) goto _bailout;
    if (!TierGraphSetInitial(initial_tier)) goto _bailout;

    while (!TierStackEmpty(&fringe)) {
        Tier parent = TierStackTop(&fringe);
        int status = GetStatus(parent);
        if (status == kStatusInProgress) {
            if (!TierGraphSetStatus(parent, kStatusClosed)) goto _bailout;
            TierStackPop(&fringe);
            continue;
        } else if (status == kStatusClosed) {
            TierStackPop(&fringe);
            continue;
        }
        if (!TierGraphSetStatus(parent, kStatusInProgress)) goto _bailout;
        int error = BuildTierGraphProcessChildren(parent, &fringe, type);
        if (error != kTierGraphNoError) {
            ret = error;
            goto _bailout;
        }
    }
    ret = 0;

_bailout:
    TierStackDestroy(&fringe);
    if (ret != 0) {
        TierHashMapDestroy(&tier_graph);
        ReverseTierGraphDestroy(&reverse_tier_graph);
        CreateTierGraphPrintError(ret);
    } else if (type == kTierSolving) {
        EnqueuePrimitiveTiers();
    } else {  // type == kTierAnalyzing
        TierQueuePush(&pending_tiers, initial_tier);
    }

    return ret;
}

/**
 * @brief Returns an array of unique canonical child tiers of tier \p parent.
 * Uniqueness is enforced through deduplication of child tiers that are
 * symmetric to each other.
 */
static int GetCanonicalChildTiers(
    Tier parent, Tier child_tiers[static kTierSolverNumChildTiersMax]) {
    //
    int ret = 0;
    TierHashSet dedup;
    TierHashSetInit(&dedup, 0.5);
    Tier raw[kTierSolverNumChildTiersMax];
    int num_raw = api_internal->GetChildTiers(parent, raw);
    for (int i = 0; i < num_raw; ++i) {
        Tier canonical = api_internal->GetCanonicalTier(raw[i]);
        if (TierHashSetAdd(&dedup, canonical)) {
            child_tiers[ret++] = canonical;
        }
    }
    TierHashSetDestroy(&dedup);

    return ret;
}

static void PrintDuplicateError(
    Tier parent, const Tier children[static kTierSolverNumChildTiersMax],
    int num_children, int i) {
    //
    char name[kDbFileNameLengthMax + 1];
    api_internal->GetTierName(parent, name);
    printf("ERROR: tier [%s] (#%" PRITier
           ") contains duplicate tier children\n",
           name, parent);
    api_internal->GetTierName(children[i], name);
    printf("The duplicated child tier is [%s] (#%" PRITier ")\n", name,
           children[i]);
    printf("List of all child tiers:\n");
    for (int j = 0; j < num_children; ++j) {
        api_internal->GetTierName(children[j], name);
        printf("[%s] (#%" PRITier ")\n", name, children[j]);
    }
    printf("\n");
}

/**
 * @brief Returns the number of unique canonical child tiers of tier \p parent
 * in the array of tier \p children, or -1 if there is a duplicate in
 * \p children.
 */
static int GetNumCanonicalChildTiers(
    Tier parent, const Tier children[static kTierSolverNumChildTiersMax],
    int num_children) {
    //
    int ret = 0;
    TierHashSet dedup, canonical_dedup;
    TierHashSetInit(&dedup, 0.5);
    TierHashSetInit(&canonical_dedup, 0.5);
    int i;
    for (i = 0; i < num_children; ++i) {  // For each child
        if (!TierHashSetAdd(&dedup, children[i])) {
            ret = -1;
            break;
        }

        Tier canonical = api_internal->GetCanonicalTier(children[i]);
        ret += TierHashSetAdd(&canonical_dedup, canonical);
    }
    TierHashSetDestroy(&dedup);
    TierHashSetDestroy(&canonical_dedup);
    if (ret < 0) PrintDuplicateError(parent, children, num_children, i);

    return ret;
}

static int BuildTierGraphProcessChildren(Tier parent, TierStack *fringe,
                                         int type) {
    // Add tier size to total if it is canonical.
    ++total_tiers;
    if (IsCanonicalTier(parent)) {
        ++total_canonical_tiers;
        total_size += api_internal->GetTierSize(parent);
    }

    Tier children[kTierSolverNumChildTiersMax];
    int num_children = api_internal->GetChildTiers(parent, children);
    BuildTierGraphUpdateAnalysis(parent);
    int num_canonical_tier_children =
        GetNumCanonicalChildTiers(parent, children, num_children);
    if (num_canonical_tier_children < 0) return kIllegalGameTierGraphError;

    if (type == kTierSolving) {
        if (!TierGraphSetNumTiers(parent, num_canonical_tier_children)) {
            return kTierGraphOutOfMemory;
        }
    } else {  // type == kTierAnalyzing
        for (int i = 0; i < num_children; ++i) {
            Tier child = children[i];
            if (!IncrementNumParentTiers(child)) return kTierGraphOutOfMemory;
        }
    }

    for (int i = 0; i < num_children; ++i) {
        Tier child = children[i];
        if (ReverseTierGraphAdd(&reverse_tier_graph, child, parent) != 0) {
            return kTierGraphOutOfMemory;
        }

        if (!TierHashMapContains(&tier_graph, child)) {
            if (!TierGraphSetInitial(child)) return kTierGraphOutOfMemory;
        }

        int status = GetStatus(child);
        if (status == kStatusNotVisited) {
            TierStackPush(fringe, child);
        } else if (status == kStatusInProgress) {
            return kTierGraphLoopDetected;
        }  // else, child tier is already closed and we take no action.
    }

    return kTierGraphNoError;
}

static void BuildTierGraphUpdateAnalysis(Tier parent) {
    // If the parent tier is not canonical, then it is never solved.
    // So, there is no need to consider it in the analysis.
    if (!IsCanonicalTier(parent)) return;

    // Check if this is the largest tier.
    int64_t group_size = api_internal->GetTierSize(parent);
    if (group_size > max_tier_size) {
        max_tier_size = group_size;
        largest_tier = parent;
    }

    // Check if this is the largest group of tiers.
    Tier canonical_children[kTierSolverNumChildTiersMax];
    int num_canonical_children =
        GetCanonicalChildTiers(parent, canonical_children);
    if (api_internal->GetTierType(parent) == kTierTypeImmediateTransition) {
        int64_t largest_child_size = 0;
        for (int i = 0; i < num_canonical_children; ++i) {
            int64_t this_child_size =
                api_internal->GetTierSize(canonical_children[i]);
            if (this_child_size > largest_child_size) {
                largest_child_size = this_child_size;
            }
        }
        group_size += largest_child_size;
    } else {
        for (int i = 0; i < num_canonical_children; ++i) {
            group_size += api_internal->GetTierSize(canonical_children[i]);
        }
    }

    if (group_size > max_tier_group_size) {
        max_tier_group_size = group_size;
        largest_tier_group_parent = parent;
    }
}

static int EnqueuePrimitiveTiers(void) {
    TierHashMapIterator it = TierHashMapBegin(&tier_graph);
    Tier tier;
    int64_t value;
    while (TierHashMapIteratorNext(&it, &tier, &value)) {
        if (ValueToNumTiers(value) == 0) {
            if (!TierQueuePush(&pending_tiers, tier)) {
                return kMallocFailureError;
            }
        }
    }

    if (TierQueueEmpty(&pending_tiers)) {
        fprintf(stderr,
                "EnqueuePrimitiveTiers: (BUG) The tier graph contains no "
                "primitive tiers.\n");
        return kIllegalGameTierGraphError;
    }
    return kSuccess;
}

static void CreateTierGraphPrintError(int error) {
    switch (error) {
        case kSuccess:
            break;

        case kTierGraphOutOfMemory:
            fprintf(stderr, "BuildTierGraph: out of memory.\n");
            break;

        case kTierGraphLoopDetected:
            fprintf(stderr,
                    "BuildTierGraph: a loop is detected in the tier graph.\n");
            break;
    }
}

#ifndef USE_MPI

static int SolveTierGraph(const TierSolverSolveOptions *options) {
    double time_elapsed = 0.0;
    if (options->verbose > 0) {
        printf("Begin solving all %" PRId64 " tiers (%" PRId64
               " canonical) of total size %" PRId64 " (positions)\n",
               total_tiers, total_canonical_tiers, total_size);
    }

    while (!TierQueueEmpty(&pending_tiers)) {
        Tier tier = TierQueuePop(&pending_tiers);
        if (IsCanonicalTier(tier)) {  // Only solve canonical tiers.
            time_t begin = time(NULL);
            bool solved;
            TierType type = api_internal->GetTierType(tier);
            int method = TierWorkerRecommendMethodForTierType(type);
            int error = TierWorkerSolve(method, tier, options, &solved);
            if (error == 0) {
                // Solve succeeded.
                SolveUpdateTierGraph(tier);
                ++processed_tiers;
            } else {
                printf("Failed to solve tier %" PRITier ", code %d\n", tier,
                       error);
                ++failed_tiers;
            }
            time_t end = time(NULL);
            time_elapsed += difftime(end, begin);
            SolveTierGraphPrintTime(tier, time_elapsed, solved,
                                    options->verbose);
        } else {
            ++skipped_tiers;
        }
    }
    if (options->verbose > 0) PrintSolverResult(time_elapsed);
    if (failed_tiers == 0) {
        int error = DbManagerSetGameSolved();
        if (error != kSuccess) {
            fprintf(stderr,
                    "SolveTierGraph: DB manager failed to set current game as "
                    "solved (code %d)\n",
                    error);
            return error;
        }
    }

    return kSuccess;
}

#else  // USE_MPI

static int SolveTierGraphMpi(const TierSolverSolveOptions *options) {
    if (options->verbose > 0) {
        printf("Begin solving all %" PRId64 " tiers (%" PRId64
               " canonical) of total size %" PRId64 " (positions)\n",
               total_tiers, total_canonical_tiers, total_size);
    }

    time_t begin_time = time(NULL);
    SolveTierGraphMpiSolveAll(begin_time, options);
    SolveTierGraphMpiTerminateWorkers();
    double time_elapsed = difftime(time(NULL), begin_time);
    if (options->verbose > 0) PrintSolverResult(time_elapsed);
    if (failed_tiers == 0) {
        int error = DbManagerSetGameSolved();
        if (error != kSuccess) {
            fprintf(
                stderr,
                "SolveTierGraphMpi: DB manager failed to set current game as "
                "solved (code %d)\n",
                error);
            return error;
        }
    }

    return kSuccess;
}

static void SolveTierGraphMpiTerminateWorkers(void) {
    int num_workers = SafeMpiCommSize(MPI_COMM_WORLD) - 1, num_terminated = 0;

    while (num_terminated < num_workers) {
        TierMpiWorkerMessage worker_msg;
        int worker_rank;
        TierMpiManagerRecvAnySource(&worker_msg, &worker_rank);
        TierMpiManagerSendTerminate(worker_rank);
        ++num_terminated;
    }
}

static void SolveTierGraphMpiSolveAll(time_t begin_time,
                                      const TierSolverSolveOptions *options) {
    static Tier job_list[kMpiNumNodesMax];
    static TierArray solving_tiers;
    TierArrayInit(&solving_tiers);

    while (!TierQueueEmpty(&pending_tiers) || !TierArrayEmpty(&solving_tiers)) {
        TierMpiWorkerMessage worker_msg;
        int worker_rank;
        TierMpiManagerRecvAnySource(&worker_msg, &worker_rank);
        if (worker_msg.request != kTierMpiRequestCheck) {  // Not just checking.
            bool solved = (worker_msg.request == kTierMpiRequestReportSolved);
            Tier tier = job_list[worker_rank];
            if (worker_msg.request == kTierMpiRequestReportError) {  // Failed.
                printf("Failed to solve tier %" PRITier ", code %d\n", tier,
                       worker_msg.error);
                ++failed_tiers;
            } else {  // Successfully solved or loaded.
                SolveUpdateTierGraph(tier);
                ++processed_tiers;
            }
            TierArrayRemoveUnordered(&solving_tiers, tier);

            double time_elapsed = difftime(time(NULL), begin_time);
            SolveTierGraphPrintTime(tier, time_elapsed, solved,
                                    options->verbose);
        }
        // The worker node that we received a message from is now idle.

        // Keep popping off non-nanonical tiers from the front of the pending
        // tier queue until we see the first canonical one or the list becomes
        // empty.
        while (!TierQueueEmpty(&pending_tiers) &&
               !IsCanonicalTier(TierQueueFront(&pending_tiers))) {
            ++skipped_tiers;
            TierQueuePop(&pending_tiers);
        }
        if (!TierQueueEmpty(&pending_tiers)) {
            // A solvable tier is available, dispatch it to the worker node.
            Tier tier = TierQueuePop(&pending_tiers);
            PrintDispatchMessage(tier, worker_rank);
            job_list[worker_rank] = tier;
            TierMpiManagerSendSolve(worker_rank, tier);
            TierArrayAppend(&solving_tiers, tier);
        } else {
            // No solvable tiers available, let the worker node go to sleep.
            TierMpiManagerSendSleep(worker_rank);
        }
    }

    TierArrayDestroy(&solving_tiers);
}

static void PrintDispatchMessage(Tier tier, int worker_rank) {
    char tier_name[kDbFileNameLengthMax + 1];
    api_internal->GetTierName(tier, tier_name);
    printf("Dispatching tier [%s] (#%" PRITier ") to worker %d.\n", tier_name,
           tier, worker_rank);
    fflush(stdout);
}

#endif  // USE_MPI

static bool SolveUpdateTierGraph(Tier solved_tier) {
    TierArray parent_tiers = PopParentTiers(solved_tier);
    TierHashSet canonical_parents;
    TierHashSetInit(&canonical_parents, 0.5);
    for (int64_t i = 0; i < parent_tiers.size; ++i) {
        // Update canonical parent's number of unsolved children only.
        Tier canonical = api_internal->GetCanonicalTier(parent_tiers.array[i]);
        if (!TierHashSetAdd(&canonical_parents, canonical)) {
            // It is possible that a child has two parents that are symmetrical
            // to each other. In this case, we should only decrement the child
            // counter once.
            continue;
        }
        int num_unsolved_child_tiers = GetNumTiers(canonical);
        if (num_unsolved_child_tiers <= 0) {
            char name[kDbFileNameLengthMax + 1];
            api_internal->GetTierName(canonical, name);
            printf(
                "SolveUpdateTierGraph: ERROR - attempting to reduce the number "
                "of unsolved children of tier [%s] (#%" PRITier
                ") below zero. This typically indicates a bug in the game's "
                "tier symmetry removal code.\n",
                name, canonical);
            return false;
        }

        bool success =
            TierGraphSetNumTiers(canonical, num_unsolved_child_tiers - 1);
        assert(success);
        (void)success;
        if (num_unsolved_child_tiers == 1) {
            TierQueuePush(&pending_tiers, canonical);
        }
    }
    TierHashSetDestroy(&canonical_parents);
    TierArrayDestroy(&parent_tiers);

    return true;
}

static char *GetTimeStampString(void) {
    time_t rawtime = time(NULL);
    static char time_str[26];  // 26 bytes as requested by ctime_r.
    ctime_r(&rawtime, time_str);
    time_str[strlen(time_str) - 1] = '\0';  // Get rid of the trailing '\n'.

    return time_str;
}

static void SolveTierGraphPrintTime(Tier tier, double time_elapsed_seconds,
                                    bool solved, bool verbose) {
    int64_t tier_size = api_internal->GetTierSize(tier);
    if (verbose > 0) printf("%s: ", GetTimeStampString());
    ReadOnlyString operation;
    if (solved) {
        processed_size += tier_size;
        operation = "solving";
    } else {
        total_size -= tier_size;
        operation = "checking";
    }
    if (verbose > 0) {
        char tier_name[kDbFileNameLengthMax + 1];
        api_internal->GetTierName(tier, tier_name);
        printf("Finished %s tier [%s] ", operation, tier_name);
        printf("(#%" PRITier ") of size %" PRId64 ", ", tier, tier_size);

        int64_t remaining_size = total_size - processed_size;
        printf("remaining size %" PRId64 ". ", remaining_size);

        printf("Current speed: ");
        if (time_elapsed_seconds > 0.0) {
            double speed = (double)processed_size / time_elapsed_seconds;
            printf("%f positions/sec. ", speed);
        } else {
            printf("N/A. ");
        }

        char time_string[32];
        if (processed_size > 0) {
            double time_remaining = time_elapsed_seconds /
                                    (double)processed_size *
                                    (double)remaining_size;
            SecondsToFormattedTimeString(time_remaining, time_string,
                                         sizeof(time_string));
        } else {
            snprintf(time_string, sizeof(time_string), "unknown");
        }
        printf("Estimated time remaining: %s.\n", time_string);
    }
    fflush(stdout);
}

static void PrintSolverResult(double time_elapsed) {
    printf(
        "Finished solving all tiers in %d second(s).\n"
        "Number of canonical tiers solved: %" PRId64
        "\nNumber of non-canonical tiers skipped: %" PRId64
        "\nNumber of tiers failed due to OOM: %" PRId64
        "\nTotal tiers scanned: %" PRId64 "\n",
        (int)time_elapsed, processed_tiers, skipped_tiers, failed_tiers,
        processed_tiers + skipped_tiers + failed_tiers);
    printf("\n");
}

static int64_t NumTiersAndStatusToValue(int num_tiers, int status) {
    return num_tiers * kNumStatus + status;
}

static int ValueToStatus(int64_t value) { return (int)(value % kNumStatus); }

static int ValueToNumTiers(int64_t value) { return (int)(value / kNumStatus); }

static int64_t GetValue(Tier tier) {
    TierHashMapIterator it = TierHashMapGet(&tier_graph, tier);
    if (!TierHashMapIteratorIsValid(&it)) return -1;
    return TierHashMapIteratorValue(&it);
}

static int GetStatus(Tier tier) { return ValueToStatus(GetValue(tier)); }

static int GetNumTiers(Tier tier) { return ValueToNumTiers(GetValue(tier)); }

static bool TierGraphSetInitial(Tier tier) {
    assert(!TierHashMapContains(&tier_graph, tier));
    int64_t value = NumTiersAndStatusToValue(0, kStatusNotVisited);
    return TierHashMapSet(&tier_graph, tier, value);
}

static bool TierGraphSetStatus(Tier tier, int status) {
    int64_t value = GetValue(tier);
    int num_tiers = ValueToNumTiers(value);
    value = NumTiersAndStatusToValue(num_tiers, status);
    return TierHashMapSet(&tier_graph, tier, value);
}

static bool TierGraphSetNumTiers(Tier tier, int num_tiers) {
    int64_t value = GetValue(tier);
    int status = ValueToStatus(value);
    value = NumTiersAndStatusToValue(num_tiers, status);
    return TierHashMapSet(&tier_graph, tier, value);
}

static bool IncrementNumParentTiers(Tier tier) {
    int64_t value = GetValue(tier);
    if (value < 0) value = NumTiersAndStatusToValue(0, kStatusNotVisited);

    int status = ValueToStatus(value);
    int num_tiers = ValueToNumTiers(value) + 1;
    value = NumTiersAndStatusToValue(num_tiers, status);
    return TierHashMapSet(&tier_graph, tier, value);
}

static bool IsCanonicalTier(Tier tier) {
    return api_internal->GetCanonicalTier(tier) == tier;
}

static int DiscoverTierGraph(bool force, int verbose, size_t memlimit) {
    TierAnalyzerInit(api_internal, memlimit);
    while (!TierQueueEmpty(&pending_tiers)) {
        Tier tier = TierQueuePop(&pending_tiers);
        Tier canonical = api_internal->GetCanonicalTier(tier);

        // Analyze the canonical tier instead.
        Analysis *tier_analysis = (Analysis *)GamesmanMalloc(sizeof(Analysis));
        if (tier_analysis == NULL) {
            TierAnalyzerFinalize();
            return kMallocFailureError;
        }
        AnalysisInit(tier_analysis);

        int error = TierAnalyzerAnalyze(tier_analysis, canonical, force);
        if (error == 0) {
            // Analyzer succeeded.
            PrintAnalyzed(tier, tier_analysis, verbose);
            AnalyzeUpdateTierGraph(tier);
            ++processed_tiers;

            // If tier is non-canonical, we must convert the analysis to non-
            // cannonical. Note that the analysis here is the analysis of the
            // canonical tier on disk.
            if (tier != canonical) {
                AnalysisConvertToNoncanonical(
                    tier_analysis, tier,
                    api_internal->GetPositionInSymmetricTier);
            }
            AnalysisAggregate(&game_analysis, tier_analysis);
        } else {
            printf("Failed to analyze tier %" PRITier ", code %d\n", tier,
                   error);
            ++failed_tiers;
        }
        GamesmanFree(tier_analysis);
    }

    if (verbose > 0) PrintAnalyzerResult();
    TierAnalyzerFinalize();
    return kSuccess;
}

static void PrintAnalyzed(Tier tier, const Analysis *analysis, int verbose) {
    char tier_name[kDbFileNameLengthMax + 1];
    api_internal->GetTierName(tier, tier_name);
    if (verbose > 0) {
        printf("\n--- Tier [%s] (#%" PRITier ") analyzed ---\n", tier_name,
               tier);
    }
    if (verbose > 1) {
        AnalysisPrintEverything(stdout, analysis);
    } else if (verbose > 0) {
        AnalysisPrintStatistics(stdout, analysis);
    }
    fflush(stdout);
}

static void AnalyzeUpdateTierGraph(Tier analyzed_tier) {
    Tier child_tiers[kTierSolverNumChildTiersMax];
    int num_child_tiers =
        api_internal->GetChildTiers(analyzed_tier, child_tiers);
    for (int i = 0; i < num_child_tiers; ++i) {
        Tier child = child_tiers[i];
        int num_undiscovered_parent_tiers = GetNumTiers(child);
        assert(num_undiscovered_parent_tiers > 0);
        if (!TierGraphSetNumTiers(child, num_undiscovered_parent_tiers - 1)) {
            NotReached(
                "AnalyzeUpdateTierGraph: unexpected error while resetting an "
                "existing entry in tier hash map");
        }
        if (num_undiscovered_parent_tiers == 1) {
            TierQueuePush(&pending_tiers, child);
        }
    }
}

static void PrintAnalyzerResult(void) {
    printf(
        "\n--- Finished analyzing all tiers. ---\n"
        "Number of canonical tiers analyzed: %" PRId64
        "\nNumber of tiers failed due to OOM: %" PRId64
        "\nTotal tiers scanned: %" PRId64 "\n\n",
        processed_tiers, failed_tiers, processed_tiers + failed_tiers);

    if (failed_tiers > 0) {
        printf(
            "DiscoverTierGraph: (WARNING) At least one tier failed to be "
            "analyzed and the analysis of the game may be inaccurate.\n");
    }

    AnalysisPrintEverything(stdout, &game_analysis);
    fflush(stdout);
}

static int TestTierGraph(long seed, int64_t test_size) {
    double time_elapsed = 0.0;
    printf("Begin random sanity testing of all %" PRId64 " tiers (%" PRId64
           " canonical) of total size %" PRId64 " (positions). %" PRId64
           " tiers are primitive.\n",
           total_tiers, total_canonical_tiers, total_size,
           TierQueueSize(&pending_tiers));

    TierWorkerTestStackBufferStat *stat = TierWorkerTestStackBufferStatCreate();
    char tier_name[kDbFileNameLengthMax + 1];
    while (!TierQueueEmpty(&pending_tiers)) {
        Tier tier = TierQueuePop(&pending_tiers);
        if (!IsCanonicalTier(tier)) {  // Only test canonical tiers.
            ++skipped_tiers;
            continue;
        }

        time_t begin = time(NULL);
        int error = api_internal->GetTierName(tier, tier_name);
        if (error != kSuccess) {
            printf("Failed to get name of tier %" PRITier "\n", tier);
            return kTierSolverTestGetTierNameError;
        }

        printf("Testing tier [%s] (#%" PRITier ") of size %" PRId64 "... ",
               tier_name, tier, api_internal->GetTierSize(tier));
        // The initial tier has no parent tiers, and hence no entry in the
        // reverse tier graph. It gets an illegal array that we must replace
        // with an empty one. The tier itself is then always added: the tier
        // graph excludes moves within a tier, but any tier may have them, so
        // positions in this tier may have parents in it (see
        // TierSolverApi::GetCanonicalParentPositions).
        TierArray parent_tiers = GetParentTiers(tier);
        if (parent_tiers.size < 0) {
            TierArrayInit(&parent_tiers);
        }
        if (!TierArrayAppend(&parent_tiers, tier)) {
            TierArrayDestroy(&parent_tiers);
            TierWorkerTestStackBufferStatDestroy(stat);
            fprintf(stderr, "TestTierGraph: out of memory\n");
            return kTierSolverTestDependencyError;
        }
        error = TierWorkerTest(tier, &parent_tiers, seed, test_size, stat);
        TierArrayDestroy(&parent_tiers);
        if (error == kTierSolverTestNoError) {
            // Test passed.
            if (!SolveUpdateTierGraph(tier)) return kIllegalGameTierGraphError;
            ++processed_tiers;
        } else {
            printf("FAILED\n");
            return error;
        }
        time_t end = time(NULL);
        time_elapsed += difftime(end, begin);
        printf("PASSED. %" PRId64 " tiers ready in test queue\n",
               TierQueueSize(&pending_tiers));
    }
    TierWorkerTestStackBufferStatPrint(stat);
    TierWorkerTestStackBufferStatDestroy(stat);
    PrintTestResult(time_elapsed);

    return kTierSolverTestNoError;
}

static void PrintTierGraphAnalysis(void) {
    char name[kDbFileNameLengthMax + 1];

    // Report on the largest canonical tier.
    printf("Finished building the tier graph.\n");
    api_internal->GetTierName(largest_tier, name);
    printf("One of the largest canonical tier is [%s] (#%" PRITier
           "), which contains %" PRId64 " positions.\n",
           name, largest_tier, max_tier_size);

    // Report on the largest canonical tier group.
    api_internal->GetTierName(largest_tier_group_parent, name);
    printf(
        "The largest canonical tier group, whose parent tier is [%s] "
        "(#%" PRITier "), contains %" PRId64 " positions.\n",
        name, largest_tier_group_parent, max_tier_group_size);
    printf(
        "The largest canonical tier group contains the following child "
        "tiers:\n");
    Tier children[kTierSolverNumChildTiersMax];
    int num_children =
        api_internal->GetChildTiers(largest_tier_group_parent, children);
    TierHashSet dedup;
    TierHashSetInit(&dedup, 0.5);
    for (int i = 0; i < num_children; ++i) {
        api_internal->GetTierName(children[i], name);
        printf("[%s] (#%" PRITier "), ", name, children[i]);
        const Tier canonical = api_internal->GetCanonicalTier(children[i]);
        api_internal->GetTierName(canonical, name);
        if (!TierHashSetAdd(&dedup, canonical)) {
            printf("which is already loaded as [%s] (#%" PRITier ")\n", name,
                   canonical);
        } else {
            int64_t size = api_internal->GetTierSize(canonical);
            if (canonical == children[i]) {
                printf("which is canonical and contains %" PRId64
                       " positions\n",
                       size);
            } else {
                printf("which will be loaded as [%s] (#%" PRITier
                       ") of size %" PRId64 " positions\n",
                       name, canonical, size);
            }
        }
    }
    TierHashSetDestroy(&dedup);
}

static void PrintTestResult(double time_elapsed) {
    assert(failed_tiers == 0);
    printf(
        "Finished testing all tiers in %d second(s).\n"
        "Number of canonical tiers tested: %" PRId64
        "\nNumber of non-canonical tiers skipped: %" PRId64
        "\nTotal tiers tested: %" PRId64 "\n",
        (int)time_elapsed, processed_tiers, skipped_tiers,
        processed_tiers + skipped_tiers);
    printf("\n");
}
