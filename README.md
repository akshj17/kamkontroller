# KamKontroller

KamKontroller is a Linux desktop camera console for V4L2 cameras. It brings a live preview,
camera controls, video recording, still photos, and timelapse capture into one Qt application.
Controls, formats, and menu values are read from the selected device at runtime, so the interface
follows what each camera actually exposes.

## What It Does

- Discovers V4L2 capture devices and picks up cameras as they are plugged in.
- Shows a live preview that **keeps running at full frame rate while recording**.
- Reads and adjusts every control the driver reports (sliders, menus, toggles, buttons), and keeps
  dependent controls in sync, e.g. turning auto exposure on greys out manual exposure.
- Lets you pick the camera's pixel format, resolution, and frame rate.
- Records H.264 (or MJPEG) video, takes JPEG photos, and records timelapses with a configurable
  interval.
- Includes a debug console with live pipeline statistics and the full application log.

## How It Works

KamKontroller talks to the camera directly through the V4L2 kernel API. It uses no FFmpeg,
GStreamer, or `v4l2-ctl`.

```
camera ──mmap──▶ capture thread ──▶ latest-frame slot ──▶ preview (UI thread)
                     │
                     └──▶ recorder queue ──▶ encoder thread (x264 / libjpeg-turbo) ──▶ .mkv
```

A single capture thread owns the stream and hands every frame to both the preview and the
recorder, the way OBS does, so starting a recording never pauses the preview. The encoder runs on
its own thread behind a bounded queue. If it ever falls behind it drops frames, and the drops show
up in the debug console instead of stalling capture.

Recordings are written as Matroska (`.mkv`) by a small built-in muxer. The file is flushed every
two seconds and stays playable even if the app or the machine dies mid-recording.

## Requirements

- Linux with a V4L2-compatible camera
- CMake 3.21 or newer, a C99 and C++17 compiler, and `pkg-config`
- Qt 6.2 or newer (Widgets)
- libjpeg-turbo 3.0 or newer (`libturbojpeg`)
- libx264, optional; without it, video is recorded as MJPEG

On Arch Linux: `pacman -S cmake qt6-base libjpeg-turbo x264`. On Debian/Ubuntu:
`apt install cmake qt6-base-dev libturbojpeg0-dev libx264-dev pkg-config`.

Camera access usually requires membership in the `video` group. Log out and back in after
changing group membership.

## Build and Run

```sh
cmake -S . -B build -G Ninja
cmake --build build
./build/kamkontroller
```

Command-line options:

| Option | Purpose |
| --- | --- |
| `--debug`, `-d` | Open the debug console at startup and enable verbose logging |
| `--verbose` | Verbose logging to stderr |
| `--controls` | Open the controls panel at startup |
| `--screenshot FILE` | Save a screenshot of the window and exit (testing) |
| `--auto MODE:SECONDS` | Click capture in `video`, `photo` or `timelapse` mode, stop, and quit (testing) |

`KAM_DEBUG=1` in the environment has the same effect as `--debug`.

A headless end-to-end test runs against a real camera. It checks streaming, controls, recording
in each codec, timelapse, photos, and a live resolution switch, and that the preview keeps
running while recording:

```sh
./build/kamkontroller-selftest /dev/video0 /tmp
```

## Using KamKontroller

1. Pick a camera at the top. New cameras appear automatically, and **Scan** forces a rescan.
2. Open **Controls** (Ctrl+K) to adjust image controls or the stream format. Press Esc or **Close**
   to hide the panel. **Reset defaults** restores the driver's defaults.
3. Choose **Video**, **Photo**, or **Timelapse** and press the capture button (or Space).
4. **Settings > Video codec** switches between H.264 (small files) and MJPEG (lowest CPU).
5. **Settings > Default save location...** sets one folder for all captures. This persists.
6. **View > Debug console** (F12) shows logs and live stats. **View > Stream statistics overlay**
   (Ctrl+I) draws them on the preview.

By default, captures are placed in `~/kamkontroller/videos`, `~/kamkontroller/pictures`, or
`~/kamkontroller/timelapse`, depending on the capture type.

## Troubleshooting

- **No camera appears:** check that the camera shows up as `/dev/video*` and that your user can
  open it (usually through the `video` group).
- **"Device or resource busy":** another application (browser, video call) is using the camera.
- **"Not enough USB bandwidth":** choose a lower resolution, or MJPEG, in the controls panel.
- **Low frame rate in dim light:** many webcams lengthen exposure in low light and drop to around
  7–15 fps. Add light, or turn off the exposure "dynamic framerate" control if the camera has one.
  The debug console shows the real capture rate.
- **Anything else:** open the debug console (F12), reproduce the problem, and use **Copy all**
  when reporting it.

## Contributing

Bug reports, fixes, and focused improvements are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md)
before opening a pull request. By participating, you agree to follow the
[Code of Conduct](CODE_OF_CONDUCT.md).

## License

KamKontroller is distributed under the GNU General Public License, version 3 only. See
[LICENSE](LICENSE) for the complete license text.