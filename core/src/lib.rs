//! Protocol core for the Qt Runner client.
//!
//! Owns hub enrollment, presence, per-host companion channels
//! (CPace pairing + Noise + records) and exposes a small C ABI:
//! JSON events out via callback, JSON/plain commands in.
mod api;
mod channel;
mod conn;
mod local;
mod cpace;
mod records;
mod route;
mod state;

pub use state::Pairing;
use serde_json::{json, Value};
use std::collections::HashMap;
use std::ffi::{c_char, c_void, CStr};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, OnceLock};

pub fn random_bytes(n: usize) -> Vec<u8> {
    use rand::RngCore;
    let mut buf = vec![0u8; n];
    rand::thread_rng().fill_bytes(&mut buf);
    buf
}

pub fn x25519_public(private: &[u8]) -> Vec<u8> {
    // Via snow's keypair generation from a fixed private key is not
    // exposed; derive with curve25519-dalek Montgomery form.
    use curve25519_dalek::montgomery::MontgomeryPoint;
    if private.len() != 32 { return vec![0u8; 32]; }
    let mut clamped = [0u8; 32];
    clamped.copy_from_slice(private);
    MontgomeryPoint::mul_base_clamped(clamped).to_bytes().to_vec()
}

pub fn device_name() -> String {
    let name = std::env::var("COMPUTERNAME")
        .or_else(|_| std::env::var("HOSTNAME"))
        .unwrap_or_else(|_| "RunnerQt".into());
    name.chars().take(21).collect()
}

struct Core {
    state: state::State,
    callback: Option<(usize, usize)>, // fn ptr, ctx as usize (Send)
    hosts: HashMap<String, std::sync::mpsc::Sender<conn::HostCmd>>,
    local_tx: Option<std::sync::mpsc::Sender<local::LocalCmd>>,
    presence_started: bool,
}

static CORE: OnceLock<Mutex<Core>> = OnceLock::new();

fn core() -> &'static Mutex<Core> {
    CORE.get_or_init(|| Mutex::new(Core {
        state: state::State::load(),
        callback: None,
        hosts: HashMap::new(),
        local_tx: None,
        presence_started: false,
    }))
}

pub fn with_state<R>(f: impl FnOnce(&mut state::State) -> R) -> R {
    let mut guard = core().lock().unwrap();
    f(&mut guard.state)
}

pub fn emit(event: Value) {
    let cb = { core().lock().unwrap().callback };
    if let Some((func, ctx)) = cb {
        let text = std::ffi::CString::new(event.to_string()).unwrap();
        let f: extern "C" fn(*const c_char, *mut c_void) =
            unsafe { std::mem::transmute(func) };
        f(text.as_ptr(), ctx as *mut c_void);
    }
}

fn ensure_presence() {
    let (credential, start) = {
        let mut guard = core().lock().unwrap();
        let start = !guard.presence_started && guard.state.credential.is_some();
        if start { guard.presence_started = true; }
        (guard.state.credential.clone(), start)
    };
    if start {
        if let Some(credential) = credential {
            let welcomed = Arc::new(AtomicBool::new(false));
            std::thread::spawn(move || conn::presence_thread(credential, welcomed));
        }
    }
}

fn ensure_local() {
    let (tx, enabled) = {
        let mut guard = core().lock().unwrap();
        if guard.local_tx.is_some() { return; }
        let (tx, rx) = std::sync::mpsc::channel();
        guard.local_tx = Some(tx.clone());
        (rx, guard.state.local_enabled)
    };
    std::thread::spawn(move || local::local_thread(tx, enabled));
}

fn send_local(cmd: Value) {
    ensure_local();
    let tx = { core().lock().unwrap().local_tx.clone() };
    if let Some(tx) = tx { let _ = tx.send(local::LocalCmd::Cmd(cmd)); }
}

