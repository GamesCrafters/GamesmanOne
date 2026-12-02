#!/bin/bash
# bt_all.sbatch: solves every Breakthrough board in BOARDS, in story order, in
# ONE Savio job, then prints a results table. Each board goes through
# "scripts/solve.sh here", so it is solved and checked exactly like a board
# sent with "solve.sh submit". Boards already solved are skipped, so if the job runs
# out of time, just submit it again.
#
# Usage (Savio login node, from the GamesmanOne folder, after building):
#   mkdir -p logs && sbatch src/games/breakthrough/bt_all.sbatch
#   sbatch --export=ALL,BOARDS="6 7 8" src/games/breakthrough/bt_all.sbatch   # only some
#
# Then, on nyc, put every solved board live:
#   scripts/solve.sh publish breakthrough all
#
#SBATCH --job-name=bt_all
#SBATCH --account=fc_gamecrafters
#SBATCH --partition=savio3_htc
#SBATCH --nodes=1
#SBATCH --exclusive
#SBATCH --time=08:00:00
#SBATCH --output=logs/bt_all_%j.out

# Board ids from kBoards in breakthrough.c, in presentation order:
#   6-13  1 pawn row, 2 columns    14-20  1 pawn row, 3 columns
#   21-26 2 pawn rows, 2 columns   27-30  2 pawn rows, 3 columns
#   31-36 3 pawn rows              37-38  4 pawn rows
BOARDS=${BOARDS:-$(seq 6 38)}

cd "${SLURM_SUBMIT_DIR:-.}" || exit 1
module purge 2>/dev/null; module load gcc/13.2.0 2>/dev/null
# Solved boards go to DATA (default: data/ in this folder, which is where
# solve.sh publish looks unless SAVIO_DATA says otherwise).
DATA=${DATA:-$PWD/data}

FAILED=()
for id in $BOARDS; do
    if [ -s "$DATA/breakthrough/$id/.start_value" ]; then
        echo "== $id: already solved ($(cat "$DATA/breakthrough/$id/.start_value")), skipping"
        continue
    fi
    echo "== $id: $(date '+%H:%M:%S')"
    scripts/solve.sh here breakthrough "$id" --data "$DATA" || FAILED+=("$id")
done

# Results table (also saved to logs/bt_results.tsv).
TABLE=logs/bt_results.tsv
printf 'id\tvalue\tremoteness\ttime\tdisk\n' > "$TABLE"
for id in $BOARDS; do
    d="$DATA/breakthrough/$id"
    read -r v r < "$d/.start_value" 2>/dev/null || { v=FAILED; r=-; }
    printf '%s\t%s\t%s\t%s\t%s\n' "$id" "$v" "$r" \
        "$(cat "$d/.solve_time" 2>/dev/null || echo -)" \
        "$(du -sh --exclude=analysis "$d" 2>/dev/null | cut -f1)" >> "$TABLE"
done
column -t "$TABLE" 2>/dev/null || cat "$TABLE"

if [ ${#FAILED[@]} -gt 0 ]; then
    echo "FAILED boards: ${FAILED[*]} (see this job's log)"
    exit 1
fi
echo "All boards solved."
