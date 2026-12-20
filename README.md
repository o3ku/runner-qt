# runner-qt

A Qt desktop client for Runner, with a UI owned by its user instead of
the upstream GPUI app. Rust protocol core + Qt Widgets UI.

Layout mirrors the original: left nodes with Agents/Terminals
sections, center terminal, right Files/Changes tabs. No
crew/mission UI. Frameless window + dialogs via `app/FramelessWin.h`.

## Status (prototype 0.10.2)

Working (pending device verification on Windows):
- Hub enrollment as a "computer" client (browser approval + user code),
  presence connection, node directory
- Per-node companion channel: CPace PIN pairing, Noise IK reconnect,
  records framing/credit, 15s ping with half-open detection,
  reconnect backoff (cap 60s), paused-host handling
- Direct connection (LAN / Tailscale) bypassing the hub relay,
  desktop route order LAN -> Tailscale -> Relay: endpoints learned
  from the Welcome `lan`/`tailscale` fields (or entered manually in
  Settings -> 连接）, direct dials race with a 500ms head start
  before the relay joins (relay starts at once when it won last
  time), LAN 2s / Tailscale 3s attempt timeouts, direct failures
  fall back to relay and never unpair. Same Noise IK + companion
  v1, no re-pairing; PIN pairing stays on the relay. Node rows show
  直连/中继 with a route tooltip. Prerequisite: enable Local
  network / Tailscale in the host Runner Settings -> Remote access
  (default off) and allow the Windows firewall prompt; the host
  does not listen on loopback, so a same-machine node dials its
  LAN/Tailscale IP. Toggle in Settings -> 连接 (default on,
  instant save, live channels re-race)
- Left tree: all nodes, sessions grouped under Agents / Terminals
  (shell kind) with iOS status colors (error red, needsYou/unread
  orange, working green, starting flashing green, idle grey,
  stopped light grey); create chat (StartChat) / terminal
  (StartShell) / delete (archive) / rename via titlebar and
  context menu
- Right sidebar Files/Changes tabs. Protocol limits: companion has
  no file-listing or changes/diff request (requested upstream:
  yicheng47/runner#1778). For a session on a same-machine node
  (detected by node name == hostname, direct endpoint being a local
  address, or the cwd's git HEAD matching the overview commit) the
  client reads the local filesystem/git directly: Files is a real
  file tree rooted at the session cwd (sizes/icons, double-click
  opens, right-click reveal in Explorer / copy path, .git hidden,
  auto-watched), Changes is a real `git status` list (branch,
  commit, ahead/behind, staged/unstaged/untracked badges) with a
  read-only diff view, refreshed on open, on turn completion, on
  commit change, and manually; non-git cwd and missing git get
  clear empty states. For remote nodes Files stays a folder browser
  over the Folders action (subfolder names only, rooted at the
  session cwd) and Changes shows checkout branch/commit from the
  overview plus an honest empty state pointing at #1778
- Center terminal: **libghostty-vt 1.0.2** (static, Zig-built in CI
  from the official tarball + deps, sha256-verified; headers vendored
  under `vendor/libghostty-vt/`, search/selection/input_encode/
  kitty_graphics features on) — full VT parsing, scrollback
  (10000 lines), alt
  screen, Rosé Pine Dawn palette, IME commit + candidate rect,
  snapshot replay, device-query replies (DA/CPR/OSC) via write-pty,
  OSC 52 clipboard write, focus reporting
- Terminal interaction: selection (drag / double-click word /
  triple-click line / Ctrl+Shift+A, Shift forces local selection
  while mouse reporting is on, drag autoscroll), copy Ctrl+Shift+C
  (Ctrl+C stays SIGINT; optional auto-copy in Settings -> 终端）,
  paste Ctrl+Shift+V / right-click menu / middle-click with
  bracketed paste and multi-line confirmation, Ctrl+F find bar
  (library search over scrollback, match count, highlights,
  Enter/Shift+Enter, Esc closes), links (OSC 8 + plain-text URL
  detection, Ctrl+click opens, hover underline/pointer), mouse
  reporting + wheel forwarding via the library encoders
  (SGR/X10/UTF8/URxvt/SGR-Pixels), Shift+wheel / Shift+PageUp/Down
  local scrollback
- Inline images in the terminal: Kitty graphics protocol via
  libghostty-vt (placements, layers/z-order, source rects, virtual
  placeholder placements, animation ticking, delete commands,
  scrollback movement all from the library; raw RGB/RGBA/gray and
  PNG payloads — PNG decoded through the library's sys callback
  with QImage; direct transmission only, file/temp/shared-memory
  media stay at the library's secure defaults) plus iTerm2
  OSC 1337;File=...;inline=1 (no library support, so the widget
  scans the stream itself: width/height in cells/px/%, aspect
  preservation, doNotMoveCursor, any QImage-decodable format,
  anchored to absolute scrollback rows; limits: ED clear and
  resize reflow don't move/remove OSC 1337 images, anchors can
  drift after the 10000-line scrollback trims, at most 32 kept).
  Sixel is not supported by libghostty-vt 1.0.2 and is not drawn
- Resume stopped sessions; markViewed on open
- Session tabs + split view: clicking a session in the sidebar
  opens/focuses its tab (one pane per session window-wide); tabs
  show session name + status-colored icon, close via × /
  middle-click / Ctrl+W (detach only, the session keeps running),
  drag to reorder, Ctrl+Tab / Ctrl+Shift+Tab cycle. Each tab can
  split into two panes side by side or stacked (tab-bar corner
  buttons, tab/sidebar context menu, Ctrl+Shift+\ / Ctrl+Shift+-
  with a session chooser; a session open in another tab moves
  into the split, splitting an already-split tab replaces the
  unfocused pane). Split panes have a header strip (status dot,
  title, close-pane ×), the focused pane gets an accent top
  border, Ctrl+Shift+W closes the focused pane, Ctrl+Shift+[ / ]
  switch pane focus, tab context menu can unsplit / close others.
  All panes stay attached, so background tabs keep receiving
  output; the right Files/Changes panel and title follow the
  focused pane. Open tabs, split arrangement/sizes, active tab
  and focused pane persist in QSettings and restore on restart —
  panes whose session no longer exists are pruned when their
  host's overview arrives, offline hosts keep their tabs waiting
- Command palette + host switcher + shortcut parity:
  `Ctrl+Shift+P` opens a frameless fuzzy palette over every
  session on every node (title/project/cwd, status hint) and
  actions (switch node, new pi/Codex/Claude Code/custom agent
  or PowerShell/cmd/custom terminal per online node, split,
  close tab/pane, unsplit, close other tabs, tab/pane cycling,
  terminal find, panel toggles, settings, shortcut list, test
  notification, refresh nodes); `Ctrl+Shift+H` is the host
  switcher (sidebar order: local -> online paired -> online
  unpaired -> offline) — Enter expands the node and focuses its
  active/open session, else the session most needing attention
  (needsYou/unread, error, working, starting, idle, stopped),
  and only forces the sidebar open when there is no session to
  focus (offline/unpaired/empty/local), so it works with the
  sidebar hidden; `Ctrl+1`..`Ctrl+9` jumps to the tab with that
  1-based index (9 is the ninth tab, not the last). Both popups
  are keyboard-first (type to filter, arrows or Ctrl+N/P, Enter,
  Esc, click-outside closes). Reserved shortcuts are dispatched
  centrally before the focus widget, so the terminal cannot
  swallow them, while non-reserved keys (plain Ctrl+letter such
  as Ctrl+C/D/L/P) still reach the terminal untouched; in an
  editable text field only palette/host/panels/settings fire,
  and a modal dialog disables the main-window shortcuts. The
  full list lives in Settings -> 关于
- Auto-update via GitHub Releases (syrr/runner-qt): startup check
  at most once a day (toggle in Settings -> 关于， default on;
  offline/rate-limit fails silently) plus manual check there and
  in the command palette. A newer release shows a banner (dismiss
  per version) and a Settings badge; download goes through the
  ghfast.top mirror with direct-GitHub fallback, progress +
  cancel, and the zip must match the published SHA-256 (asset
  digest / runner-qt-windows.zip.sha256 / release notes) or it is
  discarded. Nothing installs silently: after download + verify
  it asks, then replaces the exe (old kept as
  runner-qt.exe.old-v<version> for manual rollback; any failure
  before the new exe runs renames it back) and restarts
- Windows notifications (tray toast) on session transitions across
  paired nodes: task complete (working/starting -> idle or new
  unread), needsYou, error. Fed by the existing overview/status
  events only (no extra hub requests); first sight is baseline (no
  replay), duplicates deduped, the session being viewed does not
  notify, click opens the session. Toggle + test button in
  Settings -> 通知 (default on, instant save)

Stubbed / missing:
- Remote-node Files lists folders only and Changes has no diff (protocol limits above, #1778); local diff is read-only (no stage/commit/discard); no markdown preview
- Mission/crew sessions are not listed
- This machine itself （本机） shows no chats: the client never
  serves as a host, same as the iOS client

Hub communication follows the desktop/iOS scope: enrollment,
presence, node list on demand, one channel per connected node,
15s ping. No extra polling. Direct routes add no hub requests;
the relay race leg is the same channel open the desktop client
makes, and it is cancelled when a direct route wins first.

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
.\scripts\build-ghostty-vt.ps1   # downloads Zig 0.17.0 + libghostty-vt 1.0.2, builds static lib
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<vcpkg_installed>\x64-windows-static-md
cmake --build build
```

Qt comes from the prebuilt static bundle
[o3ku/qt-static](https://github.com/o3ku/qt-static) in CI.
CI artifact: `runner-qt-windows.zip` (single static exe).

## UI

Light theme after upstream Runner Light. Shortcuts:
`Ctrl+Shift+P` command palette, `Ctrl+Shift+H` host switcher,
`Ctrl+1`..`Ctrl+9` jump to tab by index, `Ctrl+B` toggles the
left panel, `Ctrl+Shift+B` the right panel, `Ctrl+,` opens
settings (UI/terminal font, notifications, direct routes,
custom agents/terminals, persisted); `Ctrl+Tab` /
`Ctrl+Shift+Tab` cycle session tabs, `Ctrl+W` closes the tab,
`Ctrl+Shift+\` / `Ctrl+Shift+-` split right/down,
`Ctrl+Shift+W` closes the focused pane, `Ctrl+Shift+[` /
`Ctrl+Shift+]` switch pane focus, `Ctrl+F` terminal find.
Full list in Settings -> 关于. Panel visibility, splitter
widths, window geometry and the tab/split layout persist across
restarts.

## Attribution

Frameless chrome uses `app/FramelessWin.h` (supplied by the project
owner; Win7-11 snap/shadow, frameless dialogs). It reads glyph
colors from `app/Theme.h`.

Icons in `app/icons/` (app icon + Lucide-style SVGs) are taken from
upstream [yicheng47/runner](https://github.com/yicheng47/runner)
assets (MIT, Copyright (c) 2026 Yicheng Wang; see NOTICE).

Terminal emulation is [libghostty-vt](https://ghostty.org) 1.0.2
(MIT; headers vendored under `vendor/libghostty-vt/` with its
LICENSE, static library built in CI from the official release
tarball).

## UI (confirmed design, 2026-12-16)

- Left: nodes sorted local → online → offline; sessions flat under
  node (status priority: needsYou/unread, working/starting, idle, error/stopped last; icon distinguishes agent/terminal), two-line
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