fn refresh_nodes() {
    let credential = with_state(|s| s.credential.clone());
    let Some(credential) = credential else {
        emit(json!({"event":"enrollment","state":"none"}));
        return;
    };
    std::thread::spawn(move || match api::list_hosts(&credential) {
        Ok(v) => {
            let hosts = v["hosts"].clone();
            let (self_id, paired, direct_enabled, local_enabled, endpoints) =
                with_state(|s| (
                    s.host_id.clone(),
                    s.pairings.keys().cloned().collect::<Vec<_>>(),
                    s.direct_enabled,
                    s.local_enabled,
                    endpoints_json(s),
                ));
            emit(json!({"event":"nodes","hosts":hosts,"selfId":self_id,"paired":paired,
                        "directEnabled":direct_enabled,"localEnabled":local_enabled,
                        "endpoints":endpoints}));
        }
        Err(e) => emit(json!({"event":"error","host":"","tag":"nodes","code":"api","message":e})),
    });
}

fn enroll() {
    let identity_public = with_state(|s| s.identity_public());
    std::thread::spawn(move || {
        let start = match api::start_enrollment(&identity_public) {
            Ok(v) => v,
            Err(e) => {
                emit(json!({"event":"enrollment","state":"failed","message":e}));
                return;
            }
        };
        let device_code = start["deviceCode"].as_str().unwrap_or("").to_string();
        let interval = start["interval"].as_u64().unwrap_or(5).max(1);
        let expires = start["expiresIn"].as_u64().unwrap_or(600);
        emit(json!({"event":"enrollment","state":"waiting",
                    "userCode":start["userCode"],
                    "url":start["verificationUriComplete"],
                    "expiresIn":expires}));
        let deadline = std::time::Instant::now() + std::time::Duration::from_secs(expires);
        while std::time::Instant::now() < deadline {
            std::thread::sleep(std::time::Duration::from_secs(interval));
            let poll = match api::poll_enrollment(&device_code) {
                Ok(v) => v,
                Err(_) => continue,
            };
            match poll["state"].as_str().unwrap_or("") {
                "ENROLLMENT_STATE_PENDING" => continue,
                "ENROLLMENT_STATE_DENIED" => {
                    emit(json!({"event":"enrollment","state":"failed","message":"注册被拒绝"}));
                    return;
                }
                "ENROLLMENT_STATE_EXPIRED" => {
                    emit(json!({"event":"enrollment","state":"failed","message":"验证码已过期，请重试"}));
                    return;
                }
                "ENROLLMENT_STATE_APPROVED" => {
                    let (Some(host_id), Some(credential)) =
                        (poll["hostId"].as_str(), poll["credential"].as_str()) else {
                        emit(json!({"event":"enrollment","state":"failed","message":"批准响应不完整"}));
                        return;
                    };
                    // Activate: first /relay/host welcome before claim deadline.
                    let welcomed = Arc::new(AtomicBool::new(false));
                    {
                        let cred = credential.to_string();
                        let w = welcomed.clone();
                        std::thread::spawn(move || conn::presence_thread(cred, w));
                        core().lock().unwrap().presence_started = true;
                    }
                    let wait_deadline = std::time::Instant::now() + std::time::Duration::from_secs(20);
                    while !welcomed.load(Ordering::SeqCst) && std::time::Instant::now() < wait_deadline {
                        std::thread::sleep(std::time::Duration::from_millis(100));
                    }
                    if !welcomed.load(Ordering::SeqCst) {
                        emit(json!({"event":"enrollment","state":"failed","message":"激活超时，请重试"}));
                        return;
                    }
                    with_state(|s| {
                        s.host_id = Some(host_id.to_string());
                        s.credential = Some(credential.to_string());
                        s.account_username = poll["account"]["username"].as_str().map(String::from);
                        s.account_display_name = poll["account"]["displayName"].as_str().map(String::from);
                        s.save();
                    });
                    emit(json!({"event":"enrollment","state":"done",
                                "username":poll["account"]["username"]}));
                    refresh_nodes();
                    return;
                }
                _ => continue,
            }
        }
        emit(json!({"event":"enrollment","state":"failed","message":"验证码已过期，请重试"}));
    });
}

