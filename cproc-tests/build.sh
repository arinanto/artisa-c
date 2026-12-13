#!/bin/sh
# build.sh NAME -- compile NAME.c for ArtISA, link the image, run it on the VM
# and print only the program's own output.
#
#   CPROC=/path/to/cproc   the artisa-configured driver (default ../cproc/cproc)
#   ALINK=/path/to/alink   the link step (default ../alink.sh)
#   ARTARM=...             the VM binary, read by alink.sh, not here
# The driver's config.h already names the QBE binary it runs (--with-qbe).
set -e
here=$(dirname "$0")
cproc=${CPROC:-$here/../cproc/cproc}
alink=${ALINK:-$here/../alink.sh}
n=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

"$cproc" -S -o "$tmp/$n.ql" "$here/$n.c"
"$alink" -r "$tmp/$n.ql"
