#!/bin/sh
# Builds Typix.app, bundles Qt into it, signs it locally and installs it into /Applications.
#   ./build.sh               build, test, sign, make the DMG, install and restart Typix
#   ./build.sh --no-install  the same without touching /Applications or the running Typix
set -e
cd "$(dirname "$0")"
INSTALL=1
[ "$1" = "--no-install" ] && INSTALL=0

cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build build-release --target Typix tst_core tst_matcher tst_security tst_ui
for t in core matcher security ui; do ./build-release/tst_$t -silent; done

rm -rf dist
mkdir -p dist
cp -R build-release/Typix.app dist/
/opt/homebrew/opt/qtbase/bin/macdeployqt dist/Typix.app -always-overwrite
# Typix draws its pictures itself and reads only PNG (built into QtGui); pasted images go through
# AppKit. The image format plugins and the libraries only they use are dead weight.
rm -rf dist/Typix.app/Contents/PlugIns/iconengines dist/Typix.app/Contents/PlugIns/imageformats
for lib in libjpeg libtiff libwebp libwebpdemux libwebpmux libsharpyuv liblzma; do
    rm -f dist/Typix.app/Contents/Frameworks/$lib.*dylib
done

# The Accessibility permission belongs to the signature. With a local signing identity (made once
# by tools/make-signing-identity.sh) it survives rebuilds; without one the signature is ad hoc and
# macOS asks again after each update. A requirement naming only the identifier would let any app
# calling itself com.umid.typix read the keyboard, so there is none.
IDENTITY=-
if security find-identity -v -p codesigning | grep -q "Typix Local Signing"; then
    IDENTITY="Typix Local Signing"
fi
codesign --force --deep --sign "$IDENTITY" dist/Typix.app
codesign --force --sign "$IDENTITY" --options runtime --entitlements resources/Typix.entitlements dist/Typix.app
codesign --verify --deep --strict dist/Typix.app
codesign -d -r- dist/Typix.app 2>&1 | grep designated

if [ "$INSTALL" = 1 ]; then
# Quit a running copy so the new one starts fresh.
osascript -e 'tell application "Typix" to quit' >/dev/null 2>&1 || true
pkill -x Typix 2>/dev/null || true
rm -rf /Applications/Typix.app
cp -R dist/Typix.app /Applications/
xattr -dr com.apple.quarantine /Applications/Typix.app 2>/dev/null || true
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f /Applications/Typix.app
echo "Installed /Applications/Typix.app"
fi

VERSION=$(sed -n 's/^project(Typix VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
rm -rf dist/dmg "dist/Typix-$VERSION.dmg"
mkdir -p dist/dmg
cp -R dist/Typix.app dist/dmg/
ln -s /Applications dist/dmg/Applications
hdiutil create -quiet -volname "Typix $VERSION" -srcfolder dist/dmg -ov -format UDZO "dist/Typix-$VERSION.dmg"
rm -rf dist/dmg
echo "Disk image dist/Typix-$VERSION.dmg"
