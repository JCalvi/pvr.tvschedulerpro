# TV Scheduler Pro PVR

A native Kodi PVR client for [TV Scheduler Pro for Windows](https://github.com/JCalvi/TVSchedulerPro), by John Calvi.

**Status: experimental 0.1.1 preview.** The original Kodi 21 (Omega) and Kodi 22 (Piers) Windows x64 builds and backend self-tests passed in the [original combined build](https://github.com/JCalvi/TVSchedulerPro/actions/runs/49796144959). Physical tuner testing is pending. This is not yet a stable release.

## Features

- TV and radio channel lists and XMLTV electronic programme guide.
- One-off recording timers; display of existing TVSP-managed timers.
- Completed, tracked recordings and seekable HTTP playback.
- Experimental live MPEG-TS streaming through TVSP's existing multiplex-sharing tuner allocator.
- Scheduled recordings take precedence over live viewing when tuner capacity is exhausted.
- Native C++ add-on; no separate runtime download, Java, or bundled TV server.

Timeshifting, recording deletion, timer editing, series-rule editing, channel groups, remote clients and automatic refresh notifications remain future work. Live playback is limited to one viewer, a temporary capture of up to 4 GiB or two hours and a 5 GiB free-disk reserve. These are preview limits, not guarantees of uninterrupted viewing.

## Install and test

1. Back up TVSP's application and data, and stop it outside recording hours.
2. Install a current [TVSP Windows build](https://github.com/JCalvi/TVSchedulerPro/actions/workflows/windows.yml) containing PVR API v1 (main commit 30c5b389be12fdfbce8d0d29633048aef7ac0920 or later). The separate backend preview is no longer needed.
3. Disable any other Kodi PVR client that uses the same physical tuners.
4. Download the appropriate Windows x64 add-on artifact from a successful [client build](https://github.com/JCalvi/pvr.tvschedulerpro/actions/workflows/windows.yml). Extract the outer artifact ZIP and install the inner add-on ZIP using Kodi's Install from zip file.
5. Configure the add-on with the TVSP access key (copy it from the TVSP tray) and port, default 8421. The preview is loopback-only; additional web username/password authentication is not yet supported.

Test channels, guide, timer creation/cancellation, recording playback/seek, live playback/channel changes and tuner release. See [TESTING.md](TESTING.md). Do not rely on this preview for important recordings.

## Architecture and build

TVSP owns capture, recordings, schedules and tuner allocation; Kodi is a thin native client. Control uses JSON over authenticated HTTP, video uses HTTP transport streams. The API is versioned at `/api/pvr/v1`. See [BUILDING.md](BUILDING.md) and [API.md](API.md).

## Licence and source

Copyright (c) 2026 John Calvi. The new client is GPL-3.0-or-later. Kodi's SDK and nlohmann/json retain their respective upstream licences; see [LICENSE](LICENSE), [THIRD_PARTY.md](THIRD_PARTY.md) and [SOURCE.md](SOURCE.md). TVSP is a separate project and is not distributed in these add-on ZIPs.

If upgrading from 0.1.0, exit Kodi completely first. If it crashes during startup, move the old pvr.tvschedulerpro directory out of Kodi's addons folder before restarting and installing the matching 0.1.1 ZIP. Keep userdata/addon_data intact. Do not delete other PVR add-ons or databases.
