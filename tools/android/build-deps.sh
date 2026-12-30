#!/usr/bin/env bash
# Cross-compiles the media stack for Android arm64-v8a with the NDK.
#
# Everything is built LGPL-compatible and static:
#   openh264  (BSD)      H.264 encoder
#   freetype  (FTL/GPLv2) glyph rasteriser for libass
#   fribidi   (LGPL)     bidirectional text, which Arabic needs
#   harfbuzz  (MIT)      Arabic shaping, which fribidi alone does not do
#   libass    (ISC)      subtitle rendering
#   ffmpeg    (LGPL)     demux, decode, scale, resample, encode, mux
#
# FFmpeg is built shared: its aarch64 assembly is written for position
# independent code and cannot be linked into a static archive here, and shared
# libraries keep the NEON paths that a phone needs for decode speed. The .so
# files are packaged into the APK by CMake (QT_ANDROID_EXTRA_LIBS).
#
# Usage: build-deps.sh <install-prefix> [api-level] [abi]
#   abi: arm64-v8a (default), x86_64 or armeabi-v7a. x86_64 exists so the app can
#   be run in an emulator in CI, which is the only way to see a crash without a
#   phone in hand.
# Requires ANDROID_NDK_ROOT, curl, make, autoconf-free release tarballs.
set -euo pipefail

PREFIX="${1:?install prefix required}"
API="${2:-26}"
ABI="${3:-arm64-v8a}"
case "$ABI" in
  arm64-v8a)   TARGET=aarch64-linux-android;  FF_ARCH=aarch64; CPU_FAMILY=aarch64 ;;
  x86_64)      TARGET=x86_64-linux-android;   FF_ARCH=x86_64;  CPU_FAMILY=x86_64 ;;
  armeabi-v7a) TARGET=armv7a-linux-androideabi; FF_ARCH=arm;   CPU_FAMILY=arm ;;
  *) echo "unknown ABI: $ABI" >&2; exit 2 ;;
esac
: "${ANDROID_NDK_ROOT:?ANDROID_NDK_ROOT is not set}"

NDK="$ANDROID_NDK_ROOT"
HOST_TAG=linux-x86_64
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/$HOST_TAG"
CC="$TOOLCHAIN/bin/${TARGET}${API}-clang"
CXX="$TOOLCHAIN/bin/${TARGET}${API}-clang++"
AR="$TOOLCHAIN/bin/llvm-ar"
RANLIB="$TOOLCHAIN/bin/llvm-ranlib"
SYSROOT="$TOOLCHAIN/sysroot"

FREETYPE=2.13.2
FRIBIDI=1.0.13
HARFBUZZ=8.3.0
LIBASS=0.17.2
OPENH264=2.4.1
FFMPEG=6.1.2

# Per ABI: the sources are shared by the fetch below, but every build directory has
# to be its own. Reusing one across ABIs makes meson and FFmpeg reconfigure a tree that
# was configured for another architecture, which is how the x86_64 build failed twice
# with errors that had nothing to do with the real problem.
WORK="$(pwd)/android-deps-build-${ABI}"
mkdir -p "$WORK" "$PREFIX"
cd "$WORK"

fetch() { [ -d "$2" ] || { curl -fsSLo "$2.tar.gz" "$1"; tar xf "$2.tar.gz"; }; }

echo "== freetype $FREETYPE"
fetch "https://download.savannah.gnu.org/releases/freetype/freetype-${FREETYPE}.tar.gz" "freetype-${FREETYPE}"
cmake -S "freetype-${FREETYPE}" -B "freetype-build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=$ABI -DANDROID_PLATFORM="android-${API}" \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DBUILD_SHARED_LIBS=OFF -DFT_DISABLE_HARFBUZZ=TRUE -DFT_DISABLE_BZIP2=TRUE \
  -DFT_DISABLE_PNG=TRUE -DFT_DISABLE_BROTLI=TRUE -DFT_DISABLE_ZLIB=TRUE
cmake --build freetype-build --parallel
cmake --install freetype-build

echo "== fribidi $FRIBIDI"
fetch "https://github.com/fribidi/fribidi/releases/download/v${FRIBIDI}/fribidi-${FRIBIDI}.tar.xz" "fribidi-${FRIBIDI}"
( cd "fribidi-${FRIBIDI}" && ./configure --host="$TARGET" --prefix="$PREFIX" \
    --enable-static --disable-shared --disable-docs CC="$CC" AR="$AR" RANLIB="$RANLIB" \
    CFLAGS="-fPIC -O2" && make -j"$(nproc)" && make install )

echo "== harfbuzz $HARFBUZZ"
fetch "https://github.com/harfbuzz/harfbuzz/releases/download/${HARFBUZZ}/harfbuzz-${HARFBUZZ}.tar.xz" "harfbuzz-${HARFBUZZ}"
python3 -m pip install --quiet --user meson
export PATH="$HOME/.local/bin:$PATH"
cat > android.cross <<CROSS
[binaries]
c = '$CC'
cpp = '$CXX'
ar = '$AR'
strip = '$TOOLCHAIN/bin/llvm-strip'
pkgconfig = 'pkg-config'

