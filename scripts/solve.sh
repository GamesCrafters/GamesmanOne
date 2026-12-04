#!/bin/bash
# solve.sh: solve GamesmanOne boards on Savio; they go live on nyc by themselves.
# Run it on a Savio login node, from your GamesmanOne folder.
#
#   solve.sh submit <game> <board>...   start solve jobs and return
#   solve.sh status <game>              each board: queued, running, solved, and
#                                       its result on nyc
#   solve.sh resend <game> <board>      send a solved board to nyc again
#   solve.sh setup                      make your key for sending boards to nyc
#
#   e.g.  scripts/solve.sh submit breakthrough 4x7_p2
#
# <board> is a name from the game's size list (4x7_p2) or a variant number (40).
#
# Options for submit:
#   --branch B        solve the code on branch B (default: what is checked out)
#   --no-send         solve only; do not send the board to nyc
#   --force           solve again even if solved, and replace the live board
#   --time HH:MM:SS   time limit per job (default 02:00:00)
#   --partition P     Savio partition (default savio3_htc)
#
# Each job solves its board, checks it, and sends it to nyc, which puts it
# live if nyc runs the same game code. If it doesn't yet (your branch isn't
# merged), the board waits on nyc and goes live once your code is merged and
# nyc rebuilds. You get an email with the result: live, waiting, or failed
# and why.
#
# First time: run "solve.sh setup" and ask someone with access to nyc to add
# the line it prints. Settings are optional; see scripts/solve.conf.example.

set -euo pipefail

usage() { sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
die() { echo "solve.sh: $*" >&2; exit 1; }

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=solve_common.sh
source "$REPO/scripts/solve_common.sh"

# ---- Settings: change any of these in ~/.gamesman_solve.conf ----
CONF=${GAMESMAN_SOLVE_CONF:-$HOME/.gamesman_solve.conf}
# shellcheck source=/dev/null
[ -f "$CONF" ] && source "$CONF"
: "${SAVIO_ACCOUNT:=fc_gamecrafters}"
: "${SAVIO_PARTITION:=savio3_htc}"
: "${SAVIO_DATA:=$REPO/data}"                       # where boards are solved
: "${SAVIO_DTN:=dtn.brc.berkeley.edu}"              # the only Savio machine nyc lets in
: "${SAVIO_DTN_IP:=169.229.176.18}"
: "${NYC:=gamescrafters@nyc.cs.berkeley.edu}"
: "${NYC_STAGING:=/home/gamescrafters/staging}"     # where boards arrive on nyc
: "${NYC_KEY:=$HOME/.ssh/nyc_copy}"                 # made by "solve.sh setup"
: "${MAIL:=}"

# ---- Arguments ----
[ $# -ge 1 ] || usage
CMD=$1; shift
GAME=; BOARDS=(); BRANCH=; SEND=1; FORCE=0; TIME=02:00:00; PARTITION=$SAVIO_PARTITION
while [ $# -gt 0 ]; do
    case $1 in
        --branch) BRANCH=$2; shift ;;
        --no-send) SEND=0 ;;
        --force) FORCE=1 ;;
        --time) TIME=$2; shift ;;
        --partition) PARTITION=$2; shift ;;
        --data) SAVIO_DATA=$2; shift ;;
        --mail) MAIL=$2; shift ;;
        -h|--help) usage ;;
        -*) die "unknown option $1" ;;
        *) if [ -z "$GAME" ] && [ "$CMD" != setup ]; then GAME=$1; else BOARDS+=("$1"); fi ;;
    esac
    shift
done

# ---- Sending to nyc ----
# nyc only accepts connections from Savio's data transfer node, so every copy
# runs there, using your key (it can only copy files in and out of nyc's
# ~/staging).
RSH="ssh -i $NYC_KEY -o BatchMode=yes -o StrictHostKeyChecking=accept-new"
on_dtn() { ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new "$SAVIO_DTN" "$@"; }

