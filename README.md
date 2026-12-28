# PC Cleaner

A Windows desktop cleanup utility built with C++17, CMake and Microsoft WebView2. The single source of truth for the application version is the root `VERSION` file; the native updater, UI labels and installer are generated from it.

## Product modes

### Simple cleanup

Designed for people who do not want to manage Windows folders or cleanup rules.

1. Click **Check computer**.
2. Review the amount of temporary data found.
3. Click **Clean safely** when ready.

The simple scan checks dedicated Temp/Tmp folders for the current user and Windows, plus disposable browser cache folders for supported browsers. A custom TEMP path that does not identify a dedicated Temp/Tmp folder is skipped rather than treated as a general-purpose folder. It does not include the Recycle Bin.

Supported browser cache targets:
- Google Chrome
- Microsoft Edge
- Mozilla Firefox
- Opera and Opera GX
- Brave
- Vivaldi
- Yandex Browser
- Arc

The browser scan targets only known cache directories (Cache, Code Cache and GPUCache, plus Firefox cache2). It deliberately does not target cookies, passwords, browsing history, downloads, browser databases or Service Worker storage. Some files may be skipped if Windows or an application is using them.

### Disk and folder analyzer

The read-only analyzer can inspect an entire logical drive or a folder chosen by the user. Hidden and system-attributed folders are included by default; the option can be disabled. It skips inaccessible entries and reparse points, reports the largest folders and files, and supports cancellation. Known Windows, Program Files, ProgramData, recovery, driver-store and user AppData locations are labelled with their purpose. These locations are informational only and are not exposed as deletion targets by the analyzer.

### System diagnostics

The read-only diagnostics page measures overall CPU load across a sampling interval, compares process CPU-time deltas, reports physical-memory usage, and checks free space on the Windows system drive. It lists the busiest readable processes and flags cases where high total CPU load is not explained by the processes that could be queried.

An unexplained CPU remainder is a heuristic, not a diagnosis. It can point toward kernel work, drivers, interrupts, protected processes or measurement limits; it does not identify a faulty driver. The page does not change Windows settings, stop processes, disable drivers or perform repairs. Temperature sensors and detailed ETW/DPC/ISR tracing are not included yet.

## Appearance settings

The interface supports locally saved accent-color presets, compact/comfortable density and reduced motion. The overview progress rings are interactive shortcuts that start a fresh safe scan; they never trigger deletion.

### Deep cleanup

The advanced mode lets the user select individual categories and review category-level sizes before cleaning. The Recycle Bin is available only in this mode and should be treated as destructive: its contents are not recoverable through the Recycle Bin after it is emptied.

## Safety principles

- Scan first; never delete during discovery.
- Do not touch personal documents, downloads or project folders.
- Do not clear cookies, saved passwords, browser sessions or browsing history.
- Do not treat all browser profile data as disposable cache.
- Skip files that are locked or inaccessible.
- Revalidate each file against the category's approved root immediately before deletion; reject reparse points, directories and paths outside the allowlist.
- Open each target with `FILE_FLAG_OPEN_REPARSE_POINT`, compare the final path from the open handle with the approved canonical path, and mark the file for deletion through that same handle. This rejects a target swapped between path validation and opening; files that cannot be opened with delete access are skipped.
- Keep cleanup targets explicit and limited to known locations.

## Build from source

Requires Visual Studio 2022 Build Tools (Desktop development with C++), CMake 3.20+, and the WebView2 SDK in `third_party/WebView2`.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The output includes `PC_Cleaner.exe`, `WebView2Loader.dll`, and `ui/`.

## Windows installer

GitHub Actions compiles the Inno Setup script at `installer/PC-Cleaner.iss` and publishes a per-user Windows x64 installer named `PC-Cleaner-Setup-win-x64.exe`. It installs under the current user's Local AppData Programs directory, installs the Microsoft Edge WebView2 Runtime through Microsoft's bootstrapper when setup runs, creates a Start Menu shortcut, optionally creates a desktop shortcut, and registers a normal Windows uninstaller. It does not require administrator rights and does not remove user documents or browser data during uninstall.

A portable ZIP is also published for users who prefer not to install the application; it assumes the Microsoft Edge WebView2 Runtime is already present. The installer handles the runtime setup. Both release artifacts include SHA-256 checksum files.

## Updates

The application checks GitHub Releases automatically on startup; users can also run a manual check in the **Update Center**. When a newer stable release is available, the app displays the version and release notes and offers **Download and install**.

After the release changes have been merged into `master`, publish a release by running the **Build and publish PC Cleaner** workflow from the `master` branch, or push a matching version tag such as `v1.0.2`. For the initial release bootstrap, create a branch named `release/v<VERSION>` (for example, `release/v1.0.1`); the release workflow validates that exact name and publishes the version. The workflow verifies the root `VERSION`, builds the Windows x64 installer and portable ZIP, and publishes both packages with SHA-256 checksum files. Manual publishing is intentionally blocked from non-`master` branches.

The updater downloads the portable ZIP and its checksum over HTTPS, verifies SHA-256 before installation, extracts into a staging directory, backs up the current installation, replaces the application files and restores the backup if copying or first startup fails. The app restarts after the installer confirms the old process has exited.

Keep the archive layout stable: `PC_Cleaner.exe`, `WebView2Loader.dll`, and `ui/` (including `ui/index.html`) at the archive root. The updater requires the checksum asset; older releases without it are intentionally not installed.

## Background operation lifecycle

Cleanup and scan operations are serialized by a native application-wide operation gate as well as inside the Cleaner class. The WebView disables competing controls while work is active, and the native message handler rejects competing commands even if a stale or forged UI message arrives. Disk scans can be cancelled without starting another operation. A scan is prepared before the UI is notified, so an immediate cancellation request cannot be overwritten by scan startup. Cleanup state is reset with an exception-safe guard. Worker threads are tracked, completed workers are reaped, and active workers are joined during application shutdown. Exceptions from background work are converted into UI errors rather than escaping a worker thread.

## Automated tests and release validation

The Windows CI job runs a focused regression suite for cleanup path rules and compiles the actual installer. The safety suite checks dedicated Temp/Tmp roots, strict root containment, path traversal and sibling-prefix rejection, approved browser cache locations, Firefox cache2, ordinary files, directories, missing paths, symbolic links and files locked without delete sharing when Windows policy permits creating them.

Automated CI is not a substitute for testing on a normal Windows 10/11 machine. Before calling a release production-ready, test installation, first launch, cleanup with browsers open and closed, standard-user permissions, locked files, update success, checksum mismatch and rollback on a clean Windows environment.
