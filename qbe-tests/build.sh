#!/bin/sh
# build.sh NAME  -- assemble NAME.ssa with the crt0 stub and run it on artvm.
# The stub is the entry point for these QBE-level tests; crt0 in
# runtime/crt0.asm is what a linked C program gets.
set -e
here=$(dirname "$0")
qbe=${QBE:-$here/../qbe/qbe}
artvm=${ARTVM:-$here/../../artvm/target/release/artvm}
n=$1
$qbe -t artisa "$n.ssa" -o "/tmp/$n.out.asm"
{
	echo '#include "artisa.ruleset.asm"'
	cat "$here/stub.asm"
	# the compiler emits its own #include, and customasm rejects a second
	# bank definition, so drop it here; a real linker step must do the same
	grep -v '^#include' "/tmp/$n.out.asm"
} > "/tmp/$n.asm"
$artvm asm "/tmp/$n.asm" --run
