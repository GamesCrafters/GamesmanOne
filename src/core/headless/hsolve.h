/**
 * @file hsolve.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Game solving functionality of headless mode.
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

#ifndef GAMESMANONE_CORE_HEADLESS_HSOLVE_H_
#define GAMESMANONE_CORE_HEADLESS_HSOLVE_H_

#include <stdbool.h>
#include <stddef.h>

#include "core/types/base.h"

/**
 * @brief Solves a game variant and stores its database under the data path.
 *
 * @note The tier solver skips solving when it opens a legacy read-only
 * database and returns `kSuccess`.
 *
 * @warning The tier solver returns `kSuccess` even if it failed to solve some
 * tiers, for example because they exceed `memlimit`. It prints a message for
 * each tier that failed, skips the tiers that depend on it, and does not mark
 * the game as solved.
 *
 * @todo The tier solver should fail on the first tier that exceeds the memory
 * limit.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value for the default.
 * @param[in] data_path Path to the data directory, or `NULL` to use `data`.
 * @param[in] force Set to `true` to recompute previously solved results.
 * @param[in] verbose Solver output level. Use 0 for quiet mode, 1 for standard
 * output, or 2 for extra detail where supported. Some messages can appear at
 * any level.
 * @param[in] memlimit Solver memory budget in bytes. Use 0 for the default
 * budget of approximately 90% of physical memory.
 *
 * @return `kSuccess` on success, or if the tier solver failed to solve some
 * tiers (see the warning above). Otherwise, an initialization or solver error
 * code.
 */
int HeadlessSolve(ReadOnlyString game_name, int variant_id,
                  ReadOnlyString data_path, bool force, int verbose,
                  size_t memlimit);

#endif  // GAMESMANONE_CORE_HEADLESS_HSOLVE_H_
