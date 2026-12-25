//! Local runnerd connect-only client (pseudo-host "local").
//!
//! Talks to the already-running official Runner daemon over its
//! named pipe (Windows) / unix socket, exactly like the official
//! CLI: HELLO {exe_sha256:"", client:"runner-qt"} — never "app",
//! so we cannot block the official app's update takeover. We never
//! send SHUTDOWN/takeover and never call remote_* management ops;
//! exit is disconnect only. If the daemon is not running we report
//! a clear disconnected state and retry; we never spawn it.
//!
//! Daemon state is synthesized into the same event shapes the Qt
//! side already consumes from companion hosts (overview / status /
//! snapshot / output / resized / closed / result / error), so the
//! local node is a first-class node with no UI fork.
use base64::{engine::general_purpose::STANDARD as B64, Engine};
use serde_json::{json, Value};
use std::collections::{HashMap, VecDeque};
use std::io::{self, Read, Write};
use std::sync::mpsc::{Receiver, RecvTimeoutError};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

pub mod term;
pub const LOCAL_HOST: &str = "local";

// Wire frame kinds (runner-core protocol::wire).
const HELLO: u8 = 1;
const WELCOME: u8 = 2;
const MISMATCH: u8 = 3;
// 4 = SHUTDOWN: never sent by us.
const REQUEST: u8 = 5;
const RESPONSE: u8 = 6;
const EVENT: u8 = 7;
const ATTACH: u8 = 8;
const SNAPSHOT: u8 = 9;
const OUTPUT: u8 = 10;
const RESIZED: u8 = 11;
const RESYNC: u8 = 12;
const INPUT: u8 = 13;
const RESIZE: u8 = 14;
const TERMINAL_CLOSED: u8 = 15;
const ATTACH_ERROR: u8 = 16;
const DETACH: u8 = 17;
const SNAPSHOT_DATA: u8 = 18;
const REQUEST_ERROR: u8 = 19;
const SNAPSHOT_ERROR: u8 = 21;
const MAX_FRAME: usize = 64 * 1024 * 1024;
/// Memory guard (60G local-load incident): accumulated
/// snapshot/output chunks are capped; a stream that never
/// sends `last` must not grow a buffer without limit.
const MAX_SNAPSHOT_BYTES: usize = 64 * 1024 * 1024;
const MAX_OUTPUT_BYTES: usize = 16 * 1024 * 1024;
const TERMINAL_CHUNK: usize = 64 * 1024;

pub enum LocalCmd {
    /// One Qt command object (same shape as rq_command input).
    Cmd(Value),
    /// Raw terminal input (fast path): session + bytes, written
    /// as daemon INPUT frames with no JSON/base64 in between.
    Input(String, Vec<u8>),
    SetEnabled(bool),
    /// One daemon frame from the reader thread, tagged with the
    /// connection generation so frames from a dead connection
    /// never leak into the next one. Sharing the command channel
    /// means one blocking wait wakes on input AND output (the
    /// old loop drained commands only every 250 ms).
    Frame(u64, io::Result<Frame>),
}

// ---- frame codec (pure, unit-tested) ----

#[derive(Clone, Debug, PartialEq)]
pub struct Frame {
    pub kind: u8,
    pub payload: Vec<u8>,
}

impl Frame {
    pub fn json(kind: u8, value: &Value) -> Frame {
        Frame { kind, payload: serde_json::to_vec(value).unwrap_or_default() }
    }
    pub fn encode(&self) -> io::Result<Vec<u8>> {
        let len = self.payload.len() + 1;
        if len > MAX_FRAME {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "frame too large"));
        }
        let mut bytes = Vec::with_capacity(len + 4);
        bytes.extend_from_slice(&(len as u32).to_le_bytes());
        bytes.push(self.kind);
        bytes.extend_from_slice(&self.payload);
        Ok(bytes)
    }
    pub fn read(reader: &mut impl Read) -> io::Result<Frame> {
        let mut header = [0u8; 4];
        reader.read_exact(&mut header)?;
        let len = u32::from_le_bytes(header) as usize;
        if !(1..=MAX_FRAME).contains(&len) {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "invalid frame length"));
        }
        let mut bytes = vec![0u8; len];
        reader.read_exact(&mut bytes)?;
        Ok(Frame { kind: bytes[0], payload: bytes[1..].to_vec() })
    }
    pub fn decode_json(&self) -> Option<Value> {
        serde_json::from_slice(&self.payload).ok()
    }
}

pub fn numbered(kind: u8, id: u64) -> Frame {
    Frame { kind, payload: id.to_le_bytes().to_vec() }
}

pub fn session_payload(id: &str) -> io::Result<Vec<u8>> {
    let len = u16::try_from(id.len())
        .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "session id too long"))?;
    let mut payload = len.to_le_bytes().to_vec();
    payload.extend_from_slice(id.as_bytes());
    Ok(payload)
}

struct Binary<'a>(&'a [u8]);
impl<'a> Binary<'a> {
    fn take(&mut self, count: usize) -> io::Result<&'a [u8]> {
        if self.0.len() < count {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "short terminal frame"));
        }
        let (head, tail) = self.0.split_at(count);
        self.0 = tail;
        Ok(head)
    }
    fn u64(&mut self) -> io::Result<u64> {
        Ok(u64::from_le_bytes(self.take(8)?.try_into().unwrap()))
    }
    fn u32(&mut self) -> io::Result<u32> {
        Ok(u32::from_le_bytes(self.take(4)?.try_into().unwrap()))
    }
    fn u16(&mut self) -> io::Result<u16> {
        Ok(u16::from_le_bytes(self.take(2)?.try_into().unwrap()))
    }
    fn u8(&mut self) -> io::Result<u8> {
        Ok(self.take(1)?[0])
    }
}

// ---- overview synthesis (pure, unit-tested) ----

/// Map daemon AgentStatus JSON to the companion status vocabulary
/// (needsYou / working / starting / idle / stopped / error).
pub fn map_status(agent: Option<&Value>, entry_status: &str) -> (String, bool) {
    let Some(agent) = agent else {
        return match entry_status {
            "stopped" | "crashed" => ("stopped".into(), false),
            _ => ("idle".into(), false),
        };
    };
    let unread = agent["unread_since"].is_number();
    let lifecycle = agent["lifecycle"].as_str().unwrap_or("");
    let status = match lifecycle {
        "stopped" => "stopped",
        "error" => "error",
        "starting" | "resuming" => "starting",
        _ => {
            let interactions = agent["observation"]["interactions"]
                .as_array().map(|a| !a.is_empty()).unwrap_or(false);
            if interactions {
                "needsYou"
            } else if agent["observation"]["activity"].as_str() == Some("working") {
                "working"
            } else {
                "idle"
            }
        }
    };
    (status.into(), unread)
}

fn entry_title(entry: &Value, fallback: &str) -> String {
    entry["title"].as_str()
        .filter(|t| !t.is_empty())
        .or_else(|| entry["live_title"].as_str().filter(|t| !t.is_empty()))
        .or_else(|| entry["display_name"].as_str().filter(|t| !t.is_empty()))
        .unwrap_or(fallback)
        .to_string()
}

/// Local MissionPhase is snake_case; companion wire is camelCase.
fn map_phase(phase: &str) -> &str {
    match phase {
        "needs_you" => "needsYou",
        other => other, // failed/interrupted/working/settled/ended
    }
}

