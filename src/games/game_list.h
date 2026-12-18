/**
 * @file game_list.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief List of all games.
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

#ifndef GAMESMANONE_GAMES_GAME_LIST_H_
#define GAMESMANONE_GAMES_GAME_LIST_H_

#include "core/types/game/game.h"

/**
 * @brief Returns all games available in GAMESMAN.
 *
 * @details The games are sorted in ascending order of their `formal_name`
 * fields, compared byte by byte using `strcmp`. The array is sorted in place
 * the first time this function is called.
 *
 * @warning Not thread-safe on the first call. Call it once from a single
 * thread before any concurrent use.
 *
 * @return A `NULL`-terminated array of pointers to all games, which must not be
 * modified or freed.
 */
const Game *const *GameListGetAllGames(void);

/**
 * @brief Returns the number of games available in GAMESMAN.
 *
 * @return Number of games, not counting the terminating `NULL` entry of the
 * array returned by `GameListGetAllGames`.
 */
int GameListGetNumGames(void);

#endif  // GAMESMANONE_GAMES_GAME_LIST_H_
