# solve_common.sh: helpers shared by solve.sh (Savio) and publish.sh (nyc).
# Source it; it only defines functions.

# Board names of game $2 at commit $3 (default HEAD) in GamesmanOne repo $1,
# one per variant, in variant order. Empty if the game has no size list.
board_names() {
    local hit
    hit=$(git -C "$1" grep -l 'SizeChoices\[\] *= *{' "${3:-HEAD}" -- "src/games/$2/" 2>/dev/null | head -1)
    [ -n "$hit" ] || return 0
    git -C "$1" show "$hit" \
        | awk '/SizeChoices\[\] *= *\{/ {on=1; next} on && /\};/ {exit} on' \
        | grep -o '"[^"]*"' | tr -d '"'
}

# Name of variant $3 of game $2 at commit $4 (default HEAD) in repo $1, or "?".
board_name() {
    local n
    n=$(board_names "$1" "$2" "${4:-HEAD}" | sed -n "$(($3 + 1))p")
    echo "${n:-?}"
}

# Fingerprint of game $2's code at commit $3 (default HEAD) in repo $1.
# Same fingerprint, same game. At HEAD, "-dirty" is added if the game's files
# have uncommitted changes.
game_code() {
    local rev=${3:-HEAD} code
    code=$(git -C "$1" rev-parse "$rev:src/games/$2" 2>/dev/null || echo unknown)
    if [ "$rev" = HEAD ] && ! git -C "$1" diff --quiet HEAD -- "src/games/$2" 2>/dev/null; then
        code=$code-dirty
    fi
    echo "$code"
}

# Start position value, e.g. "win 9", read the way the website reads it:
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
