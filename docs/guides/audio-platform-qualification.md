# Audio platform qualification

AUD-010.10 tracks the path from an imported WAV to monitored playback. A pass applies only to the backend and build shown in its row.

| Platform | Output | Build | Evidence | Limits |
| --- | --- | --- | --- | --- |
| Debian 13, x86-64 | Null | GCC 14.2, Release | HoroAudioCookTests, archived stereo WAV, 48 kHz, 16-frame callback | CPU playback only. No driver, acoustic output or device timing measurement. |
| Linux | PipeWire | Pending native qualification | Virtual devices can exercise the backend separately | Physical routing and recovery remain unverified. |
| Windows | WASAPI | Pending native qualification | Requires a Windows run | Device switching and invalidation remain unverified. |
| macOS | Core Audio | Pending native qualification | Requires a macOS run | Device changes remain unverified. |

## Reproduce the Null check

From a configured Release build directory with tests enabled, run the following commands.

```sh
cmake --build . --target HoroAudioCookTests
./tests/HoroAudioCookTests "An archived stereo WAV*"
```

The test decodes four stereo frames across two cooked chunks. It compares both output channels sample by sample, including the silent tail and the next callback. The profiler must publish current fill ratios of 1, 0 and 0, with no underruns at natural end. Shutdown must release the archive provider and stream reservations.

This fixture exercises the frontend and mixer with stereo input. Spatial scene rendering, hardware latency and live route changes need separate evidence before the platform can be marked fully qualified.
