# PC Cleaner

Windows desktop cleaner built with C++17, CMake and Microsoft WebView2.

## Build
Requires Visual Studio 2022 Build Tools (Desktop development with C++), CMake 3.20+, and the WebView2 SDK in `third_party/WebView2`.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
```

The output includes `PC_Cleaner.exe`, `WebView2Loader.dll`, and `ui/`.

## Updates
Push a version tag such as `v1.0.1`. GitHub Actions creates a Windows x64 ZIP release asset named `PC-Cleaner-win-x64.zip`. The app checks the latest public GitHub Release and can download and apply the ZIP, then restart.

Keep the archive layout stable: executable, WebView2Loader.dll, and ui/ at the archive root.
