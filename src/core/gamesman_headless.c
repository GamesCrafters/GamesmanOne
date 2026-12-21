/**
 * @file gamesman_headless.c
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Implementation of GAMESMAN headless mode.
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

#include "core/gamesman_headless.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/headless/hanalyze.h"
#include "core/headless/hparser.h"
#include "core/headless/hquery.h"
#include "core/headless/hsolve.h"
#include "core/headless/htest.h"
#include "core/headless/hutils.h"
#include "core/types/gamesman_status.h"

#ifdef USE_MPI
#include <mpi.h>

#include "libs/mpi/xmpi.h"
#endif  // USE_MPI

// Converts the memory limit `str`, a whole number of GiB, to bytes and stores
// it in `memlimit`. Stores 0, which selects the default limit, if `str` is zero
// or `NULL`, which means that the option is omitted. Returns `kSuccess`, or
// `kHeadlessError` after printing the reason if `str` is invalid.
static int ParseMemLimit(const char *str, size_t *memlimit) {
    *memlimit = 0;
    if (!str) {
        return kSuccess;
    }

    if (*str == '\0') {
        fprintf(stderr, "ParseMemLimit: memory limit cannot be omitted\n");
        return kHeadlessError;
    }

    // Check every character, because `strtoull` accepts leading spaces and
    // signs, and ignores any text after the number.
    const bool negative = (str[0] == '-');
    const char *digits = negative ? str + 1 : str;
    if (*digits == '\0' || digits[strspn(digits, "0123456789")] != '\0') {
        fprintf(stderr,
                "ParseMemLimit: invalid input \"%s\", memory limit must be a "
                "whole number of GiB\n",
                str);
        return kHeadlessError;
    }

    if (negative) {
        fprintf(stderr, "ParseMemLimit: memory limit cannot be negative: %s\n",
                str);
        return kHeadlessError;
    }

    // If the number does not fit in `unsigned long long`, `strtoull` returns
    // the largest value that does, which is also out of range.
    const unsigned long long gib = strtoull(digits, NULL, 10);
    const unsigned long long max_gib = SIZE_MAX >> 30;
    if (gib > max_gib) {
        fprintf(stderr,
                "ParseMemLimit: memory limit out of range: %s (must be from 0 "
                "to %llu GiB)\n",
                str, max_gib);
        return kHeadlessError;
    }

    *memlimit = (size_t)gib << 30;
    return kSuccess;
}

int GamesmanHeadlessMain(int argc, char **argv) {
#ifdef USE_MPI
#ifdef _OPENMP
    int thread_level_provided;
    SafeMpiInitThread(&argc, &argv, MPI_THREAD_FUNNELED,
                      &thread_level_provided);
    if (thread_level_provided != MPI_THREAD_FUNNELED) {
        fprintf(stderr,
                "GamesmanHeadlessMain: failed to initialize MPI execution "
                "environment with thread support at level MPI_THREAD_FUNNELED. "
                "Aborting...\n");
        return kMpiError;
    }
#else
    SafeMpiInit(&argc, &argv);
#endif  // _OPENMP
#endif  // USE_MPI
    HeadlessArguments arguments = HeadlessParseArguments(argc, argv);
    char *game = arguments.game;
    char *data_path = arguments.data_path;
    bool force = arguments.force;
    char *position = arguments.position;
    int verbose = HeadlessGetVerbosity(arguments.verbose, arguments.quiet);
    int variant_id = arguments.variant_id ? atoi(arguments.variant_id) : -1;
    long seed = arguments.seed ? atol(arguments.seed) : (long)time(NULL);

    // Check the limit before the redirection, which empties the output file.
    size_t memlimit;
    int error = ParseMemLimit(arguments.memlimit, &memlimit);
    if (error != 0) {
        return error;
    }

    error = HeadlessRedirectOutput(arguments.output);
    if (error != 0) {
        return error;
    }

    switch (arguments.action) {
        case kHeadlessSolve:
            error = HeadlessSolve(game, variant_id, data_path, force, verbose,
                                  memlimit);
            break;
        case kHeadlessAnalyze:
            error = HeadlessAnalyze(game, variant_id, data_path, force, verbose,
                                    memlimit);
            break;
        case kHeadlessTest:
            error = HeadlessTest(game, variant_id, seed, verbose);
            break;
        case kHeadlessQuery:
            error = HeadlessQuery(game, variant_id, data_path, position);
            break;
        case kHeadlessGetStart:
            error = HeadlessGetStart(game, variant_id);
            break;
        case kHeadlessGetRandom:
            error = HeadlessGetRandom(game, variant_id);
            break;
        // LCOV_EXCL_START: unreachable, the parser exits on unknown commands
        default:
            fprintf(stderr, "GamesmanHeadlessMain: unknown action\n");
            error = kNotReachedError;
            // LCOV_EXCL_STOP
    }
#ifdef USE_MPI
    SafeMpiFinalize();
#endif  // USE_MPI

    return error;
}
