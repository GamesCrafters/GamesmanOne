/**
 * @file hutils.c
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Implementation of common utility functions for headless mode.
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

#include "core/headless/hutils.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "core/game_manager.h"
#include "core/gamesman_memory.h"
#include "core/solvers/solver_manager.h"
#include "core/types/game/game.h"
#include "core/types/gamesman_status.h"
#include "libs/io/xfile.h"

int HeadlessGetVerbosity(bool verbose, bool quiet) {
    if (verbose) {
        return 2;
    }

    return !quiet;
}

static int MkdirRecursiveStatusToGamesmanError(MkdirRecursiveStatus status) {
    switch (status) {
        case kMkdirRecursiveSuccess:
            return kSuccess;
        // LCOV_EXCL_START: unreachable in correct implementation
        case kMkdirRecursiveErrInvalidParam:
            return kIllegalArgumentError;
        // LCOV_EXCL_STOP
        case kMkdirRecursiveErrFileSystem:
            return kFileSystemError;
        case kMkdirRecursiveErrOom:
            return kMallocFailureError;
    }

    // LCOV_EXCL_START
    return kNotReachedError;
    // LCOV_EXCL_STOP
}

static int MakeDirectory(const char *output) {
    int length = (int)strlen(output);

    // The output path must include a filename.
    if (length == 0 || output[length - 1] == '/') {
        return -1;
    }

    int ret = kSuccess;
    char *path = (char *)SafeCalloc(length + 1, sizeof(char));
    strcpy(path, output);  // LCOV_EXCL_BR_LINE

    // Create the parent directory if the path has a directory component.
    for (int i = length; i >= 0; --i) {
        if (path[i] == '/') {
            path[i] = '\0';
            ret = MkdirRecursiveStatusToGamesmanError(MkdirRecursive(path));
            break;
        }
    }
    GamesmanFree(path);

    return ret;
}

int HeadlessRedirectOutput(const char *path) {
    if (!path) {
        return kSuccess;
    }

    int error = MakeDirectory(path);
    if (error) {
        fprintf(
            stderr,
            "HeadlessRedirectOutput: failed to mkdir for the output file\n");
        return error;
    }

    // freopen() closes stdout before it opens the new file, so a failed
    // freopen() leaves stdout closed for the rest of the process. Open the
    // file first so that the common failures (the path is a directory, a
    // parent is not a directory, permission denied) leave stdout untouched.
    FILE *probe = GuardedFopen(path, "w");
    if (probe == NULL) {
        fprintf(stderr, "HeadlessRedirectOutput: failed to redirect output\n");
        return kFileSystemError;
    }
    GuardedFclose(probe);

    if (!GuardedFreopen(path, "w", stdout)) {
        // Only reachable if the file system changed since the probe above.
        fprintf(stderr, "HeadlessRedirectOutput: failed to redirect output\n");
        return kFileSystemError;
    }

    setvbuf(stdout, NULL, _IOLBF, 0);

    return kSuccess;
}

int HeadlessInitSolver(const char *game_name, int variant_id,
                       const char *data_path) {
    const Game *game = GameManagerInitGame(game_name, NULL);
    if (!game) {
        fprintf(stderr, "HeadlessInitSolver: game [%s] not found\n", game_name);
        return kIllegalGameNameError;
    }

    if (variant_id >= 0) {
        int error = GameManagerSetVariant(variant_id);
        if (error) {
            return error;
        }
    }

    return SolverManagerInit(data_path);
}
