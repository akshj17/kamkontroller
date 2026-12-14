# KamKontroller

KamKontroller is a Linux desktop camera application for V4L2 capture devices. It combines live preview, camera controls, video recording, still photography, and timelapse capture in a Qt 6 interface.

The application is native to Linux and communicates directly with the V4L2 kernel API. It does not require FFmpeg or GStreamer.

## Features

- Discovers streaming V4L2 video capture devices and detects newly connected cameras.
- Shows a live preview while recording.
- Enumerates and edits supported integer, integer64, boolean, menu, integer-menu, button, and bitmask controls.
- Displays the stream format, resolution, and frame interval exposed by the camera.
- Supports switching formats and resolutions while the stream is running.
- Records Matroska (`.mkv`) video using H.264 or MJPEG.
- Captures JPEG photos.
- Captures timelapses at a configurable interval, then plays them back at 24 fps.
- Keeps an in-app debug log with live capture and encoder statistics.

## Architecture

KamKontroller is divided into a small, GUI-independent core and a Qt Widgets UI:

- `src/core/` owns V4L2 device access, streaming, frame conversion, capture statistics, and logging.
- `src/media/` contains pixel conversion, H.264/MJPEG encoders, the recorder, and the built-in Matroska writer.
- `src/ui/` contains the main window, preview, controls panel, and debug window.
- `tools/selftest.cpp` provides a real-camera end-to-end self-test executable.

The capture thread owns the V4L2 stream and keeps the latest frame available for preview rendering. When recording is active, the same capture frames are forwarded to a separate recorder thread. The recorder has a byte-bounded queue of approximately 192 MiB and may drop queued frames if encoding falls behind, rather than blocking camera capture.

`src/media/mkv_writer.c` is a built-in streaming Matroska muxer for a single video track. Video files are periodically flushed and include a duration and seek index during normal shutdown.

## Supported Capture Formats

The V4L2 device wrapper can enumerate and convert the following formats:

- YUYV
- UYVY
- MJPEG/JPEG
- NV12
- NV21
- YUV420
- RGB24
- BGR24
- GREY

The recorder uses the original MJPEG or supported YUV data when that avoids an extra conversion; otherwise it encodes from the preview image.

## Platform Support

- Linux uses native V4L2 capture, format negotiation, and camera controls.
- Windows and macOS use Qt Multimedia for discovery and capture.
- Native V4L2 controls are unavailable outside Linux.

## Requirements

- Linux with a V4L2 streaming video-capture device
- CMake 3.21 or newer
- A C99 compiler and C++17 compiler
- `pkg-config`
- Qt 6.2 or newer, Widgets module
- libjpeg-turbo 3.0 or newer (`libturbojpeg`)
- libx264, optional for H.264 recording

A typical Arch Linux setup is:

```sh
sudo pacman -S cmake ninja qt6-base libjpeg-turbo x264 pkgconf
```

A typical Debian/Ubuntu setup is:

```sh
sudo apt install cmake ninja-build qt6-base-dev libturbojpeg0-dev libx264-dev pkg-config
```

Install the appropriate Linux video group setup for your distribution if `/dev/videoN` is not accessible. The user commonly needs to belong to the `video` group; log out and back in after membership changes.

## Windows

Install Qt 6.2+ (Widgets and Multimedia), CMake, Ninja, and Visual Studio 2022, then build through a vcpkg toolchain:

```powershell
vcpkg install qtbase qtmultimedia libjpeg-turbo x264
cmake -S . -B build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build
```

Grant camera privacy permission in Windows Settings.

## macOS

```sh
brew install cmake ninja qt libjpeg-turbo x264 pkg-config
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
```

Grant Camera permission in **System Settings > Privacy & Security > Camera**.

## Build

```sh
cmake -S . -B build -G Ninja
cmake --build build
```

CMake defaults to `RelWithDebInfo` if no build type is selected. H.264 support is enabled when `KAM_WITH_X264=ON` and libx264 is found. If libx264 is unavailable, the build remains usable with MJPEG recording.

To explicitly disable the optional H.264 dependency:

```sh
cmake -S . -B build -G Ninja -DKAM_WITH_X264=OFF
cmake --build build
```

A build produces:

- `build/kamkontroller` — the Qt application
- `build/kamkontroller-selftest` — the hardware end-to-end test executable

Install only the application with:

```sh
cmake --install build --prefix ~/.local
```

## Run

```sh
./build/kamkontroller
```