/// Build a companion-shaped overview from daemon list responses.
/// `projects`: project_list result; `entries`:
/// session_list_recent_direct result; `statuses`:
/// session_status_snapshot result (map session -> AgentStatus);
/// `mission_snapshots`: mission_status result per mission
/// (MissionStatusSnapshot: mission/phase/crew/sessions/
/// pending_asks); `archived`: session_list_archived result.
/// All tolerant: missing/malformed parts degrade to empty, never
/// fail the whole overview. No terminalPalette: the daemon has
/// no palette getter (terminal_palette is an app->daemon setter),
/// so the UI falls back to its built-in palette for 本机.
pub fn synthesize_overview(
    projects: &Value,
    entries: &Value,
    statuses: &Value,
    mission_snapshots: &[Value],
    archived: &Value,
) -> Value {
    let mut project_rows = Vec::new();
    if let Some(list) = projects.as_array() {
        for p in list {
            project_rows.push(json!({
                "id": p["id"], "name": p["name"], "cwd": p["cwd"],
            }));
        }
    }
    let mut sessions = serde_json::Map::new();
    let mut tabs = Vec::new();
    if let Some(list) = entries.as_array() {
        for entry in list {
            let Some(id) = entry["session_id"].as_str() else { continue };
            if entry["archived_at"].is_string() { continue; }
            let runtime = entry["agent_runtime"].as_str().unwrap_or("");
            let kind = if runtime == "shell" { "shell" } else { "chat" };
            let title = entry_title(entry, id);
            let (status, unread) = map_status(
                statuses.get(id),
                entry["status"].as_str().unwrap_or(""),
            );
            sessions.insert(id.to_string(), json!({
                "title": title,
                "status": status,
                "kind": kind,
                "runtime": runtime,
                "cwd": entry["cwd"],
                "unread": unread,
                "resumable": entry["resumable"],
                "forkable": entry["forkable"],
            }));
            tabs.push(json!({
                "id": id,
                "name": title,
                "project": entry["project_id"],
                "panes": {"session": id},
                "shells": [],
            }));
        }
    }
    // Missions: member sessions join the sessions map (kind
    // agent/shell) so picker/tabs/notifications treat them like
    // any session; asks ride along for visibility.
    let mut missions = Vec::new();
    for snapshot in mission_snapshots {
        let mission = &snapshot["mission"];
        let Some(mission_id) = mission["id"].as_str() else { continue };
        if mission["archived_at"].is_string() { continue; }
        let mut members = Vec::new();
        let mut shells = Vec::new();
        if let Some(rows) = snapshot["sessions"].as_array() {
            for row in rows {
                let Some(id) = row["id"].as_str() else { continue };
                let runtime = row["runtime"].as_str().unwrap_or("");
                let handle = row["handle"].as_str().unwrap_or("");
                let is_shell = runtime == "shell";
                if is_shell {
                    shells.push(json!(id));
                } else {
                    members.push(json!({
                        "handle": handle, "session": id,
                        "lead": row["lead"].as_bool().unwrap_or(false),
                    }));
                }
                if !sessions.contains_key(id) {
                    let title = row["live_title"].as_str()
                        .filter(|t| !t.is_empty())
                        .unwrap_or(if handle.is_empty() { id } else { handle });
                    let (status, unread) = map_status(
                        statuses.get(id),
                        row["status"].as_str().unwrap_or(""),
                    );
                    sessions.insert(id.to_string(), json!({
                        "title": title,
                        "status": status,
                        "kind": if is_shell { "shell" } else { "agent" },
                        "runtime": runtime,
                        "cwd": row["cwd"],
                        "unread": unread,
                    }));
                }
            }
        }
        let mut asks = Vec::new();
        if let Some(list) = snapshot["pending_asks"].as_array() {
            for ask in list {
                asks.push(json!({
                    "question": ask["question_id"],
                    "from": ask["asker"],
                    "prompt": ask["prompt"],
                    "choices": ask["choices"],
                }));
            }
        }
        let phase = snapshot["phase"].as_str().map(map_phase);
        missions.push(json!({
            "id": mission_id,
            "project": mission["project_id"],
            "title": mission["title"].as_str().unwrap_or(mission_id),
            "crew": snapshot["crew"]["name"].as_str().unwrap_or(""),
            "state": if mission["status"].as_str() == Some("running") {
                "running"
            } else {
                "stopped"
            },
            "pinned": !mission["pinned_at"].is_null(),
            "members": members,
            "asks": asks,
            "shells": shells,
            "phase": phase,
            "cwd": mission["cwd"],
        }));
    }
    // Archived direct sessions (restore entry point; companion
    // hosts never send this).
    let mut archived_rows = Vec::new();
    if let Some(list) = archived.as_array() {
        for entry in list {
            let Some(id) = entry["session_id"].as_str() else { continue };
            archived_rows.push(json!({
                "session": id,
                "title": entry_title(entry, id),
                "runtime": entry["agent_runtime"],
                "cwd": entry["cwd"],
                "project": entry["project_id"],
            }));
        }
    }
    json!({
        "projects": project_rows,
        "sessions": Value::Object(sessions),
        "tabs": tabs,
        "missions": missions,
        "archived": archived_rows,
    })
}

// ---- transport ----

/// Windows named-pipe client with overlapped I/O (#6). A
/// synchronous pipe handle serializes concurrent read/write
/// in the kernel: the reader thread blocked waiting for the
/// next frame prevented the writer from ever issuing the
/// first REQUEST, so the local node connected but overview/
/// input hung. FILE_FLAG_OVERLAPPED + a per-operation event
/// makes reads and writes genuinely concurrent on cloned
/// handles. Raw FFI, no extra crate (same approach as the
/// WinRT toast code on the Qt side).
#[cfg(windows)]
mod win_pipe {
    use std::ffi::OsStr;
    use std::io::{self, Read, Write};
    use std::os::windows::ffi::OsStrExt;
    use std::ptr;

    type Handle = *mut core::ffi::c_void;
    const INVALID_HANDLE: isize = -1;
    const GENERIC_READ: u32 = 0x8000_0000;
    const GENERIC_WRITE: u32 = 0x4000_0000;
    const OPEN_EXISTING: u32 = 3;
    const FILE_FLAG_OVERLAPPED: u32 = 0x4000_0000;
    const ERROR_IO_PENDING: u32 = 997;
    const DUPLICATE_SAME_ACCESS: u32 = 2;

    #[repr(C)]
    struct Overlapped {
        internal: usize,
        internal_high: usize,
        offset: u32,
        offset_high: u32,
        event: Handle,
    }

    extern "system" {
        fn CreateFileW(name: *const u16, access: u32, share: u32,
                       security: *mut core::ffi::c_void,
                       disposition: u32, flags: u32,
                       template: Handle) -> Handle;
        fn ReadFile(handle: Handle, buffer: *mut u8, len: u32,
                    read: *mut u32,
                    overlapped: *mut Overlapped) -> i32;
        fn WriteFile(handle: Handle, buffer: *const u8, len: u32,
                     written: *mut u32,
                     overlapped: *mut Overlapped) -> i32;
        fn CreateEventW(security: *mut core::ffi::c_void,
                        manual_reset: i32, initial: i32,
                        name: *const u16) -> Handle;
        fn GetOverlappedResult(handle: Handle,
                               overlapped: *mut Overlapped,
                               transferred: *mut u32,
                               wait: i32) -> i32;
        fn CloseHandle(handle: Handle) -> i32;
        fn DuplicateHandle(source_process: Handle, source: Handle,
                           target_process: Handle,
                           target: *mut Handle, access: u32,
                           inherit: i32, options: u32) -> i32;
        fn GetCurrentProcess() -> Handle;
        fn GetLastError() -> u32;
    }

    pub struct WinPipe {
        handle: Handle,
    }
    // Handles are process-wide; each operation carries its
    // own OVERLAPPED + event, so concurrent read/write from
    // the reader and writer threads is safe.
    unsafe impl Send for WinPipe {}

    impl WinPipe {
        pub fn open(path: &str) -> io::Result<Self> {
            let wide: Vec<u16> = OsStr::new(path)
                .encode_wide().chain(Some(0)).collect();
            let handle = unsafe {
                CreateFileW(wide.as_ptr(),
                            GENERIC_READ | GENERIC_WRITE, 0,
                            ptr::null_mut(), OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED, ptr::null_mut())
            };
            if handle as isize == INVALID_HANDLE {
                return Err(io::Error::last_os_error());
            }
            Ok(Self { handle })
        }

        pub fn try_clone(&self) -> io::Result<Self> {
            let mut target: Handle = ptr::null_mut();
            let ok = unsafe {
                DuplicateHandle(GetCurrentProcess(), self.handle,
                                GetCurrentProcess(), &mut target,
                                0, 0, DUPLICATE_SAME_ACCESS)
            };
            if ok == 0 {
                return Err(io::Error::last_os_error());
            }
            Ok(Self { handle: target })
        }

        fn overlapped_io(&self, write: bool,
                         buffer: &mut [u8]) -> io::Result<usize> {
            let event = unsafe {
                CreateEventW(ptr::null_mut(), 1, 0, ptr::null())
            };
            if event.is_null() {
                return Err(io::Error::last_os_error());
            }
            let mut overlapped = Overlapped {
                internal: 0, internal_high: 0,
                offset: 0, offset_high: 0, event,
            };
            let mut transferred: u32 = 0;
            let started = unsafe {
                if write {
                    WriteFile(self.handle, buffer.as_ptr(),
                              buffer.len() as u32,
                              &mut transferred, &mut overlapped)
                } else {
                    ReadFile(self.handle, buffer.as_mut_ptr(),
                             buffer.len() as u32,
                             &mut transferred, &mut overlapped)
                }
            };
            let result = if started != 0 {
                Ok(transferred as usize)
            } else {
                let err = unsafe { GetLastError() };
                if err == ERROR_IO_PENDING {
                    // Block this thread only; the peer thread's
                    // operation on its cloned handle proceeds.
                    let done = unsafe {
                        GetOverlappedResult(
                            self.handle, &mut overlapped,
                            &mut transferred, 1)
                    };
                    if done != 0 {
                        Ok(transferred as usize)
                    } else {
                        Err(io::Error::last_os_error())
                    }
                } else {
                    Err(io::Error::from_raw_os_error(err as i32))
                }
            };
            unsafe { CloseHandle(event) };
            result
        }
    }

    impl Read for WinPipe {
        fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
            if buffer.is_empty() { return Ok(0); }
            self.overlapped_io(false, buffer)
        }
    }

    impl Write for WinPipe {
        fn write(&mut self, buffer: &[u8]) -> io::Result<usize> {
            if buffer.is_empty() { return Ok(0); }
            // overlapped_io takes &mut for the read path; the
            // write path never mutates through the pointer.
            let mut copy = buffer.to_vec();
            self.overlapped_io(true, &mut copy)
        }
        fn flush(&mut self) -> io::Result<()> { Ok(()) }
    }

    impl Drop for WinPipe {
        fn drop(&mut self) {
            unsafe { CloseHandle(self.handle) };
        }
    }
}

#[cfg(windows)]
type Stream = win_pipe::WinPipe;
#[cfg(unix)]
type Stream = std::os::unix::net::UnixStream;

fn endpoint() -> String {
    if let Ok(p) = std::env::var("RUNNER_QT_LOCAL_ENDPOINT") {
        if !p.is_empty() { return p; }
    }
    #[cfg(windows)]
    {
        r"\\.\pipe\com.wycstudios.runnerd".to_string()
    }
    #[cfg(unix)]
    {
        let base = std::env::var("XDG_DATA_HOME")
            .unwrap_or_else(|_| format!("{}/.local/share",
                std::env::var("HOME").unwrap_or_else(|_| ".".into())));
        format!("{base}/com.wycstudios.runner/runnerd.sock")
    }
}

