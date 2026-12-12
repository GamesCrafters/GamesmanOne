/**
 * @file hparser.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief Command-line parsing for headless mode.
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

#ifndef GAMESMANONE_CORE_HEADLESS_HPARSER_H_
#define GAMESMANONE_CORE_HEADLESS_HPARSER_H_

/** @brief Actions recognized by the headless command-line parser. */
enum HeadlessAction {
    kInvalidHeadlessAction = -1, /**< No recognized command. */
    kHeadlessSolve = 0,          /**< Solve a game variant. */
    kHeadlessAnalyze = 1,        /**< Analyze a game variant. */
    kHeadlessTest = 2,           /**< Test one or all game variants. */
    kHeadlessQuery = 3,          /**< Query a specific position. */
    kHeadlessGetStart = 4,       /**< Print the initial position. */
    kHeadlessGetRandom = 5,      /**< Print a random legal position. */
    kNumHeadlessActions = 6,     /**< Number of recognized actions. */
};

/**
 * @brief Parsed headless command, arguments, and options.
 *
 * String fields borrow their storage from the original argument strings.
 * Omitted string options are `NULL` and unset flags are zero.
 */
typedef struct HeadlessArguments {
    char *command;    /**< Command name. */
    char *game;       /**< Internal game name. */
    char *variant_id; /**< Variant index as text, or `NULL` if omitted. */
    char *position;   /**< Formal position string for `query`. */
    char *data_path;  /**< Data directory from `--data-path`. */
    char *memlimit;   /**< Memory budget in GiB as text from `--memory`. */
    char *output;     /**< Path for redirected output from `--output`. */
    char *seed;       /**< Solver test seed as text from `--seed`. */
    int action;       /**< Parsed `HeadlessAction` value. */
    int force;        /**< Whether `--force` was supplied. */
    int verbose;      /**< Whether `--verbose` was supplied. */
    int quiet;        /**< Whether `--quiet` was supplied. */
} HeadlessArguments;

/**
 * @brief Parses options and positional arguments for a headless command.
 *
 * @details The `query` command requires a game name, variant index, and
 * formal position. The `solve`, `analyze`, `test`, `getstart`, and
 * `getrandom` commands require a game name and accept an optional variant
 * index. Numeric values are returned as strings for the caller to convert.
 * Options may appear anywhere before an argument of `--`, which ends the
 * options. Use it before a position that begins with a dash.
 * The version option prints the version and exits with status 0. Help and
 * usage requests print usage and exit with status 0. Invalid options,
 * commands, and argument counts exit with `kHeadlessError`.
 *
 * @param[in] argc Number of argument strings, including the program name.
 * @param[in,out] argv Argument vector. `getopt_long` may reorder its entries.
 *
 * @pre The option parser is in its initial state.
 *
 * @return Parsed arguments by value, with strings borrowed from `argv`.
 */
HeadlessArguments HeadlessParseArguments(int argc, char **argv);

#endif  // GAMESMANONE_CORE_HEADLESS_HPARSER_H_
