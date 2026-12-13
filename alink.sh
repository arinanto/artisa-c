#!/bin/sh
# alink.sh -- the "link" step for cproc-artisa.
#
# ArtISA has no object format and no linker: an image is one block of code that
# customasm assembles in place.  This script concatenates the pieces in the
# order the machine requires, checks what customasm would only report obscurely,
# and hands the result to the VM.
#
#   runtime/crt0.asm     first word of the image -- the VM starts at PC 0
#   the given .ql files  `cproc -S` / `qbe -t artisa` output, in argument order
#   runtime/libc-min.asm the routines compiled code may call
#
# Exactly one `#include "artisa.ruleset.asm"` survives, at the top: every
# emitted file carries its own and customasm rejects a second bank definition.
#
# usage: alink.sh [-o image.asm] [-r] prog.ql [more.ql ...]
#
#   -o FILE   write the image to FILE (default: stdout)
#   -r        assemble and run it, printing only the program's own output
#
# Note on multiple .ql files: QBE numbers its local labels per input file
# (`.L1`, `.L2`, ...), so two translation units collide.  The duplicate check
# below reports that instead of letting customasm redefine silently.
set -e

here=$(dirname "$0")
runtime=$here/runtime
artvm=${ARTVM:-$here/../artvm/target/release/artvm}

out=-
run=false
while [ $# -gt 0 ]; do
	case $1 in
	-o) out=$2; shift 2 ;;
	-o*) out=${1#-o}; shift ;;
	-r|--run) run=true; shift ;;
	-h|--help) awk 'NR > 1 && $0 !~ /^#/ { exit } NR > 1 { sub(/^# ?/, ""); print }' "$0"; exit 0 ;;
	*) break ;;
	esac
done
if [ $# -eq 0 ]; then
	echo "usage: $0 [-o image.asm] [-r] prog.ql..." >&2
	exit 2
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
img=$tmp/image.asm
labels=$tmp/labels

# The concatenation.  `sed`, not `grep -v`, so a file that is nothing but an
# include cannot fail the pipeline.
{
	echo '#include "artisa.ruleset.asm"'
	sed '/^#include/d' "$runtime/crt0.asm"
	for f in "$@"; do sed '/^#include/d' "$f"; done
	sed '/^#include/d' "$runtime/libc-min.asm"
} > "$img"

# Label definitions, with the file that defines each, for a duplicate check the
# C assembler cannot give a decent message for.
for f in "$runtime/crt0.asm" "$@" "$runtime/libc-min.asm"; do
	awk -v file="$f" '/^[A-Za-z_.$][A-Za-z0-9_.$]*:/ { sub(/:.*/, ""); print $0, file }' "$f"
done > "$labels"

dupes=$(awk '
	{ if (n[$1]++) d[$1] = d[$1] " " $2; else first[$1] = $2 }
	END { for (l in d) printf "%s: defined in %s and%s\n", l, first[l], d[l] }
' "$labels" | sort)
if [ -n "$dupes" ]; then
	printf 'alink: duplicate label\n%s\n' "$dupes" >&2
	exit 1
fi

if $run; then
	if ! "$artvm" asm "$img" --run > "$tmp/run"; then
		cat "$tmp/run" >&2
		exit 1
	fi
	# The banner is line 1; the CPU dump starts at the state marker and is
	# separated from the program's output by blank lines.  What is left is
	# the program's own output (FEASIBILITY.md 8), with the trailing blanks
	# artvm adds removed -- buffered and flushed only when a non-blank line
	# follows, so nothing is printed twice and the last newline is kept.
	sed -e '1{/^Starting ArtVM /d;}' \
	    -e '/^----- Final CPU State -----$/,$d' "$tmp/run" \
	| awk '/^$/{ blank++; next } { while (blank > 0) { print ""; blank-- } print }'
elif [ "$out" = - ]; then
	cat "$img"
else
	cp "$img" "$out"
fi
