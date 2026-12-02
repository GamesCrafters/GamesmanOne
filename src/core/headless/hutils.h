/**
 * @file hutils.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Common utility functions for headless mode.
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

#ifndef GAMESMANONE_CORE_HEADLESS_HUTILS_H_
#define GAMESMANONE_CORE_HEADLESS_HUTILS_H_

#include <stdbool.h>

/**
 * @brief Converts the command-line verbosity flags to a numeric output level.
 *
 * @param[in] verbose Whether to request extra detail. Takes precedence over
 * `quiet`.
 * @param[in] quiet Whether to request quiet output.
 *
 * @retval 0 Quiet output when only `quiet` is set.
 * @retval 1 Standard output when both flags are clear.
 * @retval 2 Verbose output when `verbose` is set.
 */
int HeadlessGetVerbosity(bool verbose, bool quiet);

/**
 * @brief Redirects `stdout` to a file when an output path is supplied.
 *
 * @details Creates parent directories as needed and opens the file in write
 * mode, truncating an existing file. Requests line buffering on `stdout`.
 * If the file cannot be opened, `stdout` is left unchanged and remains usable.
 *
 * @param[in] path Output file path, or `NULL` to keep using the current
 * `stdout`.
 *
 * @return `kSuccess` if no path was supplied or redirection succeeded, `-1`
 * if the path is empty or ends in a slash, or a directory creation or file
 * system error code.
 */
int HeadlessRedirectOutput(const char *path);

/**
 * @brief Initializes a game, selects its variant, and initializes its solver.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value for the default.
 * @param[in] data_path Path to the data directory, or `NULL` to use `data`.
 *
 * @return `kSuccess` on success, `kIllegalGameNameError` if the game could
 * not be found or initialized, or an error from variant selection or solver
 * initialization.
 */
int HeadlessInitSolver(const char *game_name, int variant_id,
                       const char *data_path);

#endif  // GAMESMANONE_CORE_HEADLESS_HUTILS_H_
