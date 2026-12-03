#!/bin/bash
# solve.sh: solve GamesmanOne boards on Savio and put them live on nyc.
# Run it on nyc (ssh gamescrafters@nyc.cs.berkeley.edu).
#
#   solve.sh submit  <game> <board>...       start solve jobs on Savio and return
#   solve.sh status  <game>                  each board: queued, running, solved, live
#   solve.sh publish <game>                  put live the boards Savio sent to nyc
#   solve.sh publish <game> <board>...|all   same, fetching from Savio any board
#                                            that did not arrive
#
#   e.g.  solve.sh submit breakthrough 3x7_p2
#         solve.sh publish breakthrough      (once the email says it finished)
#
# <board> is a name from the game's size list (3x7_p2) or a variant number (28).
#
# Options:
#   --time HH:MM:SS   submit: time limit per job (default 02:00:00)
#   --partition P     submit: Savio partition (default savio3_htc)
#   --force           submit: solve again, even if already solved
#                     publish: replace a live board (the old one is kept as .bak)
#
# How it works:
#   - Commands that need Savio ask for your Savio username, then log in once
#     (PIN + code). submit also asks for your email, for Slurm's notices.
#   - submit makes your Savio copy of GamesmanOne match nyc's commit
#     (/global/scratch/users/<you>/GamesmanOne), rebuilds it in a job if
#     needed, then starts one job per board.
#   - A finished job sends its board to nyc's ~/staging through Savio's data
#     transfer node, with a key (~/.ssh/nyc_copy on Savio) that can only copy
#     into ~/staging. If that fails, publish fetches the board from Savio.
#   - publish puts a board live only if Savio and nyc have the same game code,
#     the copy is complete, and nyc reads the same start value as Savio.
#     Otherwise the live board stays as it was.
#
# Settings are optional; see scripts/solve.conf.example.

set -euo pipefail

