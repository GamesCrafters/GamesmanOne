#!/bin/bash
# solve.sh: solve one game variant on Savio and publish it to nyc, in one line.
#
#   scripts/solve.sh <game> <variant> [options]
#   e.g. scripts/solve.sh breakthrough 34
#
# Solve on a Savio login node (or inside a job with --local), from the
# GamesmanOne folder, after building bin/gamesman.
# Upload from a computer that can reach nyc (Savio cannot; your Mac on the
# VPN can): --fetch --upload-only pulls the solved board from Savio first.
#
# Steps:
#   1. Solve on a compute node (waits for the job to finish).
#   2. Check the solve finished, and save the start position's value.
#   3. Copy data/<game>/<variant> to nyc (never overwrites without --force).
#   4. Check the copy: same file count and size on both sides.
#   5. Ask nyc's own bin/gamesman for the start value; it must match Savio's.
#
# Options:
#   --no-upload     only solve and check (steps 1-2)
#   --upload-only   skip the solve; publish a board that is already solved
#   --force         replace the board on nyc (the old copy is kept as .bak)
#   --local         solve on this machine instead of submitting a Savio job
#                   (used inside batch jobs such as breakthrough/bt_all.sbatch)
#   --fetch         first copy the solved board from Savio (SAVIO, SAVIO_DATA)
#                   into DATA here; use with --upload-only on your Mac
#   --time HH:MM:SS job time limit (default 02:00:00)
#
# Settings: ~/.gamesman_solve.conf (see scripts/solve.conf.example).

set -euo pipefail

usage() { sed -n '2,30p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
die() { echo "solve.sh: $*" >&2; exit 1; }

# ---- Arguments ----
[ $# -ge 2 ] || usage
GAME=$1; VARIANT=$2; shift 2
DO_SOLVE=1; DO_UPLOAD=1; FORCE=0; LOCAL=0; FETCH=0; TIME=02:00:00
while [ $# -gt 0 ]; do
    case $1 in
        --no-upload) DO_UPLOAD=0 ;;
        --upload-only) DO_SOLVE=0 ;;
        --force) FORCE=1 ;;
        --local) LOCAL=1 ;;
        --fetch) FETCH=1 ;;
        --time) TIME=$2; shift ;;
        *) usage ;;
    esac
    shift
done
[[ $VARIANT =~ ^[0-9]+$ ]] || die "variant must be a number, got '$VARIANT'"

# ---- Settings ----
CONF=${GAMESMAN_SOLVE_CONF:-$HOME/.gamesman_solve.conf}
[ -f "$CONF" ] || die "no settings file $CONF (copy scripts/solve.conf.example)"
# shellcheck source=/dev/null
source "$CONF"
: "${SAVIO_ACCOUNT:?set SAVIO_ACCOUNT in $CONF}"
: "${SAVIO_PARTITION:=savio3_htc}"
: "${DATA:?set DATA in $CONF}"
: "${NYC:?set NYC in $CONF}"
: "${NYC_GAMESMAN:=GamesmanOne}"   # GamesmanOne folder on nyc, from its home
: "${TRANSFER_HOST:=}"             # e.g. dtn.brc.berkeley.edu; empty = here
: "${SAVIO:=savio}"                # ssh name of Savio (for --fetch)
: "${SAVIO_DATA:=}"                # DATA folder on Savio (for --fetch)

[ -x bin/gamesman ] || die "run from the GamesmanOne folder after building bin/gamesman"
DIR="$DATA/$GAME/$VARIANT"
# Reuse one ssh connection per host for 10 minutes, so a password (Savio) is
# asked once even when uploading many boards in a row.
SSH_OPTS=(-o ConnectTimeout=10 -o ControlMaster=auto -o ControlPersist=10m
          -o "ControlPath=$HOME/.ssh/cm-%r@%h-%p")
mkdir -p logs
LOG="logs/${GAME}_${VARIANT}.log"

# Start position value as "win 9", read back from a database the same way
# the front end does. Usage: start_value <gamesman binary> <data folder>
start_value() {
    local bin=$1 data=$2 pos q
    pos=$("$bin" getstart "$GAME" "$VARIANT" | grep -o '"position": "[^"]*"' | head -1 | cut -d'"' -f4)
    q=$("$bin" query --data-path="$data" -- "$GAME" "$VARIANT" "$pos")
    echo "$(echo "$q" | grep -o '"positionValue": "[a-z]*"' | head -1 | cut -d'"' -f4)" \
         "$(echo "$q" | grep -o '"remoteness": [0-9]*' | head -1 | awk '{print $2}')"
}

# ---- 1. Solve ----
if [ $DO_SOLVE = 1 ]; then
    COMMIT=$(git rev-parse --short HEAD)
    git diff --quiet HEAD -- src || COMMIT="$COMMIT-dirty"
    WHERE=$SAVIO_PARTITION; [ $LOCAL = 1 ] && WHERE="this node"
    echo "Solving $GAME $VARIANT on $WHERE (commit $COMMIT), log: $LOG"
    START=$(date +%s)
    if [ $LOCAL = 1 ]; then
        # Already on a compute node: solve here, with all cores and ~90% of RAM.
        export OMP_NUM_THREADS=${SLURM_CPUS_ON_NODE:-$(nproc)}
        MEM=$(free -g | awk '/^Mem:/ {print int($2 * 0.9)}')
        bin/gamesman solve "$GAME" "$VARIANT" --data-path="$DATA" -M "$MEM" > "$LOG" 2>&1 \
            || die "solve failed; see $LOG"
    else
        # --wait: this script continues only once the job has ended.
        sbatch --wait --parsable --job-name="solve_${GAME}_${VARIANT}" \
            --account="$SAVIO_ACCOUNT" --partition="$SAVIO_PARTITION" \
            --nodes=1 --exclusive --time="$TIME" --output="$LOG" \
            --wrap="module purge; module load gcc/13.2.0
                    export OMP_NUM_THREADS=\$SLURM_CPUS_ON_NODE
                    MEM=\$(free -g | awk '/^Mem:/ {print int(\$2 * 0.9)}')
                    bin/gamesman solve $GAME $VARIANT --data-path=$DATA -M \$MEM" \
            > /dev/null || die "solve job failed; see $LOG"
    fi
    ELAPSED=$(( $(date +%s) - START ))
    echo "$COMMIT" > "$DIR/.solved_commit"
    printf '%d:%02d:%02d\n' $((ELAPSED/3600)) $((ELAPSED%3600/60)) $((ELAPSED%60)) > "$DIR/.solve_time"
