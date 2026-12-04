#!/bin/bash
# publish.sh: put boards solved on Savio live on nyc. Runs on nyc.
#
#   publish.sh                         check the boards Savio sent and publish
#                                      the ones that pass
#   publish.sh status                  list the boards Savio sent and their results
#   publish.sh retry <game> <board>    check a failed board again
#   publish.sh install                 run publish.sh by itself whenever a board
#                                      arrives or nyc's solver is rebuilt
#                                      (once per machine)
#
# Savio sends each board to ~/staging/<game>/<board>.<job>/, then
# <board>.<job>.done. A board goes live only if:
#   1. all its files arrived,
#   2. it was solved from the game code nyc's solver was built from
#      (bin/.built_commit, written by nyc's autodeploy),
#   3. its name matches nyc's board list,
#   4. no other solve of it is live, unless it was solved with --force,
#   5. nyc reads the same start value as Savio (otherwise it is undone).
#
# Each board gets a result in ~/staging/<game>/<board>.<job>.result, which
# solve.sh on Savio reads to email the student, and in ~/staging/publish.log:
#   live      on the website (the previous copy is kept as <board>.bak)
#   waiting   nyc's solver does not have this code yet (the branch is not
#             merged). Checked again whenever nyc's solver is rebuilt;
#             dropped after 30 days.
#   failed    see the reason; fix it, then "publish.sh retry" (kept 30 days).

set -euo pipefail

GM=${NYC_GAMESMAN:-$HOME/GamesmanOne}
STAGING=${NYC_STAGING:-$HOME/staging}
DATA=$GM/data
LOG=$STAGING/publish.log
KEEP_WAITING_DAYS=30
# shellcheck source=solve_common.sh
source "$GM/scripts/solve_common.sh"

die() { echo "publish.sh: $*" >&2; exit 1; }
log() { echo "$(date '+%F %T') $*" >> "$LOG"; }

# Records result $3... for board tag $2 of game $1, logging only changes.
set_result() {
    local file=$STAGING/$1/$2.result msg=${*:3}
    [ "$(cat "$file" 2>/dev/null)" = "$msg" ] && return
    echo "$msg" > "$file"
    log "$1 $2: $msg"
}

# Checks board tag $2 of game $1 (marker file $3: .done or .waiting) and
# publishes it if it passes.
publish_one() {
    local game=$1 tag=$2 mark=$3
    local v=${tag%%.*} board=$STAGING/$1/$2 live=$DATA/$1/${tag%%.*}
    waiting() { set_result "$game" "$tag" "waiting: $*"; [ "$mark" = "${mark%.*}.waiting" ] || mv "$mark" "${mark%.*}.waiting"; }
    failed()  { set_result "$game" "$tag" "failed: $*";  mv "$mark" "${mark%.*}.failed"; }

    # 1. Complete copy.
    if [ ! -d "$board" ] || [ "$(folder_size "$board")" != "$(cut -d'|' -f1 "$mark")" ]; then
        failed "the copy is incomplete; on Savio run: solve.sh resend $game $v"; return
    fi
    # 2. Same game code as nyc's solver.
    local built code
    built=$(cat "$GM/bin/.built_commit" 2>/dev/null || true)
    [ -n "$built" ] || { waiting "nyc's solver has no build record yet"; return; }
    [ "$(git -C "$GM" rev-parse HEAD)" = "$built" ] || { waiting "nyc is rebuilding its solver"; return; }
    code=$(cat "$board/.game_tree" 2>/dev/null || echo unknown)
    [[ $code == *-dirty ]] && { failed "it was solved from uncommitted code"; return; }
    [ "$code" = "$(game_code "$GM" "$game" "$built")" ] \
        || { waiting "nyc's $game code is different; it goes live once the code it was solved from is merged to main"; return; }
    # 3. Same board name.
    local name here_name
    name=$(cat "$board/.board" 2>/dev/null || echo "?")
    here_name=$(board_name "$GM" "$game" "$v" "$built")
    [ "$name" = "$here_name" ] || { failed "board $v is '$name' on Savio but '$here_name' on nyc"; return; }
    # 4. Not replacing another solve by accident.
    local want
    want=$(cat "$board/.start_value")
    if [ -s "$live/.start_value" ]; then
        if [ "$(cat "$live/.solve_job" 2>/dev/null)" = "$(cat "$board/.solve_job")" ]; then
            rm -rf "$board" "$mark"; set_result "$game" "$tag" "live: $want (already)"; return
        fi
        [ -e "$board/.force" ] || { failed "another solve of this board is live; solve again with --force to replace it"; return; }
    fi
    # 5. Go live (renames on one disk, so instant), then check nyc reads it.
    rm -rf "$live.bak"
    [ -e "$live" ] && mv "$live" "$live.bak"
    mkdir -p "$DATA/$game"
    mv "$board" "$live"
    local got
    got=$(cd "$GM" && start_value bin/gamesman data "$game" "$v" 2>/dev/null || true)
    if [ "$got" != "$want" ]; then
        mv "$live" "$board"
        [ -e "$live.bak" ] && mv "$live.bak" "$live"
        failed "nyc reads '$got' but Savio solved '$want'; the live board was left as it was"; return
    fi
    rm -f "$mark"
    set_result "$game" "$tag" "live: $want"
}

