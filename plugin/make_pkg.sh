#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds plugin/build/PARA-POLY-800-<version>.pkg: both plugins (PARA-POLY-800, PARA-POLY-800EX) as CLAP, VST3 and AU into
# /Library/Audio/Plug-Ins (each plugin / format can be deselected). Build first: cmake --build plugin/build
# The installer is unsigned. The plug-in bundles in its payload are signed ad hoc.
set -e
cd "$(dirname "$0")"
V=0.2; OUT=build/out
W=$(mktemp -d "$PWD/build/.pkg.XXXXXX")
trap 'rm -rf "$W"' EXIT
CHOICES=""; OUTLINE=""; REFS=""
for p in PARA-POLY-800:pp800 PARA-POLY-800EX:pp800ex; do
  name=${p%%:*}; short=${p#*:}
  for f in clap:CLAP:clap vst3:VST3:vst3 au:Components:component; do
    id=${f%%:*}; rest=${f#*:}; dir=${rest%%:*}; ext=${rest#*:}; b=$name.$ext; key=${short}_$id
    [ -e "$OUT/$b" ] || { echo "missing $OUT/$b - build first"; exit 1; }
    root="$W/root_$key"
    dest="$root/Library/Audio/Plug-Ins/$dir"
    mkdir -p "$dest"
    ditto "$OUT/$b" "$dest/$b"
    codesign --force --sign - "$dest/$b"
    codesign --verify --deep --strict "$dest/$b"
    pkgbuild --analyze --root "$root" "$W/comp_$key.plist" >/dev/null
    plutil -replace 0.BundleIsRelocatable -bool NO "$W/comp_$key.plist"
    pkgbuild --root "$root" --component-plist "$W/comp_$key.plist" --identifier "com.mtzvfilm.$short.$id" --version "$V" \
             --install-location / "$W/$key.pkg" >/dev/null
    case $id in clap) T="CLAP";; vst3) T="VST3";; au) T="Audio Unit";; esac
    CHOICES="$CHOICES<choice id=\"$key\" title=\"$name - $T\" description=\"$b\"><pkg-ref id=\"com.mtzvfilm.$short.$id\"/></choice>"
    OUTLINE="$OUTLINE<line choice=\"$key\"/>"
    REFS="$REFS<pkg-ref id=\"com.mtzvfilm.$short.$id\" version=\"$V\">$key.pkg</pkg-ref>"
  done
done
mkdir -p "$W/res"
{ cat ../LICENSE; printf "\n\n"; cat resources/THIRD_PARTY_LICENSES.txt; } > "$W/res/license.txt"
cat > "$W/dist.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>PARA/POLY-800 $V</title>
    <welcome mime-type="text/plain"><![CDATA[PARA/POLY-800 $V (beta) - Poly-800 model built from measurements of a real unit.
  PARA/POLY-800    the original instrument
  PARA/POLY-800EX  with extensions (poly VCFs, unison, MG1, delay, reverb)
CLAP, VST3 and AU, installed to /Library/Audio/Plug-Ins.

Sound engine calibrated against a Korg Poly-800 unit (DCO levels, envelopes, VCF, modulation and a chorus rebuilt from the unit's BBD and compander). Version $V fixes the findings of an independent code audit: a true-peak limiter counter overflow after many hours, reverb damping at high sample rates, the tail reported to the host, and Init in EX now resets the effects. Presets and saved projects are unchanged.

DSP by mtzvfilm - ig: mtzv_film
Free software under the GNU GPL v3.0. Not affiliated with or endorsed by Korg Inc.;
Korg and Poly-800 are trademarks of Korg Inc.]]></welcome>
    <license file="license.txt" mime-type="text/plain"/>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_localSystem="true"/>
    <choices-outline>$OUTLINE</choices-outline>
    $CHOICES
    $REFS
</installer-gui-script>
XML
productbuild --distribution "$W/dist.xml" --resources "$W/res" --package-path "$W" "$W/PARA-POLY-800-$V.pkg"
mv "$W/PARA-POLY-800-$V.pkg" "build/PARA-POLY-800-$V.pkg"
echo "built plugin/build/PARA-POLY-800-$V.pkg"
