#!/bin/sh
# build.sh NAME -- compile examples/NAME.c for ArtISA, link and run it.
set -e
here=$(dirname "$0")
root=$(cd "$here/.." && pwd)
cproc=${CPROC:-$root/cproc/cproc}
alink=${ALINK:-$root/alink.sh}
n=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

"$cproc" -S -o "$tmp/$n.ql" "$here/$n.c"
"$alink" -r "$tmp/$n.ql"
