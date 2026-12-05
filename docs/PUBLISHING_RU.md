# Publishing Aureon Virtual Xover 0.3.0

License: [MIT](../LICENSE), copyright 2026 Aureon Virtual Xover contributors.

Run from the project root in PowerShell:

```powershell
./tools/package_release.ps1
```

Requires CMake 3.20+, Visual Studio C++ and the Windows SDK. The script builds x64 Release with the static MSVC runtime, runs tests, then creates binary and source ZIPs plus SHA256SUMS.txt in dist/. Personal settings, external/, old archives and build directories are excluded.

Before publishing, verify startup on the target Windows version and test audio routing on the target hardware. Automated tests do not replace hardware testing. The executable is unsigned.

Publish the source in your chosen repository, tag v0.3.0 and create a release using RELEASE_NOTES.md. Attach both ZIPs and SHA256SUMS.txt. Virtual audio cables and device drivers are installed separately. Add the actual download URL to README after publication.

Preparing these files does not publish anything online.
