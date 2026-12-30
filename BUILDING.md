# Building the Windows client

Requirements: Visual Studio 2026 with Desktop development with C++, MSVC v145, Windows SDK, CMake 4.2+, Python 3.12 and Git. The client uses WinHTTP and Kodi's VFS; no additional runtime download is needed. Run in a fresh checkout:

```powershell
python build.py 21
```

Use `22` in a separate fresh checkout for Kodi 22. The script fetches exact SDK and JSON dependency revisions, compiles x64 Release with /WX, generates the Kodi manifest using that SDK's API versions and writes the add-on ZIP and SHA-256 checksum in dist. Deprecation warnings from legacy CRT calls in the pinned Kodi headers are isolated to those headers. Our own code remains warnings-as-errors.

GitHub Actions uses the Windows Server 2025 image. CMake checks the Visual Studio 2026 generator, v145 toolset, MSVC compiler and x64 target before compiling the client and test executables. The Release DLL links the C++ runtime statically. The workflow builds both targets independently and uploads the binaries. Ordinary builds only upload artifacts. To publish, update VERSION, CHANGELOG.md and RELEASE.md and push a main commit with subject `Release TVSP PVR vX.Y.Z` matching VERSION. Both Windows builds, loopback tests and archive verification must pass. The workflow verifies the uploaded draft assets before publishing. Set KODI_CATALOG_DISPATCH_TOKEN for automatic catalog refresh or run Publish Kodi repository manually. The backend is compiled separately in TVSP. For corresponding source use the source archive artifact for the same build and the dependency revisions in SOURCE.md. See TESTING.md before installation.

The packaging step loads the compiled DLL and checks ADDON_GetTypeVersion and ADDON_GetTypeMinVersion for every manifest dependency. This catches an ABI export mismatch even when compilation succeeds; it does not replace testing inside Kodi.
