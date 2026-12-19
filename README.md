# runner-qt

A Qt desktop client for Runner, with a UI owned by its user instead of
the upstream GPUI app. Rust protocol core + Qt Widgets UI.

Layout mirrors the original: left nodes with Agents/Terminals
sections, center terminal, right Files/Changes tabs. No
crew/mission UI. Frameless window + dialogs via `app/FramelessWin.h`.

## Status (prototype 0.3.0)

Working (pending device verification on Windows):
- Hub enrollment as a "computer" client (browser approval + user code),
  presence connection, node directory
- Per-node companion channel: CPace PIN pairing, Noise IK reconnect,
  records framing/credit, 15s ping with half-open detection,
  reconnect backoff (cap 60s), paused-host handling
- Left tree: all nodes, sessions grouped under Agents / Terminals
  (shell kind) with iOS status colors (error red, needsYou/unread
  orange, working green, starting flashing green, idle grey,
  stopped light grey); create chat (StartChat) / terminal
  (StartShell) / delete (archive) / rename via titlebar and
  context menu
- Right sidebar Files/Changes tabs. Protocol limits: companion has
  no file-listing or changes/diff request. Files is a folder
  browser over the Folders action (subfolder names only, rooted at
  the session cwd); Changes shows checkout branch/commit from
  overview plus an honest empty state
- Center terminal: **minimal built-in VT renderer** (not
  libghostty-vt yet) — cell grid, SGR 16/256/truecolor, alt screen,
  scroll region, scrollback (wheel), REP expansion, IME commit,
  snapshot replay with precedingChar/unfinishedLen restore
- Resume stopped sessions; markViewed on open
- Windows notifications (tray toast) on session transitions across
  paired nodes: task complete (working/starting -> idle or new
  unread), needsYou, error. Fed by the existing overview/status
  events only (no extra hub requests); first sight is baseline (no
  replay), duplicates deduped, the session being viewed does not
  notify, click opens the session. Toggle + test button in
  Settings -> 通知 (default on, instant save)

Stubbed / missing:
- libghostty-vt rendering (planned replacement for the VT renderer)
- Files tab lists folders only and Changes has no diff (protocol limits above); no markdown preview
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
settings (UI/terminal font, notifications, custom agents/terminals,
persisted). Panel visibility,
splitter widths and window geometry persist across restarts.

## Attribution

Frameless chrome uses `app/FramelessWin.h` (supplied by the project
owner; Win7-11 snap/shadow, frameless dialogs). It reads glyph
colors from `app/Theme.h`.

Icons in `app/icons/` (app icon + Lucide-style SVGs) are taken from
upstream [yicheng47/runner](https://github.com/yicheng47/runner)
assets (MIT, Copyright (c) 2026 Yicheng Wang; see NOTICE).

## UI (confirmed design, 2026-12-16)

- Left: nodes sorted local → online → offline; sessions flat under
  node (agents first, then terminals, icon distinguishes), two-line
  rows (name / project · path), status by icon color (iOS scheme).
  Node row `+` opens a new-session popup aligned to the sidebar's
  right border: pi / Codex / Claude Code + custom agents,
  PowerShell / cmd + custom terminals.
- Custom agents/terminals are defined in Settings （无边框，
  Runner-style nav): agents carry name/runtime/command/args/working
  dir/model (command/args go through a host role, since StartChat
  cannot carry them); terminals carry name/path-or-script/args.
  Protocol limit: StartShell cannot select a shell, so cmd/custom
  terminals start the host default shell and run the command in it.
- Titlebar: green brand, context, panel toggles, settings, Windows
  caption buttons. No statusbar, no create/refresh/register buttons;
  node list auto-refreshes (60s core re-list + presence reconnect),
  enrollment dialog gates startup when unenrolled.