fn connect_stream() -> io::Result<Stream> {
    let path = endpoint();
    #[cfg(windows)]
    {
        // Named-pipe client via CreateFile; ERROR_PIPE_BUSY (231)
        // means all instances busy: brief retry like upstream.
        let deadline = Instant::now() + Duration::from_secs(2);
        loop {
            match Stream::open(&path) {
                Ok(file) => return Ok(file),
                Err(e) if e.raw_os_error() == Some(231) && Instant::now() < deadline => {
                    std::thread::sleep(Duration::from_millis(10));
                }
                Err(e) => return Err(e),
            }
        }
    }
    #[cfg(unix)]
    {
        Stream::connect(&path)
    }
}

fn emit_host_state(state: &str, message: &str) {
    crate::emit(json!({"event":"hostState","host":LOCAL_HOST,"state":state,
                       "message":message,"route":"local","endpoint":endpoint()}));
}

fn emit_error(tag: &str, message: &str) {
    crate::emit(json!({"event":"error","host":LOCAL_HOST,"tag":tag,
                       "code":"local","message":message}));
}

/// Capped diagnostic log for local attach failures (boss blank
/// pane): %APPDATA%\syrr\RunnerQt\local-attach.log on Windows.
/// Best-effort; never blocks the protocol path on failure.
pub fn diag(message: &str) {
    let dir = std::env::var("APPDATA")
        .map(|d| format!("{d}\\syrr\\RunnerQt"))
        .unwrap_or_else(|_| format!("{}/.local/share/syrr/RunnerQt",
            std::env::var("HOME").unwrap_or_else(|_| ".".into())));
    let _ = std::fs::create_dir_all(&dir);
    let path = format!("{dir}/local-attach.log");
    if std::fs::metadata(&path).map(|m| m.len() > 128 * 1024)
        .unwrap_or(false) {
        let _ = std::fs::remove_file(&path);
    }
    if let Ok(mut f) = std::fs::OpenOptions::new()
        .create(true).append(true).open(&path) {
        let secs = std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.as_secs()).unwrap_or(0);
        let _ = writeln!(f, "{secs} {message}");
    }
}

struct Attach {
    session: String,
    subscriber: u64,
    /// Desired viewport from Qt. The daemon assigns the
    /// subscriber id only with the snapshot, so a resize sent
    /// before that (subscriber 0) can be dropped and the host
    /// keeps its old size -- snapshot/cursor then map onto the
    /// wrong grid (pwsh prompt/cursor split after connect).
    /// Remember it and send RESIZE once the subscriber is known.
    pending_cols: u64,
    pending_rows: u64,
    snapshot_meta: Option<Value>,
    snapshot_buf: Vec<u8>,
    output_buf: Vec<u8>,
}

/// Overview refresh gate (#7): at most one round in flight;
/// triggers during a round coalesce into one pending round.
/// Without this, timer/EVENT/result triggers stacked rounds
/// (5 requests + up to 50 mission_status each) until runnerd
/// rejected requests with "too many pending requests" --
/// including foreground session_resume sharing the connection.
#[derive(Default)]
struct RefreshGate {
    in_flight: bool,
    pending: bool,
}
impl RefreshGate {
    /// True = start a round now; false = coalesced.
    fn request(&mut self) -> bool {
        if self.in_flight {
            self.pending = true;
            false
        } else {
            self.in_flight = true;
            true
        }
    }
    /// Round finished/abandoned. True = run the coalesced round.
    fn finish(&mut self) -> bool {
        self.in_flight = false;
        std::mem::take(&mut self.pending)
    }
}

/// mission_status fan-out cap: daemon concurrency is 8 with a
/// 64-deep queue; leave headroom for foreground ops (resume).
const MISSION_STATUS_CONCURRENCY: usize = 2;
const OVERVIEW_TIMEOUT: Duration = Duration::from_secs(15);

struct Session {
    writer: Arc<Mutex<Stream>>,
    next_id: u64,
    /// request id -> (tag, sent-at) for queue diagnostics (#7)
    pending: HashMap<u64, (String, Instant)>,
    attaches: HashMap<u64, Attach>,
    attach_by_session: HashMap<String, u64>,
    latest_projects: Value,
    latest_entries: Value,
    latest_statuses: Value,
    latest_mission_snapshots: Vec<Value>,
    latest_archived: Value,
    session_kinds: HashMap<String, String>,
    overview_parts: u8, // bitmask of parts received this round
    overview_round: u64,
    mission_queue: VecDeque<String>, // mission_status not yet sent
    mission_in_flight: usize,
    overview_gate: RefreshGate,
    overview_started: Instant,
    last_overview: Instant,
    app_version: String,
}

impl Session {
    fn send(&self, frame: &Frame) -> io::Result<()> {
        let bytes = frame.encode()?;
        let mut writer = self.writer.lock().unwrap();
        writer.write_all(&bytes)?;
        writer.flush()
    }

    fn request(&mut self, name: &str, args: Value, tag: &str) -> io::Result<()> {
        self.next_id += 1;
        let id = self.next_id;
        // Request enum is externally tagged: {"session_list_recent_direct":{}}
        let mut request = serde_json::Map::new();
        request.insert(name.to_string(), args);
        let call = json!({"id": id, "request": Value::Object(request)});
        self.pending.insert(id, (tag.to_string(), Instant::now()));
        self.send(&Frame::json(REQUEST, &call))
    }

    // One overview round: projects + direct entries + statuses +
    // mission list + archived list, then one mission_status per
    // live mission (members + pending asks). Local pipe only;
    // tags carry the round so a slow reply from a superseded
    // round can never corrupt the current one.
    fn request_overview(&mut self) {
        if !self.overview_gate.request() {
            return; // coalesced into one pending round (#7)
        }
        self.overview_started = Instant::now();
        self.overview_round += 1;
        let round = self.overview_round;
        self.overview_parts = 0;
        self.mission_queue.clear();
        self.mission_in_flight = 0;
        self.latest_mission_snapshots.clear();
        let tag = |part: &str| format!("overview:{round}:{part}");
        let _ = self.request("project_list", json!({}), &tag("projects"));
        let _ = self.request("session_list_recent_direct", json!({}), &tag("entries"));
        let _ = self.request("session_status_snapshot", json!({}), &tag("statuses"));
        let _ = self.request("mission_list", json!({"crew_id": Value::Null}),
                             &tag("missions"));
        let _ = self.request("session_list_archived", json!({}), &tag("archived"));
        self.last_overview = Instant::now();
    }

    fn maybe_emit_overview(&mut self) {
        if self.overview_parts == 0b11111
            && self.mission_queue.is_empty()
            && self.mission_in_flight == 0 {
            self.overview_parts = 0;
            let overview = synthesize_overview(
                &self.latest_projects, &self.latest_entries,
                &self.latest_statuses, &self.latest_mission_snapshots,
                &self.latest_archived);
            crate::emit(json!({"event":"overview","host":LOCAL_HOST,"overview":overview}));
            if self.overview_gate.finish() {
                self.request_overview();
            }
        }
    }

    /// Send queued mission_status up to the concurrency cap.
    fn pump_missions(&mut self) {
        while self.mission_in_flight < MISSION_STATUS_CONCURRENCY {
            let Some(id) = self.mission_queue.pop_front() else { break };
            self.mission_in_flight += 1;
            let round = self.overview_round;
            let _ = self.request(
                "mission_status",
                json!({"id": id}),
                &format!("overview:{round}:mission:{id}"));
        }
    }

    fn mission_done(&mut self) {
        self.mission_in_flight =
            self.mission_in_flight.saturating_sub(1);
        self.pump_missions();
        self.maybe_emit_overview();
    }

    /// A round whose replies never arrive (daemon queue stuck)
    /// must not wedge refresh forever: abandon it after the
    /// timeout, drop its pending tags, and run the coalesced
    /// round if any. Foreground requests are untouched and
    /// never auto-retried (#7).
    fn check_overview_timeout(&mut self) {
        if !self.overview_gate.in_flight
            || self.overview_started.elapsed() <= OVERVIEW_TIMEOUT {
            return;
        }
        let round = self.overview_round;
        let dropped = self.pending.values()
            .filter(|(tag, _)| tag.starts_with("overview:"))
            .count();
        diag(&format!(
            "overview round {round} timed out after {:?}:              dropping {dropped} pending, {} total in flight",
            self.overview_started.elapsed(), self.pending.len()));
        self.pending.retain(|_, (tag, _)| {
            !tag.starts_with("overview:")
        });
        self.overview_parts = 0;
        self.mission_queue.clear();
        self.mission_in_flight = 0;
        if self.overview_gate.finish() {
            self.request_overview();
        }
    }

