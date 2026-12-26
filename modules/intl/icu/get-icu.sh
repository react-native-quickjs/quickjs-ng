#!/bin/sh
# Fetches the ICU4C that the bundled flavors of Intl are built from: its source and its data, into the folder named by the first argument.
#   sh modules/intl/icu/get-icu.sh ~/icu && cmake … -DQJS_INTL=compressed -DQJS_INTL_ICU_DIR=~/icu/icu4c/source
set -eu
version=78.3
dir=${1:?the folder to put ICU into}
git clone -q --depth 1 --filter=blob:none --sparse --branch "release-$version" https://github.com/unicode-org/icu "$dir"
git -C "$dir" sparse-checkout set icu4c/source/common icu4c/source/i18n
mkdir -p "$dir/icu4c/source/data/in"
curl -fsSL -o "$dir/data.zip" "https://github.com/unicode-org/icu/releases/download/release-$version/icu4c-$version-data-bin-l.zip"
unzip -qo "$dir/data.zip" -d "$dir/icu4c/source/data/in"
rm "$dir/data.zip"
ls -l "$dir/icu4c/source/data/in"
