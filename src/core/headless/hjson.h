/**
 * @file hjson.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Helpers for building headless JSON responses.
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

#ifndef GAMESMANONE_CORE_HEADLESS_HJSON_H_
#define GAMESMANONE_CORE_HEADLESS_HJSON_H_

#include <json_types.h>

#include "core/types/base.h"

/**
 * @brief Sets the `position` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] formal_position Formal position string.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddPosition(json_object *dest, ReadOnlyString formal_position);

/**
 * @brief Sets the `autoguiPosition` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] autogui_position AutoGUI position string.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddAutoGuiPosition(json_object *dest,
                                   ReadOnlyString autogui_position);

/**
 * @brief Sets the `move` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] formal_move Formal move string.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddMove(json_object *dest, ReadOnlyString formal_move);

/**
 * @brief Sets the `autoguiMove` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] autogui_move AutoGUI move string.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddAutoGuiMove(json_object *dest, ReadOnlyString autogui_move);

/**
 * @brief Sets the `from` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] from AutoGUI position string before the part-move.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddFrom(json_object *dest, ReadOnlyString from);

/**
 * @brief Sets the `to` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] to AutoGUI position string after the part-move.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddTo(json_object *dest, ReadOnlyString to);

/**
 * @brief Sets the `full` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] full Formal string for the full move completed by this
 * part-move.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddFull(json_object *dest, ReadOnlyString full);

/**
 * @brief Sets the `positionValue` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] value Position value. Negative values are written as
 * `unsolved`. Other values must be valid indices into `kValueStrings`.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddValue(json_object *dest, Value value);

/**
 * @brief Sets the `remoteness` field of the destination JSON object.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] remoteness Remoteness value to write as a JSON integer.
 *
 * @return 0 on success, `kMallocFailureError` if allocating the JSON value
 * fails, or a negative JSON-C error code if setting the field fails.
 */
int HeadlessJsonAddRemoteness(json_object *dest, int remoteness);

/**
 * @brief Sets the `moves` field of the destination JSON object.
 *
 * @note On success, `dest` takes ownership of the supplied reference.
 * The caller retains ownership on error.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] moves_array_obj JSON array of moves and their resulting
 * positions, or `NULL` to write JSON null.
 *
 * @return 0 on success or a negative JSON-C error code.
 */
int HeadlessJsonAddMovesArray(json_object *dest, json_object *moves_array_obj);

/**
 * @brief Sets the `partMoves` field of the destination JSON object.
 *
 * @note On success, `dest` takes ownership of the supplied reference.
 * The caller retains ownership on error.
 *
 * @param[in,out] dest Destination of type `json_type_object`.
 * @param[in] partmoves_array_obj JSON array of part-move edges, or
 * `NULL` to write JSON null.
 *
 * @return 0 on success or a negative JSON-C error code.
 */
int HeadlessJsonAddPartmovesArray(json_object *dest,
                                  json_object *partmoves_array_obj);

#endif  // GAMESMANONE_CORE_HEADLESS_HJSON_H_
