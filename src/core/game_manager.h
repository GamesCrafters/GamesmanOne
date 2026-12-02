/**
 * @file game_manager.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Game Manager module, which looks up, initializes, configures, and
 * finalizes the current game.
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

#ifndef GAMESMANONE_CORE_GAME_MANAGER_H_
#define GAMESMANONE_CORE_GAME_MANAGER_H_

#include "core/types/base.h"
#include "core/types/game/game.h"

/**
 * @brief Returns all games available in GAMESMAN.
 *
 * @return A `NULL`-terminated array of pointers to all games, sorted by
 * `formal_name`. See `GameListGetAllGames` for details.
 */
const Game *const *GameManagerGetAllGames(void);

/**
 * @brief Returns the number of games available in GAMESMAN.
 *
 * @return Number of games, not counting the terminating `NULL` entry of the
 * array returned by `GameManagerGetAllGames`.
 */
int GameManagerNumGames(void);

/**
 * @brief Registers extra games that `GameManagerInitGame` can find by name but
 * that `GameManagerGetAllGames` does not list.
 *
 * @details Intended for tests only, so that mock games can be loaded through
 * the same code paths as real games without appearing in the list shown to
 * users. Each call replaces the previous registration.
 *
 * @param[in] games `NULL`-terminated array of games that must remain valid
 * while it is registered, or `NULL` to clear the registration.
 */
void GameManagerSetTestGames(const Game *const *games);

/**
 * @brief Initializes the game whose internal name is `game_name` and makes it
 * the current game.
 *
 * @details Searches the array returned by `GameManagerGetAllGames` for a game
 * whose `name` field matches `game_name` exactly, then the games registered
 * with `GameManagerSetTestGames`. A game in the first array takes precedence
 * over a test game with the same name.
 *
 * @note This function does not finalize the previous current game. Call
 * `GameManagerFinalize` first when switching games.
 *
 * @param[in] game_name Internal name of the game.
 * @param[in,out] aux Auxiliary parameter passed to the game's `Init` function.
 *
 * @return Pointer to the initialized game on success, or `NULL` if no game
 * named `game_name` exists or its initialization fails. On failure, the current
 * game is left unchanged.
 */
const Game *GameManagerInitGame(ReadOnlyString game_name, void *aux);

/**
 * @brief Initializes the game at `index` in the array returned by
 * `GameManagerGetAllGames` and makes it the current game.
 *
 * @note This function does not finalize the previous current game. Call
 * `GameManagerFinalize` first when switching games.
 *
 * @param[in] index Index of the game, which must be in the range
 * [0, `GameManagerNumGames()`).
 * @param[in,out] aux Auxiliary parameter passed to the game's `Init` function.
 *
 * @return Pointer to the initialized game on success, or `NULL` if the game's
 * `Init` function fails. On failure, the current game is left unchanged.
 */
const Game *GameManagerInitGameIndex(int index, void *aux);

/**
 * @brief Returns the current game.
 *
 * @return Pointer to the most recently initialized game, or `NULL` if no game
 * has been initialized or `GameManagerFinalize` has been called since.
 */
const Game *GameManagerGetCurrentGame(void);

/**
 * @brief Returns whether the solver of the current game supports MPI.
 *
 * @pre A game has been initialized.
 *
 * @return The `supports_mpi` field of the current game's solver: 1 if the
 * solver supports MPI, or 0 otherwise.
 */
int GameManagerCurrentGameSupportsMpi(void);

/**
 * @brief Returns the number of variants of the current game.
 *
 * @pre A game has been initialized.
 *
 * @return The product of the number of choices of each variant option, or 1
 * if the current game does not implement variants.
 */
int GameManagerGetNumVariants(void);

/**
 * @brief Sets the variant of the current game to the variant at index
 * `variant_id`.
 *
 * @details Converts `variant_id` to one selection per variant option and
 * applies each selection with the game's `SetVariantOption` function. If the
 * current game does not implement variants, 0 is the only valid `variant_id`
 * and nothing is changed.
 *
 * If any `SetVariantOption` call fails, every option is restored to its
 * selection from before this call. If restoring also fails, an error message is
 * printed to `stderr` and the game may be left in a mix of the old and new
 * variants.
 *
 * @pre A game has been initialized.
 *
 * @param[in] variant_id Index of the variant, in the range
 * [0, `GameManagerGetNumVariants()`).
 *
 * @return `kSuccess` on success, `kIllegalGameVariantError` if `variant_id` is
 * out of range, `kMallocFailureError` on memory allocation failure, or the
 * error code returned by the game's `SetVariantOption` function.
 */
int GameManagerSetVariant(int variant_id);

/**
 * @brief Finalizes the current game by calling its `Finalize` function and
 * clears the current game.
 *
 * @details Does nothing if no game has been initialized.
 */
void GameManagerFinalize(void);

#endif  // GAMESMANONE_CORE_GAME_MANAGER_H_
