/**
 * @file game_manager.c
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Implementation of the Game Manager module.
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

#include "core/game_manager.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "core/data_structures/int64_array.h"
#include "core/types/base.h"
#include "core/types/game/game.h"
#include "core/types/game/game_variant.h"
#include "core/types/gamesman_status.h"
#include "games/game_list.h"

static const Game *current_game;
static const Game *const *test_games;

// -----------------------------------------------------------------------------

const Game *const *GameManagerGetAllGames(void) {
    return GameListGetAllGames();
}

int GameManagerNumGames(void) { return GameListGetNumGames(); }

void GameManagerSetTestGames(const Game *const *games) { test_games = games; }

// Initializes `game` and makes it the current game on success.
static const Game *InitGame(const Game *game, void *aux) {
    int error = game->Init(aux);
    if (error != kSuccess) {
        fprintf(stderr,
                "GameManagerInitGame: failed to initialize game [%s], "
                "code %d.\n",
                game->name, error);
        return NULL;
    }

    return current_game = game;
}

// Returns the game named `game_name` in the `NULL`-terminated array `games`, or
// `NULL` if `games` is `NULL` or contains no such game.
static const Game *FindGame(const Game *const *games,
                            ReadOnlyString game_name) {
    if (!games) {
        return NULL;
    }

    for (int i = 0; games[i]; ++i) {
        if (strcmp(game_name, games[i]->name) == 0) {
            return games[i];
        }
    }

    return NULL;
}

const Game *GameManagerInitGame(ReadOnlyString game_name, void *aux) {
    // Real games take precedence over test games with the same name.
    const Game *game = FindGame(GameListGetAllGames(), game_name);
    if (!game) {
        game = FindGame(test_games, game_name);
    }
    if (!game) {
        return NULL;
    }

    return InitGame(game, aux);
}

const Game *GameManagerInitGameIndex(int index, void *aux) {
    assert(index >= 0 && index < GameManagerNumGames());
    return InitGame(GameListGetAllGames()[index], aux);
}

const Game *GameManagerGetCurrentGame(void) { return current_game; }

int GameManagerGetNumVariants(void) {
    const GameVariant *variant = NULL;
    if (current_game->GetCurrentVariant) {
        variant = current_game->GetCurrentVariant();
    }

    return GameVariantGetNumVariants(variant);
}

int GameManagerCurrentGameSupportsMpi(void) {
    return current_game->solver->supports_mpi;
}

// Applies `selections` to options [0, `count`) of the current game in order.
// Returns `kSuccess` if all calls succeed, or the first error code otherwise.
static int ApplySelections(const Int64Array *selections, int count) {
    for (int i = 0; i < count; ++i) {
        int selection = (int)selections->array[i];
        int error = current_game->SetVariantOption(i, selection);
        if (error != kSuccess) {
            fprintf(stderr,
                    "GameManagerSetVariant: failed to make selection %d to "
                    "option %d of game %s\n",
                    selection, i, current_game->name);
            return error;
        }
    }

    return kSuccess;
}

int GameManagerSetVariant(int variant_id) {
    const GameVariant *variant = NULL;
    if (current_game->GetCurrentVariant) {
        variant = current_game->GetCurrentVariant();
    }

    // If variants are not implemented or there are no options, 0 is the only
    // valid variant id.
    if (!variant || variant->options[0].num_choices <= 0) {
        if (variant_id == 0) {
            return kSuccess;
        }
        fprintf(stderr,
                "GameManagerSetVariant: game [%s] has no variant [%d] (only "
                "variant 0 is available)\n",
                current_game->name, variant_id);
        return kIllegalGameVariantError;
    }

    int num_variants = GameVariantGetNumVariants(variant);
    if (variant_id >= num_variants || variant_id < 0) {
        fprintf(stderr,
                "GameManagerSetVariant: game [%s] has no variant [%d] (only "
                "variants 0-%d are available)\n",
                current_game->name, variant_id, num_variants - 1);
        return kIllegalGameVariantError;
    }

    // Save the current selections before modifying anything so that they can
    // be restored if any of the new selections fails to apply.
    int old_variant_id = GameVariantToIndex(variant);
    Int64Array old_selections =
        VariantIndexToSelections(old_variant_id, variant);
    if (!old_selections.array) {
        return kMallocFailureError;
    }

    Int64Array new_selections = VariantIndexToSelections(variant_id, variant);
    if (!new_selections.array) {
        Int64ArrayDestroy(&old_selections);
        return kMallocFailureError;
    }

    int num_options = (int)new_selections.size;
    int error = ApplySelections(&new_selections, num_options);
    if (error != kSuccess) {
        // Restore every option, including the one that failed, in case the
        // failed call partially modified the game state.
        if (ApplySelections(&old_selections, num_options) != kSuccess) {
            fprintf(stderr,
                    "GameManagerSetVariant: failed to restore variant [%d] of "
                    "game %s\n",
                    old_variant_id, current_game->name);
        }
    }

    Int64ArrayDestroy(&new_selections);
    Int64ArrayDestroy(&old_selections);

    return error;
}

void GameManagerFinalize(void) {
    if (current_game) {
        current_game->Finalize();
        current_game = NULL;
    }
}
