#!/bin/sh
# Builds Typix.app, bundles Qt into it, signs it locally and installs it into /Applications.
#   ./build.sh               build, test, sign, make the DMG, install and restart Typix
#   ./build.sh --no-install  the same without touching /Applications or the running Typix
set -e
cd "$(dirname "$0")"
INSTALL=1
[ "$1" = "--no-install" ] && INSTALL=0

cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew
cmake --build build-release --target Typix tst_core tst_matcher tst_security tst_ui tst_network tst_listener
# All at once; any failure stops the build.
PIDS=""
for t in core matcher security ui network listener; do ./build-release/tst_$t -silent & PIDS="$PIDS $!"; done
for p in $PIDS; do wait "$p"; done

# No network, ever: neither in the sources (Lockdown only checks that it is refused) nor among the
# functions the program imports.
if grep -rnE 'QNetwork|QTcp|QUdp|QSsl|QLocalSocket|NSURLSession|NSURLConnection|CFSocket|CFStream|WebKit|getaddrinfo|socket\(' \
    app core platform --exclude='Lockdown*'; then
    echo "Network code found" >&2; exit 1
fi
if nm -u build-release/Typix.app/Contents/MacOS/Typix | grep -E 'QNetwork|QTcp|QSsl|NSURLSession|NSURLConnection|CFNetwork|CFSocket|getaddrinfo|_sendto$|_sendmsg$'; then
    echo "Network functions imported" >&2; exit 1
fi
echo "Network check passed"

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

# Homebrew's Qt drags in 32 MB of ICU language tables Typix never reads: an empty table instead.
ICU_LIB=$(basename "$(ls dist/Typix.app/Contents/Frameworks/libicudata.*.dylib)")
ICU_VERSION=$(echo "$ICU_LIB" | sed 's/[^0-9]//g')
clang -dynamiclib -Os -DICU_VERSION="$ICU_VERSION" -mmacosx-version-min=13.0 tools/icudata_stub.c \
    -install_name "@executable_path/../Frameworks/$ICU_LIB" \
    -compatibility_version "$ICU_VERSION" -current_version "$ICU_VERSION" \
    -o "dist/Typix.app/Contents/Frameworks/$ICU_LIB"
strip -x dist/Typix.app/Contents/MacOS/Typix
# The same tests once more, now with the empty table in place.
ICU_DIR="$PWD/dist/Typix.app/Contents/Frameworks"; ICU_ONLY=$(mktemp -d)
cp "$ICU_DIR/$ICU_LIB" "$ICU_ONLY/"
for t in core security ui; do DYLD_LIBRARY_PATH="$ICU_ONLY" ./build-release/tst_$t -silent; done
rm -rf "$ICU_ONLY"

# The Accessibility permission belongs to the signature. With the Apple Development certificate (or a
# local identity made by tools/make-signing-identity.sh) it survives rebuilds; without one the
# signature is ad hoc and macOS asks again after each update. A requirement naming only the identifier would let any app
# calling itself com.umid.typix read the keyboard, so there is none.
IDENTITY=$(security find-identity -v -p codesigning | awk -F'"' '/"Apple Development: /{print $2; exit}')
if [ -z "$IDENTITY" ] && security find-identity -v -p codesigning | grep -q "Typix Local Signing"; then
    IDENTITY="Typix Local Signing"
fi
IDENTITY=${IDENTITY:--}
codesign --force --deep --sign "$IDENTITY" dist/Typix.app
if [ "$IDENTITY" = "-" ]; then
    # Ad hoc: the bundled Qt libraries carry no team, so library validation has to be relaxed.
    codesign --force --sign - --options runtime --entitlements resources/Typix.entitlements dist/Typix.app
else
    # One certificate for Typix and its Qt libraries: library validation stays on and macOS
    # loads nothing into Typix that this certificate did not sign.
    codesign --force --sign "$IDENTITY" --options runtime dist/Typix.app
fi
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
