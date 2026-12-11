/**
 * @file hanalyze.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Analyze functionality of headless mode.
 * @version 2.0.0
 * @date 2025-03-31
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

#ifndef GAMESMANONE_CORE_HEADLESS_HANALYZE_H_
#define GAMESMANONE_CORE_HEADLESS_HANALYZE_H_

#include <stdbool.h>
#include <stddef.h>

#include "core/types/base.h"

/**
 * @brief Analyzes a game variant using its solver database.
 *
 * @note The tier solver skips legacy read-only databases and returns
 * `kSuccess`. It can also return `kSuccess` after reporting individual
 * tier failures.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value for the default.
 * @param[in] data_path Path to the data directory, or `NULL` to use `data`.
 * @param[in] force Set to `true` to recompute existing analysis results.
 * @param[in] verbose Analysis output level. Use 0 to suppress normal output,
 * 1 for standard output, or 2 for extra detail where supported.
 * @param[in] memlimit Analysis memory budget in bytes. Use 0 for the default
 * budget of approximately 90% of physical memory.
 *
 * @return `kSuccess` on success, or an initialization or analysis error code.
 */
int HeadlessAnalyze(ReadOnlyString game_name, int variant_id,
                    ReadOnlyString data_path, bool force, int verbose,
                    size_t memlimit);

#endif  // GAMESMANONE_CORE_HEADLESS_HANALYZE_H_
