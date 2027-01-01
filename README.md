# Squeezelite - Multichannel PCM & IEC 61937 Bitstream Passthrough Fork

This fork of [ralph-irving/squeezelite](https://github.com/ralph-irving/squeezelite) adds native support for high-bitrate multichannel LPCM (3.0 to 7.1 channels) and direct IEC 61937 HDMI bitstream passthrough for Dolby Digital Plus Atmos (`E-AC-3`), Dolby TrueHD Atmos, and DTS-HD Master Audio / Auro-3D. It operates seamlessly with Lyrion Music Server (LMS 9.0+) and the [lms-multichannel-audio](https://github.com/gorman42/lms-multichannel-audio) plugin. Verified on **LibreELEC (x86_64, Intel HDA HDMI)**, **Raspberry Pi 4/5 64-bit (piCorePlayer, `vc4hdmi`)**, and **Windows 10/11 x86_64 (WASAPI Exclusive, NVIDIA HDMI)**.

---

## Key Features

- **IEC 61937 Bitstream Passthrough:** Direct encapsulation of E-AC-3, TrueHD, and DTS-HD MA streams via FFmpeg's `spdif` muxer (`spdifenc`).
- **Persistent Muxer Architecture:** Keeps the FFmpeg `spdif` context active across natural track boundaries to eliminate AVR re-lock delay and pops during track transitions.
- **Direct TrueHD & E-AC-3 Gapless Framing:** Custom raw frame extraction from `streambuf` bypasses `libavformat` / `mlp_parser` teardown and resync drops on chapter and track boundaries, enabling gapless TrueHD Atmos and E-AC-3 Atmos playback.
- **Zero-Delay Gapless Track Transitions:** Continues writing audio immediately across `track_start` boundaries when no rate, channel, or format change delay is required, preventing 10 ms period stalls.
- **Automatic HDMI Channel Status Control:** Sets ALSA `AES0=0x06` (IEC 60958 Consumer / Non-Audio) automatically when outputting raw bitstreams, forcing HDMI receivers directly into bitstream decoding mode.
- **Multichannel LPCM Routing:** Supports bit-exact discrete 3.0–7.1 LPCM output over HDMI ALSA and Windows WASAPI Exclusive interfaces (verified 4.0, 5.1, and 7.1, including Auro-3D metadata preservation over LPCM).
- **Dynamic ALSA Channel-Map Remapping:** Queries `snd_pcm_get_chmap()` on ALSA open and dynamically remaps LPCM channels when the driver's channel order differs from CEA-861 (e.g., Raspberry Pi `vc4hdmi`), while preserving the zero-overhead fast path on standard drivers (e.g., Intel HDA).
- **Native Windows WASAPI Exclusive Backend:** Outputs bit-exact `WAVEFORMATEXTENSIBLE` multichannel LPCM (with automatic Microsoft channel-order permutation) and IEC 61937 HDMI bitstreams (`E-AC-3`, `TrueHD`, `DTS-HD MA`), bypassing the Windows shared audio mixer.
- **Comprehensive Codec Support:** Includes standard stereo and hi-res formats: FLAC, ALAC, DSD, PCM, Ogg Vorbis, Opus, WMA, MP3 (`libmad`/`libmpg123`), and AAC (`libfaad`).

---

## Architectural Modifications

| Source File | Functionality & Changes |
| :--- | :--- |
| `slimproto.c` | Registers extended opcodes (`e` for E-AC-3, `t` for TrueHD, `h` for DTS-HD MA) and handles 6ch/8ch stream allocation. |
| `output.c` | Manages multichannel buffer sizing, channel mapping, bitstream format/mode transitions, and zero-delay gapless `track_start` continuation. |
| `output_alsa.c` | Dynamically updates ALSA channel status controls (`AES0=0x06`) for non-PCM bitstreams, queries `snd_pcm_get_chmap()` for LPCM channel remapping, and handles HBR 8-channel HDMI layout. |
| `output_wasapi.c` | Implements native Windows WASAPI Exclusive output, `WAVEFORMATEXTENSIBLE` LPCM negotiation, Microsoft channel-order permutation mapping, and IEC 61937 subtype GUID negotiation (`E-AC-3`, `TrueHD`, `DTS-HD MA`). |
| `output_pack.c` | Applies dynamic multichannel LPCM channel remapping (ALSA and WASAPI Microsoft order) when `chmap_active` is enabled, keeping the standard `memcpy` fast path otherwise. |
| `ffmpeg.c` | Implements persistent `spdif` stream encapsulation with dynamic link-rate selection (`176.4`/`192` kHz), major-sync alignment on track skips, and direct `streambuf` TrueHD AU and raw E-AC-3 (`0x0B77`) frame extraction. |
| `squeezelite.h` | Header declarations for multichannel frame buffers, ALSA/WASAPI channel-map state, bitstream format flags, and codec state structs. |

---

## Pre-Built Binaries

Pre-built binaries and `SHA256SUMS.txt` are available on the [Releases](https://github.com/gorman42/squeezelite-multichannel/releases) page:

- **`squeezelite-pcp-arm64`** — Raspberry Pi 4/5 64-bit (piCorePlayer). Place at `/mnt/mmcblk0p2/tce/squeezelite-custom` (`chmod +x`), select **Custom** binary in piCorePlayer, and configure HDMI output flags below.
- **`squeezelite-libreelec-x86_64`** — LibreELEC x86_64 (Intel/AMD HDMI). Statically linked codecs and resampler with `dlopen()` FFmpeg support for LibreELEC's system FFmpeg 8.1 (`chmod +x`).
- **`squeezelite-win64.exe`** — Windows 10/11 x86_64 (WASAPI Exclusive HDMI). Standalone 64-bit executable with statically linked codecs, `libsoxr`, and minimal FFmpeg 7.1.1 `spdif` muxer (requires only built-in Windows system DLLs).

---

## Building

### Standard Linux Build

Ensure dependencies are installed (`libasound2-dev`, `libavcodec-dev`, `libavformat-dev`, `libavutil-dev`, `libflac-dev`, `libsoxr-dev`, `libmad0-dev` or `libmpg123-dev`, `libfaad-dev`):

```bash
make clean
make OPTS="-DFFMPEG -DRESAMPLE"
```

### LibreELEC Build (Static Codecs + Dynamic FFmpeg)

LibreELEC ships FFmpeg shared libraries (`libavcodec`, `libavformat`, `libavutil`) but omits several standalone codec libraries such as `libfaad.so.2`. `Makefile.libreelec` builds a self-contained x86_64 binary that statically links FLAC, Vorbis, Opus, Ogg, MAD, `libsoxr`, and `libfaad` (including native client-side AAC decoding via `faad.c`) while keeping `ffmpeg.o` in `dlopen()` mode to use LibreELEC's system FFmpeg.

1. Install static codec packages on the build host (Debian/Ubuntu/Mint):
   ```bash
   sudo apt install libasound2-dev libflac-dev libvorbis-dev libopus-dev libopusfile-dev libogg-dev libmad0-dev cmake
   ```

2. Build static `libsoxr.a` and `libfaad.a` alongside the repository (or point `SOXR_DIR` / `FAAD_DIR` to existing prefixes):
   ```bash
   # Static libfaad2
   git clone --depth 1 https://github.com/knik0/faad2.git ../faad2-src
   cmake -S ../faad2-src -B ../faad2-src/build \
     -DCMAKE_BUILD_TYPE=Release \
     -DBUILD_SHARED_LIBS=OFF \
     -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
     -DCMAKE_INSTALL_PREFIX=../faad2-static
   cmake --build ../faad2-src/build -j$(nproc)
   cmake --install ../faad2-src/build
   ```

3. Build `squeezelite` using `Makefile.libreelec` (override `FFMPEG_INC`, `SOXR_DIR`, `FAAD_DIR`, or `LIBDIR` as needed):
   ```bash
   make -f Makefile.libreelec clean
   make -f Makefile.libreelec FFMPEG_INC=../ffmpeg-master
   ```

### piCorePlayer Build (Raspberry Pi 4/5 64-bit, Docker Cross-Compile)

piCorePlayer (64-bit `aarch64`) does not ship FFmpeg or all standalone codec libraries by default. `build-pcp-arm64.sh` builds a self-contained `aarch64` binary inside a Debian Bookworm Docker container, statically linking all codecs, `libsoxr`, and a minimal FFmpeg 7.1.1 build (`spdif` muxer + required audio demuxers/parsers/decoders) while dynamically linking only standard system libraries (`libasound`, `libssl`, `libcrypto`, `libc`, `libm`).

1. Ensure Docker is installed and running on your build host.
2. Run the cross-compile script from the repository root (outputs the stripped binary to `../pcp-build/squeezelite-custom` by default, or pass custom source and output directories):
   ```bash
   ./build-pcp-arm64.sh
   # Optional: ./build-pcp-arm64.sh /path/to/squeezelite /path/to/output-dir
   ```
3. Copy `squeezelite-custom` to `/mnt/mmcblk0p2/tce/squeezelite-custom` on piCorePlayer (`chmod +x`), select **Custom** binary in the piCorePlayer web UI, and save/reboot.

### Windows 10/11 Build (64-bit WASAPI Exclusive, Docker Cross-Compile)

`build-win64.sh` cross-compiles a standalone 64-bit Windows executable (`squeezelite-win64.exe`) inside a Debian Bookworm MinGW-w64 (`x86_64-w64-mingw32-gcc`) Docker container. It statically links all audio codecs (`libFLAC`, `libvorbis`, `libopus`, `libogg`, `faad2`, `libmad`), `libsoxr`, and a minimal FFmpeg 7.1.1 build (`spdif` muxer + required audio demuxers/parsers/decoders), importing only standard Windows system DLLs.

1. Ensure Docker is installed and running on your Linux build host.
2. Run the cross-compile script from the repository root (outputs the stripped binary to `../win64-build/squeezelite-win64.exe` by default):
   ```bash
   ./build-win64.sh
   ```
3. Copy `squeezelite-win64.exe` to your Windows 10/11 machine and ensure **Exclusive Mode** (*"Allow applications to take exclusive control of this device"*) is enabled on your HDMI AVR playback endpoint in Windows Sound settings (`mmsys.cpl`).

### Build Flags

Standard Squeezelite Makefile flags apply:
- `-DFFMPEG`: Enables FFmpeg decoding and bitstream `spdif` encapsulation.
- `-DALSA`: Enables ALSA hardware output driver with HDMI `AES0` controls.
- `-DWASAPI`: Enables native Windows WASAPI Exclusive output driver for bit-exact multichannel LPCM and IEC 61937 HDMI bitstreams.
- `-DRESAMPLE`: Enables client-side SoX resampling (`libsoxr`) for `-R` / `-u` flags (e.g., locked sample-rate pipelines such as CamillaDSP).
- `-DMAD` / `-DFAAD`: Enable MP3 and AAC decoding libraries.
- `-DLINKALL`: Statically links codec libraries instead of loading them via `dlopen()`.

---

## Command Line Usage Notes

When outputting bitstreams or multichannel PCM over HDMI, target the HDMI ALSA device (`hdmi:CARD=X,DEV=Y` or `hdmi:CARD=vc4hdmi0`) to bypass ALSA software mixing (`dmix`) and ensure proper IEC958 channel status control:

```bash
# List available ALSA output devices
squeezelite -L

# Raspberry Pi 4/5 (piCorePlayer, vc4hdmi0)
squeezelite-custom -o hdmi:CARD=vc4hdmi0 -a 80::32:0 -b 8192:16384 -h 750

# LibreELEC (Intel HDA HDMI)
squeezelite -o hdmi:CARD=PCH,DEV=0 -b 8192:16384 -h 750
```

On Windows 10/11 (WASAPI Exclusive), list endpoints with `-l` and pass either the numeric endpoint index (e.g., `-o 0`) or a device-name substring (e.g., `-o "DENON-AVR"`, omitting the `"0 - "` prefix printed by `-l`):

```powershell
# List active WASAPI output endpoints and indices
.\squeezelite-win64.exe -l

# Windows 10/11 (WASAPI Exclusive over HDMI by endpoint index or name substring)
.\squeezelite-win64.exe -o 0 -b 8192:16384 -h 750 -n "Squeezelite-Win10"
```

---

## License

This software is released under the GNU General Public License v3 (GPLv3).
