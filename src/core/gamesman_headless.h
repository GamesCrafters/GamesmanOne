/**
 * @file gamesman_headless.h
 * @author Robert Shi (robertyishi@berkeley.edu)
 * @author GamesCrafters Research Group, UC Berkeley
 *         Supervised by Dan Garcia <ddgarcia@cs.berkeley.edu>
 * @brief GAMESMAN headless mode.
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

#ifndef GAMESMANONE_CORE_GAMESMAN_HEADLESS_H_
#define GAMESMANONE_CORE_GAMESMAN_HEADLESS_H_

/**
 * @brief Runs the headless command given on the command line.
 *
 * @details Parses the command line with `HeadlessParseArguments`, checks the
 * memory limit, redirects `stdout` if an output path is given, and runs the
 * command. The first error ends the function, so the command is not run if the
 * memory limit is invalid or the redirection fails. An invalid memory limit is
 * reported before the output file is opened, so an existing file is left
 * unchanged. Other options and an
 * omitted variant are handled as follows:
 *
 * - Variant: if omitted, `test` tests all variants and the other commands use
 * the default variant of the game.
 * - `--data-path`: used by `solve`, `analyze`, and `query`. The other commands
 * always use the default path, `data`.
 * - `--force`, `--quiet`, and `--verbose`: used by `solve` and `analyze`.
 * `--verbose` takes precedence over `--quiet`.
 * - `--memory`: used by `solve` and `analyze`, but checked for every command.
 * A whole number of GiB, written with digits only. 0 selects the default limit
 * of the solver, as if the option were omitted. The limit is invalid if its
 * value is empty, is negative, contains other characters, or is too large for
 * its number of bytes to fit in `size_t`.
 * - `--seed`: used by `test`. If omitted, the current time is used.
 *
 * @note Help, usage, and version requests and invalid command lines end the
 * process instead of returning. See `HeadlessParseArguments`.
 *
 * @param[in] argc Number of argument strings, including the program name.
 * @param[in,out] argv Argument vector. `getopt_long` may reorder its entries.
 *
 * @pre The option parser is in its initial state.
 *
 * @return `kSuccess` on success, `kHeadlessError` if the memory limit is
 * invalid, or an error code from redirecting the output or running the command.
 */
int GamesmanHeadlessMain(int argc, char **argv);

#endif  // GAMESMANONE_CORE_GAMESMAN_HEADLESS_H_
