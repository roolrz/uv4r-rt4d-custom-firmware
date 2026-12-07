#!/bin/sh
set -eu

directory=$1
url=$2
revision=$3

# An explicit dependency path can also point to an unpacked source archive.
if [ -r "$directory/LICENSE" ] || [ -r "$directory/LICENSE.md" ]; then
    exit 0
fi

mkdir -p "$directory"
if [ ! -d "$directory/.git" ]; then
    git -C "$directory" init -q
fi
git -C "$directory" fetch --depth=1 "$url" "$revision"
git -C "$directory" checkout --detach "$revision"
