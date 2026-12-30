# Changelog

## 1.0.5

- Build both Kodi 21 and Kodi 22 Windows x64 packages with Visual Studio 2026, MSVC v145 and CMake 4.2 or later. Reject unexpected toolsets and architectures during configuration.
- Keep the existing Kodi SDK revisions, static C++ runtime and TVSP connection settings.

## 1.0.4

- Enable confirmed removal of completed recordings with a compatible TVSP backend.
- Edit one-off timers and extend running captures, stop or cancel individual occurrences, and receive pushed timer updates from TVSP without polling.
- Refresh after stale or repeated actions; TVSP web lists also receive event updates.

## 1.0.3

- Replace periodic recording list refresh with authenticated TVSP recording-change notifications.
- Verify fragmented notifications and cancellation while the server connection is idle.

## 1.0.2

- Automatically refresh TV recordings and display episode details, programme grouping and artwork from the updated TVSP catalogue.
- Continue supporting older API v1 servers.

## 1.0.1

- Use 1024 × 1024 TV and stopwatch artwork for high-resolution Kodi screens.

## 1.0.0 — First repository release

- Provide separate Windows x64 builds for Kodi 21 and 22 with the TVSP Modern icon and connection help.
- Keep existing settings and include live TV, RAM timeshift, guide, instant and scheduled recording, and recorded playback.
- Link the C++ runtime statically and report HTTP errors without logging credentials.
- Exercise the native HTTP transport against a loopback recorder and verify both packages and corresponding source before publishing.

## 0.1.4 — Live TV recording

- Convert Kodi's instant start marker to UTC and preserve the requested end.
- Offer a programme timer for Record current programme and guide recordings.
- Refresh timer state while TVSP starts capture. Active captures remain managed by TVSP.

## 0.1.3 — Recorder port update

- Default to local port 8420 in Kodi settings and the native client to match TV Scheduler Pro Windows build 104. Explicit port settings still take precedence.

## 0.1.2 — RAM timeshift preview

- Continuously drain the selected live stream in a dedicated reader; playback and pause/seek use a bounded, lazily allocated client-side RAM ring.
- Configurable RAM limit (512 MiB default, 0 disables, 1024 MiB maximum), approximate retained time window, explicit handling of expired data.
- Synthetic ring tests for wrapping, seeks, expiry and cross-boundary reads, plus existing ABI checks for Kodi 21/22.
- No backend or API changes. Keyframe-aware startup, persistent retune, and disk extension are deferred; real Kodi pause/seek integration needs testing.

## 0.1.1 — ABI compatibility correction

- Declare Kodi global and PVR binary API interfaces at compile time, matching the working MediaPortal client.
- Verify the built DLL's exported API versions against the generated manifest for both targets before packaging.
- Guard instance creation and update installation instructions for the integrated TVSP main branch backend.
- Runtime crash resolution still requires testing in Kodi.

## 0.1.0 — experimental preview

- Independent native Kodi 21/22 Windows x64 client, migrated from the TVSP PVR preview branch.
- Channel and guide import, one-off timers, completed recording playback and seek.
- Experimental single-viewer live MPEG-TS and shared tuner allocation with recording priority.
- Separate CI and corresponding source/licence packaging. No stable publication until physical tests pass.