    /// Parse "overview:{round}:{part}" -> part, current round only.
    fn overview_part<'a>(&self, tag: &'a str) -> Option<&'a str> {
        let rest = tag.strip_prefix("overview:")?;
        let (round, part) = rest.split_once(':')?;
        if round.parse::<u64>().ok()? != self.overview_round {
            return None;
        }
        Some(part)
    }

    fn overview_part_done(&mut self, part: &str) {
        self.overview_parts |= match part {
            "projects" => 0b00001,
            "entries" => 0b00010,
            "statuses" => 0b00100,
            "missions" => 0b01000,
            "archived" => 0b10000,
            _ => 0,
        };
        self.maybe_emit_overview();
    }

    fn attach(&mut self, session: &str, cols: u64, rows: u64) {
        if self.attach_by_session.contains_key(session) {
            // Re-attach: drop the old subscription first.
            self.detach(session);
        }
        self.next_id += 1;
        let id = self.next_id;
        let Ok(mut payload) = session_payload(session) else { return };
        let mut frame = numbered(ATTACH, id);
        frame.payload.append(&mut payload);
        self.attaches.insert(id, Attach {
            session: session.to_string(),
            subscriber: 0,
            pending_cols: cols,
            pending_rows: rows,
            snapshot_meta: None,
            snapshot_buf: Vec::new(),
            output_buf: Vec::new(),
        });
        self.attach_by_session.insert(session.to_string(), id);
        diag(&format!("attach session={session} id={id} cols={cols} rows={rows}"));
        if self.send(&frame).is_err() {
            diag(&format!("attach send failed session={session}"));
            self.attaches.remove(&id);
            self.attach_by_session.remove(session);
        }
    }

    fn send_resize(&self, session: &str, subscriber: u64,
                   cols: u64, rows: u64) {
        if subscriber == 0 { return; }
        if let Ok(mut payload) = session_payload(session) {
            payload.extend_from_slice(&subscriber.to_le_bytes());
            payload.extend_from_slice(&(cols as u16).to_le_bytes());
            payload.extend_from_slice(&(rows as u16).to_le_bytes());
            payload.extend_from_slice(&9u16.to_le_bytes()); // cell w
            payload.extend_from_slice(&18u16.to_le_bytes()); // cell h
            let _ = self.send(&Frame { kind: RESIZE, payload });
        }
    }

    /// Raw input -> INPUT frames (64 KiB chunking as before,
    /// payload built in one allocation per frame).
    fn send_input(&self, session: &str, data: &[u8]) {
        let Ok(prefix) = session_payload(session) else { return };
        let chunk_max = TERMINAL_CHUNK
            .saturating_sub(prefix.len()).max(1);
        for chunk in data.chunks(chunk_max) {
            let mut payload = Vec::with_capacity(prefix.len()
                                                 + chunk.len());
            payload.extend_from_slice(&prefix);
            payload.extend_from_slice(chunk);
            let _ = self.send(&Frame { kind: INPUT, payload });
        }
    }

    fn detach(&mut self, session: &str) {
        if let Some(id) = self.attach_by_session.remove(session) {
            self.attaches.remove(&id);
            let _ = self.send(&numbered(DETACH, id));
        }
    }

    fn handle_frame(&mut self, frame: Frame) -> io::Result<()> {
        match frame.kind {
            RESPONSE => {
                let Some(reply) = frame.decode_json() else { return Ok(()) };
                let id = reply["id"].as_u64().unwrap_or(0);
                let Some((tag, _sent_at)) = self.pending.remove(&id) else { return Ok(()) };
                // Response enum externally tagged, value is
                // Result<T, ClientError>: {"Ok": ...} | {"Err": ...}
                let Some((name, result)) = reply["response"].as_object()
                    .and_then(|o| o.iter().next()) else { return Ok(()) };
                let _ = name;
                if let Some(err) = result.get("Err") {
                    let message = err["message"].as_str()
                        .or_else(|| err.as_str())
                        .unwrap_or("本地 Runner 请求失败");
                    if !tag.starts_with("overview:") && tag != "appVersion" {
                        emit_error(&tag, message);
                    }
                    if let Some(part) = self.overview_part(&tag).map(String::from) {
                        // Degrade: synthesize from whatever we have
                        // (older daemon without mission/archived ops
                        // still yields a direct-session overview).
                        if part.starts_with("mission:") {
                            self.mission_done();
                        } else {
                            self.overview_part_done(&part);
                        }
                    }
                    return Ok(());
                }
                let value = result.get("Ok").cloned().unwrap_or(Value::Null);
                if let Some(part) = self.overview_part(&tag).map(String::from) {
                    match part.as_str() {
                        "projects" => self.latest_projects = value,
                        "entries" => {
                            if let Some(list) = value.as_array() {
                                self.session_kinds = list.iter()
                                    .filter_map(|e| Some((
                                        e["session_id"].as_str()?.to_string(),
                                        e["agent_runtime"].as_str()
                                            .unwrap_or("").to_string())))
                                    .collect();
                            }
                            self.latest_entries = value;
                        }
                        "statuses" => self.latest_statuses = value,
                        "archived" => self.latest_archived = value,
                        "missions" => {
                            // Fan out mission_status per live
                            // mission (members + asks). Capped:
                            // visibility, not a full mission sync.
                            let round = self.overview_round;
                            let ids: Vec<String> = value.as_array()
                                .map(|list| list.iter()
                                    .filter(|m| !m["archived_at"].is_string())
                                    .filter_map(|m| m["id"].as_str()
                                        .map(String::from))
                                    .take(50)
                                    .collect())
                                .unwrap_or_default();
                            let _ = round;
                            self.mission_queue = ids.into();
                            self.pump_missions();
                        }
                        _ if part.starts_with("mission:") => {
                            self.latest_mission_snapshots.push(value);
                            self.mission_done();
                            return Ok(());
                        }
                        _ => {}
                    }
                    self.overview_part_done(&part);
                    return Ok(());
                }
                match tag.as_str() {
                    "appVersion" => {
                        self.app_version = value.as_str().unwrap_or("").to_string();
                        emit_host_state("connected",
                            &format!("本地进程 · Runner {}", self.app_version));
                    }
                    "startChat" | "startShell" | "fork" | "restart" => {
                        // SpawnedSession {id,...} (start_chat flattens
                        // it); normalize to companion {session}.
                        let session = value["id"].as_str()
                            .or_else(|| value["session"].as_str())
                            .unwrap_or("");
                        crate::emit(json!({"event":"result","host":LOCAL_HOST,
                            "tag":tag,"result":{"session":session}}));
                        self.request_overview();
                    }
                    "setPalette" => {
                        diag("terminal_palette written to local daemon");
                    }
                    _ => {
                        if !tag.is_empty() {
                            crate::emit(json!({"event":"result","host":LOCAL_HOST,
                                "tag":tag,"result":value}));
                        }
                        self.request_overview();
                    }
                }
            }
            REQUEST_ERROR => {
                let Some(err) = frame.decode_json() else { return Ok(()) };
                // Queue-rejection diagnostics (#7): which tag,
                // how long it waited, how much is still in
                // flight. No session content.
                diag(&format!(
                    "request_error id={} message={} pending={}",
                    err["id"].as_u64().unwrap_or(0),
                    err["message"].as_str().unwrap_or("?"),
                    self.pending.len()));
                let id = err["id"].as_u64().unwrap_or(0);
                if let Some((tag, sent_at)) = self.pending.remove(&id) {
                    diag(&format!(
                        "request_error tag={tag} waited={:?}",
                        sent_at.elapsed()));
                    if let Some(part) =
                        self.overview_part(&tag).map(String::from) {
                        // Same degrade as a response error: an old
                        // daemon rejecting mission/archived ops must
                        // not stall the overview round.
                        if part.starts_with("mission:") {
                            self.mission_done();
                        } else {
                            self.overview_part_done(&part);
                        }
                    } else if tag != "appVersion" {
                        emit_error(&tag,
                            err["message"].as_str().unwrap_or("本地 Runner 请求失败"));
                    }
                }
            }
            EVENT => {
                // Surface input rejection (e.g. terminal
                // controlled elsewhere) instead of silent drops.
                if let Some(ev) = frame.decode_json() {
                    if ev["event"]["name"].as_str()
                        == Some("session/input-error") {
                        let message = ev["event"]["payload"]["message"]
                            .as_str().unwrap_or("输入被拒绝");
                        emit_error("input", message);
                    }
                }
                // Any daemon event may change sessions/status:
                // refresh overview (debounced by poll cadence).
                if self.last_overview.elapsed() > Duration::from_millis(400) {
                    self.request_overview();
                }
            }
            SNAPSHOT => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                let subscriber = bin.u64()?;
                let seq = bin.u64()?;
                match bin.u8()? {
                    0 => {}
                    1 => { bin.take(32)?; } // activity seqs
                    _ => return Err(io::Error::new(
                        io::ErrorKind::InvalidData, "invalid snapshot activity tag")),
                }
                let format_byte = bin.u8()?;
                let unavailable = format_byte & 0x80 != 0;
                let format = match format_byte & 0x7f {
                    0 => "vt",
                    1 => "ghostty",
                    _ => return Err(io::Error::new(
                        io::ErrorKind::InvalidData, "invalid snapshot format tag")),
                };
                let cols = bin.u16()?;
                let rows = bin.u16()?;
                let _cell_w = bin.u16()?;
                let _cell_h = bin.u16()?;
                let unfinished = bin.u64()?;
                let preceding = char::from_u32(bin.u32()?)
                    .map(|c| c.to_string()).unwrap_or_default();
                let mut flush = None;
                if let Some(attach) = self.attaches.get_mut(&id) {
                    attach.subscriber = subscriber;
                    if (attach.pending_cols, attach.pending_rows)
                        != (cols as u64, rows as u64) {
                        flush = Some((attach.session.clone(),
                                      attach.pending_cols,
                                      attach.pending_rows));
                    }
                    attach.snapshot_buf.clear();
                    attach.snapshot_meta = Some(json!({
                        "session": attach.session.clone(),
                        "seq": seq, "cols": cols, "rows": rows,
                        "format": format, "unavailable": unavailable,
                        "unfinishedLen": unfinished,
                        "precedingChar": preceding,
                    }));
                }
                if let Some((session, c, r)) = flush {
                    self.send_resize(&session, subscriber, c, r);
                }
                if !self.attaches.contains_key(&id) {
                    // Snapshot for an attach we no longer track
                    // (superseded/detached): log the discriminator
                    // instead of silently dropping content.
                    diag(&format!(
                        "snapshot header for unknown attach id={id} format={format} unavailable={unavailable} cols={cols} rows={rows}"));
                }
            }
            SNAPSHOT_DATA => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                let last = bin.u8()? != 0;
                if let Some(attach) = self.attaches.get_mut(&id) {
                    if attach.snapshot_buf.len() + bin.0.len()
                        > MAX_SNAPSHOT_BYTES {
                        diag(&format!(
                            "snapshot over cap session={} bytes={} cap={MAX_SNAPSHOT_BYTES}: dropping attach",
                            attach.session, attach.snapshot_buf.len()));
                        attach.snapshot_buf.clear();
                        attach.snapshot_buf.shrink_to_fit();
                        attach.snapshot_meta = None;
                        emit_error("attach",
                            "本机会话快照过大，已停止加载");
                        // Detach below via marker: remove after
                        // borrow ends by clearing session map.
                        let session = attach.session.clone();
                        self.attach_by_session.remove(&session);
                        self.attaches.remove(&id);
                        return Ok(());
                    }
                    attach.snapshot_buf.extend_from_slice(bin.0);
                    if last {
                        if let Some(mut meta) = attach.snapshot_meta.take() {
                            meta["event"] = json!("snapshot");
                            meta["host"] = json!(LOCAL_HOST);
                            diag(&format!("snapshot session={} format={} unavailable={} bytes={}",
                                attach.session,
                                meta["format"].as_str().unwrap_or("?"),
                                meta["unavailable"].as_bool().unwrap_or(false),
                                attach.snapshot_buf.len()));
                            meta["data"] = json!(B64.encode(&attach.snapshot_buf));
                            attach.snapshot_buf.clear();
                            attach.snapshot_buf.shrink_to_fit();
                            crate::emit(meta);
                        } else {
                            // Data without a header: the pane
                            // would stay blank; surface an attach
                            // error so Qt retries instead.
                            diag(&format!(
                                "snapshot data without header session={} bytes={}",
                                attach.session,
                                attach.snapshot_buf.len()));
                            attach.snapshot_buf.clear();
                            emit_error("attach",
                                "本机会话快照不完整，正在重试…");
                        }
                    }
                } else if last {
                    diag(&format!(
                        "snapshot data for unknown attach id={id}"));
                }
            }
            OUTPUT => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                let seq = bin.u64()?;
                let last = bin.u8()? != 0;
                if let Some(attach) = self.attaches.get_mut(&id) {
                    if attach.output_buf.len() + bin.0.len()
                        > MAX_OUTPUT_BYTES {
                        // Over-cap output chunk: drop it and
                        // resync via re-attach instead of
                        // buffering without limit.
                        diag(&format!(
                            "output over cap session={} bytes={}: resync",
                            attach.session, attach.output_buf.len()));
                        attach.output_buf.clear();
                        attach.output_buf.shrink_to_fit();
                        let session = attach.session.clone();
                        let (c, r) = (attach.pending_cols,
                                      attach.pending_rows);
                        self.attach(&session, c, r);
                        return Ok(());
                    }
                    attach.output_buf.extend_from_slice(bin.0);
                    if last {
                        let data = B64.encode(&attach.output_buf);
                        attach.output_buf.clear();
                        crate::emit(json!({"event":"output","host":LOCAL_HOST,
                            "session":attach.session.clone(),"seq":seq,"data":data}));
                    }
                }
            }
            RESIZED => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                let _seq = bin.u64()?;
                let cols = bin.u16()?;
                let rows = bin.u16()?;
                if let Some(attach) = self.attaches.get(&id) {
                    crate::emit(json!({"event":"resized","host":LOCAL_HOST,
                        "session":attach.session.clone(),"cols":cols,"rows":rows}));
                }
            }
            RESYNC => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                if let Some(attach) = self.attaches.get(&id) {
                    let session = attach.session.clone();
                    let (c, r) = self.attaches.get(&id)
                        .map(|a| (a.pending_cols, a.pending_rows))
                        .unwrap_or((80, 24));
                    self.attach(&session, c, r);
                }
            }
            TERMINAL_CLOSED => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                if let Some(attach) = self.attaches.remove(&id) {
                    self.attach_by_session.remove(&attach.session);
                    crate::emit(json!({"event":"closed","host":LOCAL_HOST,
                        "session":attach.session,"reason":"会话已停止"}));
                    self.request_overview();
                }
            }
            ATTACH_ERROR | SNAPSHOT_ERROR => {
                let mut bin = Binary(&frame.payload);
                let id = bin.u64()?;
                let message = String::from_utf8_lossy(bin.0).into_owned();
                if let Some(attach) = self.attaches.remove(&id) {
                    self.attach_by_session.remove(&attach.session);
                }
                diag(&format!("attach error: {message}"));
                emit_error("attach", &message);
            }
            _ => {
                // Unknown frame kind: tolerant — ignore rather than
                // drop the connection (private protocol may grow).
            }
        }
        Ok(())
    }

    fn handle_cmd(&mut self, cmd: &Value) {
        let session = cmd["session"].as_str().unwrap_or("");
        let cols = cmd["cols"].as_u64().unwrap_or(80).clamp(20, 512);
        let rows = cmd["rows"].as_u64().unwrap_or(24).clamp(8, 256);
        match cmd["cmd"].as_str().unwrap_or("") {
            "openSession" => {
                // Attach != viewed (background tabs attach too);
                // the UI sends markViewed only on actual focus.
                self.attach(session, cols, rows);
            }
            "closeSession" => self.detach(session),
            "input" => {
                // Legacy JSON command; Qt uses LocalCmd::Input.
                if let Some(data) = cmd["data"].as_str()
                    .and_then(|d| B64.decode(d).ok()) {
                    self.send_input(session, &data);
                }
            }
            "resize" => {
                if let Some(id) = self.attach_by_session.get(session).copied() {
                    let subscriber = match self.attaches.get_mut(&id) {
                        Some(a) => {
                            a.pending_cols = cols;
                            a.pending_rows = rows;
                            a.subscriber
                        }
                        None => 0,
                    };
                    // subscriber 0 = snapshot not arrived yet;
                    // the pending size flushes with the snapshot.
                    self.send_resize(session, subscriber, cols, rows);
                }
            }
            "createChat" => {
                let mut args = json!({
                    "runtime": cmd["runtime"].as_str().unwrap_or("pi"),
                    "cols": cols, "rows": rows,
                });
                for key in ["cwd", "model", "effort"] {
                    if let Some(v) = cmd[key].as_str().filter(|v| !v.is_empty()) {
                        args[key] = json!(v);
                    }
                }
                if let Some(project) = cmd["project"].as_str().filter(|v| !v.is_empty()) {
                    args["project_id"] = json!(project);
                }
                let _ = self.request("session_start_chat",
                    json!({"args": args}), "startChat");
            }
            "createShell" => {
                let mut args = json!({
                    "scope": "Infer", "cols": cols, "rows": rows,
                    "cwd": cmd["cwd"], "worktree": null,
                });
                if cmd["cwd"].is_null() { args["cwd"] = Value::Null; }
                let _ = self.request("session_start_shell_in", args, "startShell");
            }
            "deleteChat" => {
                // Our synthesized tab id is the session id.
                // Shells close (row deleted); chats archive —
                // session_archive_direct rejects shells.
                let tab = cmd["tab"].as_str().filter(|t| !t.is_empty())
                    .unwrap_or(session);
                if self.session_kinds.get(tab).map(|k| k.as_str())
                    == Some("shell") {
                    let _ = self.request("session_close",
                        json!({"session_id": tab}), "archive");
                } else {
                    let _ = self.request("session_archive_direct",
                        json!({"session_id": tab}), "archive");
                }
            }
            "resumeSession" => {
                let _ = self.request("session_resume", json!({
                    "session_id": session, "cols": cols, "rows": rows,
                    "restore_in_main": null,
                }), "resume");
            }
            "forkSession" => {
                let _ = self.request("session_fork", json!({
                    "source_session_id": session,
                    "title": cmd["title"],
                    "cols": cols, "rows": rows,
                }), "fork");
            }
            "restartSession" => {
                let _ = self.request("session_restart", json!({
                    "session_id": session, "cols": cols, "rows": rows,
                }), "restart");
            }
            "stopSession" => {
                // Same op the companion host runs for Stop.
                let _ = self.request("session_stop",
                    json!({"session_id": session}), "stop");
            }
            "unarchiveSession" => {
                let _ = self.request("session_unarchive", json!({
                    "session_id": session, "restore_in_main": null,
                }), "unarchive");
            }
            "markViewed" => {
                let _ = self.request("mark_direct_sessions_viewed",
                    json!({"session_ids":[session]}), "");
            }
            "setLocalPalette" => {
                // Theme sync (boss ruling): write our palette to
                // the local daemon so local agents flip light/
                // dark with the UI. Daemon persists it (official
                // app + remote viewers affected). Tag empty-ish:
                // failures surface as a toast via emit_error.
                let palette = cmd["palette"].clone();
                if palette.is_object() {
                    let _ = self.request("terminal_palette",
                        json!({"palette": palette}), "setPalette");
                }
            }
            other => {
                crate::emit(json!({"event":"error","host":LOCAL_HOST,
                    "tag":"command","code":"unknownCommand",
                    "message":format!("未知命令：{other}")}));
            }
        }
    }
}


fn run_connected(stream: Stream, cmd_rx: &Receiver<LocalCmd>,
                 cmd_tx: &std::sync::mpsc::Sender<LocalCmd>,
                 generation: u64,
                 enabled: &mut bool,
                 pending_attaches: &mut Vec<Value>,
                 pending_palette: &mut Option<Value>) -> io::Result<()> {
    let writer = Arc::new(Mutex::new(
        stream.try_clone().map_err(|e| e)?));
    // Handshake first (blocking, short): HELLO -> WELCOME/MISMATCH.
    {
        let hello = json!({"exe_sha256": "", "client": "runner-qt"});
        let frame = Frame::json(HELLO, &hello);
        let mut w = writer.lock().unwrap();
        w.write_all(&frame.encode()?)?;
        w.flush()?;
    }
    {
        let mut reader = stream;
        let frame_tx = cmd_tx.clone();
        std::thread::spawn(move || loop {
            match Frame::read(&mut reader) {
                Ok(frame) => {
                    if frame_tx.send(LocalCmd::Frame(
                        generation, Ok(frame))).is_err() { break; }
                }
                Err(e) => {
                    let _ = frame_tx.send(
                        LocalCmd::Frame(generation, Err(e)));
                    break;
                }
            }
        });
    }
    // Welcome must be first frame of this generation. Commands
    // arriving during the handshake are queued, not dropped.
    let mut queued: Vec<LocalCmd> = Vec::new();
    let deadline = Instant::now() + Duration::from_secs(5);
    let first = loop {
        let remaining = deadline.saturating_duration_since(
            Instant::now());
        if remaining.is_zero() {
            return Err(io::Error::new(io::ErrorKind::TimedOut,
                                      "runnerd welcome timeout"));
        }
        match cmd_rx.recv_timeout(remaining) {
            Ok(LocalCmd::Frame(gen, frame)) if gen == generation => {
                break frame?;
            }
            Ok(LocalCmd::Frame(_, _)) => {} // stale generation
            Ok(cmd) => queued.push(cmd),
            Err(RecvTimeoutError::Timeout) => {
                return Err(io::Error::new(io::ErrorKind::TimedOut,
                                          "runnerd welcome timeout"));
            }
            Err(RecvTimeoutError::Disconnected) => {
                return Err(io::Error::new(
                    io::ErrorKind::ConnectionAborted, "reader closed"));
            }
        }
    };
    if first.kind == MISMATCH {
        emit_host_state("error",
            "本地 Runner 版本不兼容（协议不匹配），请更新官方 Runner");
        return Err(io::Error::new(io::ErrorKind::InvalidData, "protocol mismatch"));
    }
    if first.kind != WELCOME {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "expected welcome"));
    }
    let welcome = first.decode_json().unwrap_or(json!({}));
    let pid = welcome["pid"].as_u64().unwrap_or(0);
    crate::emit(json!({"event":"welcome","host":LOCAL_HOST,"route":"local",
                       "endpoint":endpoint(),"pid":pid}));
    emit_host_state("connected", "本地进程");

    let mut session = Session {
        writer,
        next_id: 0,
        pending: HashMap::new(),
        attaches: HashMap::new(),
        attach_by_session: HashMap::new(),
        latest_projects: json!([]),
        latest_entries: json!([]),
        latest_statuses: json!({}),
        latest_mission_snapshots: Vec::new(),
        latest_archived: json!([]),
        session_kinds: HashMap::new(),
        overview_parts: 0,
        overview_round: 0,
        mission_queue: VecDeque::new(),
        mission_in_flight: 0,
        overview_gate: RefreshGate::default(),
        overview_started: Instant::now(),
        last_overview: Instant::now() - Duration::from_secs(10),
        app_version: String::new(),
    };
    let _ = session.request("app_version", json!({}), "appVersion");
    session.request_overview();
    // Replay attaches queued while disconnected (restored tabs
    // open before the pipe connects; dropping them left panes
    // blank forever because Qt had marked them attached), then
    // commands queued during the handshake.
    if let Some(cmd) = pending_palette.take() {
        diag("replay queued palette on connect");
        session.handle_cmd(&cmd);
    }
    for cmd in pending_attaches.drain(..) {
        diag(&format!("replay queued attach session={}",
            cmd["session"].as_str().unwrap_or("")));
        session.handle_cmd(&cmd);
    }
    let mut coalescer = crate::InputCoalescer::new();
    for cmd in queued {
        if handle_local_cmd(&mut session, cmd, enabled,
                            &mut coalescer) {
            return Ok(());
        }
    }
    if let Some((s, d)) = coalescer.flush() {
        session.send_input(&s, &d);
    }

    // One blocking wait for commands, input and daemon frames:
    // a key frame wakes the loop immediately (was: commands
    // drained only on a 250 ms frame-recv timeout). The timeout
    // is just the 3 s overview cadence.
    loop {
        let wait = Duration::from_secs(3)
            .saturating_sub(session.last_overview.elapsed())
            .max(Duration::from_millis(1));
        let first = match cmd_rx.recv_timeout(wait) {
            Ok(cmd) => Some(cmd),
            Err(RecvTimeoutError::Timeout) => None,
            Err(RecvTimeoutError::Disconnected) => {
                return Err(io::Error::new(
                    io::ErrorKind::ConnectionAborted, "reader closed"));
            }
        };
        // Process the wakeup, then drain everything already
        // queued so adjacent inputs coalesce into one frame.
        let mut next = first;
        loop {
            let Some(cmd) = next.take() else { break };
            match cmd {
                LocalCmd::Frame(gen, frame) if gen == generation => {
                    if let Some((s, d)) = coalescer.flush() {
                        session.send_input(&s, &d);
                    }
                    let frame = frame?;
                    session.handle_frame(frame)?;
                }
                LocalCmd::Frame(_, _) => {} // stale generation
                cmd => {
                    if handle_local_cmd(&mut session, cmd, enabled,
                                        &mut coalescer) {
                        return Ok(());
                    }
                }
            }
            next = cmd_rx.try_recv().ok();
        }
        if let Some((s, d)) = coalescer.flush() {
            session.send_input(&s, &d);
        }
        session.check_overview_timeout();
        if session.last_overview.elapsed() > Duration::from_secs(3) {
            session.request_overview();
        }
    }
}

