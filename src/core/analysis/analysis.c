/**
 * @file analysis.c
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Implementation of game analysis helper structure.
 * @version 2.1.0
 * @date 2025-06-03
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

#include "core/analysis/analysis.h"

#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#include "core/constants.h"
#include "core/types/base.h"
#include "core/types/gamesman_status.h"
#include "libs/io/xfile.h"

static const int kFirstLineReservedRemotness = -1;
static const int kLastLineReservedRemotness = -2;

static void CountWin(Analysis *analysis, TierPosition tier_position,
                     int remoteness, bool is_canonical);
static void CountLose(Analysis *analysis, TierPosition tier_position,
                      int remoteness, bool is_canonical);
static void CountTie(Analysis *analysis, TierPosition tier_position,
                     int remoteness, bool is_canonical);
static void CountDraw(Analysis *analysis, TierPosition tier_position,
                      bool is_canonical);

static void CountWinGroup(Analysis *analysis, TierPosition canonical,
                          int num_symmetries, int remoteness);
static void CountLoseGroup(Analysis *analysis, TierPosition canonical,
                           int num_symmetries, int remoteness);
static void CountTieGroup(Analysis *analysis, TierPosition canonical,
                          int num_symmetries, int remoteness);
static void CountDrawGroup(Analysis *analysis, TierPosition canonical,
                           int num_symmetries);

static void AggregatePositions(Analysis *dest, const Analysis *src,
                               int remoteness);
static void AggregateCanonicalPositions(Analysis *dest, const Analysis *src,
                                        int remoteness);

static void PrintSummary(FILE *stream, const Analysis *analysis,
                         bool canonical);
static int WidthOf(int64_t n);
static void PrintDashedLine(FILE *stream, int column_width, int num_headers);
static int PrintSummaryHeader(FILE *stream, int column_width);
static void PrintSummaryLine(FILE *stream, const Analysis *analysis,
                             int remoteness, int column_width, bool canonical);
static void PrintFirstSummaryLine(FILE *stream, ReadOnlyString format,
                                  const Analysis *analysis, bool canonical);
static void PrintLastSummaryLine(FILE *stream, ReadOnlyString format,
                                 const Analysis *analysis, bool canonical);
static void PrintSummaryLineHelper(FILE *stream, ReadOnlyString format,
                                   const Analysis *analysis, int remoteness,
                                   bool canonical);

// -----------------------------------------------------------------------------

void AnalysisInit(Analysis *analysis) {
    memset(analysis, 0, sizeof(*analysis));
    analysis->hash_size = -1;  // Unset.

    for (int i = 0; i < kNumRemotenesses; ++i) {
        analysis->win_examples[i] = kIllegalTierPosition;
        analysis->lose_examples[i] = kIllegalTierPosition;
        analysis->tie_examples[i] = kIllegalTierPosition;

        analysis->canonical_win_examples[i] = kIllegalTierPosition;
        analysis->canonical_lose_examples[i] = kIllegalTierPosition;
        analysis->canonical_tie_examples[i] = kIllegalTierPosition;
    }

    analysis->draw_example = kIllegalTierPosition;
    analysis->canonical_draw_example = kIllegalTierPosition;

    analysis->position_with_most_moves = kIllegalTierPosition;
    analysis->longest_win_position = kIllegalTierPosition;
    analysis->longest_lose_position = kIllegalTierPosition;
    analysis->longest_tie_position = kIllegalTierPosition;

    analysis->max_num_moves = -1;
    analysis->largest_win_remoteness = kErrorRemoteness;
    analysis->largest_lose_remoteness = kErrorRemoteness;
    analysis->largest_tie_remoteness = kErrorRemoteness;
}

int AnalysisWrite(const Analysis *analysis, int fd) {
    int gzfd = dup(fd);
    gzFile file = GuardedGzdopen(gzfd, "wb");
    int error = GuardedGzwrite(file, analysis, sizeof(*analysis));
    GuardedGzclose(file);
    // No need to close the original fd as it will be closed by the caller.
    return error;
}

int AnalysisRead(Analysis *analysis, int fd) {
    // gzclose() frees the stream, but also closes its file descriptor. Give the
    // stream a duplicate so that the original stays open for the caller.
    int gzfd = dup(fd);
    gzFile file = GuardedGzdopen(gzfd, "rb");
    int error = GuardedGzread(file, analysis, sizeof(*analysis), false);
    GuardedGzclose(file);
    return error;
}

// Discovering

void AnalysisSetHashSize(Analysis *analysis, int64_t hash_size) {
    analysis->hash_size = hash_size;
}

void AnalysisDiscoverMoves(Analysis *analysis, TierPosition tier_position,
                           int num_moves, int num_canonical_moves) {
    analysis->move_count += num_moves;
    analysis->canonical_move_count += num_canonical_moves;
    if (num_moves > analysis->max_num_moves) {
        analysis->max_num_moves = num_moves;
        analysis->position_with_most_moves = tier_position;
    }
}

void AnalysisDiscoverMovesGroup(Analysis *analysis, TierPosition canonical,
                                int group_size, int num_moves,
                                int num_canonical_moves) {
    analysis->move_count += (int64_t)num_moves * group_size;
    analysis->canonical_move_count += num_canonical_moves;
    if (num_moves > analysis->max_num_moves) {
        analysis->max_num_moves = num_moves;
        analysis->position_with_most_moves = canonical;
    }
}

void AnalysisMergeMoves(Analysis *dest, const CacheAlignedAnalysis *part) {
    dest->move_count += part->data.move_count;
    dest->canonical_move_count += part->data.canonical_move_count;
    if (part->data.max_num_moves > dest->max_num_moves) {
        dest->max_num_moves = part->data.max_num_moves;
        dest->position_with_most_moves = part->data.position_with_most_moves;
    }
}

// Counting

int AnalysisCount(Analysis *analysis, TierPosition tier_position, Value value,
                  int remoteness, bool is_canonical) {
    switch (value) {
        case kWin:
            CountWin(analysis, tier_position, remoteness, is_canonical);
            break;

        case kLose:
            CountLose(analysis, tier_position, remoteness, is_canonical);
            break;

        case kTie:
            CountTie(analysis, tier_position, remoteness, is_canonical);
            break;

        case kDraw:
            CountDraw(analysis, tier_position, is_canonical);
            break;

        default:
            fprintf(stderr,
                    "AnalysisCount: unknown value %d encountered at position "
                    "%" PRIPos " in tier %" PRITier
                    "; the position is believed to be %s\n",
                    value, tier_position.position, tier_position.tier,
                    is_canonical ? "canonical" : "non-canonical");
            return kIllegalGamePositionValueError;
    }
    return kSuccess;
}

int AnalysisCountGroup(Analysis *analysis, TierPosition canonical,
                       int num_symmetries, Value value, int remoteness) {
    switch (value) {
        case kWin:
            CountWinGroup(analysis, canonical, num_symmetries, remoteness);
            break;

        case kLose:
            CountLoseGroup(analysis, canonical, num_symmetries, remoteness);
            break;

        case kTie:
            CountTieGroup(analysis, canonical, num_symmetries, remoteness);
            break;

        case kDraw:
            CountDrawGroup(analysis, canonical, num_symmetries);
            break;

        default:
            fprintf(
                stderr,
                "AnalysisCountGroup: unknown value %d encountered at position "
                "%" PRIPos " in tier %" PRITier
                "; the position is believed to be canonical\n",
                value, canonical.position, canonical.tier);
            return kIllegalGamePositionValueError;
    }
    return kSuccess;
}

static void MergeWinCounts(Analysis *dest, const Analysis *part) {
    dest->win_count += part->win_count;
    dest->canonical_win_count += part->canonical_win_count;
    for (int i = 0; i <= kRemotenessMax; ++i) {
        dest->win_summary[i] += part->win_summary[i];
        dest->canonical_win_summary[i] += part->canonical_win_summary[i];
        if (dest->win_examples[i].tier == kIllegalTier) {
            dest->win_examples[i] = part->win_examples[i];
        }
        if (dest->canonical_win_examples[i].tier == kIllegalTier) {
            dest->canonical_win_examples[i] = part->canonical_win_examples[i];
        }
    }
    if (dest->largest_win_remoteness < part->largest_win_remoteness) {
        dest->largest_win_remoteness = part->largest_win_remoteness;
        dest->longest_win_position = part->longest_win_position;
    }
}

static void MergeLoseCounts(Analysis *dest, const Analysis *part) {
    dest->lose_count += part->lose_count;
    dest->canonical_lose_count += part->canonical_lose_count;
    for (int i = 0; i <= kRemotenessMax; ++i) {
        dest->lose_summary[i] += part->lose_summary[i];
        dest->canonical_lose_summary[i] += part->canonical_lose_summary[i];
        if (dest->lose_examples[i].tier == kIllegalTier) {
            dest->lose_examples[i] = part->lose_examples[i];
        }
        if (dest->canonical_lose_examples[i].tier == kIllegalTier) {
            dest->canonical_lose_examples[i] = part->canonical_lose_examples[i];
        }
    }
    if (dest->largest_lose_remoteness < part->largest_lose_remoteness) {
        dest->largest_lose_remoteness = part->largest_lose_remoteness;
        dest->longest_lose_position = part->longest_lose_position;
    }
}

static void MergeTieCounts(Analysis *dest, const Analysis *part) {
    dest->tie_count += part->tie_count;
    dest->canonical_tie_count += part->canonical_tie_count;
    for (int i = 0; i <= kRemotenessMax; ++i) {
        dest->tie_summary[i] += part->tie_summary[i];
        dest->canonical_tie_summary[i] += part->canonical_tie_summary[i];
        if (dest->tie_examples[i].tier == kIllegalTier) {
            dest->tie_examples[i] = part->tie_examples[i];
        }
        if (dest->canonical_tie_examples[i].tier == kIllegalTier) {
            dest->canonical_tie_examples[i] = part->canonical_tie_examples[i];
        }
    }
    if (dest->largest_tie_remoteness < part->largest_tie_remoteness) {
        dest->largest_tie_remoteness = part->largest_tie_remoteness;
        dest->longest_tie_position = part->longest_tie_position;
    }
}

static void MergeDrawCounts(Analysis *dest, const Analysis *part) {
    dest->draw_count += part->draw_count;
    dest->canonical_draw_count += part->canonical_draw_count;
    if (dest->draw_example.tier == kIllegalTier) {
        dest->draw_example = part->draw_example;
    }
    if (dest->canonical_draw_example.tier == kIllegalTier) {
        dest->canonical_draw_example = part->canonical_draw_example;
    }
}

void AnalysisMergeCounts(Analysis *dest, const CacheAlignedAnalysis *part) {
    MergeWinCounts(dest, &part->data);
    MergeLoseCounts(dest, &part->data);
    MergeTieCounts(dest, &part->data);
    MergeDrawCounts(dest, &part->data);
}

// Aggregating

static bool TierPositionIsLegal(const TierPosition *tp) {
    return tp->tier != kIllegalTierPosition.tier &&
           tp->position != kIllegalTierPosition.position;
}

void AnalysisConvertToNoncanonical(
    Analysis *analysis, Tier noncanonical,
    Position (*GetPositionInSymmetricTier)(TierPosition tier_position,
                                           Tier symmetric)) {
    // Convert all position examples to those in the non-canonical tier.
    for (int i = 0; i < kNumRemotenesses; ++i) {
        if (TierPositionIsLegal(&analysis->win_examples[i])) {
            analysis->win_examples[i].position = GetPositionInSymmetricTier(
                analysis->win_examples[i], noncanonical);
            analysis->win_examples[i].tier = noncanonical;
        }
        if (TierPositionIsLegal(&analysis->lose_examples[i])) {
            analysis->lose_examples[i].position = GetPositionInSymmetricTier(
                analysis->lose_examples[i], noncanonical);
            analysis->lose_examples[i].tier = noncanonical;
        }
        if (TierPositionIsLegal(&analysis->tie_examples[i])) {
            analysis->tie_examples[i].position = GetPositionInSymmetricTier(
                analysis->tie_examples[i], noncanonical);
            analysis->tie_examples[i].tier = noncanonical;
        }
    }
    if (TierPositionIsLegal(&analysis->draw_example)) {
        analysis->draw_example.position =
            GetPositionInSymmetricTier(analysis->draw_example, noncanonical);
        analysis->draw_example.tier = noncanonical;
    }

    AnalysisClearCanonicalCounts(analysis);
}

void AnalysisClearCanonicalCounts(Analysis *analysis) {
    analysis->canonical_win_count = 0;
    analysis->canonical_lose_count = 0;
    analysis->canonical_tie_count = 0;
    analysis->canonical_draw_count = 0;
    analysis->canonical_move_count = 0;
    for (int i = 0; i < kNumRemotenesses; ++i) {
        analysis->canonical_win_summary[i] = 0;
        analysis->canonical_lose_summary[i] = 0;
        analysis->canonical_tie_summary[i] = 0;
        analysis->canonical_win_examples[i] = kIllegalTierPosition;
        analysis->canonical_lose_examples[i] = kIllegalTierPosition;
        analysis->canonical_tie_examples[i] = kIllegalTierPosition;
    }
    analysis->canonical_draw_example = kIllegalTierPosition;
}

void AnalysisAggregate(Analysis *dest, const Analysis *src) {
    dest->hash_size += src->hash_size;
    dest->win_count += src->win_count;
    dest->lose_count += src->lose_count;
    dest->tie_count += src->tie_count;
    dest->draw_count += src->draw_count;
    dest->move_count += src->move_count;
    dest->canonical_win_count += src->canonical_win_count;
    dest->canonical_lose_count += src->canonical_lose_count;
    dest->canonical_tie_count += src->canonical_tie_count;
    dest->canonical_draw_count += src->canonical_draw_count;
    dest->canonical_move_count += src->canonical_move_count;

    for (int remoteness = 0; remoteness <= kRemotenessMax; ++remoteness) {
        AggregatePositions(dest, src, remoteness);
        AggregateCanonicalPositions(dest, src, remoteness);
    }

    if (src->max_num_moves > dest->max_num_moves) {
        dest->max_num_moves = src->max_num_moves;
        dest->position_with_most_moves = src->position_with_most_moves;
    }

    if (src->largest_win_remoteness > dest->largest_win_remoteness) {
        dest->largest_win_remoteness = src->largest_win_remoteness;
        dest->longest_win_position = src->longest_win_position;
    }
    if (src->largest_lose_remoteness > dest->largest_lose_remoteness) {
        dest->largest_lose_remoteness = src->largest_lose_remoteness;
        dest->longest_lose_position = src->longest_lose_position;
    }
    if (src->largest_tie_remoteness > dest->largest_tie_remoteness) {
        dest->largest_tie_remoteness = src->largest_tie_remoteness;
        dest->longest_tie_position = src->longest_tie_position;
    }
}

// Post-Analysis

TierPosition AnalysisGetExamplePosition(const Analysis *analysis, Value value,
                                        int remoteness) {
    switch (value) {
        case kWin:
            return analysis->win_examples[remoteness];

        case kLose:
            return analysis->lose_examples[remoteness];

        case kTie:
            return analysis->tie_examples[remoteness];

        case kDraw:
            return analysis->draw_example;

        default:
            fprintf(stderr, "AnalysisGetExamplePosition: unknown value %d\n",
                    value);
            return kIllegalTierPosition;
    }
}

TierPosition AnalysisGetExampleCanonicalPosition(const Analysis *analysis,
                                                 Value value, int remoteness) {
    switch (value) {
        case kWin:
            return analysis->canonical_win_examples[remoteness];

        case kLose:
            return analysis->canonical_lose_examples[remoteness];

        case kTie:
            return analysis->canonical_tie_examples[remoteness];

        case kDraw:
            return analysis->canonical_draw_example;

        default:
            fprintf(stderr,
                    "AnalysisGetExampleCanonicalPosition: unknown value %d\n",
                    value);
            return kIllegalTierPosition;
    }
}

int64_t AnalysisGetNumReachablePositions(const Analysis *analysis) {
    return analysis->win_count + analysis->lose_count + analysis->tie_count +
           analysis->draw_count;
}

int64_t AnalysisGetNumCanonicalPositions(const Analysis *analysis) {
    return analysis->canonical_win_count + analysis->canonical_lose_count +
           analysis->canonical_tie_count + analysis->canonical_draw_count;
}

int64_t AnalysisGetNumNonCanonicalPositions(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return num_reachable - num_canonical;
}

double AnalysisGetSymmetryFactor(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return (double)num_canonical / (double)num_reachable;
}

bool AnalysisAverageBranchingFactorIsValid(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return num_reachable > 0;
}

double AnalysisGetAverageBranchingFactor(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return (double)analysis->move_count / (double)num_reachable;
}

bool AnalysisCanonicalBranchingFactorIsValid(const Analysis *analysis) {
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return num_canonical > 0;
}

double AnalysisGetCanonicalBranchingFactor(const Analysis *analysis) {
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return (double)analysis->canonical_move_count / (double)num_canonical;
}

double AnalysisGetHashEfficiency(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return (double)num_reachable / (double)analysis->hash_size;
}

int AnalysisGetLargestRemoteness(const Analysis *analysis) {
    int max = analysis->largest_win_remoteness;
    if (analysis->largest_lose_remoteness > max) {
        max = analysis->largest_lose_remoteness;
    }
    if (analysis->largest_tie_remoteness > max) {
        max = analysis->largest_tie_remoteness;
    }

    return max;
}

double AnalysisGetWinRatio(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return (double)analysis->win_count / (double)num_reachable;
}

double AnalysisGetLoseRatio(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return (double)analysis->lose_count / (double)num_reachable;
}

double AnalysisGetTieRatio(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return (double)analysis->tie_count / (double)num_reachable;
}

double AnalysisGetDrawRatio(const Analysis *analysis) {
    int64_t num_reachable = AnalysisGetNumReachablePositions(analysis);
    return (double)analysis->draw_count / (double)num_reachable;
}

double AnalysisGetCanonicalWinRatio(const Analysis *analysis) {
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return (double)analysis->canonical_win_count / (double)num_canonical;
}

double AnalysisGetCanonicalLoseRatio(const Analysis *analysis) {
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return (double)analysis->canonical_lose_count / (double)num_canonical;
}

double AnalysisGetCanonicalTieRatio(const Analysis *analysis) {
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return (double)analysis->canonical_tie_count / (double)num_canonical;
}

double AnalysisGetCanonicalDrawRatio(const Analysis *analysis) {
    int64_t num_canonical = AnalysisGetNumCanonicalPositions(analysis);
    return (double)analysis->canonical_draw_count / (double)num_canonical;
}

void AnalysisPrintSummary(FILE *stream, const Analysis *analysis) {
    static const bool kPrintCanonical = false;
    fprintf(stream, "Summary of all positions:\n");
    PrintSummary(stream, analysis, kPrintCanonical);
}

void AnalysisPrintCanonicalSummary(FILE *stream, const Analysis *analysis) {
    static const bool kPrintCanonical = true;
    fprintf(stream, "\nSummary of canonical positions:\n");
    PrintSummary(stream, analysis, kPrintCanonical);
}

void AnalysisPrintStatistics(FILE *stream, const Analysis *analysis) {
    // Hash size.
    fprintf(stream, "Hash size: %" PRId64 "\n", analysis->hash_size);

    // Position counts.
    fprintf(stream, "Winning positions: %" PRId64 " (%" PRId64 " canonical)\n",
            analysis->win_count, analysis->canonical_win_count);
    fprintf(stream, "Losing positions: %" PRId64 " (%" PRId64 " canonical)\n",
            analysis->lose_count, analysis->canonical_lose_count);
    fprintf(stream, "Tying positions: %" PRId64 " (%" PRId64 " canonical)\n",
            analysis->tie_count, analysis->canonical_tie_count);
    fprintf(stream, "Drawing positions: %" PRId64 " (%" PRId64 " canonical)\n",
            analysis->draw_count, analysis->canonical_draw_count);

    // Move count.
    fprintf(stream, "Total moves: %" PRId64 " (%" PRId64 " canonical)\n",
            analysis->move_count, analysis->canonical_move_count);

    // Average branching factor.
    fprintf(stream, "Average branching factor: ");
    if (!AnalysisAverageBranchingFactorIsValid(analysis)) {
        fprintf(stream, "N/A ");
    } else {
        double branching_factor = AnalysisGetAverageBranchingFactor(analysis);
        fprintf(stream, "%f ", branching_factor);
    }
    if (AnalysisCanonicalBranchingFactorIsValid(analysis)) {
        double canonical_branching_factor =
            AnalysisGetCanonicalBranchingFactor(analysis);
        fprintf(stream, "(%f canonical)", canonical_branching_factor);
    }
    fprintf(stream, "\n");
}

void AnalysisPrintPositionWithMostMoves(FILE *stream,
                                        const Analysis *analysis) {
    fprintf(stream,
            "Position %" PRIPos " in tier %" PRITier
            " has the largest number of available moves: %d\n",
            analysis->position_with_most_moves.position,
            analysis->position_with_most_moves.tier, analysis->max_num_moves);
}

void AnalysisPrintLargestRemotenesses(FILE *stream, const Analysis *analysis) {
    static ConstantReadOnlyString longest_position_format =
        "One longest %s starts from position %" PRIPos " in tier %" PRITier
        ", which has remoteness %d\n";
    static ConstantReadOnlyString not_available_format =
        "No %s positions were found\n";

    if (analysis->largest_win_remoteness >= 0) {
        fprintf(stream, longest_position_format, "win",
                analysis->longest_win_position.position,
                analysis->longest_win_position.tier,
                analysis->largest_win_remoteness);
    } else {
        fprintf(stream, not_available_format, "winning");
    }

    if (analysis->largest_lose_remoteness >= 0) {
        fprintf(stream, longest_position_format, "lose",
                analysis->longest_lose_position.position,
                analysis->longest_lose_position.tier,
                analysis->largest_lose_remoteness);
    } else {
        fprintf(stream, not_available_format, "losing");
    }

    if (analysis->largest_tie_remoteness >= 0) {
        fprintf(stream, longest_position_format, "tie",
                analysis->longest_tie_position.position,
                analysis->longest_tie_position.tier,
                analysis->largest_tie_remoteness);
    } else {
        fprintf(stream, not_available_format, "tying");
    }
}

void AnalysisPrintEverything(FILE *stream, const Analysis *analysis) {
    AnalysisPrintStatistics(stream, analysis);
    fprintf(stream, "\n");
    AnalysisPrintSummary(stream, analysis);
    fprintf(stream, "\n");
    AnalysisPrintCanonicalSummary(stream, analysis);
    fprintf(stream, "\n");
    AnalysisPrintPositionWithMostMoves(stream, analysis);
    AnalysisPrintLargestRemotenesses(stream, analysis);
    fprintf(stream, "\n\n\n");
}

// -----------------------------------------------------------------------------

static void CountWin(Analysis *analysis, TierPosition tier_position,
                     int remoteness, bool is_canonical) {
    ++analysis->win_count;
    analysis->canonical_win_count += is_canonical;
    ++analysis->win_summary[remoteness];
    analysis->canonical_win_summary[remoteness] += is_canonical;
    if (analysis->win_examples[remoteness].tier == kIllegalTier) {
        analysis->win_examples[remoteness] = tier_position;
    }
    if (analysis->canonical_win_examples[remoteness].tier == kIllegalTier &&
        is_canonical) {
        //
        analysis->canonical_win_examples[remoteness] = tier_position;
    }
    if (remoteness > analysis->largest_win_remoteness) {
        analysis->largest_win_remoteness = remoteness;
        analysis->longest_win_position = tier_position;
    }
}

static void CountLose(Analysis *analysis, TierPosition tier_position,
                      int remoteness, bool is_canonical) {
    ++analysis->lose_count;
    analysis->canonical_lose_count += is_canonical;
    ++analysis->lose_summary[remoteness];
    analysis->canonical_lose_summary[remoteness] += is_canonical;
    if (analysis->lose_examples[remoteness].tier == kIllegalTier) {
        analysis->lose_examples[remoteness] = tier_position;
    }
    if (analysis->canonical_lose_examples[remoteness].tier == kIllegalTier &&
        is_canonical) {
        //
        analysis->canonical_lose_examples[remoteness] = tier_position;
    }
    if (remoteness > analysis->largest_lose_remoteness) {
        analysis->largest_lose_remoteness = remoteness;
        analysis->longest_lose_position = tier_position;
    }
}

static void CountTie(Analysis *analysis, TierPosition tier_position,
                     int remoteness, bool is_canonical) {
    ++analysis->tie_count;
    analysis->canonical_tie_count += is_canonical;
    ++analysis->tie_summary[remoteness];
    analysis->canonical_tie_summary[remoteness] += is_canonical;
    if (analysis->tie_examples[remoteness].tier == kIllegalTier) {
        analysis->tie_examples[remoteness] = tier_position;
    }
    if (analysis->canonical_tie_examples[remoteness].tier == kIllegalTier &&
        is_canonical) {
        //
        analysis->canonical_tie_examples[remoteness] = tier_position;
    }
    if (remoteness > analysis->largest_tie_remoteness) {
        analysis->largest_tie_remoteness = remoteness;
        analysis->longest_tie_position = tier_position;
    }
}

static void CountDraw(Analysis *analysis, TierPosition tier_position,
                      bool is_canonical) {
    ++analysis->draw_count;
    analysis->canonical_draw_count += is_canonical;
    if (analysis->draw_example.tier == kIllegalTier) {
        analysis->draw_example = tier_position;
    }
    if (analysis->canonical_draw_example.tier == kIllegalTier && is_canonical) {
        analysis->canonical_draw_example = tier_position;
    }
}

static void CountWinGroup(Analysis *analysis, TierPosition canonical,
                          int num_symmetries, int remoteness) {
    analysis->win_count += num_symmetries;
    ++analysis->canonical_win_count;
    analysis->win_summary[remoteness] += num_symmetries;
    ++analysis->canonical_win_summary[remoteness];
    if (analysis->win_examples[remoteness].tier == kIllegalTier) {
        analysis->canonical_win_examples[remoteness] =
            analysis->win_examples[remoteness] = canonical;
    }
    if (remoteness > analysis->largest_win_remoteness) {
        analysis->largest_win_remoteness = remoteness;
        analysis->longest_win_position = canonical;
    }
}

static void CountLoseGroup(Analysis *analysis, TierPosition canonical,
                           int num_symmetries, int remoteness) {
    analysis->lose_count += num_symmetries;
    ++analysis->canonical_lose_count;
    analysis->lose_summary[remoteness] += num_symmetries;
    ++analysis->canonical_lose_summary[remoteness];
    if (analysis->lose_examples[remoteness].tier == kIllegalTier) {
        analysis->canonical_lose_examples[remoteness] =
            analysis->lose_examples[remoteness] = canonical;
    }
    if (remoteness > analysis->largest_lose_remoteness) {
        analysis->largest_lose_remoteness = remoteness;
        analysis->longest_lose_position = canonical;
    }
}

static void CountTieGroup(Analysis *analysis, TierPosition canonical,
                          int num_symmetries, int remoteness) {
    analysis->tie_count += num_symmetries;
    ++analysis->canonical_tie_count;
    analysis->tie_summary[remoteness] += num_symmetries;
    ++analysis->canonical_tie_summary[remoteness];
    if (analysis->tie_examples[remoteness].tier == kIllegalTier) {
        analysis->canonical_tie_examples[remoteness] =
            analysis->tie_examples[remoteness] = canonical;
    }
    if (remoteness > analysis->largest_tie_remoteness) {
        analysis->largest_tie_remoteness = remoteness;
        analysis->longest_tie_position = canonical;
    }
}

static void CountDrawGroup(Analysis *analysis, TierPosition canonical,
                           int num_symmetries) {
    analysis->draw_count += num_symmetries;
    ++analysis->canonical_draw_count;
    if (analysis->draw_example.tier == kIllegalTier) {
        analysis->canonical_draw_example = analysis->draw_example = canonical;
    }
}

static void AggregatePositions(Analysis *dest, const Analysis *src,
                               int remoteness) {
    dest->win_summary[remoteness] += src->win_summary[remoteness];
    dest->lose_summary[remoteness] += src->lose_summary[remoteness];
    dest->tie_summary[remoteness] += src->tie_summary[remoteness];

    if (dest->win_examples[remoteness].tier == kIllegalTier) {
        dest->win_examples[remoteness] = src->win_examples[remoteness];
    }
    if (dest->lose_examples[remoteness].tier == kIllegalTier) {
        dest->lose_examples[remoteness] = src->lose_examples[remoteness];
    }
    if (dest->tie_examples[remoteness].tier == kIllegalTier) {
        dest->tie_examples[remoteness] = src->tie_examples[remoteness];
    }
    if (dest->draw_example.tier == kIllegalTier) {
        dest->draw_example = src->draw_example;
    }
}

static void AggregateCanonicalPositions(Analysis *dest, const Analysis *src,
                                        int remoteness) {
    dest->canonical_win_summary[remoteness] +=
        src->canonical_win_summary[remoteness];
    dest->canonical_lose_summary[remoteness] +=
        src->canonical_lose_summary[remoteness];
    dest->canonical_tie_summary[remoteness] +=
        src->canonical_tie_summary[remoteness];

    if (dest->canonical_win_examples[remoteness].tier == kIllegalTier) {
        dest->canonical_win_examples[remoteness] =
            src->canonical_win_examples[remoteness];
    }
    if (dest->canonical_lose_examples[remoteness].tier == kIllegalTier) {
        dest->canonical_lose_examples[remoteness] =
            src->canonical_lose_examples[remoteness];
    }
    if (dest->canonical_tie_examples[remoteness].tier == kIllegalTier) {
        dest->canonical_tie_examples[remoteness] =
            src->canonical_tie_examples[remoteness];
    }
    if (dest->canonical_draw_example.tier == kIllegalTier) {
        dest->canonical_draw_example = src->canonical_draw_example;
    }
}

static void PrintSummary(FILE *stream, const Analysis *analysis,
                         bool canonical) {
    int column_width = WidthOf(analysis->hash_size) + 1;
    if (column_width < kInt32Base10StringLengthMax + 1) {
        column_width = kInt32Base10StringLengthMax + 1;
    }
    int num_headers = PrintSummaryHeader(stream, column_width);
    PrintDashedLine(stream, column_width, num_headers);
    PrintSummaryLine(stream, analysis, kFirstLineReservedRemotness,
                     column_width, canonical);
    for (int remoteness = AnalysisGetLargestRemoteness(analysis);
         remoteness >= 0; --remoteness) {
        PrintSummaryLine(stream, analysis, remoteness, column_width, canonical);
    }
    PrintDashedLine(stream, column_width, num_headers);
    PrintSummaryLine(stream, analysis, kLastLineReservedRemotness, column_width,
                     canonical);
    if (!canonical) {
        fprintf(stream, "\n\tHash space: %" PRId64 " | Hash efficiency: %f\n",
                analysis->hash_size, AnalysisGetHashEfficiency(analysis));
    }
}

static int WidthOf(int64_t n) {
    assert(n >= 0);
    int width = 0;
    do {
        ++width;
        n /= 10;
    } while (n != 0);
    return width;
}

static void PrintDashedLine(FILE *stream, int column_width, int num_headers) {
    fprintf(stream, "\t");
    for (int i = 0; i < num_headers; ++i) {
        for (int j = 0; j < column_width; ++j) {
            fprintf(stream, "-");
        }
    }
    fprintf(stream, "---\n");
}

static int PrintSummaryHeader(FILE *stream, int column_width) {
    static ReadOnlyString headers[] = {
        "Remoteness", "Win", "Lose", "Tie", "Draw", "Total",
    };
    const int num_headers = sizeof(headers) / sizeof(headers[0]);

    fprintf(stream, "\t");
    for (int i = 0; i < num_headers; ++i) {
        int spaces = column_width - (int)strlen(headers[i]);
        for (int j = 0; j < spaces; ++j) {
            fprintf(stream, " ");
        }
        fprintf(stream, "%s", headers[i]);
    }
    fprintf(stream, "\n");
    return num_headers;
}

static void PrintSummaryLine(FILE *stream, const Analysis *analysis,
                             int remoteness, int column_width, bool canonical) {
    bool first_line = (remoteness == kFirstLineReservedRemotness);
    bool last_line = (remoteness == kLastLineReservedRemotness);
    char format[128];
    snprintf(format, sizeof(format),
             "\t%%%s%ds%%%d" PRId64 "%%%d" PRId64 "%%%d" PRId64 "%%%d" PRId64
             "%%%d" PRId64 "\n",
             (last_line ? "-" : ""), column_width, column_width, column_width,
             column_width, column_width, column_width);

    if (first_line) {
        PrintFirstSummaryLine(stream, format, analysis, canonical);
    } else if (last_line) {
        PrintLastSummaryLine(stream, format, analysis, canonical);
    } else {
        PrintSummaryLineHelper(stream, format, analysis, remoteness, canonical);
    }
}

static void PrintFirstSummaryLine(FILE *stream, ReadOnlyString format,
                                  const Analysis *analysis, bool canonical) {
    int64_t draw_count;
    if (canonical) {
        draw_count = analysis->canonical_draw_count;
    } else {
        draw_count = analysis->draw_count;
    }
    fprintf(stream, format, "Inf", 0, 0, 0, draw_count, draw_count);
}

static void PrintLastSummaryLine(FILE *stream, ReadOnlyString format,
                                 const Analysis *analysis, bool canonical) {
    if (canonical) {
        fprintf(stream, format, "Totals", analysis->canonical_win_count,
                analysis->canonical_lose_count, analysis->canonical_tie_count,
                analysis->canonical_draw_count,
                AnalysisGetNumCanonicalPositions(analysis));
    } else {
        fprintf(stream, format, "Totals", analysis->win_count,
                analysis->lose_count, analysis->tie_count, analysis->draw_count,
                AnalysisGetNumReachablePositions(analysis));
    }
}

static void PrintSummaryLineHelper(FILE *stream, ReadOnlyString format,
                                   const Analysis *analysis, int remoteness,
                                   bool canonical) {
    int64_t win_count, lose_count, tie_count;
    if (canonical) {
        win_count = analysis->canonical_win_summary[remoteness];
        lose_count = analysis->canonical_lose_summary[remoteness];
        tie_count = analysis->canonical_tie_summary[remoteness];
    } else {
        win_count = analysis->win_summary[remoteness];
        lose_count = analysis->lose_summary[remoteness];
        tie_count = analysis->tie_summary[remoteness];
    }

    int64_t total = win_count + lose_count + tie_count;
    char remoteness_string[kInt32Base10StringLengthMax + 1];
    snprintf(remoteness_string, sizeof(remoteness_string), "%d", remoteness);
    fprintf(stream, format, remoteness_string, win_count, lose_count, tie_count,
            0, total);
}
