/**
 * @file hquery.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Headless position queries and position generation.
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

#ifndef GAMESMANONE_CORE_HEADLESS_HQUERY_H_
#define GAMESMANONE_CORE_HEADLESS_HQUERY_H_

#include "core/types/base.h"

/**
 * @brief Prints a UWAPI position response as JSON to `stdout`.
 *
 * @details The response includes the formal and AutoGUI position strings,
 * solver value and remoteness, moves with their resulting positions, and any
 * part-move edges.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value for the default.
 * @param[in] data_path Path to the data directory, or `NULL` to use `data`.
 * @param[in] formal_position Formal position string to query.
 *
 * @return `kSuccess` on success, `kIllegalGamePositionError` if the game
 * rejects `formal_position` or converts it to a negative tier or position, or
 * another initialization or query error code.
 */
int HeadlessQuery(ReadOnlyString game_name, int variant_id,
                  ReadOnlyString data_path, ReadOnlyString formal_position);

/**
 * @brief Prints the initial position in formal and AutoGUI formats as JSON to
 * `stdout`.
 *
 * @note Initializes the solver with the default data path, `data`.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value for the default.
 *
 * @return `kSuccess` on success, or an initialization or position error code.
 */
int HeadlessGetStart(ReadOnlyString game_name, int variant_id);

/**
 * @brief Prints a random legal position in formal and AutoGUI formats as JSON
 * to `stdout`.
 *
 * @note Initializes the solver with the default data path, `data`.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in] variant_id Variant index, or a negative value for the default.
 *
 * @return `kSuccess` on success or an error code. If the game lacks random
 * position generation, prints a diagnostic to `stderr` and returns
 * `kNotImplementedError`.
 */
int HeadlessGetRandom(ReadOnlyString game_name, int variant_id);

#endif  // GAMESMANONE_CORE_HEADLESS_HQUERY_H_
