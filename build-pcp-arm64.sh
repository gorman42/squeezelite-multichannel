#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="${1:-${SCRIPT_DIR}}"
BUILD_DIR="${2:-${SRC_DIR}/../pcp-build}"
IMAGE_NAME="squeezelite-pcp-arm64"

if [ ! -f "${SRC_DIR}/Makefile" ]; then
    echo "ERROR: Squeezelite source not found at ${SRC_DIR}" >&2
    exit 1
fi

mkdir -p "${BUILD_DIR}"

cat <<'EOF' > "${BUILD_DIR}/Dockerfile"
FROM debian:bookworm

ENV DEBIAN_FRONTEND=noninteractive

RUN dpkg --add-architecture arm64 && \
    apt-get update && \
    apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config ca-certificates curl xz-utils file \
      gcc-aarch64-linux-gnu g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
      libasound2-dev:arm64 \
      libflac-dev:arm64 \
      libvorbis-dev:arm64 \
      libopusfile-dev:arm64 \
      libopus-dev:arm64 \
      libogg-dev:arm64 \
      libmad0-dev:arm64 \
      libfaad-dev:arm64 \
      libssl-dev:arm64 \
      zlib1g-dev:arm64 && \
    rm -rf /var/lib/apt/lists/*

# Build static libsoxr.a for aarch64
RUN mkdir -p /opt/arm64-static /tmp/build-soxr && cd /tmp/build-soxr && \
    curl -fsSL https://downloads.sourceforge.net/project/soxr/soxr-0.1.3-Source.tar.xz | tar -xJ && \
    cd soxr-0.1.3-Source && mkdir build && cd build && \
    cmake .. \
      -DCMAKE_SYSTEM_NAME=Linux \
      -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
      -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
      -DCMAKE_INSTALL_PREFIX=/opt/arm64-static \
      -DBUILD_SHARED_LIBS=OFF \
      -DWITH_OPENMP=OFF \
      -DBUILD_TESTS=OFF \
      -DBUILD_EXAMPLES=OFF && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-soxr

# Build minimal static FFmpeg (spdif muxer + audio demuxers/parsers/decoders used by ffmpeg.c)
RUN mkdir -p /tmp/build-ff && cd /tmp/build-ff && \
    curl -fsSL https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz | tar -xJ && \
    cd ffmpeg-7.1.1 && \
    ./configure \
      --prefix=/opt/arm64-static \
      --arch=aarch64 \
      --target-os=linux \
      --enable-cross-compile \
      --cross-prefix=aarch64-linux-gnu- \
      --enable-static --disable-shared \
      --disable-programs --disable-doc --disable-network \
      --disable-avdevice --disable-swscale --disable-swresample --disable-avfilter \
      --disable-everything --disable-autodetect \
      --enable-muxer=spdif \
      --enable-demuxer=dts,eac3,truehd,asf,mov \
      --enable-parser=dca,mlp,ac3 \
      --enable-decoder=wmav1,wmav2,wmapro,wmalossless,alac \
      --extra-cflags="-O2 -fPIC" && \
    make -j"$(nproc)" && make install && \
    rm -rf /tmp/build-ff

WORKDIR /src
EOF

echo "=== Building Docker image ${IMAGE_NAME} ==="
docker build -t "${IMAGE_NAME}" "${BUILD_DIR}"

echo "=== Cross-compiling squeezelite-custom (aarch64) ==="
docker run --rm \
  -v "${SRC_DIR}:/src:ro" \
  -v "${BUILD_DIR}:/out" \
  "${IMAGE_NAME}" \
  bash -c '
    set -euo pipefail
    cp -a /src/. /tmp/src
    cd /tmp/src
    LIBDIR=/usr/lib/aarch64-linux-gnu
    STATIC=/opt/arm64-static
    make clean
    make -j"$(nproc)" \
      CC=aarch64-linux-gnu-gcc \
      CFLAGS="-Wall -fPIC -O2 -fcommon -std=gnu99 -I${STATIC}/include -I/usr/include/opus" \
      OPTS="-DFFMPEG -DRESAMPLE -DOPUS -DVISEXPORT -DDSD -DUSE_SSL -DNO_MPG123 -DLINKALL" \
      LDADD="${STATIC}/lib/libavformat.a ${STATIC}/lib/libavcodec.a ${STATIC}/lib/libavutil.a ${LIBDIR}/libFLAC.a ${LIBDIR}/libvorbisfile.a ${LIBDIR}/libvorbis.a ${LIBDIR}/libopusfile.a ${LIBDIR}/libopus.a ${LIBDIR}/libogg.a ${STATIC}/lib/libsoxr.a ${LIBDIR}/libfaad.a ${LIBDIR}/libmad.a -lssl -lcrypto -lasound -lpthread -lm -lrt -ldl" \
      EXECUTABLE=/out/squeezelite-custom
    aarch64-linux-gnu-strip /out/squeezelite-custom
    echo "=== Build verification ==="
    file /out/squeezelite-custom
    aarch64-linux-gnu-readelf -d /out/squeezelite-custom | grep NEEDED
    ls -lh /out/squeezelite-custom
  '

echo "=== Done: ${BUILD_DIR}/squeezelite-custom ==="