# send_board NUMBER JOB
# Copies the board to nyc as <board>.<job>/, then sends <board>.<job>.done,
# which tells nyc the copy is finished.
send_board() {
    local dir=$SAVIO_DATA/$GAME/$1 tag=$1.$2
    local done=$SAVIO_DATA/$GAME/$tag.done empty=$SAVIO_DATA/.empty
    mkdir -p "$empty"
    echo "$(folder_size "$dir")|$(cat "$dir/.start_value")" > "$done"
    # rsync can only create one missing folder at a time, so make <game>/ first.
    local rc=0
    on_dtn "rsync -a --dirs -e '$RSH' '$empty/' '$NYC:$GAME/' &&
            rsync -a --partial --delete --exclude analysis -e '$RSH' '$dir/' '$NYC:$GAME/$tag/' &&
            rsync -a -e '$RSH' '$done' '$NYC:$GAME/'" || rc=1
    rm -f "$done"
    return $rc
}

# nyc_result BOARD.JOB
# Prints what nyc did with the board (e.g. "live: win 39"). Waits up to two
# minutes for it; prints nothing if nyc hasn't answered by then.
nyc_result() {
    local file=$SAVIO_DATA/$GAME/.results/$1.result
    mkdir -p "$(dirname "$file")"
    rm -f "$file"
    for _ in $(seq 12); do
        sleep 10
        if on_dtn "rsync -a -e '$RSH' '$NYC:$GAME/$1.result' '$file'" 2>/dev/null && [ -s "$file" ]; then
            cat "$file"; return 0
        fi
    done
}

# notify SUBJECT  (message on stdin)
# Emails the student, if they gave an email and Savio can send mail.
notify() {
    [ -n "$MAIL" ] || { cat > /dev/null; return 0; }
    if command -v mail > /dev/null; then
        mail -s "$1" "$MAIL" || true
    elif [ -x /usr/sbin/sendmail ]; then
        { echo "To: $MAIL"; echo "Subject: $1"; echo; cat; } | /usr/sbin/sendmail -t || true
    else
        cat > /dev/null
    fi
}
can_email() { command -v mail > /dev/null || [ -x /usr/sbin/sendmail ]; }

# variant_of BOARD: turns a board name (4x7_p2) into its number (40).
variant_of() {
    if [[ $1 =~ ^[0-9]+$ ]]; then echo "$1"; return; fi
    local n
    n=$(board_names "$REPO" "$GAME" | grep -nx -- "$1" | head -1 | cut -d: -f1)
    [ -n "$n" ] || die "$GAME has no board named '$1' in this code"
    echo $((n - 1))
}

case $CMD in

