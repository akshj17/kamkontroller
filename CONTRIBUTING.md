# Contributing to KamKontroller

Thank you for helping improve KamKontroller. Bug reports, fixes, documentation improvements, tests, and focused features are welcome.

## Ways to Contribute

- Report reproducible camera, capture, recording, or UI issues.
- Improve Linux/V4L2 compatibility and supported format handling.
- Improve Qt Widgets behavior and accessibility.
- Add or refine encoding and Matroska handling.
- Improve documentation and hardware-test coverage.

## Before Starting

For bugs, include:

- KamKontroller and Linux distribution versions.
- Camera model and driver name.
- The `/dev/videoN` path and the relevant format or resolution.
- Steps needed to reproduce the issue.
- Expected and actual behavior.
- Relevant output from **View > Debug console** (`F12`) or `--debug`/`--verbose`.

Do not submit private footage, personal data, or unredacted device logs. Search existing issues before opening a duplicate.

For substantial features or behavior changes, open an issue first. Changes to V4L2 controls, stream negotiation, recording formats, output paths, or Qt event behavior can affect many cameras and should be discussed before implementation.

## Development Environment

KamKontroller requires:

- Linux with V4L2 capture support
- CMake 3.21 or newer
- C99 and C++17 compilers
- Qt 6.2 or newer with Widgets
- `pkg-config`
- libjpeg-turbo 3.0 or newer
- libx264 for H.264 builds, optional at runtime and build time

Install dependencies using the distribution-specific commands in [README.md](README.md). Ensure the current user can open the camera device, typically through the `video` group.

Configure and build from the repository root:

```sh
cmake -S . -B build -G Ninja
cmake --build build
```

Launch the application:

```sh
./build/kamkontroller --debug
```

Useful development options include:

```sh
./build/kamkontroller --controls
./build/kamkontroller --auto video:5
./build/kamkontroller --auto photo:3 --screenshot /tmp/kamkontroller.png
```

If Ninja is not available, configure with another CMake generator supported by the local environment.

## Project Layout

- `src/main.cpp`: Qt application startup, command-line options, signal handling, and logging.
- `src/core/v4l2device.cpp`: V4L2 discovery, format negotiation, controls, streaming buffers, and capture devices.
- `src/core/captureengine.cpp`: capture thread, frame conversion, latest-frame slot, statistics, and recorder sink.
- `src/core/log.cpp`: application log bus and Qt logging categories.
- `src/media/pixconv.c`: C99 pixel conversion helpers.
- `src/media/encoder.cpp`: libjpeg-turbo and libx264 encoders.
- `src/media/recorder.cpp`: encoder worker thread and frame queue.
- `src/media/mkv_writer.c`: streaming Matroska muxer.
- `src/ui/`: Qt main window, preview, controls panel, and debug window.
- `tools/selftest.cpp`: real-camera end-to-end executable.

Keep capture and media code independent from Qt Widgets when practical. UI behavior belongs in `src/ui/`, while V4L2 and encoding behavior belongs in `src/core/` or `src/media/`.

## Making a Change

1. Create a focused branch.
2. Keep the pull request limited to one behavior or closely related set of improvements.
3. Follow the surrounding style: four-space indentation, descriptive names, `#pragma once` headers, and Qt camelCase APIs.
4. Keep thread ownership and synchronization explicit. Capture, UI, recorder, and encoder code have separate threads.
5. Preserve graceful shutdown and recording finalization behavior.
6. Update README or other documentation for user-visible options, requirements, defaults, or workflows.
7. Add or update hardware self-test coverage when capture or recording behavior changes.

CMake builds `kamcore` as a static library and the application with `-Wall -Wextra`. Do not introduce warnings in the default build. There is currently no CTest test registration, so test results should be reported explicitly.

## Hardware Testing

A real-camera test executable is built as `kamkontroller-selftest`:

```sh
./build/kamkontroller-selftest /dev/video0 /tmp
```

It exercises:

- Device and format enumeration.
- V4L2 control reads and writes.
- Live streaming and preview delivery.
- H.264 and MJPEG recording when available.
- Timelapse sampling.
- A live resolution switch.
- JPEG photo encoding.
- Clean stream shutdown.

The test mutates the first discovered control and restores it, and it writes multiple output files. Run it only with an appropriate test camera, and remove or isolate generated files as needed.

For UI changes, test at least:

- Camera discovery and device switching.
- Opening and closing the controls and debug panels.
- Starting and stopping every capture mode.
- Recording with both the selected camera format and available codec.
- Application shutdown during an active recording.

Useful manual commands include:

```sh
./build/kamkontroller --debug
./build/kamkontroller --controls
./build/kamkontroller --auto video:5
./build/kamkontroller --auto photo:3
./build/kamkontroller --auto timelapse:3
```

A MJPEG-only build must be able to build and run without libx264:

```sh
cmake -S . -B build-mjpeg -G Ninja -DKAM_WITH_X264=OFF
cmake --build build-mjpeg
```

If hardware testing is unavailable, state that clearly in the pull request instead of claiming it was run.

## V4L2 and Media Safety

Camera drivers can expose unusual or contradictory values. Preserve the following expectations:

- Validate negotiated dimensions and frame intervals.
- Honor read-only, inactive, grabbed, and disabled control flags.
- Avoid assuming that nominal frame rate equals delivered frame rate.
- Handle format changes and device removal while the capture thread is active.
- Keep UI access on the Qt main thread unless deliberately transferred with Qt ownership rules.
- Bound recorder memory and preserve preview responsiveness if encoding falls behind.
- Finalize Matroska files on normal stop and window shutdown.
- Do not treat corrupt or incomplete encoder input as a fatal recording failure unless the output or hardware state requires it.

## Pull Requests

A good pull request includes:

- A clear title describing the user-visible or technical change.
- The problem being solved and the approach used.
- Relevant source files or modules.
- Build commands and compiler/build type used.
- Manual test results and camera details when hardware was involved.
- Self-test output when capture or recording code changed.
- Screenshots or short recordings for meaningful UI changes, without private footage or personal information.
- A note if hardware or H.264 testing could not be completed.

Keep unrelated cleanup out of the same pull request. Before submitting, build from a clean or representative build directory and check for warnings or generated-file changes.

## Reporting Security Issues

Do not publish a security vulnerability in a public issue before maintainers have had a chance to address it. Use the repository's private security reporting channel if one is enabled. If none is available, contact a maintainer directly or open an issue with no exploit details and request a private follow-up.

## Code of Conduct

By contributing, you agree to follow the [Code of Conduct](CODE_OF_CONDUCT.md). Be constructive, respectful, and specific in code reviews and issue discussions.