usage() { sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
die() { echo "solve.sh: $*" >&2; exit 1; }

# ---- Helpers (also run on Savio, so they use nothing else) ----

# Board names of game $2 in GamesmanOne folder $1, one per variant, in order.
board_names() {
    local src
    src=$(grep -l 'SizeChoices\[\] *= *{' "$1"/src/games/"$2"/*.c 2>/dev/null | head -1 || true)
    [ -n "$src" ] || return 0
    awk '/SizeChoices\[\] *= *\{/ {on=1; next} on && /\};/ {exit} on' "$src" \
        | grep -o '"[^"]*"' | tr -d '"'
}

# Name of variant $3 of game $2 in GamesmanOne folder $1, or "?".
board_name() {
    local n
    n=$(board_names "$1" "$2" | sed -n "$(($3 + 1))p")
    echo "${n:-?}"
}

# Fingerprint of game $2's code in GamesmanOne folder $1 ("-dirty" if it has
# uncommitted changes). Same fingerprint, same game.
game_tree() {
    local t
    t=$(git -C "$1" rev-parse --short "HEAD:src/games/$2" 2>/dev/null || echo unknown)
    git -C "$1" diff --quiet HEAD -- "src/games/$2" 2>/dev/null || t="$t-dirty"
    echo "$t"
}

# Start position value, e.g. "win 9", read like the website reads it:
# binary $1, data folder $2, game $3, variant $4.
start_value() {
    local pos q
    pos=$("$1" getstart "$3" "$4" | grep -o '"position": "[^"]*"' | head -1 | cut -d'"' -f4)
    q=$("$1" query --data-path="$2" -- "$3" "$4" "$pos")
    echo "$(echo "$q" | grep -o '"positionValue": "[a-z]*"' | head -1 | cut -d'"' -f4)" \
         "$(echo "$q" | grep -o '"remoteness": [0-9]*' | head -1 | awk '{print $2}')"
}

# "<n> files, <n> bytes" for folder $1, not counting analysis/.
folder_size() {
    find "$1" -type f ! -path '*/analysis/*' -exec wc -c {} + \
        | awk '$2 != "total" {n++; s+=$1} END {printf "%d files, %d bytes\n", n, s}'
}
HELPERS=$(declare -f board_names board_name game_tree start_value folder_size)

# ---- Arguments ----
[ $# -ge 2 ] || usage
CMD=$1; GAME=$2; shift 2
TIME=02:00:00; PARTITION=; FORCE=0; HERE_DATA=; REPO=; BOARDS=()
while [ $# -gt 0 ]; do
    case $1 in
        --time) TIME=$2; shift ;;
        --partition) PARTITION=$2; shift ;;
        --force) FORCE=1 ;;
        --data) HERE_DATA=$2; shift ;;
        --repo) REPO=$2; shift ;;
        -h|--help) usage ;;
        -*) die "unknown option $1" ;;
        *) BOARDS+=("$1") ;;
    esac
    shift
done

# ---- here: solve one board on this machine ----
# Used inside Savio jobs and by bt_all.sbatch:
#   solve.sh here <game> <variant> --data <folder> [--repo <folder>]
# Writes marker files next to the board; .start_value comes last, so it only
# exists for a finished, checked solve.
if [ "$CMD" = here ]; then
    [ ${#BOARDS[@]} = 1 ] && [[ ${BOARDS[0]} =~ ^[0-9]+$ ]] || die "usage: solve.sh here <game> <variant> --data <folder>"
    [ -n "$HERE_DATA" ] || die "here needs --data <folder>"
    VARIANT=${BOARDS[0]}
    cd "${REPO:-$(dirname "$0")/..}"
    [ -x bin/gamesman ] || die "build bin/gamesman first"
    DIR="$HERE_DATA/$GAME/$VARIANT"
    mkdir -p "$DIR"
    rm -f "$DIR/.start_value"
    NAME=$(board_name . "$GAME" "$VARIANT")
    echo "Solving $GAME $VARIANT ($NAME), job ${SLURM_JOB_ID:-none}, on $(hostname)"
    START=$(date +%s)
    # All cores and ~90% of RAM.
    export OMP_NUM_THREADS=${SLURM_CPUS_ON_NODE:-$(nproc)}
    MEM=$(free -g | awk '/^Mem:/ {print int($2 * 0.9)}')
    bin/gamesman solve "$GAME" "$VARIANT" --data-path="$HERE_DATA" -M "$MEM" || die "solve failed"
    ELAPSED=$(( $(date +%s) - START ))
    [ -z "$(find "$DIR" -name '*.tmp' -print -quit)" ] || die "$DIR has unfinished .tmp files"
    VALUE=$(start_value bin/gamesman "$HERE_DATA" "$GAME" "$VARIANT")
    [[ $VALUE =~ ^(win|lose|tie|draw)\ [0-9]+$ ]] || die "could not read the start value (got '$VALUE')"
    COMMIT=$(git rev-parse --short HEAD)
    git diff --quiet HEAD -- src || COMMIT="$COMMIT-dirty"
    echo "$NAME" > "$DIR/.board"
    echo "$COMMIT" > "$DIR/.solved_commit"
    game_tree . "$GAME" > "$DIR/.game_tree"
    echo "${SLURM_JOB_ID:-none}" > "$DIR/.solve_job"
    printf '%d:%02d:%02d\n' $((ELAPSED/3600)) $((ELAPSED%3600/60)) $((ELAPSED%60)) > "$DIR/.solve_time"
    echo "$VALUE" > "$DIR/.start_value"
    echo "Solved: $GAME $VARIANT ($NAME), start position = $VALUE"
    # Send the board to nyc's ~/staging. Only the data transfer node can reach
    # nyc. <variant>.done is sent last; publish only trusts a board whose files
    # match it.
    KEY=${NYC_COPY_KEY:-$HOME/.ssh/nyc_copy}
    DTN=${SAVIO_DTN:-dtn.brc.berkeley.edu}
    NYC=${NYC_COPY_TO:-gamescrafters@nyc.cs.berkeley.edu}
    if [ -r "$KEY" ]; then
        SIZE=$(folder_size "$DIR")
        echo "Sending to nyc: $SIZE"
        DONE=$HERE_DATA/$GAME/$VARIANT.done
        printf '%s|%s\n' "$SIZE" "$VALUE" > "$DONE"
        RSH="ssh -i $KEY -o BatchMode=yes -o StrictHostKeyChecking=accept-new"
        if ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new "$DTN" \
            "rsync -aR --partial --delete --exclude analysis -e '$RSH' '$HERE_DATA/./$GAME/$VARIANT/' '$NYC:./' &&
             rsync -aR -e '$RSH' '$HERE_DATA/./$GAME/$VARIANT.done' '$NYC:./'"; then
            echo "Sent to nyc. Put it live with: solve.sh publish $GAME"
        else
            echo "WARNING: could not send to nyc; publish will pull it from Savio instead"
        fi
        rm -f "$DONE"
    else
        echo "No $KEY, so not sent to nyc; publish will pull it from Savio"
    fi
    exit 0
fi

# ---- build: build GamesmanOne in --repo (inside a Savio job) ----
#   solve.sh build - --repo <folder>
if [ "$CMD" = build ]; then
    [ -n "$REPO" ] || die "usage: solve.sh build - --repo <folder>"
    cd "$REPO"
    type module >/dev/null 2>&1 || source /etc/profile.d/lmod.sh 2>/dev/null || true
    module purge 2>/dev/null || true
    module load gcc/13.2.0 2>/dev/null || true
    export PATH=$HOME/.local/bin:$PATH
    if ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; then
        echo "Installing cmake and ninja (first time)"
        python3 -m pip install --user -q cmake ninja || die "could not install cmake and ninja"
    fi
    echo "Building GamesmanOne $(git rev-parse --short HEAD) on $(hostname)"
    rm -f .built_commit
    cmake --preset release && cmake --build --preset release-build -j "${SLURM_CPUS_ON_NODE:-8}" \
        || die "build failed"
    [ -x bin/gamesman ] || die "build finished but bin/gamesman is missing"
    git rev-parse HEAD > .built_commit
    echo "Built bin/gamesman"
    exit 0
fi

# ---- Settings (nyc) ----
# Team defaults; override in the environment or in ~/.gamesman_solve.conf.
CONF=${GAMESMAN_SOLVE_CONF:-$HOME/.gamesman_solve.conf}
# shellcheck source=/dev/null
[ -f "$CONF" ] && source "$CONF"
: "${SAVIO_HOST:=hpc.brc.berkeley.edu}"
: "${SAVIO_ACCOUNT:=fc_gamecrafters}"
: "${SAVIO_PARTITION:=savio3_htc}"
: "${NYC_GAMESMAN:=$HOME/GamesmanOne}"
: "${MAIL:=}"
PARTITION=${PARTITION:-$SAVIO_PARTITION}
[ -x "$NYC_GAMESMAN/bin/gamesman" ] || die "no $NYC_GAMESMAN/bin/gamesman; is this nyc? (set NYC_GAMESMAN)"
NYC_DATA=$NYC_GAMESMAN/data
STATE=$HOME/.gamesman_solve
mkdir -p "$STATE"
# Where Savio's jobs send finished boards (the copy-only key's folder).
ARRIVED=${NYC_ARRIVED:-$HOME/staging}/$GAME

# One ssh connection to Savio per command, so you log in only once.
SSH=${GAMESMAN_SSH:-ssh}
SSH_OPTS=(-o "ControlPath=$STATE/cm-%r@%h-%p" -o ServerAliveInterval=30)
# Asks for the Savio username (only when Savio is needed), then logs in.
savio_login() {
    if [ -z "${SAVIO_USER:-}" ]; then
        read -rp "Savio username: " SAVIO_USER
        [ -n "$SAVIO_USER" ] || die "need a Savio username"
    fi
    SAVIO=$SAVIO_USER@$SAVIO_HOST
    : "${SAVIO_GAMESMAN:=/global/scratch/users/$SAVIO_USER/GamesmanOne}"
    : "${SAVIO_DATA:=$SAVIO_GAMESMAN/data}"
    "$SSH" "${SSH_OPTS[@]}" -O check "$SAVIO" 2>/dev/null && return
    echo "Logging in to $SAVIO (PIN + authenticator code)"
    "$SSH" "${SSH_OPTS[@]}" -o ControlMaster=yes -o ControlPersist=yes -fN "$SAVIO" \
        || die "could not log in to $SAVIO"
    trap '"$SSH" "${SSH_OPTS[@]}" -O exit "$SAVIO" 2>/dev/null || true' EXIT
}
# Runs the bash script on stdin on Savio, with the helpers defined.
on_savio() {
    { echo "$HELPERS"; cat; } | "$SSH" "${SSH_OPTS[@]}" "$SAVIO" "bash -s -- $(printf '%q ' "$@")" 2> >(grep -v lmod >&2)
}

# Board name or number -> variant number.
variant_of() {
    if [[ $1 =~ ^[0-9]+$ ]]; then echo "$1"; return; fi
    local n
    n=$(board_names "$NYC_GAMESMAN" "$GAME" | grep -nx -- "$1" | head -1 | cut -d: -f1)
    [ -n "$n" ] || die "$GAME has no board named '$1' on nyc (add it to the size list, pull and rebuild on both sides)"
    echo $((n - 1))
}

case $CMD in

# ---- submit ----
submit)
    [ ${#BOARDS[@]} -ge 1 ] || usage
    VARIANTS=(); for b in "${BOARDS[@]}"; do VARIANTS+=("$(variant_of "$b")"); done
    COMMIT=$(git -C "$NYC_GAMESMAN" rev-parse HEAD)
    REPO_URL=$(git -C "$NYC_GAMESMAN" remote get-url origin)
    git -C "$NYC_GAMESMAN" diff --quiet HEAD -- "src/games/$GAME" \
        || echo "WARNING: nyc has uncommitted changes to src/games/$GAME; Savio will build the committed code"
    # nyc's account is shared, so ask each time who gets the email.
    [ -n "$MAIL" ] || read -rp "Your email, for when the solves end (Enter to skip): " MAIL
    savio_login
    # The jobs run this script, so Savio gets a copy.
    "$SSH" "${SSH_OPTS[@]}" "$SAVIO" 'mkdir -p ~/.gamesman_solve && cat > ~/.gamesman_solve/solve.sh' < "$0" \
        || die "could not copy solve.sh to Savio"
    on_savio "$SAVIO_GAMESMAN" "$SAVIO_DATA" "$GAME" "$SAVIO_ACCOUNT" "$PARTITION" \
             "$TIME" "$MAIL" "$FORCE" "$COMMIT" "$REPO_URL" "${VARIANTS[@]}" <<'EOF'
set -u
GM=$1 DATA=$2 GAME=$3 ACCOUNT=$4 PARTITION=$5 TIME=$6 MAIL=$7 FORCE=$8 COMMIT=$9 REPO=${10}; shift 10
ME=${USER:-$(id -un)}
SCRIPT=$HOME/.gamesman_solve/solve.sh
fail() { echo "Savio: $*" >&2; exit 1; }

# 1. Make the Savio folder match nyc's commit, and build it if needed.
if [ ! -e "$GM" ]; then
    echo "Setting up $GM (first time)"
    git clone -q "$REPO" "$GM" || fail "could not clone $REPO"
fi
[ -d "$GM/.git" ] || fail "$GM is not a git checkout; move it aside (mv $GM ${GM}_old) and rerun"
cd "$GM"
EDITS=$(git status --porcelain --untracked-files=all -- src scripts CMakeLists.txt CMakePresets.json cmake 2>/dev/null)
if [ -n "$EDITS" ]; then
    echo "$EDITS" | head -5 >&2
    fail "$GM has changes that are not in git (above). Commit them, or move the folder aside (mv $GM ${GM}_old), then rerun"
fi
mkdir -p logs
DEPEND=()
if [ "$(git rev-parse HEAD)" != "$COMMIT" ] || [ "$(cat .built_commit 2>/dev/null)" != "$COMMIT" ] || [ ! -x bin/gamesman ]; then
    BUSY=$(squeue -h -u "$ME" -o %j | grep -c -e '^solve_' -e '^build_gamesman')
    [ "$BUSY" = 0 ] || fail "nyc's code changed, but $BUSY of your jobs still use the current build; rerun after they finish (solve.sh status)"
    git fetch -q origin || fail "git fetch failed"
    git checkout -q --detach "$COMMIT" || fail "commit ${COMMIT:0:7} is not on GitHub; push it first"
    BID=$(sbatch --parsable --job-name=build_gamesman --account="$ACCOUNT" --partition="$PARTITION" \
        --nodes=1 --cpus-per-task=8 --time=00:30:00 --output="logs/build_gamesman_%j.log" \
        --wrap="bash $SCRIPT build - --repo $GM") || fail "could not submit the build job"
    echo "Savio is updating to nyc's code (${COMMIT:0:7}): build job $BID, log $GM/logs/build_gamesman_$BID.log"
    DEPEND=(--dependency=afterok:"$BID" --kill-on-invalid-dep=yes)
fi

# 2. One solve job per board, after the build if there is one.
for V in "$@"; do
    NAME=$(board_name . "$GAME" "$V")
    JOB=solve_${GAME}_$V
    RUNNING=$(squeue -h -u "$ME" -n "$JOB" -o %i | head -1)
    if [ -n "$RUNNING" ]; then
        echo "$V ($NAME): already queued or running as job $RUNNING, skipped"; continue
    fi
    if [ -s "$DATA/$GAME/$V/.start_value" ] && [ "$FORCE" != 1 ]; then
        echo "$V ($NAME): already solved ($(cat "$DATA/$GAME/$V/.start_value")), skipped; --force to re-solve"; continue
    fi
    MAILOPTS=(); [ -n "$MAIL" ] && MAILOPTS=(--mail-type=END,FAIL --mail-user="$MAIL")
    ID=$(sbatch --parsable --job-name="$JOB" --account="$ACCOUNT" --partition="$PARTITION" \
        --nodes=1 --exclusive --time="$TIME" --output="logs/${JOB}_%j.log" "${MAILOPTS[@]}" "${DEPEND[@]}" \
        --wrap="module purge; module load gcc/13.2.0; bash $SCRIPT here $GAME $V --data $DATA --repo $GM") \
        || { echo "$V ($NAME): sbatch failed" >&2; continue; }
    echo "$V ($NAME): submitted as job $ID"
done
EOF
    echo "Check with: solve.sh status $GAME    Publish with: solve.sh publish $GAME all"
    ;;

# ---- status ----
status)
    savio_login
    # Savio prints one line per board: variant, job state, time, value, job id.
    SAVIO_LINES=$(on_savio "$SAVIO_GAMESMAN" "$SAVIO_DATA" "$GAME" <<'EOF'
GM=$1 DATA=$2 GAME=$3
cd "$GM" || exit 1
declare -A STATE TIME ID
# Latest job per board in the last 30 days, then anything queued now.
while IFS='|' read -r id name state elapsed; do
    v=${name#solve_${GAME}_}
    STATE[$v]=${state%% *}; TIME[$v]=$elapsed; ID[$v]=$id
done < <(sacct -u "${USER:-$(id -un)}" -S now-30days -X -n -P -o JobID,JobName,State,Elapsed 2>/dev/null \
         | grep "|solve_${GAME}_[0-9]*|")
while read -r id name state; do
    v=${name#solve_${GAME}_}; STATE[$v]=$state; ID[$v]=$id; TIME[$v]=-
done < <(squeue -h -u "${USER:-$(id -un)}" -o '%i %j %T' | grep " solve_${GAME}_[0-9]* ")
# The last build job, if it did not succeed.
B=$(sacct -u "${USER:-$(id -un)}" -S now-30days -X -n -P -o JobID,JobName,State 2>/dev/null | grep '|build_gamesman|' | tail -1)
if [ -n "$B" ] && [[ $B != *COMPLETED* ]]; then
    BID=$(cut -d'|' -f1 <<< "$B"); BSTATE=$(cut -d'|' -f3 <<< "$B")
    echo "build ${BSTATE%% *} - $BID -"
    case $BSTATE in FAILED*|TIMEOUT*|OUT_OF_MEMORY*|CANCELLED*)
        tail -n 3 "logs/build_gamesman_$BID.log" 2>/dev/null | sed 's/^/      | /' ;; esac
fi
VS=$( { printf '%s\n' "${!STATE[@]}"; ls "$DATA/$GAME" 2>/dev/null | grep -x '[0-9]*'; } | sort -nu)
for v in $VS; do
    val=$(cat "$DATA/$GAME/$v/.start_value" 2>/dev/null | tr ' ' :)
    echo "$v ${STATE[$v]:--} ${TIME[$v]:--} ${val:--} ${ID[$v]:--}"
    case ${STATE[$v]:-} in FAILED|TIMEOUT|OUT_OF_MEMORY|CANCELLED|NODE_FAIL)
        tail -n 2 "logs/solve_${GAME}_${v}_${ID[$v]}.log" 2>/dev/null | sed 's/^/      | /' ;;
    esac
done
EOF
    )
    printf '%-4s %-10s %-12s %-10s %-10s %s\n' ID BOARD SAVIO_JOB TIME SOLVED LIVE_ON_NYC
    while IFS= read -r line; do
        if [[ $line == "      |"* ]]; then echo "$line"; continue; fi
        read -r v state elapsed val _ <<< "$line"
        if [ "$v" = build ]; then
            case $state in
                PENDING|RUNNING) printf '%-4s %-10s %-12s (job %s; solves start after it)\n' - build "$state" "$val" ;;
                *) printf '%-4s %-10s %-12s (job %s; its solves were cancelled; fix and submit again)\n' - build "$state" "$val" ;;
            esac
            continue
        fi
        live=$(cat "$NYC_DATA/$GAME/$v/.start_value" 2>/dev/null || true)
        [ -z "$live" ] && [ -e "$ARRIVED/$v.done" ] && live="arrived; run publish"
        printf '%-4s %-10s %-12s %-10s %-10s %s\n' "$v" "$(board_name "$NYC_GAMESMAN" "$GAME" "$v")" \
            "$state" "$elapsed" "${val/:/ }" "${live:--}"
    done <<< "$SAVIO_LINES"
    ;;

# ---- publish ----
publish)
    LOCK=$STATE/publish.lock
    mkdir "$LOCK" 2>/dev/null || die "another publish is running (if not, remove $LOCK)"
    trap 'rmdir "$LOCK"' EXIT
    LOGGED_IN=0
    login_once() {
        [ $LOGGED_IN = 1 ] && return
        savio_login
        trap 'rmdir "$LOCK"; "$SSH" "${SSH_OPTS[@]}" -O exit "$SAVIO" 2>/dev/null || true' EXIT
        LOGGED_IN=1
    }

    if [ ${#BOARDS[@]} = 0 ]; then
        mapfile -t VARIANTS < <(ls "$ARRIVED" 2>/dev/null | sed -n 's/^\([0-9]*\)\.done$/\1/p' | sort -n)
        [ ${#VARIANTS[@]} -gt 0 ] || die "no $GAME boards have arrived from Savio (see: solve.sh status $GAME)"
    elif [ "${BOARDS[*]}" = all ]; then
        login_once
        mapfile -t VARIANTS < <(echo 'ls "$1" 2>/dev/null | grep -x "[0-9]*" | while read -r v; do
                [ -s "$1/$v/.start_value" ] && echo "$v"; done | sort -n' \
            | on_savio "$SAVIO_DATA/$GAME")
        [ ${#VARIANTS[@]} -gt 0 ] || die "no solved $GAME boards on Savio"
    else
        VARIANTS=(); for b in "${BOARDS[@]}"; do VARIANTS+=("$(variant_of "$b")"); done
    fi
    NYC_TREE=$(game_tree "$NYC_GAMESMAN" "$GAME")
    LIVE=(); SKIPPED=(); FAILED=()

    # Publishes variant $1. Returns 0 if live, 2 if already live, 1 if not.
    publish_one() {
        local V=$1 NAME INFO
        NAME=$(board_name "$NYC_GAMESMAN" "$GAME" "$V")
        local DIR= LIVE_DIR=$NYC_DATA/$GAME/$V
        local STAGE=$NYC_DATA/.staging/$GAME/$V
        echo "== $V ($NAME)"

        # Use the copy Savio sent if it is complete; otherwise ask Savio.
        local SENT=$ARRIVED/$V FROM_SAVIO=1
        if [ -s "$ARRIVED/$V.done" ] && [ -d "$SENT" ] &&
           [ "$(folder_size "$SENT")" = "$(cut -d'|' -f1 "$ARRIVED/$V.done")" ]; then
            FROM_SAVIO=0
            INFO="value=$(cat "$SENT/.start_value" 2>/dev/null)
job=$(cat "$SENT/.solve_job" 2>/dev/null || echo none)
commit=$(cat "$SENT/.solved_commit" 2>/dev/null)
jobstate=
name=$(cat "$SENT/.board" 2>/dev/null)
tree=$(cat "$SENT/.game_tree" 2>/dev/null)
size=$(cut -d'|' -f1 "$ARRIVED/$V.done")
bytes=$(du -sb --exclude=analysis "$SENT" | cut -f1)"
            echo "   using the copy Savio sent to nyc"
        else
            [ -e "$ARRIVED/$V.done" ] && echo "   the copy Savio sent is incomplete; pulling from Savio instead"
            login_once
            DIR=$SAVIO_DATA/$GAME/$V
        INFO=$(on_savio "$SAVIO_GAMESMAN" "$DIR" "$GAME" "$V" <<'EOF'
GM=$1 DIR=$2 GAME=$3 V=$4
[ -s "$DIR/.start_value" ] || { echo "value="; exit 0; }
JOB=$(cat "$DIR/.solve_job" 2>/dev/null || echo none)
STATE=
[ "$JOB" != none ] && STATE=$(sacct -j "$JOB" -X -n -P -o JobName,State 2>/dev/null | head -1)
echo "value=$(cat "$DIR/.start_value")"
echo "job=$JOB"
echo "commit=$(cat "$DIR/.solved_commit" 2>/dev/null)"
echo "jobstate=${STATE%% *}"
echo "name=$(board_name "$GM" "$GAME" "$V")"
echo "tree=$(cat "$DIR/.game_tree" 2>/dev/null || game_tree "$GM" "$GAME")"
echo "size=$(folder_size "$DIR")"
echo "bytes=$(du -sb --exclude=analysis "$DIR" | cut -f1)"
EOF
        ) || { echo "   could not read $DIR on Savio"; return 1; }
        fi
        local value job jobstate name tree size bytes commit
        value=$(sed -n 's/^value=//p' <<< "$INFO"); job=$(sed -n 's/^job=//p' <<< "$INFO")
        jobstate=$(sed -n 's/^jobstate=//p' <<< "$INFO"); name=$(sed -n 's/^name=//p' <<< "$INFO")
        tree=$(sed -n 's/^tree=//p' <<< "$INFO"); size=$(sed -n 's/^size=//p' <<< "$INFO")
        bytes=$(sed -n 's/^bytes=//p' <<< "$INFO"); commit=$(sed -n 's/^commit=//p' <<< "$INFO")

        # 1. The solve finished and passed its checks.
        [ -n "$value" ] || { echo "   not solved on Savio yet (or the solve failed); see: solve.sh status $GAME"; return 1; }
        # A per-board job must also have ended well (bt_all jobs solve many
        # boards, so their state is not checked).
        if [[ ${jobstate%%|*} == solve_* && ! ${jobstate#*|} =~ ^(COMPLETED|RUNNING|COMPLETING) ]]; then
            echo "   Savio job $job ended ${jobstate#*|}"; return 1
        fi
        # 2. Same board on both sides.
        [ "$name" = "$NAME" ] || { echo "   variant $V is '$name' on Savio but '$NAME' on nyc; pull and rebuild both"; return 1; }
        # 3. Same game code on both sides.
        [ "$tree" = "$NYC_TREE" ] || { echo "   game code differs: solved with $tree, nyc has $NYC_TREE; pull and rebuild nyc (or re-solve)"; return 1; }
        [[ $tree == *-dirty ]] && echo "   WARNING: solved from uncommitted game code ($tree)"
        # 4. Not live already, unless --force.
        if [ -s "$LIVE_DIR/.start_value" ]; then
            # Same solve: same job, or, for boards published before job ids
            # were kept, same commit and start value.
            if { [ "$job" != none ] && [ "$(cat "$LIVE_DIR/.solve_job" 2>/dev/null)" = "$job" ]; } ||
               { [ ! -e "$LIVE_DIR/.solve_job" ] && [ -n "$commit" ] &&
                 [ "$(cat "$LIVE_DIR/.solved_commit" 2>/dev/null)" = "$commit" ] &&
                 [ "$(cat "$LIVE_DIR/.start_value")" = "$value" ]; }; then
                echo "   already live ($(cat "$LIVE_DIR/.start_value")), skipped"; return 2
            fi
            [ $FORCE = 1 ] || { echo "   a different solve is live ($(cat "$LIVE_DIR/.start_value")); --force to replace it"; return 1; }
        fi
        # 5. Room on nyc's disk for the board, plus 10%.
        mkdir -p "$STAGE" || { echo "   cannot create $STAGE"; return 1; }
        local free; free=$(df -PB1 "$NYC_DATA" | awk 'NR==2 {print $4}')
        # (A copy Savio sent is already on this disk.)
        [ $FROM_SAVIO = 0 ] || [ "$free" -gt $((bytes + bytes / 10)) ] \
            || { echo "   not enough disk on nyc: need $bytes bytes, $free free"; return 1; }

        # Move the sent copy, or pull from Savio (resumes if interrupted),
        # into staging, then check it.
        if [ $FROM_SAVIO = 0 ]; then
            rm -rf "$STAGE" && mv "$SENT" "$STAGE" || { echo "   could not move $SENT to $STAGE"; return 1; }
            rm -f "$ARRIVED/$V.done"
        else
            echo "   pulling $size from Savio"
            rsync -a --partial --delete --exclude analysis -e "$SSH ${SSH_OPTS[*]}" \
                "$SAVIO:$DIR/" "$STAGE/" || { echo "   copy failed; rerun publish to resume"; return 1; }
        fi
        local here; here=$(folder_size "$STAGE")
        [ "$here" = "$size" ] || { echo "   copy mismatch: Savio $size, nyc $here; rerun publish"; return 1; }

        # Go live: rename into place (instant, same disk).
        local BAK=
        if [ -e "$LIVE_DIR" ]; then
            BAK=$LIVE_DIR.bak.$(date +%Y%m%d-%H%M%S)
            mv "$LIVE_DIR" "$BAK" || { echo "   could not move the old copy aside"; return 1; }
        fi
        mkdir -p "$NYC_DATA/$GAME" && mv "$STAGE" "$LIVE_DIR" \
            || { echo "   could not move $STAGE into place"; [ -n "$BAK" ] && mv "$BAK" "$LIVE_DIR"; return 1; }

        # nyc must read the same start value as Savio; otherwise undo.
        local got
        got=$(cd "$NYC_GAMESMAN" && start_value bin/gamesman data "$GAME" "$V" 2>/dev/null || true)
        if [ "$got" != "$value" ]; then
            mv "$LIVE_DIR" "$STAGE"
            [ -n "$BAK" ] && mv "$BAK" "$LIVE_DIR"
            echo "   nyc reads '$got' but Savio solved '$value'; undone. Rebuild nyc's bin/gamesman, then rerun"
            return 1
        fi
        echo "   live: $value${BAK:+ (old copy kept as $BAK)}"
    }

    for V in "${VARIANTS[@]}"; do
        rc=0; publish_one "$V" || rc=$?
        case $rc in 0) LIVE+=("$V") ;; 2) SKIPPED+=("$V") ;; *) FAILED+=("$V") ;; esac
    done
    echo
    echo "Live now: ${LIVE[*]:-none}    Already live: ${SKIPPED[*]:-none}    Not published: ${FAILED[*]:-none}"
    [ ${#FAILED[@]} = 0 ]
    ;;

*) usage ;;
esac
