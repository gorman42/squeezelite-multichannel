#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="${1:-${SCRIPT_DIR}}"
BUILD_DIR="${2:-${SRC_DIR}/../win64-build}"
IMAGE_NAME="squeezelite-win64-mingw"

if [ ! -f "${SRC_DIR}/Makefile" ]; then
    echo "ERROR: Squeezelite source not found at ${SRC_DIR}" >&2
    exit 1
fi

mkdir -p "${BUILD_DIR}"

cat <<'EOF' > "${BUILD_DIR}/Dockerfile"
FROM debian:bookworm

ENV DEBIAN_FRONTEND=noninteractive
ENV PREFIX=/opt/win64-static
ENV HOST=x86_64-w64-mingw32
ENV PKG_CONFIG_PATH=/opt/win64-static/lib/pkgconfig
ENV PKG_CONFIG_LIBDIR=/opt/win64-static/lib/pkgconfig

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config autoconf automake libtool autotools-dev \
      nasm yasm ca-certificates curl xz-utils bzip2 file \
      mingw-w64 libz-mingw-w64-dev && \
    rm -rf /var/lib/apt/lists/*

# 1. Static libogg
RUN mkdir -p "${PREFIX}" /tmp/build-ogg && cd /tmp/build-ogg && \
    curl -fsSL https://downloads.xiph.org/releases/ogg/libogg-1.3.6.tar.xz | tar -xJ && \
    cd libogg-1.3.6 && \
    ./configure --host="${HOST}" --prefix="${PREFIX}" --enable-static --disable-shared && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-ogg

# 2. Static libvorbis
RUN mkdir -p /tmp/build-vorbis && cd /tmp/build-vorbis && \
    curl -fsSL https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz | tar -xJ && \
    cd libvorbis-1.3.7 && \
    ./configure --host="${HOST}" --prefix="${PREFIX}" --enable-static --disable-shared --with-ogg="${PREFIX}" && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-vorbis

# 3. Static libFLAC (disable stack-protector to avoid libssp-0.dll runtime dependency)
RUN mkdir -p /tmp/build-flac && cd /tmp/build-flac && \
    curl -fsSL https://downloads.xiph.org/releases/flac/flac-1.5.0.tar.xz | tar -xJ && \
    cd flac-1.5.0 && \
    ./configure --host="${HOST}" --prefix="${PREFIX}" \
      --enable-static --disable-shared \
      --disable-programs --disable-examples --disable-xmms-plugin \
      --disable-cpplibs --disable-doxygen-docs --disable-stack-protector \
      --with-ogg="${PREFIX}" && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-flac

# 4. Static libopus + libopusfile
RUN mkdir -p /tmp/build-opus && cd /tmp/build-opus && \
    curl -fsSL https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz | tar -xz && \
    cd opus-1.5.2 && \
    ./configure --host="${HOST}" --prefix="${PREFIX}" \
      --enable-static --disable-shared \
      --disable-doc --disable-extra-programs --disable-stack-protector && \
    make -j"$(nproc)" && make install && \
    cd /tmp/build-opus && \
    curl -fsSL https://downloads.xiph.org/releases/opus/opusfile-0.12.tar.gz | tar -xz && \
    cd opusfile-0.12 && \
    ./configure --host="${HOST}" --prefix="${PREFIX}" \
      --enable-static --disable-shared \
      --disable-http --disable-examples --disable-doc && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-opus

# 5. Static libfaad2
RUN mkdir -p /tmp/build-faad && cd /tmp/build-faad && \
    curl -fsSL https://github.com/knik0/faad2/archive/refs/tags/2.11.4.tar.gz | tar -xz && \
    cd faad2-2.11.4 && \
    cmake -S . -B build \
      -DCMAKE_SYSTEM_NAME=Windows \
      -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
      -DCMAKE_C_COMPILER=${HOST}-gcc \
      -DCMAKE_RC_COMPILER=${HOST}-windres \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="${PREFIX}" \
      -DBUILD_SHARED_LIBS=OFF \
      -DFAAD_BUILD_CLI=OFF && \
    cmake --build build -j"$(nproc)" && \
    cmake --install build && \
    rm -rf /tmp/build-faad

# 6. Static libmad (64-bit portable FPM_DEFAULT for Windows LLP64)
RUN mkdir -p /tmp/build-mad && cd /tmp/build-mad && \
    curl -fsSL https://downloads.sourceforge.net/project/mad/libmad/0.15.1b/libmad-0.15.1b.tar.gz | tar -xz && \
    cd libmad-0.15.1b && \
    cp /usr/share/misc/config.sub /usr/share/misc/config.guess . && \
    sed -i 's/-fforce-mem//g' configure && \
    ./configure --host="${HOST}" --prefix="${PREFIX}" \
      --enable-static --disable-shared --enable-fpm=default && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-mad

# 7. Static libsoxr
RUN mkdir -p /tmp/build-soxr && cd /tmp/build-soxr && \
    curl -fsSL https://downloads.sourceforge.net/project/soxr/soxr-0.1.3-Source.tar.xz | tar -xJ && \
    cd soxr-0.1.3-Source && mkdir build && cd build && \
    cmake .. \
      -DCMAKE_SYSTEM_NAME=Windows \
      -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
      -DCMAKE_C_COMPILER=${HOST}-gcc \
      -DCMAKE_RC_COMPILER=${HOST}-windres \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="${PREFIX}" \
      -DBUILD_SHARED_LIBS=OFF \
      -DWITH_OPENMP=OFF \
      -DBUILD_TESTS=OFF \
      -DBUILD_EXAMPLES=OFF && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-soxr

# 8. Minimal static FFmpeg 7.1.1 (spdif muxer + audio demuxers/parsers/decoders)
RUN mkdir -p /tmp/build-ff && cd /tmp/build-ff && \
    curl -fsSL https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz | tar -xJ && \
    cd ffmpeg-7.1.1 && \
    ./configure \
      --prefix="${PREFIX}" \
      --arch=x86_64 \
      --target-os=mingw32 \
      --enable-cross-compile \
      --cross-prefix=${HOST}- \
      --enable-w32threads \
      --enable-static --disable-shared \
      --disable-programs --disable-doc --disable-network \
      --disable-avdevice --disable-swscale --disable-swresample --disable-avfilter \
      --disable-everything --disable-autodetect \
      --enable-zlib \
      --enable-muxer=spdif \
      --enable-demuxer=dts,eac3,truehd,asf,mov \
      --enable-parser=dca,mlp,ac3 \
      --enable-decoder=wmav1,wmav2,wmapro,wmalossless,alac \
      --extra-cflags="-O2" && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-ff

WORKDIR /src
EOF

echo "=== Building Docker image ${IMAGE_NAME} ==="
docker build -t "${IMAGE_NAME}" "${BUILD_DIR}"

echo "=== Cross-compiling squeezelite-win64.exe (x86_64-w64-mingw32) ==="
docker run --rm \
  -v "${SRC_DIR}:/src:ro" \
  -v "${BUILD_DIR}:/out" \
  "${IMAGE_NAME}" \
  bash -c '
    set -euo pipefail
    cp -a /src/. /tmp/src
    cd /tmp/src
    STATIC=/opt/win64-static
    make clean
    make -j"$(nproc)" \
      CC=x86_64-w64-mingw32-gcc \
      CFLAGS="-Wall -O2 -fcommon -std=gnu99 -D__USE_MINGW_ANSI_STDIO=1 -I${STATIC}/include -I${STATIC}/include/opus" \
      OPTS="-DWASAPI -DFFMPEG -DRESAMPLE -DOPUS -DDSD -DNO_MPG123 -DFLAC__NO_DLL -DLINKALL" \
      LDFLAGS="-static-libgcc" \
      LDADD="${STATIC}/lib/libavformat.a ${STATIC}/lib/libavcodec.a ${STATIC}/lib/libavutil.a ${STATIC}/lib/libFLAC.a ${STATIC}/lib/libvorbisfile.a ${STATIC}/lib/libvorbis.a ${STATIC}/lib/libopusfile.a ${STATIC}/lib/libopus.a ${STATIC}/lib/libogg.a ${STATIC}/lib/libsoxr.a ${STATIC}/lib/libfaad.a ${STATIC}/lib/libmad.a -Wl,-Bstatic -lz -lssp -Wl,-Bdynamic -lbcrypt -lole32 -lavrt -lksuser -luuid -lws2_32 -liphlpapi -lm" \
      EXECUTABLE=/out/squeezelite-win64.exe
    x86_64-w64-mingw32-strip /out/squeezelite-win64.exe
    echo "=== Build verification ==="
    file /out/squeezelite-win64.exe
    x86_64-w64-mingw32-objdump -p /out/squeezelite-win64.exe | grep "DLL Name:"
    ls -lh /out/squeezelite-win64.exe
  '

echo "=== Done: ${BUILD_DIR}/squeezelite-win64.exe ==="
