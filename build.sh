#!/bin/sh
# Builds Typix.app, bundles Qt into it, signs it locally and installs it into /Applications.
set -e
cd "$(dirname "$0")"

cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build build-release --target Typix tst_core
./build-release/tst_core -silent

rm -rf dist
mkdir -p dist
cp -R build-release/Typix.app dist/
/opt/homebrew/opt/qtbase/bin/macdeployqt dist/Typix.app -always-overwrite
rm -rf dist/Typix.app/Contents/PlugIns/iconengines dist/Typix.app/Contents/PlugIns/imageformats/libqsvg.dylib

# Ad-hoc signature with a requirement that names only the bundle identifier: macOS keeps the
# Accessibility permission across rebuilds instead of asking again after every update.
codesign --force --deep --sign - dist/Typix.app
codesign --force --sign - -r='designated => identifier "com.umid.typix"' dist/Typix.app
codesign --verify --deep --strict dist/Typix.app

# Quit a running copy so the new one starts fresh.
osascript -e 'tell application "Typix" to quit' >/dev/null 2>&1 || true
pkill -x Typix 2>/dev/null || true
rm -rf /Applications/Typix.app
cp -R dist/Typix.app /Applications/
xattr -dr com.apple.quarantine /Applications/Typix.app 2>/dev/null || true
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f /Applications/Typix.app
echo "Installed /Applications/Typix.app"

VERSION=$(sed -n 's/^project(Typix VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
rm -rf dist/dmg "dist/Typix-$VERSION.dmg"
mkdir -p dist/dmg
cp -R dist/Typix.app dist/dmg/
ln -s /Applications dist/dmg/Applications
hdiutil create -quiet -volname "Typix $VERSION" -srcfolder dist/dmg -ov -format UDZO "dist/Typix-$VERSION.dmg"
rm -rf dist/dmg
echo "Disk image dist/Typix-$VERSION.dmg"
