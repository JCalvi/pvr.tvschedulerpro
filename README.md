# TV Scheduler Pro PVR

A native Kodi client for [TV Scheduler Pro for Windows](https://github.com/JCalvi/TVSchedulerPro). Supports Kodi 21 Omega and 22 Piers on Windows x64.

## Install

1. Install TV Scheduler Pro for Windows with PVR API v1 on the Kodi PC. Configure the channels and recording folder. Stop other TV servers using the same tuners.
2. In Kodi, add [JCalvi Kodi Repository](https://jcalvi.github.io/kodi-repo/) as a file source and install the repository ZIP. Use repository version 1.1.0 or later. Skip this step if already installed.
3. Open **Add-ons → Install from repository → JCalvi Kodi Repository → PVR clients → TV Scheduler Pro PVR → Install**. Kodi selects the matching build. No SlyGuy dependency.
4. Open **Configure → TVSP connection**. Copy the access key from the TVSP tray and enter the recorder's local port, normally **8420**. Upgrades keep existing settings, including a previously saved port of 8421. Enable the client and restart Kodi if needed.
5. Check live playback, then press **Record** and confirm the capture appears in TVSP. Play the completed recording in Kodi.

Enable **Settings → System → Add-ons → Updates → Install updates automatically** for repository updates. For manual installation choose the matching Windows ZIP from [Releases](https://github.com/JCalvi/pvr.tvschedulerpro/releases/latest) and install it directly.

## Watching and recording

- TV and radio channels, XMLTV guide and completed recordings come from TVSP.
- With the updated TVSP backend, TV → Recordings discovers existing captures (including v299), episode NFO information and local artwork, grouped by programme. With a compatible updated TVSP backend, the client subscribes to recording and timer change notifications and refreshes when notified. No periodic timer or recording-list polling. TVSP's browser schedule and recording lists also receive changes. Restart Kodi after upgrading from a backend without the notification endpoint. No separate Kodi recording folder is required.
- Keep any existing TV Shows video source using the same capture folder. The two Kodi views share the media files but maintain separate watched/resume state. Recording from Kodi uses normal TVSP paths and metadata options.
- Press Record during live TV for a fixed duration or the current programme. Kodi's recording settings determine the prompt. Recording begins at the live feed, even when viewing delayed TV.
- Schedule or edit one-off recordings from the guide or by time; extend a running recording, cancel a waiting timer or stop a running occurrence from either interface. Manage recurring rules in TVSP; Kodi can cancel or stop an individual recurring occurrence. Stopping finalizes the partial capture. Delete completed recordings permanently from Kodi after confirmation; active, playing or changed files are protected. Install the matching updated TVSP backend for these operations.
- The RAM buffer defaults to 512 MiB. Choose 0 to disable pause and rewind or up to 1024 MiB. A channel change clears the buffer. Seek times are approximate.
- One live viewer is supported. Recordings have priority and may interrupt playback when a tuner needs to retune.

## Troubleshooting

If the guide is empty, check TVSP's listings and the local port and key, then restart Kodi. The client connects to 127.0.0.1 only. The LAN HTTPS port and additional web credentials are unsupported. Keep your key out of screenshots and logs. See [testing](TESTING.md) for hardware checks.

## Architecture and build

TVSP owns capture, recordings, schedules and tuner allocation; Kodi is a thin native client. Control uses JSON over authenticated HTTP, video uses HTTP transport streams. The API is versioned at `/api/pvr/v1`. See [BUILDING.md](BUILDING.md) and [API.md](API.md).

## Licence and source

Copyright (c) 2026 John Calvi. The new client is GPL-3.0-or-later. Kodi's SDK and nlohmann/json retain their respective upstream licences; see [LICENSE](LICENSE), [THIRD_PARTY.md](THIRD_PARTY.md) and [SOURCE.md](SOURCE.md). TVSP is a separate project and is not distributed in these add-on ZIPs.
