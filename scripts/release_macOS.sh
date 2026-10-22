#!/bin/bash

set -euo pipefail

if [ "$(uname -s)" != Darwin ]; then
  echo "错误：macOS 打包必须在 macOS 本机或云端构建机上运行。" >&2
  exit 1
fi

ARCH="${1:-$(uname -m)}"
case "$ARCH" in
  arm64|x86_64) ;;
  *) echo "用法：$0 [arm64|x86_64]" >&2; exit 1 ;;
esac
if [ "$ARCH" != "$(uname -m)" ]; then
  echo "错误：请在与目标架构一致的构建机上运行，Qt5 也必须匹配。" >&2
  exit 1
fi

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [ -z "${QTDIR:-}" ]; then
  QTDIR="$(brew --prefix qt@5)"
fi
for tool in cmake git ditto hdiutil lipo codesign plutil; do
  command -v "$tool" >/dev/null || { echo "缺少依赖：$tool" >&2; exit 1; }
done
for tool in qmake macdeployqt; do
  [ -x "$QTDIR/bin/$tool" ] || { echo "缺少 Qt5 工具：$QTDIR/bin/$tool" >&2; exit 1; }
done
case "$("$QTDIR/bin/qmake" -query QT_VERSION)" in
  5.*) ;;
  *) echo "错误：此项目需要 Qt5。" >&2; exit 1 ;;
esac

# 默认与构建机系统一致；降低版本时还必须使用兼容该版本的 Qt。
OS_VERSION="$(sw_vers -productVersion)"
DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-${OS_VERSION%%.*}.0}"
VERSION="$(tr -d '\r\n' < "$ROOT/VERSION")-$(git -C "$ROOT" rev-parse --short HEAD)"
TARGET="rclone-browser-$VERSION-macos-$ARCH"
BUILD="$ROOT/build-macos-$ARCH"
STAGING="$(mktemp -d "${TMPDIR:-/tmp}/rclone-browser-$ARCH.XXXXXX")"
trap 'rm -rf "$STAGING"' EXIT
APP="$STAGING/Rclone Browser.app"

cmake -S "$ROOT" -B "$BUILD" \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DCMAKE_PREFIX_PATH="$QTDIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="$ARCH" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="$DEPLOYMENT_TARGET"
cmake --build "$BUILD" --parallel "${BUILD_JOBS:-2}"
cp -R "$BUILD/build/rclone-browser.app" "$APP"
cp "$ROOT/README.md" "$APP/Contents/Resources/Readme.md"
cp "$ROOT/CHANGELOG.md" "$APP/Contents/Resources/Changelog.md"
cp "$ROOT/LICENSE" "$APP/Contents/Resources/License.txt"
"$QTDIR/bin/macdeployqt" "$APP" -always-overwrite
plutil -lint "$APP/Contents/Info.plist"

# 检查主程序、Qt 框架和插件，防止交付混入其他架构的依赖。
while IFS= read -r -d '' binary; do
  if lipo -info "$binary" >/dev/null 2>&1; then
    lipo "$binary" -verify_arch "$ARCH"
  fi
done < <(find "$APP/Contents" -type f -print0)
lipo "$APP/Contents/MacOS/rclone-browser" -verify_arch "$ARCH"

# 临时签名用于本地运行，不代表 Developer ID 签名或 Apple 公证。
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"
ln -s /Applications "$STAGING/Applications"
mkdir -p "$ROOT/release"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$ROOT/release/$TARGET.zip"
hdiutil create -volname "Rclone Browser" -srcfolder "$STAGING" \
  -ov -format UDZO "$ROOT/release/$TARGET.dmg"
hdiutil verify "$ROOT/release/$TARGET.dmg"
echo "已生成：$ROOT/release/$TARGET.{zip,dmg}"