# ---- here: what each Savio job runs ----
#   solve.sh here <game> <number> [--data D] [--no-send] [--force] [--mail M]
# Solves one board, saves a few small files next to it (its name, commit,
# game code, job, time, who wins), sends it to nyc and emails the result.
# .start_value is written last, so it only exists for a finished solve.
here)
    [ ${#BOARDS[@]} = 1 ] && [[ ${BOARDS[0]} =~ ^[0-9]+$ ]] || die "usage: solve.sh here <game> <variant>"
    V=${BOARDS[0]}
    JOB=${SLURM_JOB_ID:-0}
    cd "$REPO"
    [ -x bin/gamesman ] || die "build bin/gamesman first"
    DIR=$SAVIO_DATA/$GAME/$V
    mkdir -p "$DIR"
    rm -f "$DIR/.start_value" "$DIR/.force"
    NAME=$(board_name . "$GAME" "$V")
    echo "Solving $GAME $V ($NAME), job $JOB, on $(hostname)"
    START=$(date +%s)
    # Use all cores and about 90% of the memory.
    export OMP_NUM_THREADS=${SLURM_CPUS_ON_NODE:-$(nproc)}
    MEM=$(free -g | awk '/^Mem:/ {print int($2 * 0.9)}')
    FLAGS=(); [ $FORCE = 1 ] && FLAGS=(-f)
    bin/gamesman solve "$GAME" "$V" --data-path="$SAVIO_DATA" -M "$MEM" "${FLAGS[@]}" || die "solve failed"
    ELAPSED=$(( $(date +%s) - START ))
    [ -z "$(find "$DIR" -name '*.tmp' -print -quit)" ] || die "$DIR has unfinished .tmp files"
    VALUE=$(start_value bin/gamesman "$SAVIO_DATA" "$GAME" "$V")
    [[ $VALUE =~ ^(win|lose|tie|draw)\ [0-9]+$ ]] || die "could not read the start value (got '$VALUE')"
    echo "$NAME" > "$DIR/.board"
    git rev-parse HEAD > "$DIR/.solved_commit"
    game_code . "$GAME" > "$DIR/.game_tree"
    echo "$JOB" > "$DIR/.solve_job"
    printf '%d:%02d:%02d\n' $((ELAPSED/3600)) $((ELAPSED%3600/60)) $((ELAPSED%60)) > "$DIR/.solve_time"
    [ $FORCE = 1 ] && touch "$DIR/.force"
    echo "$VALUE" > "$DIR/.start_value"
    echo "Solved: $GAME $V ($NAME), start position = $VALUE"

    SUBJECT="$GAME $NAME"
    if [ $SEND = 0 ]; then
        notify "$SUBJECT: solved ($VALUE), not sent" <<< "Solved in $(cat "$DIR/.solve_time"), job $JOB. Not sent to nyc (--no-send)."
    elif [ ! -r "$NYC_KEY" ]; then
        echo "No key at $NYC_KEY, so not sent to nyc (run solve.sh setup)"
        notify "$SUBJECT: solved ($VALUE), not sent" <<< "There is no key at $NYC_KEY to send it to nyc. Run 'solve.sh setup', then 'solve.sh resend $GAME $V'."
    elif ! send_board "$V" "$JOB"; then
        echo "Could not send to nyc"
        notify "$SUBJECT: solved ($VALUE), could not send" <<< "Sending to nyc failed. Try again with: solve.sh resend $GAME $V"
    else
        RESULT=$(nyc_result "$V.$JOB")
        echo "Sent to nyc. nyc: ${RESULT:-no result yet}"
        notify "$SUBJECT: ${RESULT:-sent to nyc}" <<< "Solved in $(cat "$DIR/.solve_time"), job $JOB: $VALUE.
nyc: ${RESULT:-no result yet; check later with 'solve.sh status $GAME'}"
    fi
    ;;

# ---- build: the Savio job that builds GamesmanOne before solving ----
build)
    cd "$REPO"
    type module > /dev/null 2>&1 || source /etc/profile.d/lmod.sh 2>/dev/null || true
    module purge 2>/dev/null || true
    module load gcc/13.2.0 2>/dev/null || true
    export PATH=$HOME/.local/bin:$PATH
    if ! command -v cmake > /dev/null || ! command -v ninja > /dev/null; then
        echo "Installing cmake and ninja (first time)"
        python3 -m pip install --user -q cmake ninja || die "could not install cmake and ninja"
    fi
    echo "Building GamesmanOne $(git rev-parse --short HEAD) on $(hostname)"
    rm -f .built_commit
    cmake --preset release && cmake --build --preset release-build -j "${SLURM_CPUS_ON_NODE:-8}" \
        || die "build failed"
    git rev-parse HEAD > .built_commit
    echo "Built bin/gamesman"
    ;;

# ---- submit ----
submit)
    [ -n "$GAME" ] && [ ${#BOARDS[@]} -ge 1 ] || usage
    command -v sbatch > /dev/null || die "run this on a Savio login node"
    cd "$REPO"
    ME=${USER:-$(id -un)}
    # Count this folder's jobs that are still waiting or running; switching or
    # rebuilding the code now would change it under them.
    BUSY=$(squeue -h -u "$ME" -o '%j|%Z' | awk -F'|' -v d="$REPO" '$2 == d && $1 ~ /^(solve_|build_gamesman)/' | wc -l)

    # 1. Switch to --branch, if given.
    if [ -n "$BRANCH" ]; then
        [ -z "$(git status --porcelain -- src scripts CMakeLists.txt CMakePresets.json cmake)" ] \
            || die "this folder has uncommitted changes; commit or stash them first"
        git fetch -q origin "$BRANCH" || die "no branch '$BRANCH' on GitHub (push it first)"
        if [ "$(git rev-parse HEAD)" != "$(git rev-parse FETCH_HEAD)" ]; then
            [ "$BUSY" = 0 ] || die "$BUSY jobs from this folder still use its current code; wait for them (solve.sh status $GAME)"
            git checkout -q --detach FETCH_HEAD
        fi
        echo "Solving $BRANCH ($(git rev-parse --short HEAD))"
    fi
    if [ $SEND = 1 ] && [[ $(game_code . "$GAME") == *-dirty ]]; then
        die "src/games/$GAME has uncommitted changes, so nyc could never match them; commit them, or use --no-send"
    fi
    [ $SEND = 0 ] || [ -r "$NYC_KEY" ] || echo "WARNING: no key at $NYC_KEY, so boards will not be sent to nyc; run: solve.sh setup"
    VARIANTS=(); for b in "${BOARDS[@]}"; do VARIANTS+=("$(variant_of "$b")"); done

    # 2. If this code isn't built yet, build it first (the solves wait for it).
    mkdir -p logs
    DEPEND=()
    if [ "$(cat .built_commit 2>/dev/null)" != "$(git rev-parse HEAD)" ] || [ ! -x bin/gamesman ]; then
        [ "$BUSY" = 0 ] || die "this code is not built, but $BUSY jobs from this folder use the current build; wait for them"
        BID=$(sbatch --parsable --job-name=build_gamesman --account="$SAVIO_ACCOUNT" --partition="$PARTITION" \
            --nodes=1 --cpus-per-task=8 --time=00:30:00 --chdir="$REPO" --output="logs/build_gamesman_%j.log" \
            --wrap="bash $REPO/scripts/solve.sh build") || die "could not submit the build job"
        echo "Building first: job $BID (log: logs/build_gamesman_$BID.log)"
        DEPEND=(--dependency=afterok:"$BID" --kill-on-invalid-dep=yes)
    fi

    # 3. Ask who gets the emails.
    if [ -z "$MAIL" ] && [ -t 0 ]; then
        read -rp "Your email, for each board's result (Enter to skip): " MAIL
    fi
    MAILOPTS=()
    if [ -n "$MAIL" ]; then
        # Slurm emails if a job crashes; otherwise the job emails the result.
        if can_email; then MAILOPTS=(--mail-type=FAIL); else MAILOPTS=(--mail-type=END,FAIL); fi
        MAILOPTS+=(--mail-user="$MAIL")
    fi
    HERE_OPTS="--data $SAVIO_DATA${MAIL:+ --mail $MAIL}"
    [ $SEND = 0 ] && HERE_OPTS+=" --no-send"
    [ $FORCE = 1 ] && HERE_OPTS+=" --force"

    # 4. Start one job per board.
    for V in "${VARIANTS[@]}"; do
        NAME=$(board_name . "$GAME" "$V")
        JOBNAME=solve_${GAME}_$V
        RUNNING=$(squeue -h -u "$ME" -n "$JOBNAME" -o %i | head -1)
        if [ -n "$RUNNING" ]; then
            echo "$V ($NAME): already queued or running as job $RUNNING, skipped"; continue
        fi
        if [ -s "$SAVIO_DATA/$GAME/$V/.start_value" ] && [ $FORCE = 0 ]; then
            echo "$V ($NAME): already solved ($(cat "$SAVIO_DATA/$GAME/$V/.start_value")); --force to solve again, or resend to send it again"
            continue
        fi
        ID=$(sbatch --parsable --job-name="$JOBNAME" --account="$SAVIO_ACCOUNT" --partition="$PARTITION" \
            --nodes=1 --exclusive --time="$TIME" --chdir="$REPO" --output="logs/${JOBNAME}_%j.log" \
            "${MAILOPTS[@]}" "${DEPEND[@]}" \
            --wrap="module purge; module load gcc/13.2.0; bash $REPO/scripts/solve.sh here $GAME $V $HERE_OPTS") \
            || { echo "$V ($NAME): sbatch failed" >&2; continue; }
        echo "$V ($NAME): submitted as job $ID"
    done
    echo "Check with: scripts/solve.sh status $GAME"
    ;;

# ---- status ----
status)
    [ -n "$GAME" ] || usage
    ME=${USER:-$(id -un)}
    declare -A STATE TIME ID
    # Each board's latest job (last 30 days), then any job waiting now.
    while IFS='|' read -r id name state elapsed; do
        v=${name#solve_${GAME}_}; STATE[$v]=${state%% *}; TIME[$v]=$elapsed; ID[$v]=$id
    done < <(sacct -u "$ME" -S now-30days -X -n -P -o JobID,JobName,State,Elapsed 2>/dev/null \
             | grep "|solve_${GAME}_[0-9]*|" || true)
    while read -r id name state; do
        v=${name#solve_${GAME}_}; STATE[$v]=$state; ID[$v]=$id; TIME[$v]=-
    done < <(squeue -h -u "$ME" -o '%i %j %T' 2>/dev/null | grep " solve_${GAME}_[0-9]* " || true)
    # Fetch nyc's results for this game (needs your key).
    RES=$SAVIO_DATA/$GAME/.results
    mkdir -p "$RES"
    if [ -r "$NYC_KEY" ]; then
        on_dtn "rsync -a --include='*.result' --exclude='*' -e '$RSH' '$NYC:$GAME/' '$RES/'" 2>/dev/null || true
    fi
    printf '%-4s %-10s %-11s %-10s %-10s %s\n' ID BOARD JOB TIME SOLVED NYC
    for v in $( { printf '%s\n' "${!STATE[@]}"; ls "$SAVIO_DATA/$GAME" 2>/dev/null | grep -x '[0-9]*'; } | sort -nu); do
        val=$(cat "$SAVIO_DATA/$GAME/$v/.start_value" 2>/dev/null || true)
        # Show nyc's result for the solve that is here now.
        res=$(cat "$RES/$v.$(cat "$SAVIO_DATA/$GAME/$v/.solve_job" 2>/dev/null).result" 2>/dev/null || true)
        printf '%-4s %-10s %-11s %-10s %-10s %s\n' "$v" "$(board_name . "$GAME" "$v")" \
            "${STATE[$v]:--}" "${TIME[$v]:--}" "${val:--}" "${res:--}"
        case ${STATE[$v]:-} in FAILED|TIMEOUT|OUT_OF_MEMORY|CANCELLED|NODE_FAIL)
            tail -n 2 "$REPO/logs/solve_${GAME}_${v}_${ID[$v]}.log" 2>/dev/null | sed 's/^/      | /' ;;
        esac
    done
    ;;

# ---- resend ----
resend)
    [ -n "$GAME" ] && [ ${#BOARDS[@]} = 1 ] || usage
    V=$(variant_of "${BOARDS[0]}")
    DIR=$SAVIO_DATA/$GAME/$V
    [ -s "$DIR/.start_value" ] || die "$GAME $V is not solved here"
    [ -r "$NYC_KEY" ] || die "no key at $NYC_KEY; run: solve.sh setup"
    JOB=$(cat "$DIR/.solve_job")
    echo "Sending $GAME $V ($(cat "$DIR/.board")) to nyc"
    send_board "$V" "$JOB" || die "could not send to nyc"
    echo "nyc: $(nyc_result "$V.$JOB")"
    ;;

# ---- setup ----
setup)
    if [ ! -f "$NYC_KEY" ]; then
        mkdir -p "$(dirname "$NYC_KEY")"
        ssh-keygen -q -t ed25519 -N "" -C "${USER:-me}@savio nyc-copy" -f "$NYC_KEY"
    fi
    echo "Ask someone with access to nyc to add this line to ~gamescrafters/.ssh/authorized_keys:"
    echo
    echo "from=\"$SAVIO_DTN_IP\",command=\"/usr/bin/rrsync $NYC_STAGING\",restrict $(cat "$NYC_KEY.pub")"
    echo
    echo "Then check it with: scripts/solve.sh setup   (it says 'Your key works.')"
    if on_dtn "rsync --list-only -e '$RSH' '$NYC:'" > /dev/null 2>&1; then
        echo "Your key works."
    fi
    ;;

*) usage ;;
esac
