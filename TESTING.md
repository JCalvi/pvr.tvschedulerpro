# Release validation

Use a spare machine or test outside recording hours. Back up TVSP settings and recording folders. The initial build passed the existing backend tests and PVR ID, UTC guide and actual-written-byte offset tests; neither live tuner behaviour nor Kodi playback has been confirmed on hardware.

- Check Kodi 21 and 22 load the matching add-on and reject an invalid key.
- Check TV/radio channels, EPG times (including daylight saving), timer creation and cancellation, completed recordings and seek.
- Test live playback on several channels, switching on the same and different frequencies, exit Kodi and verify the live consumer and unused producer close.
- Test watching during an existing recording and starting a scheduled recording when tuners are exhausted. Confirm the recording has priority and is playable.
- Verify that disconnects, no-data conditions, buffer limit and service shutdown release the tuner and remove temporary capture files.
- Review Kodi and TVSP logs before relying on recordings.

Report Kodi version, backend/client commit, steps, tuner type and relevant logs with credentials removed.

CI checks actual DLL ABI exports against the manifest; a successful ABI check alone does not prove crash-free initialization.

## RAM timeshift

Use the previously tested fast-live backend. Verify cold and same-multiplex timings against 0.1.1, pause for 30 seconds, resume, seek backwards and forwards, and return to live. Test a 64 MiB buffer until it wraps, and ensure expired history cannot be read. Test channel changes during pause and simultaneous scheduled recording. Set 0 to compare nonseekable playback. Review Kodi log for ring overrun, seek errors, or decoder restarts. CI tests the ring independently; actual Kodi seeking and picture latency require a physical test.

## connection settings

With a fresh profile check that Port shows 8420. Enter the access key and verify guide, live TV and recording playback against Windows build 104. Repeat with a custom port on both ends and confirm the saved value survives a restart.

## live Record

On both Kodi versions, press Record during playback. Try a fixed duration with and without guide data, then Record current programme partway through a show. Verify one TVSP schedule on the watched channel, correct end time, transition to Recording in both apps, a growing capture file and playable output after completion. Repeat after changing multiplex. A retuned tuner may restart playback when TVSP gives recording priority. Recording starts at the live feed, excluding buffered history. Confirm a future guide timer remains scheduled and cancellable.

## Shared capture catalogue

With the updated backend, use a folder containing existing legacy recordings, episode NFOs and artwork. Check TV → Recordings grouping, title, episode, artwork, playback and seek. Add/remove a completed file and verify that TVSP pushes a recording update (external file changes may settle for about 11 seconds). Verify that an idle subscription makes no periodic recording-list requests, and that unplugging/restarting TVSP reconnects once available. Test Kodi exit while the subscription is idle. Confirm an active capture and temporary live buffer do not appear. Create a recording from Kodi and verify the normal TVSP filename, metadata and existing Kodi TV Shows source. Confirm the client still connects to an older backend without the optional recording fields.

- Stop a Kodi-started one-off recording from TVSP's keyboard interface. Verify Kodi clears its recording indicator automatically and the partial capture plays. Repeat with Kodi's Stop recording action.
- Delete disposable completed legacy and new captures from Kodi and TVSP's keyboard Recordings menu; verify both views update, and playing or changed files are protected.

- Edit an upcoming one-off timer in Kodi, extend a running one-off capture, skip one recurring occurrence and confirm the next occurrence survives. Cancel an Auto-Add occurrence and rescan; it must not return. Open the TVSP schedule and recordings lists before the Kodi operations to verify pushed updates. Disconnect and reconnect Kodi and verify convergence without periodic refreshes.
