# runner-qt

A Qt desktop client for Runner, with a UI owned by its user instead of
the upstream GPUI app. Rust protocol core + Qt Widgets UI.

- Left: all nodes and their chats (create/delete/rename chats)
- Center: terminal (libghostty-vt)
- Right: side panel
- Crew/mission UI: out of scope for now

The core speaks the companion protocol (hub relay, CPace pairing,
Noise channel) and exposes a small C ABI (`include/runner_qt_core.h`);
the Qt UI never speaks the wire protocol directly.

## Build (Windows)

CI does this; locally:

```powershell
cargo build --release
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<vcpkg_installed>\x64-windows-static-md
cmake --build build
```

Qt comes from the prebuilt static bundle
[o3ku/qt-static](https://github.com/o3ku/qt-static) in CI.
