# TVSP PVR API v1

The server is provided by TV Scheduler Pro, not this repository. Implementation: [PvrApi.cs](https://github.com/JCalvi/TVSchedulerPro/blob/kodi-pvr-preview/Windows/PvrApi.cs) and [PvrLive.cs](https://github.com/JCalvi/TVSchedulerPro/blob/kodi-pvr-preview/Windows/PvrLive.cs). All requests are local HTTP, default 127.0.0.1:8421, with X-TVSP access-key header. Additional configured web credentials are not yet supported by the Kodi client. Never put access keys in URLs or logs.

| Method and path (prefix /api/pvr/v1) | Purpose |
| --- | --- |
| GET /channels | TV/radio channel metadata, numeric IDs |
| GET /epg/{channel}?start=...&end=... | EPG overlap window, Unix UTC seconds, maximum 32 days |
| GET /timers | Pending schedules, numeric IDs and status |
| POST /timers | One-off timer: channelId, title, start, end, before, after (padding minutes) |
| DELETE /timers/{id} | Cancel a waiting one-off timer |
| GET /recordings | Completed tracked recordings, opaque GUIDs |
| GET or HEAD /recordings/{id}/stream | Authenticated byte-range recording playback |
| GET /live/{channel} | Experimental live MPEG-TS, connection owns temporary live session |

The backend remains responsible for authentication, tuning, job validation, recording priority, allowed file locations and stream cleanup. This protocol is preview status and may change before the first stable release.
