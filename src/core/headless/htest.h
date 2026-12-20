/**
 * @file htest.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Game testing functionality of headless mode.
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

#ifndef GAMESMANONE_CORE_HEADLESS_HTEST_H_
#define GAMESMANONE_CORE_HEADLESS_HTEST_H_

#include "core/types/base.h"

/**
 * @brief Runs solver tests for one or all variants of a game.
 *
 * @details When testing all variants, the function tests them in index order
 * and stops at the first error.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value to test all.
 * @param[in] seed Pseudorandom seed supplied to the solver for each variant.
 * @param[in] verbose Reserved. Solver tests currently use verbosity level 1.
 *
 * @return `kSuccess` if all requested tests pass, or the first initialization
 * or solver test error code.
 */
int HeadlessTest(ReadOnlyString game_name, int variant_id, long seed,
                 int verbose);

#endif  // GAMESMANONE_CORE_HEADLESS_HTEST_H_
