#!/usr/bin/env python3
"""Apply LCOV-style exclusion markers to an LCOV tracefile.

llvm-cov ignores comment markers in source code, so this script reproduces the
behaviour of lcov's default exclusion markers on its output:

  LCOV_EXCL_LINE            exclude this line (lines and branches)
  LCOV_EXCL_START/STOP      exclude the enclosed lines (lines and branches)
  LCOV_EXCL_BR_LINE         exclude branches on this line only
  LCOV_EXCL_BR_START/STOP   exclude branches within the enclosed range

Usage: gamesman_lcov_exclusions.py <input.info> <output.info>
Source paths are taken from the SF: records of the tracefile.
"""

import re
import sys

MARKERS = [
    "LCOV_EXCL_LINE",
    "LCOV_EXCL_START",
    "LCOV_EXCL_STOP",
    "LCOV_EXCL_BR_LINE",
    "LCOV_EXCL_BR_START",
    "LCOV_EXCL_BR_STOP",
]


def excluded_lines(path):
    """Return (lines_excluded, branches_excluded) as sets of 1-based numbers."""
    lines_ex, br_ex = set(), set()
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            source = f.readlines()
    except OSError:
        return lines_ex, br_ex

    in_line_range = False
    in_br_range = False
    for lineno, text in enumerate(source, start=1):
        # Check the longer marker names first so LCOV_EXCL_START does not
        # match inside LCOV_EXCL_BR_START and vice versa.
        found = None
        for marker in MARKERS:
            if marker in text:
                found = marker
                break
        if found is None:
            if in_line_range:
                lines_ex.add(lineno)
            if in_br_range:
                br_ex.add(lineno)
            continue

        if found == "LCOV_EXCL_LINE":
            lines_ex.add(lineno)
            br_ex.add(lineno)
        elif found == "LCOV_EXCL_BR_LINE":
            br_ex.add(lineno)
        elif found == "LCOV_EXCL_START":
            in_line_range = True
            lines_ex.add(lineno)
            br_ex.add(lineno)
        elif found == "LCOV_EXCL_STOP":
            in_line_range = False
            lines_ex.add(lineno)
            br_ex.add(lineno)
        elif found == "LCOV_EXCL_BR_START":
            in_br_range = True
            br_ex.add(lineno)
        elif found == "LCOV_EXCL_BR_STOP":
            in_br_range = False
            br_ex.add(lineno)
    return lines_ex, br_ex


def process_record(lines, source_path):
    lines_ex, br_ex = excluded_lines(source_path)
    if not lines_ex and not br_ex:
        return lines

    out = []
    da_total = da_hit = 0
    brda_total = brda_hit = 0
    fn_total = fn_hit = 0
    fn_hits = {}  # function name -> execution count, for FNDA lookup
    fn_lines = {}  # function name -> start line

    # First pass: learn function start lines and hit counts.
    for rec in lines:
        if rec.startswith("FN:"):
            start, name = rec[3:].split(",", 1)
            fn_lines[name.strip()] = int(start)
        elif rec.startswith("FNDA:"):
            count, name = rec[5:].split(",", 1)
            fn_hits[name.strip()] = int(count)

    excluded_fn_names = {
        name for name, start in fn_lines.items() if start in lines_ex
    }

    for rec in lines:
        if rec.startswith("DA:"):
            lineno = int(rec[3:].split(",", 1)[0])
            if lineno in lines_ex:
                continue
            da_total += 1
            if int(rec[3:].split(",")[1]) > 0:
                da_hit += 1
        elif rec.startswith("BRDA:"):
            lineno = int(rec[5:].split(",", 1)[0])
            if lineno in br_ex:
                continue
            brda_total += 1
            taken = rec.rsplit(",", 1)[1]
            if taken not in ("-", "0"):
                brda_hit += 1
        elif rec.startswith("FN:"):
            name = rec[3:].split(",", 1)[1].strip()
            if name in excluded_fn_names:
                continue
            fn_total += 1
            if fn_hits.get(name, 0) > 0:
                fn_hit += 1
        elif rec.startswith("FNDA:"):
            name = rec[5:].split(",", 1)[1].strip()
            if name in excluded_fn_names:
                continue
        elif rec.startswith(("LH:", "LF:", "BRH:", "BRF:", "FNH:", "FNF:")):
            continue  # recomputed below
        out.append(rec)

    # Insert recomputed totals before end_of_record.
    summary = [
        f"FNF:{fn_total}",
        f"FNH:{fn_hit}",
        f"BRF:{brda_total}",
        f"BRH:{brda_hit}",
        f"LF:{da_total}",
        f"LH:{da_hit}",
    ]
    end = out.pop() if out and out[-1] == "end_of_record" else None
    out.extend(summary)
    if end is not None:
        out.append(end)
    return out


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    in_path, out_path = sys.argv[1], sys.argv[2]

    with open(in_path, encoding="utf-8") as f:
        raw = [line.rstrip("\n") for line in f]

    result = []
    record = []
    source = None
    for line in raw:
        if line.startswith("SF:"):
            source = line[3:]
            record = [line]
        elif line == "end_of_record":
            record.append(line)
            result.extend(process_record(record, source))
            record = []
            source = None
        elif source is not None:
            record.append(line)
        else:
            result.append(line)

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(result) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