Command-line options:

| Option | Purpose |
| --- | --- |
| `-d`, `--debug` | Open the debug window at startup and enable verbose logging |
| `--verbose` | Send verbose application logging to stderr |
| `--controls` | Open the camera controls panel at startup |
| `--screenshot FILE` | Save a screenshot of the main window and visible tool windows, then exit |
| `--screenshot-delay MS` | Wait time before `--screenshot`; defaults to 2500 ms |
| `--auto MODE:SECONDS` | Exercise `video`, `photo`, or `timelapse` capture through the real UI and exit |
| `--help`, `--version` | Display Qt command help or version information |

`KAM_DEBUG=1` has the same effect as `--debug`.

For example:

```sh
./build/kamkontroller --debug --controls
./build/kamkontroller --auto video:5 --screenshot /tmp/kamkontroller.png
```

## Using the Application

1. Select a camera in the device picker at the top of the main window. Cameras are rescanned automatically.
2. Open **Controls** with the `Ctrl+K` shortcut to inspect stream formats and V4L2 controls.
3. In the controls panel, choose a format, resolution, and frame interval, or adjust controls reported by the driver.
4. Choose **Video**, **Photo**, or **Timelapse**.
5. Start capture with the capture button or the `Space` shortcut.
6. Open **View > Debug console** with `F12`, or enable the stream statistics overlay with `Ctrl+I`.

Controls marked read-only or inactive by the V4L2 driver are not editable. Dependent controls remain synchronized when the driver emits control-change events or is polled again. **Reset defaults** restores writable controls to the defaults reported by the driver.

### Output locations

By default, captures are written below the user's home directory:

- Videos: `~/kamkontroller/videos/`
- Photos: `~/kamkontroller/pictures/`
- Timelapses: `~/kamkontroller/timelapse/`

**Settings > Default save location...** replaces these category-specific defaults with one shared folder for every capture mode. The selected folder is persisted in Qt `QSettings`.

Names follow `kamkontroller_yyyyMMdd_hhmmss`, with `_2`, `_3`, and later numeric suffixes for collisions:

- Video and timelapse: `.mkv`
- Photo: `.jpg`

## Video and Timelapse Behavior

**Video** uses the camera timestamp origin and writes the continuous captured stream to Matroska.

**Timelapse** uses the configured interval from 0.1 to 3600 seconds. It samples frames on that interval and writes synthetic timestamps that play back at 24 fps.

**Settings > Video codec** chooses H.264 or MJPEG. H.264 uses libx264 and produces smaller files. MJPEG uses libjpeg-turbo and is generally lower in complexity. H.264 is unavailable and disabled in builds where libx264 was not found.

## Hardware Self-Test

The project includes a real-hardware, headless end-to-end executable. It is not currently registered with CTest, but it should be run when changing capture or recording code.

```sh
./build/kamkontroller-selftest /dev/video0 /tmp
```

The test:

- Enumerates devices, formats, sizes, frame intervals, and controls.
- Opens a streaming V4L2 device.
- Verifies control set/read behavior.
- Checks preview continuity while recording.
- Records short H.264 and MJPEG videos when supported.
- Records a timelapse.
- Exercises a live resolution switch.
- Encodes a JPEG photo.
- Checks that the stream stops cleanly.

Its first discovered control is briefly modified and restored, so hardware availability and write permissions are important. The test writes files to the supplied output directory.

## Troubleshooting

- **No camera is listed:** verify `/dev/video*`, V4L2 streaming support, and camera permissions.
- **Device or resource busy:** close applications or browser tabs that currently own the camera.
- **USB bandwidth errors or low resolution:** select a lower resolution or MJPEG in the controls panel.
- **Low measured frame rate:** UVC cameras often extend exposure in dim light and may deliver only 7–15 fps. Improve lighting or disable a camera-specific dynamic-framerate control if exposed.
- **An unsupported control cannot be changed:** some controls are read-only, inactive, grabbed, or disabled by the driver.
- **No H.264 option:** install libx264 and rebuild with `KAM_WITH_X264=ON`.
- **Crashes or corrupt output:** open the debug window with `F12`, reproduce the issue, and copy the relevant log section for a report.

## Contributing

Bug reports, fixes, documentation improvements, and focused features are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) and follow the [Code of Conduct](CODE_OF_CONDUCT.md).

## License

KamKontroller is licensed under the GNU General Public License version 3 only. See [LICENSE](LICENSE).