[host_machine]
system = 'android'
cpu_family = '$CPU_FAMILY'
cpu = '$CPU_FAMILY'
endian = 'little'
CROSS
( cd "harfbuzz-${HARFBUZZ}" && PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" \
    meson setup build-android --cross-file ../android.cross --prefix="$PREFIX" \
      --default-library=static --buildtype=release \
      -Dfreetype=enabled -Dglib=disabled -Dgobject=disabled -Dicu=disabled \
      -Dcairo=disabled -Dtests=disabled -Dutilities=disabled -Ddocs=disabled \
  && ninja -C build-android && ninja -C build-android install )

echo "== openh264 $OPENH264"
# openh264's own android makefile only understands the old NDK layout, so the
# meson build is used with an explicit cross file.
fetch "https://github.com/cisco/openh264/archive/refs/tags/v${OPENH264}.tar.gz" "openh264-${OPENH264}"
python3 -m pip install --quiet --user meson
export PATH="$HOME/.local/bin:$PATH"
cat > android.cross <<CROSS
[binaries]
c = '$CC'
cpp = '$CXX'
ar = '$AR'
strip = '$TOOLCHAIN/bin/llvm-strip'

[host_machine]
system = 'android'
cpu_family = '$CPU_FAMILY'
cpu = '$CPU_FAMILY'
endian = 'little'
CROSS
( cd "openh264-${OPENH264}" && meson setup build-android --cross-file ../android.cross \
    --prefix="$PREFIX" --default-library=static --buildtype=release \
  && ninja -C build-android && ninja -C build-android install )
# openh264 is C++, so anything linking its static archive from C needs the C++
# runtime named explicitly. FFmpeg's configure test does exactly that link.
if [ -f "$PREFIX/lib/pkgconfig/openh264.pc" ]; then
  sed -i 's|^Libs:\(.*\)$|Libs:\1 -lc++_static -lc++abi|' "$PREFIX/lib/pkgconfig/openh264.pc"
fi
# FFmpeg finds the encoder through pkg-config; openh264's meson install does not
# always ship one, so write it when it is missing.
if [ ! -f "$PREFIX/lib/pkgconfig/openh264.pc" ]; then
  printf 'prefix=%s\nexec_prefix=${prefix}\nlibdir=${prefix}/lib\nincludedir=${prefix}/include\n\nName: openh264\nDescription: OpenH264\nVersion: %s\nLibs: -L${libdir} -lopenh264 -lc++_static -lc++abi\nCflags: -I${includedir}\n' \
    "$PREFIX" "$OPENH264" > "$PREFIX/lib/pkgconfig/openh264.pc"
fi

echo "== libass $LIBASS"
fetch "https://github.com/libass/libass/releases/download/${LIBASS}/libass-${LIBASS}.tar.xz" "libass-${LIBASS}"
( cd "libass-${LIBASS}" && PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig" \
    ./configure --host="$TARGET" --prefix="$PREFIX" --enable-static --disable-shared \
    --disable-fontconfig --enable-harfbuzz --disable-require-system-font-provider --disable-asm \
    CC="$CC" CXX="$CXX" AR="$AR" RANLIB="$RANLIB" CFLAGS="-fPIC -O2" CXXFLAGS="-fPIC -O2" \
    && make -j"$(nproc)" && make install )

echo "== ffmpeg $FFMPEG"
fetch "https://ffmpeg.org/releases/ffmpeg-${FFMPEG}.tar.xz" "ffmpeg-${FFMPEG}"
( cd "ffmpeg-${FFMPEG}" && PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" ./configure \
    --prefix="$PREFIX" --target-os=android --arch=$FF_ARCH --enable-cross-compile \
    --cc="$CC" --cxx="$CXX" --ar="$AR" --ranlib="$RANLIB" \
    --strip="$TOOLCHAIN/bin/llvm-strip" --sysroot="$SYSROOT" \
    --disable-gpl --disable-nonfree --disable-doc --disable-programs \
    --disable-avdevice --disable-avfilter --disable-postproc --disable-network --disable-autodetect \
    --disable-everything --enable-swscale --enable-swresample \
    --enable-libopenh264 \
    --enable-jni --enable-mediacodec --enable-encoder=h264_mediacodec \
    --enable-decoder=h264,hevc,mpeg4,aac,mp3,opus,vorbis,flac,pcm_s16le \
    --enable-parser=h264,hevc,mpeg4video,aac,opus,vorbis \
    --enable-demuxer=mov,matroska,mp3,ogg,wav,flac,h264,hevc \
    --enable-muxer=mp4,mov \
    --enable-encoder=libopenh264,aac,h264_mediacodec \
    --enable-protocol=file \
    --extra-libs="-lc++_static -lc++abi" \
    --enable-shared --disable-static --enable-pic \
    $( [ "$ABI" = x86_64 ] && ! command -v nasm >/dev/null && echo --disable-x86asm ) \
    || { echo "--- ffmpeg configure failed, last 80 lines of ffbuild/config.log:"; \
         tail -80 ffbuild/config.log; exit 1; }
    make -j"$(nproc)" && make install )

echo "== done: $PREFIX"
ls "$PREFIX/lib"