case ${1:-run} in

run)
    mkdir -p "$STAGING"
    # One run at a time; a run that starts while another is going waits.
    exec 9> "$STAGING/.publish.lock"
    flock 9
    shopt -s nullglob
    # Failed boards are kept for a look, then cleared too.
    for mark in "$STAGING"/*/*.failed; do
        [ -n "$(find "$mark" -mtime +"$KEEP_WAITING_DAYS")" ] && rm -rf "${mark%.*}" "$mark"
    done
    for mark in "$STAGING"/*/*.done "$STAGING"/*/*.waiting; do
        game=$(basename "$(dirname "$mark")")
        tag=$(basename "${mark%.*}")
        # Only real game folders and <board>.<job> names.
        if [[ ! $game =~ ^[a-z0-9_]+$ ]] || [ ! -d "$GM/src/games/$game" ] || [[ ! $tag =~ ^[0-9]+\.[0-9]+$ ]]; then
            log "ignored $mark: not a known game or board"
            mv "$mark" "$mark.ignored"; continue
        fi
        if [[ $mark == *.waiting ]] && [ -n "$(find "$mark" -mtime +"$KEEP_WAITING_DAYS")" ]; then
            rm -rf "${mark%.*}" "$mark"
            set_result "$game" "$tag" "dropped: waited more than $KEEP_WAITING_DAYS days; solve again"
            continue
        fi
        publish_one "$game" "$tag" "$mark" || log "$game $tag: error while checking"
    done
    ;;

status)
    shopt -s nullglob
    printf '%-14s %-12s %s\n' GAME BOARD.JOB RESULT
    for r in "$STAGING"/*/*.result; do
        printf '%-14s %-12s %s\n' "$(basename "$(dirname "$r")")" "$(basename "${r%.result}")" "$(cat "$r")"
    done
    ;;

retry)
    [ $# = 3 ] || die "usage: publish.sh retry <game> <board>"
    shopt -s nullglob
    n=0
    for f in "$STAGING/$2/$3".*.failed; do mv "$f" "${f%.failed}.done"; n=$((n + 1)); done
    [ $n -gt 0 ] || die "no failed $2 board $3 in $STAGING/$2"
    exec "$0"
    ;;

install)
    units=$HOME/.config/systemd/user
    mkdir -p "$units" "$STAGING"
    cp "$GM/scripts/nyc/gamesman-publish.path" "$GM/scripts/nyc/gamesman-publish.service" "$units/"
    systemctl --user daemon-reload
    systemctl --user enable --now gamesman-publish.path
    loginctl show-user "$USER" -p Linger | grep -q yes \
        || echo "Note: run 'loginctl enable-linger $USER' so this keeps running after you log out."
    echo "Installed: publish.sh now runs when a board arrives or nyc's solver is rebuilt."
    ;;

-h|--help|*) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac
