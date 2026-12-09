#!/bin/bash
set -euo pipefail

# Builds a macOS Universal (arm64 + x86_64) .pkg installer for Deeemtee
# containing VST3, AU (Component), and Standalone app, with a postinstall
# script that strips com.apple.quarantine from the freshly installed bundles.
#
# Usage:
#   ./tools/macos/build_pkg.sh [build_dir] [out_dir] [version]

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD_DIR="${1:-$ROOT_DIR/build-mac}"
OUT_DIR="${2:-$ROOT_DIR/dist}"
VERSION="${3:-0.2.0}"

ARTEFACTS="$BUILD_DIR/Deeemtee_artefacts/Release"
VST3_SRC="$ARTEFACTS/VST3/Deeemtee.vst3"
AU_SRC="$ARTEFACTS/AU/Deeemtee.component"
APP_SRC="$ARTEFACTS/Standalone/Deeemtee.app"

for p in "$VST3_SRC" "$AU_SRC" "$APP_SRC"; do
  if [ ! -d "$p" ]; then
    echo "ERROR: Missing build artefact: $p" >&2
    exit 1
  fi
done

echo "==> Verifying Universal (arm64 + x86_64) slices..."
for bin in \
  "$VST3_SRC/Contents/MacOS/Deeemtee" \
  "$AU_SRC/Contents/MacOS/Deeemtee" \
  "$APP_SRC/Contents/MacOS/Deeemtee"
do
  archs="$(lipo -archs "$bin")"
  echo "  $bin -> $archs"
  if [[ "$archs" != *"arm64"* ]] || [[ "$archs" != *"x86_64"* ]]; then
    echo "ERROR: $bin is not universal (got: $archs)" >&2
    exit 1
  fi
done

STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/deeemtee-pkg-stage.XXXXXX")"
SCRIPTS_DIR="$STAGE_DIR/scripts"
PAYLOAD_DIR="$STAGE_DIR/root"
trap 'rm -rf "$STAGE_DIR"' EXIT

mkdir -p \
  "$PAYLOAD_DIR/Library/Audio/Plug-Ins/VST3" \
  "$PAYLOAD_DIR/Library/Audio/Plug-Ins/Components" \
  "$PAYLOAD_DIR/Applications" \
  "$SCRIPTS_DIR" \
  "$OUT_DIR"

cp -R "$VST3_SRC" "$PAYLOAD_DIR/Library/Audio/Plug-Ins/VST3/Deeemtee.vst3"
cp -R "$AU_SRC"   "$PAYLOAD_DIR/Library/Audio/Plug-Ins/Components/Deeemtee.component"
cp -R "$APP_SRC"  "$PAYLOAD_DIR/Applications/Deeemtee.app"

# Strip any stray extended attributes and ad-hoc sign every bundle cleanly
for target in \
  "$PAYLOAD_DIR/Library/Audio/Plug-Ins/VST3/Deeemtee.vst3" \
  "$PAYLOAD_DIR/Library/Audio/Plug-Ins/Components/Deeemtee.component" \
  "$PAYLOAD_DIR/Applications/Deeemtee.app"
do
  xattr -cr "$target" 2>/dev/null || true
  codesign --force --deep --sign - "$target"
  codesign --verify --deep --strict "$target"
done

cp "$ROOT_DIR/tools/macos/scripts/postinstall" "$SCRIPTS_DIR/postinstall"
chmod +x "$SCRIPTS_DIR/postinstall"

# Disable bundle relocation so macOS Installer always writes to /Applications and /Library
COMPONENT_PLIST="$STAGE_DIR/components.plist"
pkgbuild --analyze --root "$PAYLOAD_DIR" "$COMPONENT_PLIST"
/usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$COMPONENT_PLIST" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Set :1:BundleIsRelocatable false" "$COMPONENT_PLIST" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Set :2:BundleIsRelocatable false" "$COMPONENT_PLIST" 2>/dev/null || true

COMPONENT_PKG="$STAGE_DIR/Deeemtee-Component.pkg"
pkgbuild \
  --root "$PAYLOAD_DIR" \
  --component-plist "$COMPONENT_PLIST" \
  --scripts "$SCRIPTS_DIR" \
  --identifier "com.deeemtee.plugin.pkg" \
  --version "$VERSION" \
  --install-location "/" \
  --ownership recommended \
  "$COMPONENT_PKG"

DIST_XML="$STAGE_DIR/distribution.xml"
cat > "$DIST_XML" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>Deeemtee $VERSION (macOS Universal)</title>
    <organization>com.deeemtee</organization>
    <domains enable_localSystem="true"/>
    <options customize="never" require-scripts="true" hostArchitectures="x86_64,arm64"/>
    <choices-outline>
        <line choice="default">
            <line choice="com.deeemtee.plugin.pkg"/>
        </line>
    </choices-outline>
    <choice id="default"/>
    <choice id="com.deeemtee.plugin.pkg" visible="false">
        <pkg-ref id="com.deeemtee.plugin.pkg"/>
    </choice>
    <pkg-ref id="com.deeemtee.plugin.pkg" version="$VERSION" onConclusion="none">Deeemtee-Component.pkg</pkg-ref>
</installer-gui-script>
EOF

FINAL_PKG="$OUT_DIR/Deeemtee-${VERSION}-macOS-Universal.pkg"
productbuild \
  --distribution "$DIST_XML" \
  --package-path "$STAGE_DIR" \
  "$FINAL_PKG"

echo "==> Built installer: $FINAL_PKG"
ls -lh "$FINAL_PKG"
