/**
 * @file hanalyze.c
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Dispatches headless game analysis to the selected solver.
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

#include "core/headless/hanalyze.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#include "core/game_manager.h"
#include "core/gamesman_memory.h"
#include "core/headless/hutils.h"
#include "core/misc.h"
#include "core/solvers/regular_solver/regular_solver.h"
#include "core/solvers/solver_manager.h"
#include "core/solvers/tier_solver/tier_solver.h"
#include "core/types/base.h"
#include "core/types/game/game.h"

static void *GenerateAnalyzeOptions(bool force, int verbose, size_t memlimit) {
    const Game *game = GameManagerGetCurrentGame();
    assert(game);  // LCOV_EXCL_BR_LINE
    if (game->solver == &kRegularSolver) {
        RegularSolverAnalyzeOptions *options =
            (RegularSolverAnalyzeOptions *)SafeMalloc(
                sizeof(RegularSolverAnalyzeOptions));
        options->force = force;
        options->verbose = verbose;
        options->memlimit = memlimit;
        return (void *)options;
        // LCOV_EXCL_BR_START: last possible case unless there's a bug
    } else if (game->solver == &kTierSolver) {
        // LCOV_EXCL_BR_STOP
        TierSolverAnalyzeOptions *options =
            (TierSolverAnalyzeOptions *)SafeMalloc(
                sizeof(TierSolverAnalyzeOptions));
        options->force = force;
        options->verbose = verbose;
        options->memlimit = memlimit;
        return (void *)options;
    }

    // LCOV_EXCL_START: unreachable in normal execution
    NotReached("GenerateAnalyzeOptions: no valid solver found");
    return NULL;
    // LCOV_EXCL_STOP
}

int HeadlessAnalyze(ReadOnlyString game_name, int variant_id,
                    ReadOnlyString data_path, bool force, int verbose,
                    size_t memlimit) {
    int error = HeadlessInitSolver(game_name, variant_id, data_path);
    if (error != 0) {
        return error;
    }

    void *options = GenerateAnalyzeOptions(force, verbose, memlimit);
    error = SolverManagerAnalyze(options);
    GamesmanFree(options);
    if (error != 0) {
        fprintf(stderr, "HeadlessAnalyze: analysis failed with code %d\n",
                error);
    }

    return error;
}
