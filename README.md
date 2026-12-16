# runner-qt

A Qt desktop client for Runner, with a UI owned by its user instead of
the upstream GPUI app. Rust protocol core + Qt Widgets UI.

Layout mirrors the original: left nodes+chats, center terminal,
right session info. No crew/mission UI.

## Status (prototype 0.2.0)

Working (pending device verification on Windows):
- Hub enrollment as a "computer" client (browser approval + user code),
  presence connection, node directory
- Per-node companion channel: CPace PIN pairing, Noise IK reconnect,
  records framing/credit, 15s ping with half-open detection,
  reconnect backoff (cap 60s), paused-host handling
- Left tree: all nodes and their chats with iOS status colors
  (error red, needsYou/unread orange, working green, starting
  flashing green, idle grey, stopped light grey); create / delete
  (archive) / rename chat via toolbar and context menu
- Center terminal: **minimal built-in VT renderer** (not
  libghostty-vt yet) — cell grid, SGR 16/256/truecolor, alt screen,
  scroll region, scrollback (wheel), REP expansion, IME commit,
  snapshot replay with precedingChar/unfinishedLen restore
- Resume stopped sessions; markViewed on open

Stubbed / missing:
- libghostty-vt rendering (planned replacement for the VT renderer)
- Right panel is session info only (no files/markdown preview)
- No text selection/copy in terminal, no mouse reporting
- Mission/crew sessions are not listed (tabs only)
- This machine itself （本机） shows no chats: the client never
  serves as a host, same as the iOS client

Hub communication follows the desktop/iOS scope: enrollment,
presence, node list on demand, one channel per connected node,
15s ping. No extra polling.

## State file

Identity, enrollment credential and pairings live in
`%APPDATA%\RunnerQt\state.json` (Windows) /
`~/.config/RunnerQt/state.json` (Linux), mode 0600 on Unix.
Override with `RUNNER_QT_STATE`. Delete it to start over
(re-enroll + re-pair).

## Pairing flow

1. Toolbar 注册本机 → browser opens the approval page, confirm the
   user code; the app activates presence and lists your nodes.
2. Click an unpaired online node → enter the 6-digit PIN from that
   host's Runner Settings → Remote access. Pairing is saved after
   the first welcome; later connects are automatic.
3. Click a chat to attach; 新建 Chat creates one on the connected
   node; right-click a chat to rename/archive/resume.

## Build (Windows)

CI does this; locally:

```powershell
cargo build --release
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<vcpkg_installed>\x64-windows-static-md
cmake --build build
```

Qt comes from the prebuilt static bundle
[o3ku/qt-static](https://github.com/o3ku/qt-static) in CI.
CI artifact: `runner-qt-windows.zip` (single static exe).

## UI

Light theme after upstream Runner Light. Shortcuts: `Ctrl+B` toggles
the left panel, `Ctrl+Shift+B` the right panel, `Ctrl+,` opens
settings (UI font and terminal font, persisted). Panel visibility,
splitter widths and window geometry persist across restarts.

## Attribution

The frameless window frame (`app/window_frame.{h,cpp}`) is adapted
from [LingCore/WinShun](https://github.com/LingCore/WinShun)
`src/app/WindowFrame` (Copyright (c) 2026 LingCore, MIT; notice in
the file). Visual style also references
[mg-chao/snow-shot](https://github.com/mg-chao/snow-shot); no code
was taken from it (its main app is GPL-3.0-or-later).
