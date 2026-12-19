# TVSP PVR API v1

The server is provided by TV Scheduler Pro, not this repository. Implementation: [PvrApi.cs](https://github.com/JCalvi/TVSchedulerPro/blob/main/Windows/PvrApi.cs) and [PvrLive.cs](https://github.com/JCalvi/TVSchedulerPro/blob/main/Windows/PvrLive.cs). All requests are local HTTP, default 127.0.0.1:8420, with X-TVSP access-key header. Additional configured web credentials are not yet supported by the Kodi client. Never put access keys in URLs or logs.

| Method and path (prefix /api/pvr/v1) | Purpose |
| --- | --- |
| GET /channels | TV/radio channel metadata, numeric IDs |
| GET /epg/{channel}?start=...&end=... | EPG overlap window, Unix UTC seconds, maximum 32 days |
| GET /timers | Pending schedules, numeric IDs and status |
| POST /timers | One-off timer: channelId, title, start, end, before, after (padding minutes) |
| PUT /timers/{id} | Edit one-off timer or adjust a running recording's end; same body as POST |
| DELETE /timers/{id} | Cancel a waiting timer or stop its running occurrence, without deleting recurring rules |
| GET /recordings | Completed captures in configured folders, opaque GUIDs |
| GET /recordings/events | Authenticated persistent text stream, sends newline-delimited `recordings` and `timers` on connection and corresponding changes |
| DELETE /recordings/{id}?revision=... | Permanently delete a completed recording with its current revision; 409 if changed or in use |
| GET or HEAD /recordings/{id}/stream | Authenticated byte-range recording playback |
| GET /live/{channel} | Live MPEG-TS, connection owns temporary live session |

Recording rows retain the original v1 fields and may also include `episodeTitle`, `series`, `season`, `episode` and `artwork` (verified local image path; no access key). Kodi 1.0.2 handles missing optional fields from older backends. The backend assigns stable path-based recording GUIDs; legacy job GUIDs are accepted for playback while their history exists. Listing excludes active or still-changing files and includes a `revision` token for safe explicit deletion. Discovery does not grant automatic retention ownership. A running stop finalizes the partial recording; repeated stop/deletion requests after completion are harmless. A recurring timer may be stopped or cancelled as an occurrence, while its recurring rule is edited in TVSP.

The recording event stream stays open while idle. The client reconnects after connection loss with bounded exponential backoff and does not issue periodic catalogue requests. An older backend returning HTTP 404 disables the subscription until the add-on restarts; normal catalogue requests still work.

The backend remains responsible for authentication, tuning, job validation, recording priority, allowed file locations and stream cleanup.