fi

# ---- Fetch from Savio (when uploading from another computer) ----
if [ $FETCH = 1 ]; then
    [ -n "$SAVIO_DATA" ] || die "set SAVIO_DATA in $CONF to use --fetch"
    mkdir -p "$DATA/$GAME"
    echo "Fetching $GAME $VARIANT from $SAVIO"
    rsync -a --exclude analysis -e "ssh ${SSH_OPTS[*]}" \
        "$SAVIO:$SAVIO_DATA/$GAME/$VARIANT" "$DATA/$GAME/" \
        || die "could not fetch $SAVIO:$SAVIO_DATA/$GAME/$VARIANT"
fi

# ---- 2. Check the solve ----
[ -d "$DIR" ] || die "$DIR does not exist; solve it first"
[ -z "$(find "$DIR" -name '*.tmp' -print -quit)" ] || die "$DIR has unfinished .tmp files"
VALUE=$(start_value bin/gamesman "$DATA")
[[ $VALUE =~ ^(win|lose|tie|draw)\ [0-9]+$ ]] || die "could not read the start value from $DIR (got '$VALUE')"
echo "$VALUE" > "$DIR/.start_value"
echo "Solved: $GAME $VARIANT, start position = $VALUE"
[ $DO_UPLOAD = 1 ] || exit 0

# ---- 3. Copy to nyc ----
# Runs a bash script (given on stdin) on nyc, whatever nyc's login shell is.
on_nyc() { ssh "${SSH_OPTS[@]}" -o BatchMode=yes "$NYC" bash -s -- "$@"; }
REMOTE="$NYC_GAMESMAN/data/$GAME/$VARIANT"
echo true | on_nyc || die "cannot reach $NYC (Savio cannot; run the upload from your Mac on the VPN with --fetch)"
if echo 'test -e "$1"' | on_nyc "$REMOTE"; then
    [ $FORCE = 1 ] || die "$REMOTE already exists on nyc; rerun with --force to replace it"
    BAK="$REMOTE.bak.$(date +%Y%m%d-%H%M%S)"
    echo "Moving the old copy on nyc to $BAK"
    echo 'mv "$1" "$2"' | on_nyc "$REMOTE" "$BAK"
fi
echo 'mkdir -p "$1"' | on_nyc "$NYC_GAMESMAN/data/$GAME"
# No slash after $DIR: rsync creates data/<game>/<variant> on nyc.
RSYNC=(rsync -a --exclude analysis -e "ssh ${SSH_OPTS[*]}" "$DIR" "$NYC:$NYC_GAMESMAN/data/$GAME/")
echo "Copying $DIR to $NYC"
if [ -n "$TRANSFER_HOST" ]; then
    ssh -A -o BatchMode=yes "$TRANSFER_HOST" "$(printf '%q ' "${RSYNC[@]}")"
else
    "${RSYNC[@]}"
fi

# ---- 4. Check the copy ----
# Prints "<files> files, <bytes> bytes" for folder $1, skipping analysis/.
SIZE_SCRIPT='find "$1" -type f ! -path "*/analysis/*" -exec wc -c {} + |
    awk "\$2 != \"total\" {n++; s+=\$1} END {printf \"%d files, %d bytes\n\", n, s}"'
LOCAL=$(bash -c "$SIZE_SCRIPT" _ "$DIR")
THERE=$(echo "$SIZE_SCRIPT" | on_nyc "$REMOTE")
[ "$LOCAL" = "$THERE" ] || die "copy mismatch: Savio $LOCAL, nyc $THERE"
echo "Copy checked: $LOCAL"

# ---- 5. Check nyc reads it the same way ----
SOLVED=$(cat "$DIR/.solved_commit" 2>/dev/null || echo unknown)
NYC_COMMIT=$(echo 'git -C "$1" rev-parse --short HEAD' | on_nyc "$NYC_GAMESMAN")
[ "${SOLVED%-dirty}" = "$NYC_COMMIT" ] \
    || echo "WARNING: solved with commit $SOLVED, nyc is on $NYC_COMMIT; rebuild nyc if the game code differs."
NYC_VALUE=$( { declare -f start_value; echo 'cd "$1" && GAME=$2 VARIANT=$3 start_value bin/gamesman data'; } \
    | on_nyc "$NYC_GAMESMAN" "$GAME" "$VARIANT" 2>/dev/null || true)
if [ "$NYC_VALUE" = "$VALUE" ]; then
    echo "Live: nyc reads $GAME $VARIANT as $VALUE. Done."
else
    die "nyc reads '$NYC_VALUE' but Savio solved '$VALUE'; nyc's bin/gamesman probably needs a rebuild"
fi
