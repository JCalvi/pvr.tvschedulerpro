# Corresponding source

The client is developed at https://github.com/JCalvi/pvr.tvschedulerpro. The preview originated in TVSP at commit bdb5b3d9577ad82cf9e35a41e3d42117b772e667. The complete local source and build scripts are in this repository; each build produces a source ZIP and checksum for its exact commit. The package includes the revision in SOURCE_REVISION.txt.

Pinned build dependencies (unmodified):

- Kodi 21 SDK: https://github.com/xbmc/xbmc/tree/a3a448d26b8d560a65655dab2cd122994dc4e146/xbmc/addons/kodi-dev-kit
- Kodi 22 SDK: https://github.com/xbmc/xbmc/tree/1ca8866afdedd2784a25258988ac11ff9c1ec79b/xbmc/addons/kodi-dev-kit
- nlohmann/json v3.11.3: https://github.com/nlohmann/json/tree/9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03

See BUILDING.md for instructions. The independently distributed backend source is at https://github.com/JCalvi/TVSchedulerPro/tree/kodi-pvr-preview. No backend binaries are shipped by this repository.
