# Changelog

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