fn ensure_host(host_id: &str, host_name: &str) -> Option<std::sync::mpsc::Sender<conn::HostCmd>> {
    let mut guard = core().lock().unwrap();
    if let Some(tx) = guard.hosts.get(host_id) { return Some(tx.clone()); }
    let credential = guard.state.credential.clone()?;
    let (tx, rx) = std::sync::mpsc::channel();
    guard.hosts.insert(host_id.to_string(), tx.clone());
    let (id, name) = (host_id.to_string(), host_name.to_string());
    std::thread::spawn(move || conn::host_thread(id, name, credential, rx));
    Some(tx)
}

/// Per-node direct endpoints for the UI (Settings -> 连接 table).
fn endpoints_json(state: &state::State) -> Value {
    let mut map = serde_json::Map::new();
    for (host, routes) in &state.routes {
        map.insert(host.clone(), routes.to_json());
    }
    Value::Object(map)
}

fn emit_endpoints() {
    let (direct_enabled, local_enabled, endpoints) =
        with_state(|s| (s.direct_enabled, s.local_enabled, endpoints_json(s)));
    emit(json!({"event":"endpoints","directEnabled":direct_enabled,
                "localEnabled":local_enabled,"endpoints":endpoints}));
}

fn send_to_host(host_id: &str, msg: Value, tag: &str) {
    let tx = { core().lock().unwrap().hosts.get(host_id).cloned() };
    if let Some(tx) = tx {
        let _ = tx.send(conn::HostCmd::Send(msg, tag.to_string()));
    }
}

// ---- C ABI ----

#[no_mangle]
pub extern "C" fn rq_abi_version() -> u32 { 2 }

#[no_mangle]
pub extern "C" fn rq_core_version() -> *const c_char {
    concat!(env!("CARGO_PKG_VERSION"), "\0").as_ptr().cast()
}

/// Register the JSON event callback and start presence if enrolled.
/// Events: enrollment, nodes, hostState (with route/endpoint),
/// welcome (with route/endpoint), endpoints, overview, status,
/// snapshot, output, resized, closed, closing, result, error, presence.
#[no_mangle]
pub extern "C" fn rq_init(
    callback: extern "C" fn(*const c_char, *mut c_void),
    ctx: *mut c_void,
) {
    {
        let mut guard = core().lock().unwrap();
        guard.callback = Some((callback as usize, ctx as usize));
    }
    ensure_local();
    let enrolled = with_state(|s| s.credential.is_some());
    if enrolled {
        ensure_presence();
        refresh_nodes();
        // Node directory auto-refresh: hub has no directory push to
        // clients, so re-list at low frequency (60s, desktop scope).
        std::thread::spawn(|| loop {
            std::thread::sleep(std::time::Duration::from_secs(60));
            if with_state(|s| s.credential.is_some()) { refresh_nodes(); }
        });
    } else {
        emit(json!({"event":"enrollment","state":"none"}));
    }
}

