#!/bin/sh
# Compiles TextView.java into text_dex.h. Needed only after changing it. Takes a JDK and the
# directory of an Android SDK, by default $ANDROID_HOME.
set -eu
cd "$(dirname "$0")"
sdk=${1:-${ANDROID_HOME:?"no Android SDK given"}}
jar=$(ls "$sdk"/platforms/android-3[5-9]*/android.jar | tail -n 1)
d8=$(ls "$sdk"/build-tools/*/d8 | tail -n 1)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
javac -nowarn --release 8 -Xlint:-options -cp "$jar" -d "$out" TextView.java
"$d8" --release --min-api 26 --lib "$jar" --output "$out" "$out"/razorwings/*.class
{
  echo "/* Made from TextView.java by build_dex.sh. */"
  echo "static const unsigned char text_dex[] = {"
  od -An -v -tu1 -w24 "$out/classes.dex" | sed 's/^ *//; s/  */,/g; s/$/,/'
  echo "};"
} > text_dex.h
echo "text_dex.h: $(wc -c < "$out/classes.dex") bytes of code"
