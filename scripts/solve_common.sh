# solve_common.sh: small helpers used by both solve.sh (on Savio) and
# publish.sh (on nyc). It only defines functions.

# board_names REPO GAME [COMMIT]
# Prints the game's board names, one per line, in board-number order, as of
# COMMIT (default: the current commit). Prints nothing if the game has none.
board_names() {
    local hit
    hit=$(git -C "$1" grep -l 'SizeChoices\[\] *= *{' "${3:-HEAD}" -- "src/games/$2/" 2>/dev/null | head -1)
    [ -n "$hit" ] || return 0
    git -C "$1" show "$hit" \
        | awk '/SizeChoices\[\] *= *\{/ {on=1; next} on && /\};/ {exit} on' \
        | grep -o '"[^"]*"' | tr -d '"'
}

# board_name REPO GAME NUMBER [COMMIT]
# Prints the name of board NUMBER (e.g. 40 -> 4x7_p2), or "?" if unknown.
board_name() {
    local n
    n=$(board_names "$1" "$2" "${4:-HEAD}" | sed -n "$(($3 + 1))p")
    echo "${n:-?}"
}

# game_code REPO GAME [COMMIT]
# Prints an ID for the game's code (git's hash of its folder). Two copies with
# the same ID have the same game code. For the current commit, "-dirty" is
# added if the game's files have changes that are not committed.
game_code() {
    local rev=${3:-HEAD} code
    code=$(git -C "$1" rev-parse "$rev:src/games/$2" 2>/dev/null || echo unknown)
    if [ "$rev" = HEAD ] && ! git -C "$1" diff --quiet HEAD -- "src/games/$2" 2>/dev/null; then
        code=$code-dirty
    fi
    echo "$code"
}

# start_value GAMESMAN DATA_FOLDER GAME NUMBER
# Prints who wins from the start, e.g. "win 9", reading the database the same
# way the website does.
start_value() {
    local pos q
    pos=$("$1" getstart "$3" "$4" | grep -o '"position": "[^"]*"' | head -1 | cut -d'"' -f4)
    q=$("$1" query --data-path="$2" -- "$3" "$4" "$pos")
    echo "$(echo "$q" | grep -o '"positionValue": "[a-z]*"' | head -1 | cut -d'"' -f4)" \
         "$(echo "$q" | grep -o '"remoteness": [0-9]*' | head -1 | awk '{print $2}')"
}

# folder_size FOLDER
# Prints "<n> files, <n> bytes" for a board's folder (analysis/ not counted).
# Used to check that a copy arrived whole.
folder_size() {
    find "$1" -type f ! -path '*/analysis/*' -exec wc -c {} + \
        | awk '$2 != "total" {n++; s+=$1} END {printf "%d files, %d bytes\n", n, s}'
}