/// Command entry point. `json` is {"cmd": "...", ...}:
/// enroll | refreshNodes | connect{host,name} | pair{host,name,pin} |
/// openSession{host,session,cols,rows} | input{host,session,data(base64)} |
/// resize{host,session,cols,rows} | takeControl{...} | closeSession{host,session} |
/// createChat{host,project?,cols,rows} | createShell{host,project?,cwd?,cols,rows} |
/// folders{host,path?} | deleteChat{host,tab?,session?} |
/// renameChat{host,tab?,session?,name} | resumeSession{host,session,cols,rows} |
/// forkSession{host,session,title?,cols,rows} |
/// restartSession{host,session,cols,rows} | stopSession{host,session} |
/// unarchiveSession{host,session} (local only: companion has no
/// unarchive action or archived listing) |
/// markViewed{host,session} | setDirectEnabled{enabled} |
/// setManualEndpoint{host,route,address}
#[no_mangle]
pub extern "C" fn rq_command(json_ptr: *const c_char) {
    if json_ptr.is_null() { return; }
    let text = unsafe { CStr::from_ptr(json_ptr) }.to_string_lossy();
    let Ok(cmd) = serde_json::from_str::<Value>(&text) else { return };
    let host = cmd["host"].as_str().unwrap_or("");
    let session = cmd["session"].as_str().unwrap_or("");
    let cols = cmd["cols"].as_u64().unwrap_or(80).clamp(20, 512);
    let rows = cmd["rows"].as_u64().unwrap_or(24).clamp(8, 256);
    if host == local::LOCAL_HOST
        && !matches!(cmd["cmd"].as_str().unwrap_or(""),
                     "connect" | "pair" | "unpair" | "setManualEndpoint") {
        send_local(cmd.clone());
        return;
    }
    match cmd["cmd"].as_str().unwrap_or("") {
        "setLocalEnabled" => {
            let enabled = cmd["enabled"].as_bool().unwrap_or(true);
            with_state(|s| { s.local_enabled = enabled; s.save(); });
            ensure_local();
            let tx = { core().lock().unwrap().local_tx.clone() };
            if let Some(tx) = tx {
                let _ = tx.send(local::LocalCmd::SetEnabled(enabled));
            }
            emit_endpoints();
        }
        "enroll" => enroll(),
        "refreshNodes" => refresh_nodes(),
        "connect" => { ensure_host(host, cmd["name"].as_str().unwrap_or(host)); }
        "pair" => {
            if let Some(tx) = ensure_host(host, cmd["name"].as_str().unwrap_or(host)) {
                let _ = tx.send(conn::HostCmd::Pair(cmd["pin"].as_str().unwrap_or("").into()));
            }
        }
        "openSession" => {
            // Attach is NOT viewing: background tabs attach at
            // startup/reconnect. markViewed is sent by the UI only
            // when the tab is actually focused/viewed, so unread
            // (orange/bold) survives until then.
            send_to_host(host, json!({"type":"attach","session":session,
                "cols":cols,"rows":rows,"control":"take","history":1000}), "attach");
        }
        "input" => send_to_host(host, json!({"type":"input","session":session,
            "data":cmd["data"]}), ""),
        "resize" => send_to_host(host, json!({"type":"viewport","session":session,
            "cols":cols,"rows":rows}), ""),
        "takeControl" => send_to_host(host, json!({"type":"takeControl","session":session,
            "cols":cols,"rows":rows}), ""),
        "closeSession" => send_to_host(host, json!({"type":"detach","session":session}), ""),
        "createChat" => {
            // StartChat requires role or runtime (host rejects neither).
            let mut msg = json!({"type":"startChat","cols":cols,"rows":rows});
            for key in ["project","cwd","runtime","role","model","effort","speed"] {
                if let Some(v) = cmd[key].as_str() {
                    if !v.is_empty() { msg[key] = json!(v); }
                }
            }
            if msg.get("role").is_none() && msg.get("runtime").is_none() {
                msg["runtime"] = json!("pi");
            }
            send_to_host(host, msg, "startChat");
        }
        "createRole" => {
            // Custom agent definition on the host (CreateRole carries
            // command/args; StartChat itself cannot).
            let mut msg = json!({"type":"createRole",
                "handle":cmd["handle"],"name":cmd["name"],
                "runtime":cmd["runtime"],"args":cmd["args"]});
            for key in ["command","workingDir","model"] {
                if let Some(v) = cmd[key].as_str() {
                    if !v.is_empty() { msg[key] = json!(v); }
                }
            }
            send_to_host(host, msg, "createRole");
        }
        "unpair" => {
            with_state(|s| {
                s.pairings.remove(host);
                s.routes.remove(host);
                s.save();
            });
            refresh_nodes();
        }
        "setDirectEnabled" => {
            // Instant save; live channels whose route no longer
            // matches the policy reconnect and re-race.
            let enabled = cmd["enabled"].as_bool().unwrap_or(true);
            with_state(|s| { s.direct_enabled = enabled; s.save(); });
            let senders: Vec<_> = core().lock().unwrap()
                .hosts.values().cloned().collect();
            for tx in senders {
                let _ = tx.send(conn::HostCmd::RoutePolicyChanged(enabled));
            }
            emit_endpoints();
        }
        "setManualEndpoint" => {
            // {host, route: "lan"|"tailscale", address: "ip[:port]"};
            // empty address clears the manual endpoint (learning
            // resumes from the next welcome).
            let route_kind = match cmd["route"].as_str() {
                Some("lan") => route::RouteKind::Lan,
                Some("tailscale") => route::RouteKind::Tailscale,
                _ => return,
            };
            match route::parse_manual_endpoint(cmd["address"].as_str().unwrap_or("")) {
                Ok(endpoint) => {
                    with_state(|s| {
                        let entry = s.routes.entry(host.to_string()).or_default();
                        match route_kind {
                            route::RouteKind::Lan => entry.lan = endpoint,
                            _ => entry.tailscale = endpoint,
                        }
                        s.save();
                    });
                    let tx = { core().lock().unwrap().hosts.get(host).cloned() };
                    if let Some(tx) = tx {
                        let _ = tx.send(conn::HostCmd::EndpointsChanged);
                    }
                    emit_endpoints();
                }
                Err(message) => {
                    emit(json!({"event":"error","host":host,"tag":"direct",
                                "code":"badEndpoint","message":message}));
                    emit_endpoints(); // UI reverts the cell
                }
            }
        }
        "createShell" => {
            let mut msg = json!({"type":"startShell","cols":cols,"rows":rows});
            if let Some(p) = cmd["project"].as_str() { msg["project"] = json!(p); }
            if let Some(c) = cmd["cwd"].as_str() { msg["cwd"] = json!(c); }
            send_to_host(host, msg, "startShell");
        }
        "folders" => {
            // Companion Folders action: subfolder names of a path
            // (directory picker primitive; no file listing exists).
            let mut msg = json!({"type":"folders"});
            if let Some(path) = cmd["path"].as_str() { msg["path"] = json!(path); }
            send_to_host(host, msg, "folders");
        }
        "deleteChat" => {
            // Direct tab chats archive by tab; a session-only
            // target archives that direct session (host rejects
            // mission members / shells it cannot archive).
            let target = match cmd["tab"].as_str().filter(|t| !t.is_empty()) {
                Some(tab) => json!({"kind":"tab","id":tab}),
                None => json!({"kind":"session","id":session}),
            };
            send_to_host(host, json!({"type":"archive","target":target}),
                         "archive")
        }
        "renameChat" => {
            let target = match cmd["tab"].as_str().filter(|t| !t.is_empty()) {
                Some(tab) => json!({"kind":"tab","id":tab}),
                None => json!({"kind":"session","id":session}),
            };
            send_to_host(host, json!({"type":"rename","target":target,
                "name":cmd["name"]}), "rename")
        }
        "resumeSession" => send_to_host(host, json!({"type":"resume","session":session,
            "cols":cols,"rows":rows}), "resume"),
        "forkSession" => {
            let mut msg = json!({"type":"fork","session":session,
                "title":Value::Null,"cols":cols,"rows":rows});
            if let Some(title) = cmd["title"].as_str().filter(|t| !t.is_empty()) {
                msg["title"] = json!(title);
            }
            send_to_host(host, msg, "fork");
        }
        "restartSession" => send_to_host(host, json!({"type":"restart",
            "session":session,"cols":cols,"rows":rows}), "restart"),
        "stopSession" => send_to_host(host, json!({"type":"stop",
            "session":session}), "stop"),
        "unarchiveSession" => {
            // Companion protocol has no unarchive action (and no
            // archived listing to restore from); only the local
            // daemon path above supports it. Surface, don't fake.
            emit(json!({"event":"error","host":host,"tag":"unarchive",
                        "code":"unsupported",
                        "message":"远程节点协议不支持恢复归档会话"}));
        }
        "markViewed" => send_to_host(host, json!({"type":"markViewed","session":session}), ""),
        _ => {}
    }
}
