#!/usr/bin/env bash
set -euo pipefail

ARTEFACTS_DIR="${1:?Usage: build_pkg.sh <artefacts_dir> <out_pkg> <version>}"
OUT_PKG="${2:?Usage: build_pkg.sh <artefacts_dir> <out_pkg> <version>}"
VERSION="${3:?Usage: build_pkg.sh <artefacts_dir> <out_pkg> <version>}"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

build_component() {
    local name="$1" src="$2" install_loc="$3" id="$4"
    local root="$WORK/root_${name}"
    mkdir -p "$root"
    cp -R "$src" "$root/"
    pkgbuild \
        --root "$root" \
        --identifier "$id" \
        --version "$VERSION" \
        --install-location "$install_loc" \
        "$WORK/${name}.pkg"
}

build_component "vst3"       "$ARTEFACTS_DIR/VST3/OpenAM-AlphaJuno2.vst3"           "/Library/Audio/Plug-Ins/VST3"       "com.alanmarcero.openamalphajuno2.vst3"
build_component "au"         "$ARTEFACTS_DIR/AU/OpenAM-AlphaJuno2.component"        "/Library/Audio/Plug-Ins/Components" "com.alanmarcero.openamalphajuno2.au"
build_component "clap"       "$ARTEFACTS_DIR/CLAP/OpenAM-AlphaJuno2.clap"           "/Library/Audio/Plug-Ins/CLAP"       "com.alanmarcero.openamalphajuno2.clap"
build_component "standalone" "$ARTEFACTS_DIR/Standalone/OpenAM-AlphaJuno2.app"      "/Applications"                      "com.alanmarcero.openamalphajuno2.standalone"

cat > "$WORK/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>OpenAM-AlphaJuno2 v${VERSION}</title>
    <organization>com.alanmarcero</organization>
    <options customize="allow" require-scripts="false"/>
    <choices-outline>
        <line choice="vst3"/>
        <line choice="au"/>
        <line choice="clap"/>
        <line choice="standalone"/>
    </choices-outline>
    <choice id="vst3" title="VST3 Plugin">
        <pkg-ref id="com.alanmarcero.openamalphajuno2.vst3"/>
    </choice>
    <choice id="au" title="Audio Unit (AU) Plugin">
        <pkg-ref id="com.alanmarcero.openamalphajuno2.au"/>
    </choice>
    <choice id="clap" title="CLAP Plugin">
        <pkg-ref id="com.alanmarcero.openamalphajuno2.clap"/>
    </choice>
    <choice id="standalone" title="Standalone App">
        <pkg-ref id="com.alanmarcero.openamalphajuno2.standalone"/>
    </choice>
    <pkg-ref id="com.alanmarcero.openamalphajuno2.vst3" version="${VERSION}">vst3.pkg</pkg-ref>
    <pkg-ref id="com.alanmarcero.openamalphajuno2.au" version="${VERSION}">au.pkg</pkg-ref>
    <pkg-ref id="com.alanmarcero.openamalphajuno2.clap" version="${VERSION}">clap.pkg</pkg-ref>
    <pkg-ref id="com.alanmarcero.openamalphajuno2.standalone" version="${VERSION}">standalone.pkg</pkg-ref>
</installer-gui-script>
EOF

productbuild \
    --distribution "$WORK/distribution.xml" \
    --package-path "$WORK" \
    "$OUT_PKG"

echo "Built macOS installer package: $OUT_PKG"