/// One UI command on the connected session. Returns true when
/// the connection should close (local node disabled). Input
/// coalesces with adjacent queued inputs; every other command
/// flushes pending input first (ordering preserved).
fn handle_local_cmd(session: &mut Session, cmd: LocalCmd,
                    enabled: &mut bool,
                    coalescer: &mut crate::InputCoalescer) -> bool {
    match cmd {
        LocalCmd::Input(s, data) => {
            if let Some((fs, fd)) = coalescer.push(s, data) {
                session.send_input(&fs, &fd);
            }
            false
        }
        LocalCmd::Cmd(cmd) => {
            if let Some((s, d)) = coalescer.flush() {
                session.send_input(&s, &d);
            }
            session.handle_cmd(&cmd);
            false
        }
        LocalCmd::SetEnabled(on) => {
            if let Some((s, d)) = coalescer.flush() {
                session.send_input(&s, &d);
            }
            *enabled = on;
            if !on {
                emit_host_state("disconnected", "本地连接已关闭");
                return true;
            }
            false
        }
        LocalCmd::Frame(_, _) => false, // handled by caller
    }
}

/// Local thread: connect-only with retry. Generation change
/// (official update takeover / daemon restart) surfaces as a
/// disconnect; we reconnect and Qt re-attaches open panes.
pub fn local_thread(cmd_rx: Receiver<LocalCmd>,
                    cmd_tx: std::sync::mpsc::Sender<LocalCmd>,
                    mut enabled: bool) {
    let mut announced_down = false;
    let mut generation: u64 = 0;
    // openSession commands received while disconnected, replayed
    // on connect (latest per session wins; closeSession cancels).
    let mut pending_attaches: Vec<Value> = Vec::new();
    // Latest theme palette received while down (startup sync
    // usually beats the pipe); replayed on connect.
    let mut pending_palette: Option<Value> = None;
    loop {
        if !enabled {
            match cmd_rx.recv() {
                Ok(LocalCmd::SetEnabled(on)) => {
                    enabled = on;
                    announced_down = false;
                }
                Ok(LocalCmd::Cmd(cmd))
                    if cmd["cmd"].as_str() == Some("setLocalPalette") => {
                    pending_palette = Some(cmd);
                }
                Ok(LocalCmd::Cmd(_)) | Ok(LocalCmd::Input(_, _)) => {
                    emit_error("", "本地连接已关闭（设置 → 连接）");
                }
                Ok(LocalCmd::Frame(_, _)) => {} // stale reader
                Err(_) => return,
            }
            continue;
        }
        match connect_stream() {
            Ok(stream) => {
                announced_down = false;
                generation += 1;
                match run_connected(stream, &cmd_rx, &cmd_tx,
                                    generation, &mut enabled,
                                    &mut pending_attaches,
                                    &mut pending_palette) {
                    Ok(()) => {}
                    Err(_) => {
                        if enabled {
                            emit_host_state("disconnected",
                                "本地 Runner 已断开，正在重连…");
                        }
                    }
                }
            }
            Err(_) => {
                if !announced_down {
                    announced_down = true;
                    emit_host_state("disconnected",
                        "本地 Runner 未运行，请打开官方 Runner");
                }
            }
        }
        // Retry cadence, still responsive to toggle/commands.
        let deadline = Instant::now() + Duration::from_secs(3);
        while Instant::now() < deadline {
            match cmd_rx.recv_timeout(
                deadline.saturating_duration_since(Instant::now())) {
                Ok(LocalCmd::SetEnabled(on)) => {
                    enabled = on;
                    announced_down = false;
                    break;
                }
                Ok(LocalCmd::Cmd(cmd)) => {
                    match cmd["cmd"].as_str().unwrap_or("") {
                        "openSession" => {
                            let session = cmd["session"].as_str()
                                .unwrap_or("").to_string();
                            pending_attaches.retain(|c|
                                c["session"].as_str() != Some(&session));
                            diag(&format!(
                                "queue attach while down session={session}"));
                            pending_attaches.push(cmd);
                        }
                        "closeSession" => {
                            let session = cmd["session"].as_str()
                                .unwrap_or("");
                            pending_attaches.retain(|c|
                                c["session"].as_str() != Some(session));
                        }
                        "setLocalPalette" => {
                            pending_palette = Some(cmd);
                        }
                        _ => emit_error("",
                            "本地 Runner 未运行，请打开官方 Runner"),
                    }
                }
                Ok(LocalCmd::Input(_, _)) => {
                    emit_error("",
                        "本地 Runner 未运行，请打开官方 Runner");
                }
                Ok(LocalCmd::Frame(_, _)) => {} // stale reader
                Err(_) => break,
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// #6 regression: a silent fake daemon (welcome, then
    /// waits for the client request) must not block the
    /// client's first write while its reader thread waits
    /// for the next frame. Synchronous pipe handles hung
    /// here for the whole observation window.
    #[cfg(windows)]
    #[test]
    fn memory_guard_caps_are_bounded() {
        // 60G incident: accumulation buffers must stay capped
        // well below frame size multiples.
        assert!(MAX_SNAPSHOT_BYTES <= 64 * 1024 * 1024);
        assert!(MAX_OUTPUT_BYTES <= 16 * 1024 * 1024);
        assert!(MAX_SNAPSHOT_BYTES > 0 && MAX_OUTPUT_BYTES > 0);
    }

    #[test]
    fn windows_pipe_write_not_blocked_by_pending_read() {
        use std::ffi::OsStr;
        use std::os::windows::ffi::OsStrExt;
        type Handle = *mut core::ffi::c_void;
        extern "system" {
            fn CreateNamedPipeW(name: *const u16, open_mode: u32,
                                pipe_mode: u32, max_instances: u32,
                                out_buffer: u32, in_buffer: u32,
                                timeout: u32,
                                security: *mut core::ffi::c_void)
                                -> Handle;
            fn ConnectNamedPipe(handle: Handle,
                                overlapped: *mut core::ffi::c_void)
                                -> i32;
            fn CloseHandle(handle: Handle) -> i32;
        }
        const PIPE_ACCESS_DUPLEX: u32 = 0x3;
        const FILE_FLAG_OVERLAPPED: u32 = 0x4000_0000;
        let name = format!(r"\\.\pipe\runner-qt-test-{}",
                           std::process::id());
        let wide: Vec<u16> = OsStr::new(&name)
            .encode_wide().chain(Some(0)).collect();
        let server = unsafe {
            CreateNamedPipeW(wide.as_ptr(),
                             PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                             0, 1, 65536, 65536, 0,
                             std::ptr::null_mut())
        };
        assert!(server as isize != -1, "CreateNamedPipeW failed");
        let server_addr = server as usize;
        let daemon = std::thread::spawn(move || {
            let server = server_addr as Handle;
            // Synchronous connect on an overlapped handle
            // still completes when the client opens.
            unsafe { ConnectNamedPipe(server, std::ptr::null_mut()) };
            // Stay silent: read the client request with a
            // plain overlapped read via WinPipe-shaped FFI is
            // overkill; just wait, then close. The client
            // write must complete into the pipe buffer while
            // its own reader is pending.
            std::thread::sleep(Duration::from_millis(800));
            unsafe { CloseHandle(server) };
        });
        std::thread::sleep(Duration::from_millis(50));
        let mut client = Stream::open(&name).unwrap();
        let mut writer = client.try_clone().unwrap();
        // Reader thread blocks waiting for a frame that the
        // silent daemon never sends (until it closes).
        let reader = std::thread::spawn(move || {
            let _ = Frame::read(&mut client);
        });
        std::thread::sleep(Duration::from_millis(100));
        let started = Instant::now();
        writer.write_all(b"first-request").unwrap();
        writer.flush().unwrap();
        assert!(started.elapsed() < Duration::from_millis(500),
                "write blocked behind pending read: {:?}",
                started.elapsed());
        drop(writer);
        daemon.join().unwrap();
        reader.join().unwrap();
    }

    #[test]
    fn refresh_gate_coalesces() {
        // #7: triggers during a round collapse to one pending
        // round; finish runs it exactly once.
        let mut gate = RefreshGate::default();
        assert!(gate.request());
        assert!(!gate.request());
        assert!(!gate.request());
        assert!(gate.finish());
        assert!(gate.request());
        assert!(!gate.finish());
        assert!(gate.request());
    }

    #[test]
    fn frame_round_trip() {
        let frame = Frame::json(HELLO, &json!({"exe_sha256":"","client":"runner-qt"}));
        let bytes = frame.encode().unwrap();
        let decoded = Frame::read(&mut bytes.as_slice()).unwrap();
        assert_eq!(decoded, frame);
        assert_eq!(decoded.decode_json().unwrap()["client"], "runner-qt");
    }

    #[test]
    fn frame_rejects_bad_length() {
        assert!(Frame::read(&mut [0u8; 4].as_slice()).is_err());
        let huge = (MAX_FRAME as u32 + 1).to_le_bytes();
        assert!(Frame::read(&mut huge.as_slice()).is_err());
    }

    #[test]
    fn session_payload_layout() {
        let payload = session_payload("abc").unwrap();
        assert_eq!(payload, vec![3, 0, b'a', b'b', b'c']);
    }

    #[test]
    fn status_mapping() {
        let (s, u) = map_status(Some(&json!({
            "lifecycle":"running","unread_since":123,
            "observation":{"activity":"working","interactions":[]}})), "running");
        assert_eq!((s.as_str(), u), ("working", true));
        let (s, _) = map_status(Some(&json!({
            "lifecycle":"running",
            "observation":{"activity":"idle",
                "interactions":[{"id":"1","reason":"approval"}]}})), "running");
        assert_eq!(s, "needsYou");
        let (s, _) = map_status(Some(&json!({"lifecycle":"stopped"})), "running");
        assert_eq!(s, "stopped");
        let (s, u) = map_status(None, "crashed");
        assert_eq!((s.as_str(), u), ("stopped", false));
    }

    #[test]
    fn overview_synthesis_shape() {
        let overview = synthesize_overview(
            &json!([{"id":"p1","name":"proj","cwd":"/tmp"}]),
            &json!([
                {"session_id":"s1","project_id":"p1","agent_runtime":"pi",
                 "display_name":"pi chat","status":"running","title":null,
                 "live_title":"live","cwd":"/tmp","resumable":true,
                 "archived_at":null},
                {"session_id":"s2","project_id":null,"agent_runtime":"shell",
                 "display_name":"shell","status":"stopped","title":"term",
                 "cwd":null,"resumable":false,"archived_at":null},
                {"session_id":"s3","agent_runtime":"pi","display_name":"old",
                 "status":"stopped","archived_at":"2026-01-01"},
            ]),
            &json!({"s1":{"lifecycle":"running","unread_since":null,
                "observation":{"activity":"working","interactions":[]}}}),
            &[],
            &json!([]),
        );
        assert_eq!(overview["projects"][0]["name"], "proj");
        assert_eq!(overview["sessions"]["s1"]["title"], "live");
        assert_eq!(overview["sessions"]["s1"]["status"], "working");
        assert_eq!(overview["sessions"]["s1"]["kind"], "chat");
        assert_eq!(overview["sessions"]["s2"]["kind"], "shell");
        assert_eq!(overview["sessions"]["s2"]["status"], "stopped");
        assert!(overview["sessions"].get("s3").is_none());
        assert_eq!(overview["tabs"].as_array().unwrap().len(), 2);
        assert_eq!(overview["tabs"][0]["panes"]["session"], "s1");
        assert_eq!(overview["tabs"][0]["project"], "p1");
        assert_eq!(overview["missions"].as_array().unwrap().len(), 0);
        assert_eq!(overview["archived"].as_array().unwrap().len(), 0);
    }

    #[test]
    fn overview_synthesis_missions_and_archived() {
        let snapshots = vec![json!({
            "mission": {"id":"m1","project_id":"p1","title":"Fix it",
                        "status":"running","cwd":"/tmp",
                        "pinned_at":null,"archived_at":null},
            "phase": "needs_you",
            "crew": {"name":"duo"},
            "sessions": [
                {"id":"a1","handle":"coder","lead":true,
                 "runtime":"pi","status":"running","cwd":"/tmp",
                 "live_title":"Coder"},
                {"id":"a2","handle":"shell","lead":false,
                 "runtime":"shell","status":"running","cwd":"/tmp",
                 "live_title":null},
            ],
            "pending_asks": [
                {"question_id":"q1","asker":"coder",
                 "prompt":"Run tests?","choices":["Yes","No"]},
            ],
        })];
        let overview = synthesize_overview(
            &json!([{"id":"p1","name":"proj","cwd":"/tmp"}]),
            &json!([]),
            &json!({"a1":{"lifecycle":"running","unread_since":5,
                "observation":{"activity":"idle",
                    "interactions":[{"id":"1","reason":"answer"}]}}}),
            &snapshots,
            &json!([{"session_id":"old1","project_id":"p1",
                     "agent_runtime":"pi","display_name":"old chat",
                     "title":null,"live_title":null,"cwd":"/tmp"}]),
        );
        let mission = &overview["missions"][0];
        assert_eq!(mission["title"], "Fix it");
        assert_eq!(mission["crew"], "duo");
        assert_eq!(mission["state"], "running");
        assert_eq!(mission["phase"], "needsYou");
        assert_eq!(mission["members"][0]["handle"], "coder");
        assert_eq!(mission["members"][0]["session"], "a1");
        assert_eq!(mission["shells"][0], "a2");
        assert_eq!(mission["asks"][0]["from"], "coder");
        assert_eq!(mission["asks"][0]["prompt"], "Run tests?");
        assert_eq!(overview["sessions"]["a1"]["kind"], "agent");
        assert_eq!(overview["sessions"]["a1"]["status"], "needsYou");
        assert_eq!(overview["sessions"]["a1"]["unread"], true);
        assert_eq!(overview["sessions"]["a2"]["kind"], "shell");
        assert_eq!(overview["archived"][0]["session"], "old1");
        assert_eq!(overview["archived"][0]["title"], "old chat");
        // Malformed parts degrade instead of failing.
        let bare = synthesize_overview(
            &Value::Null, &Value::Null, &Value::Null,
            &[json!({"nope":1})], &Value::Null);
        assert_eq!(bare["missions"].as_array().unwrap().len(), 0);
        assert_eq!(bare["tabs"].as_array().unwrap().len(), 0);
    }
    /// End-to-end against a fake daemon on a unix socket:
    /// handshake client name, overview synthesis, attach
    /// snapshot+output, input frame. Unix only (Windows pipe
    /// path shares the same frame logic).
    #[cfg(unix)]
    #[test]
    fn fake_daemon_end_to_end() {
        use std::os::unix::net::UnixListener;
        let dir = std::env::temp_dir()
            .join(format!("rq-local-test-{}", std::process::id()));
        let _ = std::fs::create_dir_all(&dir);
        let sock = dir.join("runnerd.sock");
        let _ = std::fs::remove_file(&sock);
        let listener = UnixListener::bind(&sock).unwrap();
        std::env::set_var("RUNNER_QT_LOCAL_ENDPOINT", &sock);
        std::env::set_var("RUNNER_QT_STATE", dir.join("state.json"));

        let (cmd_tx, cmd_rx) = std::sync::mpsc::channel::<LocalCmd>();
        let (event_tx, event_rx) = std::sync::mpsc::channel::<Value>();
        // Capture emit() via the real callback registration.
        static TX: std::sync::OnceLock<
            std::sync::Mutex<Option<std::sync::mpsc::Sender<Value>>>> =
            std::sync::OnceLock::new();
        *TX.get_or_init(|| std::sync::Mutex::new(None))
            .lock().unwrap() = Some(event_tx);
        extern "C" fn cb(json: *const std::ffi::c_char,
                         _ctx: *mut std::ffi::c_void) {
            let text = unsafe { std::ffi::CStr::from_ptr(json) }
                .to_string_lossy().into_owned();
            if let Ok(v) = serde_json::from_str::<Value>(&text) {
                if let Some(tx) = TX.get().unwrap().lock().unwrap().as_ref() {
                    let _ = tx.send(v);
                }
            }
        }
        crate::rq_init(cb, std::ptr::null_mut());

        let daemon = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let hello = Frame::read(&mut stream).unwrap();
            assert_eq!(hello.kind, HELLO);
            let hello_json = hello.decode_json().unwrap();
            assert_eq!(hello_json["client"], "runner-qt");
            assert_eq!(hello_json["exe_sha256"], "");
            let welcome = Frame::json(WELCOME, &json!({
                "exe_sha256":"x","pid":42,
                "started_at":"2026-12-21T00:00:00Z","app_clients":1}));
            stream.write_all(&welcome.encode().unwrap()).unwrap();
            let mut attach_id = 0u64;
            let mut received: Vec<u8> = Vec::new();
            loop {
                let frame = match Frame::read(&mut stream) {
                    Ok(f) => f,
                    Err(_) => break,
                };
                match frame.kind {
                    REQUEST => {
                        let call = frame.decode_json().unwrap();
                        let id = call["id"].as_u64().unwrap();
                        let (name, _) = call["request"].as_object()
                            .unwrap().iter().next().unwrap();
                        assert!(!name.starts_with("remote_"),
                                "must never call remote_* ops");
                        let value = match name.as_str() {
                            "app_version" => json!("0.22.0"),
                            "project_list" => json!([{
                                "id":"p1","name":"proj","cwd":"/tmp"}]),
                            "session_list_recent_direct" => json!([{
                                "session_id":"s1","project_id":"p1",
                                "agent_runtime":"pi",
                                "display_name":"pi chat",
                                "status":"running","title":null,
                                "live_title":null,"cwd":"/tmp",
                                "resumable":true,"archived_at":null}]),
                            "session_status_snapshot" => json!({"s1":{
                                "lifecycle":"running","unread_since":null,
                                "observation":{"activity":"working",
                                    "interactions":[]}}}),
                            "mission_list" => json!([{
                                "id":"m1","title":"Mission",
                                "status":"running","archived_at":null}]),
                            "mission_status" => json!({
                                "mission":{"id":"m1","project_id":"p1",
                                    "title":"Mission","status":"running",
                                    "cwd":"/tmp","pinned_at":null,
                                    "archived_at":null},
                                "phase":"needs_you",
                                "crew":{"name":"duo"},
                                "sessions":[{"id":"a1","handle":"coder",
                                    "lead":true,"runtime":"pi",
                                    "status":"running","cwd":"/tmp",
                                    "live_title":"Coder"}],
                                "pending_asks":[{"question_id":"q1",
                                    "asker":"coder","prompt":"Go?",
                                    "choices":null}]}),
                            "session_list_archived" => json!([{
                                "session_id":"old1","project_id":"p1",
                                "agent_runtime":"pi",
                                "display_name":"old","title":null,
                                "live_title":null,"cwd":"/tmp"}]),
                            _ => json!(null),
                        };
                        let mut response = serde_json::Map::new();
                        response.insert(name.clone(), json!({"Ok": value}));
                        let reply = json!({"id": id,
                            "response": Value::Object(response)});
                        stream.write_all(
                            &Frame::json(RESPONSE, &reply).encode().unwrap()
                        ).unwrap();
                    }
                    ATTACH => {
                        let mut bin = Binary(&frame.payload);
                        attach_id = bin.u64().unwrap();
                        // Snapshot header (vt format) + data + output.
                        let mut header = numbered(SNAPSHOT, attach_id);
                        header.payload.extend_from_slice(&7u64.to_le_bytes());
                        header.payload.extend_from_slice(&10u64.to_le_bytes());
                        header.payload.push(0); // no activity
                        header.payload.push(0); // vt, available
                        header.payload.extend_from_slice(&80u16.to_le_bytes());
                        header.payload.extend_from_slice(&24u16.to_le_bytes());
                        header.payload.extend_from_slice(&9u16.to_le_bytes());
                        header.payload.extend_from_slice(&18u16.to_le_bytes());
                        header.payload.extend_from_slice(&0u64.to_le_bytes());
                        header.payload.extend_from_slice(&u32::MAX.to_le_bytes());
                        header.payload.extend_from_slice(
                            br#"{"controller":"none"}"#);
                        stream.write_all(&header.encode().unwrap()).unwrap();
                        let mut data = numbered(SNAPSHOT_DATA, attach_id);
                        data.payload.push(1);
                        data.payload.extend_from_slice(b"hello");
                        stream.write_all(&data.encode().unwrap()).unwrap();
                        let mut out = numbered(OUTPUT, attach_id);
                        out.payload.extend_from_slice(&11u64.to_le_bytes());
                        out.payload.push(1);
                        out.payload.extend_from_slice(b"world");
                        stream.write_all(&out.encode().unwrap()).unwrap();
                    }
                    INPUT => {
                        let mut bin = Binary(&frame.payload);
                        let len = bin.u16().unwrap() as usize;
                        let _session = bin.take(len).unwrap();
                        // Raw fast-path bytes, coalesced or not:
                        // three rq_input calls, one byte stream.
                        received.extend_from_slice(bin.0);
                        if received.len() >= 5 { break; }
                    }
                    _ => {}
                }
            }
            (attach_id, received)
        });

        // Wait for overview, then open the session.
        let deadline = Instant::now() + Duration::from_secs(10);
        let mut saw_overview = false;
        while Instant::now() < deadline && !saw_overview {
            if let Ok(ev) = event_rx.recv_timeout(Duration::from_millis(200)) {
                if ev["event"] == "overview" && ev["host"] == "local" {
                    assert_eq!(ev["overview"]["sessions"]["s1"]["status"],
                               "working");
                    assert_eq!(ev["overview"]["missions"][0]["phase"],
                               "needsYou");
                    assert_eq!(ev["overview"]["missions"][0]["asks"][0]
                                   ["prompt"], "Go?");
                    assert_eq!(ev["overview"]["archived"][0]["session"],
                               "old1");
                    saw_overview = true;
                }
            }
        }
        assert!(saw_overview, "local overview not emitted");
        crate::rq_command(std::ffi::CString::new(
            r#"{"cmd":"openSession","host":"local","session":"s1","cols":80,"rows":24}"#
        ).unwrap().as_ptr());
        let mut saw_snapshot = false;
        let mut saw_output = false;
        while Instant::now() < deadline && !(saw_snapshot && saw_output) {
            if let Ok(ev) = event_rx.recv_timeout(Duration::from_millis(200)) {
                match ev["event"].as_str() {
                    Some("snapshot") => {
                        assert_eq!(B64.decode(ev["data"].as_str().unwrap())
                            .unwrap(), b"hello");
                        saw_snapshot = true;
                    }
                    Some("output") => {
                        assert_eq!(B64.decode(ev["data"].as_str().unwrap())
                            .unwrap(), b"world");
                        saw_output = true;
                    }
                    _ => {}
                }
            }
        }
        assert!(saw_snapshot && saw_output);
        // Input fast path: raw bytes via rq_input, and it must
        // wake the local loop immediately (the old loop drained
        // commands only every 250 ms).
        let sent_at = Instant::now();
        for chunk in [&b"l"[..], &b"s"[..], &b"\r\x1b[A"[..]] {
            crate::rq_input(
                std::ffi::CString::new("local").unwrap().as_ptr(),
                std::ffi::CString::new("s1").unwrap().as_ptr(),
                chunk.as_ptr(), chunk.len());
        }
        let _ = cmd_tx;
        let _ = cmd_rx;
        let (_attach, received) = daemon.join().unwrap();
        assert_eq!(received, b"ls\r\x1b[A");
        assert!(sent_at.elapsed() < Duration::from_millis(200),
                "local input took {:?} (250 ms poll is back?)",
                sent_at.elapsed());
    }

}
