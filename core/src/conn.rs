//! Per-host connection thread + presence thread. Blocking I/O,
//! mirroring iOS HostConnection/HostPresenceService behavior:
//! 15s companion ping, reconnect backoff capped at 60s, no polling
//! beyond that (hub-communication principle).
//!
//! Route selection follows the desktop client: for a paired node,
//! LAN and Tailscale direct dials (ws://<endpoint>/runner/v1/channel,
//! no Authorization/subprotocol/Origin, same Noise IK + companion
//! v1, raw channel frames) race in parallel; the hub relay joins
//! after a 500ms head start (immediately when relay won last time,
//! so repeat reconnects are not slowed). PIN pairing always uses
//! the relay — direct PIN pairing is rejected by the host, and
//! PairLink first pairing is out of scope. Direct failures are
//! neutral: they never mark the node unpaired, the relay result is
//! authoritative.
use crate::channel::{ChannelError, ConnectClient, PairingClient};
use crate::records::Records;
use crate::route::{self, Endpoint, NodeRoutes, RouteKind};
use crate::{emit, with_state, Pairing};
use base64::{engine::general_purpose::STANDARD as B64, Engine};
use serde_json::{json, Value};
use std::collections::HashMap;
use std::io::ErrorKind;
use std::net::ToSocketAddrs;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{Receiver, RecvTimeoutError};
use std::sync::Arc;
use std::time::{Duration, Instant};
use tungstenite::client::IntoClientRequest;
use tungstenite::Message;

pub enum HostCmd {
    Pair(String),
    /// Companion message without id; tag correlates the result event.
    Send(Value, String),
    /// Raw terminal input (fast path): session + bytes. Adjacent
    /// queued inputs for one session coalesce in the channel loop.
    Input(String, Vec<u8>),
    /// Settings direct toggle flipped; reconnect if the live route
    /// no longer matches the policy.
    RoutePolicyChanged(bool),
    /// Manual endpoint edited for this host; reconnect to re-race.
    EndpointsChanged,
    /// Re-enrollment replaced the credential: retry now.
    Wake,
    Shutdown,
}

type Ws = tungstenite::WebSocket<tungstenite::stream::MaybeTlsStream<std::net::TcpStream>>;

fn set_nonblocking(ws: &Ws, nb: bool) {
    use tungstenite::stream::MaybeTlsStream::*;
    match ws.get_ref() {
        Plain(s) => { let _ = s.set_nonblocking(nb); }
        Rustls(s) => { let _ = s.get_ref().set_nonblocking(nb); }
        _ => {}
    }
}

pub(crate) enum RelayError { AuthInvalid, Other(String) }
impl std::fmt::Display for RelayError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::AuthInvalid => write!(f, "hub 登录凭据已失效"),
            Self::Other(m) => write!(f, "{m}"),
        }
    }
}
fn relay_http_status(e: &tungstenite::Error) -> Option<u16> {
    match e {
        tungstenite::Error::Http(resp) => Some(resp.status().as_u16()),
        _ => None,
    }
}

fn open_relay(path_and_query: &str, credential: &str, protocol: &str)
    -> Result<Ws, RelayError> {
    let url = format!("wss://{}{}", crate::api::WS_HOST, path_and_query);
    let mut req = url.into_client_request()
        .map_err(|e| RelayError::Other(e.to_string()))?;
    let headers = req.headers_mut();
    headers.insert("Authorization", format!("Bearer {credential}").parse().unwrap());
    headers.insert("Sec-WebSocket-Protocol", protocol.parse().unwrap());
    let (ws, _) = tungstenite::connect(req).map_err(|e| {
        if relay_http_status(&e) == Some(401) {
            crate::note_auth_invalid();
            RelayError::AuthInvalid
        } else {
            RelayError::Other(e.to_string())
        }
    })?;
    // Key frames are tiny; Nagle + delayed ACK would add up to
    // ~40 ms to typed input over the relay (direct already sets
    // this in open_direct).
    match ws.get_ref() {
        tungstenite::stream::MaybeTlsStream::Plain(s) => {
            let _ = s.set_nodelay(true);
        }
        tungstenite::stream::MaybeTlsStream::Rustls(s) => {
            let _ = s.get_ref().set_nodelay(true);
        }
        _ => {}
    }
    Ok(ws)
}

/// Direct dial, mirroring desktop `connect_direct`: plain TCP to the
/// endpoint (connect timeout bounded by the attempt deadline), then
/// a WebSocket upgrade to /runner/v1/channel with only the standard
/// upgrade headers — no Authorization, no subprotocol, no Origin.
/// `into_client_request` produces exactly that header set.
fn open_direct(endpoint: &Endpoint, deadline: Instant) -> Result<Ws, String> {
    let addrs: Vec<std::net::SocketAddr> = (endpoint.address.as_str(), endpoint.port)
        .to_socket_addrs()
        .map_err(|e| format!("解析 {} 失败: {e}", endpoint.address))?
        .collect();
    if addrs.is_empty() {
        return Err(format!("解析 {} 无结果", endpoint.address));
    }
    let url = format!("ws://{}{}", endpoint.display(), route::DIRECT_PATH);
    let mut last_err = "direct connect failed".to_string();
    for addr in addrs {
        let remaining = deadline.saturating_duration_since(Instant::now());
        if remaining.is_zero() {
            return Err("timeout".into());
        }
        let tcp = match std::net::TcpStream::connect_timeout(&addr, remaining) {
            Ok(tcp) => tcp,
            Err(e) => { last_err = e.to_string(); continue; }
        };
        let _ = tcp.set_nodelay(true);
        let remaining = deadline.saturating_duration_since(Instant::now());
        if remaining.is_zero() {
            return Err("timeout".into());
        }
        let _ = tcp.set_read_timeout(Some(remaining));
        let _ = tcp.set_write_timeout(Some(remaining));
        let req = url.clone().into_client_request().map_err(|e| e.to_string())?;
        match tungstenite::client(req, tungstenite::stream::MaybeTlsStream::Plain(tcp)) {
            Ok((ws, _)) => {
                // Handshake done; the channel loop polls nonblocking
                // with its own deadlines, so drop the socket timeouts.
                if let tungstenite::stream::MaybeTlsStream::Plain(s) = ws.get_ref() {
                    let _ = s.set_read_timeout(None);
                    let _ = s.set_write_timeout(None);
                }
                return Ok(ws);
            }
            Err(e) => last_err = e.to_string(),
        }
    }
    Err(last_err)
}

fn recv_frame(ws: &mut Ws, deadline: Instant, cancel: Option<&AtomicBool>)
    -> Result<Vec<u8>, String> {
    loop {
        if cancel.is_some_and(|c| c.load(Ordering::SeqCst)) {
            return Err("cancelled".into());
        }
        match ws.read() {
            Ok(Message::Binary(data)) => return Ok(data.to_vec()),
            Ok(Message::Ping(p)) => { let _ = ws.send(Message::Pong(p)); }
            Ok(Message::Close(_)) => return Err("closed".into()),
            Ok(_) => continue,
            Err(tungstenite::Error::Io(e)) if e.kind() == ErrorKind::WouldBlock => {
                if Instant::now() > deadline { return Err("timeout".into()); }
                std::thread::sleep(Duration::from_millis(20));
            }
            Err(e) => return Err(e.to_string()),
        }
    }
}

fn host_event(host: &str, state: &str, message: &str,
              route: Option<RouteKind>, endpoint: Option<&Endpoint>) {
    emit(json!({"event":"hostState","host":host,"state":state,"message":message,
                "route":route.map(|r| r.as_str()).unwrap_or(""),
                "endpoint":endpoint.map(|e| e.display()).unwrap_or_default()}));
}

pub fn host_thread(host_id: String, host_name: String, rx: Receiver<HostCmd>) {
    let mut attempt: u32 = 0;
    let mut pending_pin: Option<String> = None;
    loop {
        let pairing = with_state(|s| s.pairings.get(&host_id).cloned());
        if pairing.is_none() && pending_pin.is_none() {
            host_event(&host_id, "needsPin", "", None, None);
            match rx.recv() {
                Ok(HostCmd::Pair(pin)) => pending_pin = Some(pin),
                Ok(HostCmd::Shutdown) | Err(_) => return,
                Ok(_) => continue,
            }
        }
        host_event(&host_id, if pending_pin.is_some() { "pairing" } else { "connecting" },
                   "", None, None);
        // Fresh credential each attempt: re-enrollment
        // replaces it while this thread lives on.
        let credential = with_state(|s| s.credential.clone())
            .unwrap_or_default();
        match run_channel(&host_id, &host_name, &credential, pairing, pending_pin.take(), &rx) {
            ChannelOutcome::Shutdown => return,
            ChannelOutcome::Reconnect => {
                // Route policy/endpoint change or endpoints just
                // learned over relay: re-race immediately.
                attempt = 0;
            }
            ChannelOutcome::NeedsPin(msg) => {
                host_event(&host_id, "needsPin", &msg, None, None);
                attempt = 0;
            }
            ChannelOutcome::AuthInvalid => {
                host_event(&host_id, "authExpired",
                    "hub 登录凭据已失效，请重新注册", None, None);
                // No retry loop on a dead credential; direct
                // routes already had their chance in the race.
                // Re-enrollment wakes us with the new one.
                loop {
                    match rx.recv() {
                        Ok(HostCmd::Shutdown) | Err(_) => return,
                        Ok(HostCmd::Pair(pin)) => { pending_pin = Some(pin); break; }
                        Ok(HostCmd::Wake) => break,
                        Ok(_) => continue,
                    }
                }
                attempt = 0;
            }
            ChannelOutcome::Paused => {
                host_event(&host_id, "paused", "", None, None);
                // Wait for an explicit command before reconnecting.
                loop {
                    match rx.recv() {
                        Ok(HostCmd::Shutdown) | Err(_) => return,
                        Ok(HostCmd::Pair(pin)) => { pending_pin = Some(pin); break; }
                        Ok(HostCmd::Send(_, _)) | Ok(HostCmd::Input(_, _)) => break,
                        Ok(_) => continue, // policy edits don't wake a paused host
                    }
                }
                attempt = 0;
            }
            ChannelOutcome::Dropped(msg) => {
                attempt += 1;
                host_event(&host_id, "reconnecting", &msg, None, None);
                let cap = 60f64.min(2f64.powi(attempt as i32 - 1));
                let delay = cap * (0.5 + 0.5 * rand::random::<f64>());
                match rx.recv_timeout(Duration::from_secs_f64(delay)) {
                    Ok(HostCmd::Shutdown) => return,
                    Ok(HostCmd::Pair(pin)) => pending_pin = Some(pin),
                    Ok(_) => {} // user action / Wake: retry now
                    Err(RecvTimeoutError::Disconnected) => return,
                    Err(RecvTimeoutError::Timeout) => {}
                }
            }
        }
    }
}

enum ChannelOutcome { Shutdown, Reconnect, NeedsPin(String), Paused, AuthInvalid, Dropped(String) }

fn reject_message(reason: &str, pairing: bool) -> ChannelOutcome {
    match reason {
        "wrongPin" => ChannelOutcome::NeedsPin("PIN 不正确，请重试（连续错 5 次会锁定配对）".into()),
        "pinLocked" => ChannelOutcome::NeedsPin("PIN 已锁定，请在主机 Runner 设置中解锁".into()),
        "noPin" => ChannelOutcome::NeedsPin("主机尚未设置 PIN，请先在主机 Runner 设置 → Remote access 中设置".into()),
        "unknownDevice" => ChannelOutcome::NeedsPin("主机不认识本设备（可能已被撤销），确认后可重新配对".into()),
        "busy" if !pairing => ChannelOutcome::Dropped("主机连接数已满".into()),
        _ if pairing => ChannelOutcome::NeedsPin(format!("配对被主机拒绝（{reason}）")),
        _ => ChannelOutcome::Dropped(format!("连接被主机拒绝（{reason}）")),
    }
}

/// A channel that completed Noise + hello/welcome on one route.
struct Established {
    ws: Ws,
    records: Records,
    welcome: Value,
    route: RouteKind,
    endpoint: Option<Endpoint>,
    new_pairing: Option<Pairing>,
    /// Companion messages that arrived before the welcome; the
    /// winner's are dispatched, losers' are dropped with the socket.
    pre_welcome: Vec<Value>,
}

/// Direct-route failures are neutral (fall through to the next
/// route; never unpaired). Relay failures carry the outcome the
/// host thread should act on.
enum AttemptError {
    Outcome(ChannelOutcome),
    Neutral(String),
}

fn attempt(route_kind: RouteKind, endpoint: Option<Endpoint>,
           host_id: &str, host_name: &str, credential: &str,
           pairing: Option<Pairing>, pin: Option<String>,
           deadline: Instant, cancel: Option<&AtomicBool>)
    -> Result<Established, AttemptError> {
    let direct = route_kind.is_direct();
    let fail = |msg: String| -> AttemptError {
        if direct { AttemptError::Neutral(msg) }
        else { AttemptError::Outcome(ChannelOutcome::Dropped(msg)) }
    };
    let reject = |reason: &str, pairing: bool| -> AttemptError {
        if direct { AttemptError::Neutral(format!("reject:{reason}")) }
        else { AttemptError::Outcome(reject_message(reason, pairing)) }
    };
    let cancelled = || cancel.is_some_and(|c| c.load(Ordering::SeqCst));

    let mut ws = match route_kind {
        RouteKind::Relay => match open_relay(
                &format!("/relay/client?host={host_id}"),
                credential, "runner-client.v1") {
            Ok(ws) => ws,
            Err(RelayError::AuthInvalid) => return Err(
                AttemptError::Outcome(ChannelOutcome::AuthInvalid)),
            Err(e) => return Err(fail(e.to_string())),
        },
        _ => open_direct(endpoint.as_ref().expect("direct endpoint"), deadline)
            .map_err(fail)?,
    };
    if cancelled() { return Err(fail("cancelled".into())); }
    set_nonblocking(&ws, true);

    // Handshake: pairing (XXpsk3+CPace, relay only) or reconnect (IK).
    let mut new_pairing: Option<Pairing> = None;
    let transport = if let Some(pin) = &pin {
        let client_priv = crate::random_bytes(32);
        let sid: [u8; 16] = crate::random_bytes(16).try_into().unwrap();
        let scalar: [u8; 32] = crate::random_bytes(32).try_into().unwrap();
        let (client, frame) = match PairingClient::start(&client_priv, pin, sid, &scalar) {
            Ok(v) => v,
            Err(e) => return Err(AttemptError::Outcome(
                ChannelOutcome::NeedsPin(e.to_string()))),
        };
        if ws.send(Message::Binary(frame.into())).is_err() {
            return Err(fail("send failed".into()));
        }
        let reply = recv_frame(&mut ws, deadline, cancel).map_err(fail)?;
        let device_name = crate::device_name();
        match client.finish(&reply, &device_name) {
            Ok((transport, finish, host_key)) => {
                if ws.send(Message::Binary(finish.into())).is_err() {
                    return Err(fail("send failed".into()));
                }
                new_pairing = Some(Pairing {
                    client_private_key: B64.encode(&client_priv),
                    host_public_key: B64.encode(&host_key),
                    host_name: host_name.to_string(),
                });
                transport
            }
            Err(ChannelError::Reject(r)) => return Err(reject(&r, true)),
            Err(e) => return Err(AttemptError::Outcome(
                ChannelOutcome::NeedsPin(e.to_string()))),
        }
    } else {
        let pairing = pairing.expect("pairing or pin");
        let client_priv = B64.decode(&pairing.client_private_key).unwrap_or_default();
        let host_pub = B64.decode(&pairing.host_public_key).unwrap_or_default();
        let (client, frame) = match ConnectClient::start(&client_priv, &host_pub) {
            Ok(v) => v,
            Err(e) => return Err(fail(e.to_string())),
        };
        if ws.send(Message::Binary(frame.into())).is_err() {
            return Err(fail("send failed".into()));
        }
        let reply = recv_frame(&mut ws, deadline, cancel).map_err(fail)?;
        match client.accept(&reply) {
            Ok(t) => t,
            Err(ChannelError::Reject(r)) => return Err(reject(&r, false)),
            Err(e) => return Err(fail(e.to_string())),
        }
    };
    if cancelled() { return Err(fail("cancelled".into())); }

    let mut records = Records::new(transport);
    // Hello, then wait for welcome (first decrypted data proves pairing).
    let hello = json!({"type":"hello","versions":[1],"client":"qt",
                       "build": concat!("RunnerQt-", env!("CARGO_PKG_VERSION"))});
    if records.queue(serde_json::to_vec(&hello).unwrap()).is_err() {
        return Err(fail("queue hello".into()));
    }
    let mut pre_welcome: Vec<Value> = Vec::new();
    loop {
        if drain(&mut ws, &mut records).is_err() { return Err(fail("send".into())); }
        let frame = recv_frame(&mut ws, deadline, cancel).map_err(fail)?;
        match records.receive(&frame) {
            Ok(Some(data)) => {
                if let Ok(msg) = serde_json::from_slice::<Value>(&data) {
                    if msg["type"] == "welcome" {
                        return Ok(Established {
                            ws, records, welcome: msg, route: route_kind,
                            endpoint, new_pairing, pre_welcome,
                        });
                    } else if msg["type"] == "error" {
                        return Err(fail(format!("[{}] {}",
                            msg["code"].as_str().unwrap_or(""),
                            msg["message"].as_str().unwrap_or(""))));
                    } else {
                        pre_welcome.push(msg);
                    }
                }
            }
            Ok(None) => {}
            Err(e) => return Err(fail(e)),
        }
        let _ = records.flush_credit(true).map(|f| f.map(|f| ws.send(Message::Binary(f.into()))));
    }
}

/// Race the planned routes for a paired node. Direct dials start at
/// once; the relay joins after its head start. First success wins,
/// with a short grace for a higher-priority route that worked last
/// time (see route::grace_for). Losers are cancelled and dropped.
fn race(host_id: &str, host_name: &str, credential: &str,
        pairing: Pairing, direct_enabled: bool, routes: NodeRoutes)
    -> Result<Established, ChannelOutcome> {
    let plan = route::plan(direct_enabled, &routes);
    if plan == [RouteKind::Relay] {
        let deadline = Instant::now() + Duration::from_secs(30);
        return attempt(RouteKind::Relay, None, host_id, host_name, credential,
                       Some(pairing), None, deadline, None)
            .map_err(|e| match e {
                AttemptError::Outcome(o) => o,
                AttemptError::Neutral(m) => ChannelOutcome::Dropped(m),
            });
    }
    let start = Instant::now();
    let head_start = route::relay_head_start(routes.last_route, routes.has_direct());
    let cancel = Arc::new(AtomicBool::new(false));
    let (tx, rx) = std::sync::mpsc::channel::<(RouteKind, Result<Established, AttemptError>)>();
    for kind in &plan {
        let (tx, cancel) = (tx.clone(), cancel.clone());
        let (host_id, host_name, credential, pairing) = (
            host_id.to_string(), host_name.to_string(),
            credential.to_string(), pairing.clone());
        let endpoint = routes.endpoint(*kind).cloned();
        let kind = *kind;
        std::thread::spawn(move || {
            if kind == RouteKind::Relay && !head_start.is_zero() {
                // Head start: give direct a chance to win before
                // touching the hub at all.
                let until = start + head_start;
                while Instant::now() < until {
                    if cancel.load(Ordering::SeqCst) {
                        let _ = tx.send((kind, Err(AttemptError::Neutral("cancelled".into()))));
                        return;
                    }
                    std::thread::sleep(Duration::from_millis(25));
                }
            }
            let deadline = match kind.direct_timeout() {
                Some(timeout) => start + timeout,
                None => Instant::now() + Duration::from_secs(30),
            };
            let result = attempt(kind, endpoint, &host_id, &host_name, &credential,
                                 Some(pairing), None, deadline, Some(&cancel));
            // If the race already committed, the receiver is gone
            // and the established channel drops here.
            let _ = tx.send((kind, result));
        });
    }
    drop(tx);

    let mut pending: Vec<RouteKind> = plan.clone();
    let mut successes: Vec<Established> = Vec::new();
    let mut relay_failure: Option<ChannelOutcome> = None;
    let mut grace_deadline: Option<Instant> = None;
    loop {
        if !successes.is_empty() {
            let best_rank = successes.iter().map(|s| s.route.rank()).min().unwrap();
            let higher_pending = pending.iter().any(|r| r.rank() < best_rank);
            if !higher_pending {
                break;
            }
            let winner = successes.iter()
                .find(|s| s.route.rank() == best_rank).unwrap().route;
            match grace_deadline {
                None => {
                    let grace = route::grace_for(winner, routes.last_route);
                    if grace.is_zero() { break; }
                    grace_deadline = Some(Instant::now() + grace);
                }
                Some(at) if Instant::now() >= at => break,
                Some(_) => {}
            }
        }
        if pending.is_empty() {
            break;
        }
        let wait = grace_deadline
            .map(|at| at.saturating_duration_since(Instant::now()))
            .unwrap_or(Duration::from_millis(100))
            .min(Duration::from_millis(100));
        match rx.recv_timeout(wait) {
            Ok((kind, result)) => {
                pending.retain(|r| *r != kind);
                match result {
                    Ok(est) => successes.push(est),
                    Err(AttemptError::Outcome(o)) => {
                        if kind == RouteKind::Relay { relay_failure = Some(o); }
                    }
                    Err(AttemptError::Neutral(_)) => {}
                }
            }
            Err(RecvTimeoutError::Timeout) => {}
            Err(RecvTimeoutError::Disconnected) => break,
        }
    }
    cancel.store(true, Ordering::SeqCst);
    if successes.is_empty() {
        return Err(relay_failure
            .unwrap_or_else(|| ChannelOutcome::Dropped("所有线路连接失败".into())));
    }
    successes.sort_by_key(|s| s.route.rank());
    Ok(successes.into_iter().next().unwrap())
}

/// Companion input wire message, built directly: the protocol
/// carries base64 data, but no serde Value tree is built or
/// re-serialized on the key path (one allocation: the output).
pub(crate) fn input_wire(session: &str, data: &[u8], id: u64) -> Vec<u8> {
    let b64_len = (data.len() + 2) / 3 * 4;
    let mut out = Vec::with_capacity(64 + session.len() + b64_len);
    out.extend_from_slice(b"{\"type\":\"input\",\"session\":\"");
    // Session ids are host-issued; still JSON-escape properly
    // (into the same allocation).
    for ch in session.chars() {
        match ch {
            '"' => out.extend_from_slice(b"\\\""),
            '\\' => out.extend_from_slice(b"\\\\"),
            c if (c as u32) < 0x20 => {
                out.extend_from_slice(
                    format!("\\u{:04x}", c as u32).as_bytes());
            }
            c => {
                let mut buf = [0u8; 4];
                out.extend_from_slice(c.encode_utf8(&mut buf).as_bytes());
            }
        }
    }
    out.extend_from_slice(b"\",\"data\":\"");
    let start = out.len();
    out.resize(start + b64_len, 0);
    let written = B64.encode_slice(data, &mut out[start..])
        .unwrap_or(0);
    out.truncate(start + written);
    out.extend_from_slice(b"\",\"id\":");
    // Decimal id into a stack buffer (no temp String alloc).
    let mut digits = [0u8; 20];
    let mut n = id;
    let mut i = digits.len();
    loop {
        i -= 1;
        digits[i] = b'0' + (n % 10) as u8;
        n /= 10;
        if n == 0 { break; }
    }
    out.extend_from_slice(&digits[i..]);
    out.push(b'}');
    out
}

fn send_value(records: &mut Records, mut msg: Value, tag: &str,
              next_id: &mut u64,
              pending: &mut HashMap<u64, String>) -> Result<(), String> {
    msg["id"] = json!(*next_id);
    if !tag.is_empty() { pending.insert(*next_id, tag.to_string()); }
    *next_id += 1;
    records.queue(serde_json::to_vec(&msg).unwrap())
}

/// Raw bytes per input message. Base64 inflates by 4/3, so
/// 512 KiB raw stays well under the 1 MiB records cap even
/// with the JSON envelope (#3: a single 768 KiB paste used
/// to encode past the cap and be dropped silently).
const INPUT_CHUNK: usize = 512 * 1024;

/// Split one input burst into wire messages under the
/// records cap, ids assigned in order.
fn input_wires(session: &str, data: &[u8],
               next_id: &mut u64) -> Vec<Vec<u8>> {
    data.chunks(INPUT_CHUNK).map(|chunk| {
        let wire = input_wire(session, chunk, *next_id);
        *next_id += 1;
        wire
    }).collect()
}

fn queue_input(host_id: &str, records: &mut Records, session: &str,
               data: &[u8], next_id: &mut u64) {
    // Chunk before encoding, queue in order: the records
    // layer frames each message and credit flow-controls the
    // stream, so a large paste arrives whole and in order
    // relative to surrounding resize/detach commands (the
    // coalescer flush ordering in run_channel is unchanged).
    for wire in input_wires(session, data, next_id) {
        if let Err(e) = records.queue(wire) {
            emit(json!({"event":"error","host":host_id,
                        "tag":"input",
                        "message":format!("输入发送失败：{e}")}));
            return;
        }
    }
}

fn run_channel(host_id: &str, host_name: &str, credential: &str,
               pairing: Option<Pairing>, pin: Option<String>,
               rx: &Receiver<HostCmd>) -> ChannelOutcome {
    let (direct_enabled, routes) = with_state(|s| (
        s.direct_enabled,
        s.routes.get(host_id).cloned().unwrap_or_default(),
    ));
    let established = if let Some(pin) = pin {
        // PIN pairing always goes through the authenticated relay
        // (desktop behavior; the host rejects direct PIN pairing).
        let deadline = Instant::now() + Duration::from_secs(30);
        match attempt(RouteKind::Relay, None, host_id, host_name, credential,
                      pairing, Some(pin), deadline, None) {
            Ok(est) => est,
            Err(AttemptError::Outcome(o)) => return o,
            Err(AttemptError::Neutral(m)) => return ChannelOutcome::Dropped(m),
        }
    } else {
        match race(host_id, host_name, credential,
                   pairing.expect("pairing or pin"), direct_enabled, routes) {
            Ok(est) => est,
            Err(outcome) => return outcome,
        }
    };
    let Established { mut ws, mut records, welcome, route: route_kind,
                      endpoint, new_pairing, pre_welcome } = established;

    if let Some(p) = new_pairing {
        with_state(|s| { s.pairings.insert(host_id.to_string(), p); s.save(); });
    }
    // Learn direct endpoints from the welcome (any route) and cache
    // the route that just worked.
    let endpoints_changed = with_state(|s| {
        let entry = s.routes.entry(host_id.to_string()).or_default();
        let changed = entry.learn(&welcome);
        entry.last_route = Some(route_kind);
        s.save();
        changed
    });
    emit(json!({"event":"welcome","host":host_id,
                "name":welcome["name"],"features":welcome["features"],
                "route":route_kind.as_str(),
                "endpoint":endpoint.as_ref().map(|e| e.display()).unwrap_or_default()}));
    // Endpoints newly learned over the relay (host just enabled
    // LAN/Tailscale, or first pairing): reconnect once to race
    // direct, before any overview/session state is built on relay.
    // Unchanged endpoints never retrigger this, so no loop when
    // direct turns out unreachable.
    if route_kind == RouteKind::Relay && direct_enabled && endpoints_changed
        && with_state(|s| s.routes.get(host_id).is_some_and(|r| r.has_direct())) {
        return ChannelOutcome::Reconnect;
    }
    host_event(host_id, "connected", "", Some(route_kind), endpoint.as_ref());

    let mut next_id: u64 = 1;
    let mut pending_tags: HashMap<u64, String> = HashMap::new();
    let mut snapshot_buf: Vec<u8> = Vec::new();
    let mut snapshot_meta = json!({});
    for msg in &pre_welcome {
        dispatch(host_id, msg, &mut pending_tags, &mut snapshot_buf, &mut snapshot_meta);
    }
    let _ = send_value(&mut records, json!({"type":"overview"}),
                       "overview", &mut next_id, &mut pending_tags);

    let mut last_ping = Instant::now();
    let mut pong_deadline: Option<Instant> = None;
    let mut credit_flush_at: Option<Instant> = None;
    // Adaptive poll: 1 ms while the user/host is active (typing
    // bursts, streaming output), 10 ms idle. Was a flat 15 ms
    // sleep, i.e. up to 15 ms added to every key frame.
    let mut last_activity = Instant::now();
    let mut coalescer = crate::InputCoalescer::new();
    loop {
        // Commands from UI. Adjacent queued inputs for one
        // session coalesce; any other command flushes first so
        // ordering vs resize/attach/detach is preserved.
        loop {
            match rx.try_recv() {
                Ok(HostCmd::Input(session, data)) => {
                    last_activity = Instant::now();
                    if let Some((s, d)) = coalescer.push(session, data) {
                        queue_input(host_id, &mut records, &s, &d, &mut next_id);
                    }
                }
                Ok(HostCmd::Send(msg, tag)) => {
                    last_activity = Instant::now();
                    if let Some((s, d)) = coalescer.flush() {
                        queue_input(host_id, &mut records, &s, &d, &mut next_id);
                    }
                    let _ = send_value(&mut records, msg, &tag,
                                       &mut next_id, &mut pending_tags);
                }
                Ok(HostCmd::Pair(_)) | Ok(HostCmd::Wake) => {}
                Ok(HostCmd::RoutePolicyChanged(enabled)) => {
                    let has_direct = with_state(|s| s.routes.get(host_id)
                        .is_some_and(|r| r.has_direct()));
                    if (!enabled && route_kind.is_direct())
                        || (enabled && route_kind == RouteKind::Relay && has_direct) {
                        // Best effort: typed input queued in the
                        // same drain must not die with the route.
                        if let Some((s, d)) = coalescer.flush() {
                            queue_input(host_id, &mut records, &s, &d,
                                        &mut next_id);
                        }
                        let _ = drain(&mut ws, &mut records);
                        return ChannelOutcome::Reconnect;
                    }
                }
                Ok(HostCmd::EndpointsChanged) => {
                    let (enabled, has_direct) = with_state(|s| (
                        s.direct_enabled,
                        s.routes.get(host_id).is_some_and(|r| r.has_direct()),
                    ));
                    if enabled && (route_kind.is_direct() || has_direct) {
                        if let Some((s, d)) = coalescer.flush() {
                            queue_input(host_id, &mut records, &s, &d,
                                        &mut next_id);
                        }
                        let _ = drain(&mut ws, &mut records);
                        return ChannelOutcome::Reconnect;
                    }
                }
                Ok(HostCmd::Shutdown) => return ChannelOutcome::Shutdown,
                Err(_) => break,
            }
        }
        if let Some((s, d)) = coalescer.flush() {
            queue_input(host_id, &mut records, &s, &d, &mut next_id);
        }
        if drain(&mut ws, &mut records).is_err() {
            return ChannelOutcome::Dropped("send failed".into());
        }
        // Credit: immediate at threshold, else coalesce 75ms.
        if records.pending_credit() >= crate::records::CREDIT_THRESHOLD {
            credit_flush_at = None;
            if let Ok(Some(f)) = records.flush_credit(true) {
                if ws.send(Message::Binary(f.into())).is_err() {
                    return ChannelOutcome::Dropped("send failed".into());
                }
            }
        } else if records.pending_credit() > 0 && credit_flush_at.is_none() {
            credit_flush_at = Some(Instant::now() + Duration::from_millis(75));
        }
        if let Some(at) = credit_flush_at {
            if Instant::now() >= at {
                credit_flush_at = None;
                if let Ok(Some(f)) = records.flush_credit(true) {
                    if ws.send(Message::Binary(f.into())).is_err() {
                        return ChannelOutcome::Dropped("send failed".into());
                    }
                }
            }
        }
        // 15s ping, 10s pong deadline (half-open detection, as iOS).
        if last_ping.elapsed() >= Duration::from_secs(15) {
            last_ping = Instant::now();
            pong_deadline = Some(Instant::now() + Duration::from_secs(10));
            let _ = send_value(&mut records, json!({"type":"ping"}), "",
                               &mut next_id, &mut pending_tags);
        }
        if let Some(d) = pong_deadline {
            if Instant::now() > d { return ChannelOutcome::Dropped("ping timeout".into()); }
        }
        match ws.read() {
            Ok(Message::Binary(frame)) => {
                last_activity = Instant::now();
                match records.receive(&frame) {
                Ok(Some(data)) => {
                    if let Ok(msg) = serde_json::from_slice::<Value>(&data) {
                        if msg["type"] == "pong" { pong_deadline = None; }
                        if msg["type"] == "closing" && msg["reason"] == "paused" {
                            return ChannelOutcome::Paused;
                        }
                        dispatch(host_id, &msg, &mut pending_tags, &mut snapshot_buf, &mut snapshot_meta);
                    }
                }
                Ok(None) => {}
                Err(e) => return ChannelOutcome::Dropped(e),
                }
            }
            Ok(Message::Ping(p)) => { let _ = ws.send(Message::Pong(p)); }
            Ok(Message::Close(_)) => return ChannelOutcome::Dropped(
                if route_kind.is_direct() { "直连已断开".into() }
                else { "closed by relay".into() }),
            Ok(_) => {}
            Err(tungstenite::Error::Io(e)) if e.kind() == ErrorKind::WouldBlock => {
                let idle = last_activity.elapsed() > Duration::from_secs(2);
                std::thread::sleep(Duration::from_millis(
                    if idle { 10 } else { 1 }));
            }
            Err(e) => return ChannelOutcome::Dropped(e.to_string()),
        }
    }
}

fn drain(ws: &mut Ws, records: &mut Records) -> Result<(), String> {
    loop {
        match records.next_frame()? {
            Some(frame) => ws.send(Message::Binary(frame.into())).map_err(|e| e.to_string())?,
            None => return Ok(()),
        }
    }
}

fn dispatch(host_id: &str, msg: &Value, pending: &mut HashMap<u64, String>,
            snapshot_buf: &mut Vec<u8>, snapshot_meta: &mut Value) {
    match msg["type"].as_str().unwrap_or("") {
        "result" => {
            let id = msg["id"].as_u64().unwrap_or(0);
            let tag = pending.remove(&id).unwrap_or_default();
            if tag == "overview" {
                emit(json!({"event":"overview","host":host_id,"overview":msg["result"]}));
            } else if !tag.is_empty() {
                emit(json!({"event":"result","host":host_id,"tag":tag,"result":msg["result"]}));
            }
        }
        "error" => {
            let id = msg["id"].as_u64().unwrap_or(0);
            let tag = pending.remove(&id).unwrap_or_default();
            emit(json!({"event":"error","host":host_id,"tag":tag,
                        "code":msg["code"],"message":msg["message"]}));
        }
        "overview" => emit(json!({"event":"overview","host":host_id,"overview":msg})),
        "status" => emit(json!({"event":"status","host":host_id,"session":msg["session"],
                                 "status":msg["status"],"reason":msg["reason"],"unread":msg["unread"]})),
        "snapshot" => {
            if snapshot_buf.is_empty() {
                *snapshot_meta = json!({"session":msg["session"],"seq":msg["seq"],
                    "cols":msg["cols"],"rows":msg["rows"],
                    "precedingChar":msg["precedingChar"],"unfinishedLen":msg["unfinishedLen"]});
            }
            if let Some(data) = msg["data"].as_str().and_then(|d| B64.decode(d).ok()) {
                // Memory guard: chunked snapshot accumulation
                // is capped (64 MiB, same as local path).
                if snapshot_buf.len() + data.len()
                    <= 64 * 1024 * 1024 {
                    snapshot_buf.extend(data);
                } else {
                    snapshot_buf.clear();
                    snapshot_buf.shrink_to_fit();
                    emit(json!({"event":"error","host":host_id,
                        "tag":"attach","code":"snapshot-too-large",
                        "message":"会话快照过大，已停止加载"}));
                    return;
                }
            }
            if msg["more"].as_bool() != Some(true) {
                let mut ev = snapshot_meta.clone();
                ev["event"] = json!("snapshot");
                ev["host"] = json!(host_id);
                ev["data"] = json!(B64.encode(&*snapshot_buf));
                snapshot_buf.clear();
                snapshot_buf.shrink_to_fit();
                emit(ev);
            }
        }
        "output" => emit(json!({"event":"output","host":host_id,"session":msg["session"],
                                 "seq":msg["seq"],"data":msg["data"]})),
        "resized" => emit(json!({"event":"resized","host":host_id,"session":msg["session"],
                                  "cols":msg["cols"],"rows":msg["rows"],"controller":msg["controller"]})),
        "closed" => emit(json!({"event":"closed","host":host_id,"session":msg["session"],
                                 "reason":msg["reason"]})),
        "closing" => emit(json!({"event":"closing","host":host_id,"reason":msg["reason"]})),
        _ => {}
    }
}

/// Presence: keep /relay/host open so the hub shows this device
/// online; refuse inbound channels (we never serve as a host).
/// `welcomed` flips true on the first welcome (enrollment activation).
pub fn presence_thread(credential: String, welcomed: std::sync::Arc<std::sync::atomic::AtomicBool>) {
    let mut attempt: u32 = 0;
    loop {
        let close_code = presence_once(&credential, &welcomed);
        if close_code == Some(4401) {
            crate::note_auth_invalid();
            return;
        }
        if close_code == Some(4001) || close_code == Some(4003) {
            emit(json!({"event":"error","host":"","tag":"presence",
                        "code":"halted","message":"凭据被占用或已被移除，presence 已停止"}));
            return;
        }
        attempt += 1;
        let cap = 60f64.min(2f64.powi(attempt as i32 - 1));
        std::thread::sleep(Duration::from_secs_f64(cap * rand::random::<f64>()));
    }
}

fn presence_once(credential: &str, welcomed: &std::sync::atomic::AtomicBool) -> Option<u16> {
    let mut ws = match open_relay("/relay/host", credential, "runner-relay.v1") {
        Ok(ws) => ws,
        Err(RelayError::AuthInvalid) => return Some(4401),
        Err(_) => return None,
    };
    let hello = json!({"type":"hello","host":crate::api::host_info(),"features":["channels"]});
    ws.send(Message::Text(hello.to_string().into())).ok()?;
    loop {
        match ws.read() {
            Ok(Message::Text(text)) => {
                if let Ok(msg) = serde_json::from_str::<Value>(&text) {
                    match msg["type"].as_str() {
                        Some("welcome") => {
                            welcomed.store(true, std::sync::atomic::Ordering::SeqCst);
                            emit(json!({"event":"presence","connected":true}));
                        }
                        Some("channelOpen") => {
                            let close = json!({"type":"closeChannel","channel":msg["channel"]});
                            let _ = ws.send(Message::Text(close.to_string().into()));
                        }
                        _ => {}
                    }
                }
            }
            Ok(Message::Ping(p)) => { let _ = ws.send(Message::Pong(p)); }
            Ok(Message::Close(frame)) => {
                emit(json!({"event":"presence","connected":false}));
                return frame.map(|f| u16::from(f.code));
            }
            Ok(_) => {}
            Err(_) => {
                emit(json!({"event":"presence","connected":false}));
                return None;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;

    #[test]
    fn relay_401_is_auth_invalid() {
        let resp = tungstenite::http::Response::builder()
            .status(401).body(None).unwrap();
        assert_eq!(relay_http_status(
            &tungstenite::Error::Http(resp)), Some(401));
        assert_eq!(relay_http_status(
            &tungstenite::Error::ConnectionClosed), None);
    }

    #[test]
    fn large_paste_chunks_under_cap_and_reassembles() {
        // #3 repro: 768 KiB single paste encoded to 1048624
        // bytes, over the 1 MiB records cap, and was dropped.
        for size in [786_432usize, 3 * 1024 * 1024 + 17] {
            let data: Vec<u8> = (0..size)
                .map(|i| b'a' + (i % 26) as u8).collect();
            let mut next_id = 1u64;
            let wires = input_wires("s1", &data, &mut next_id);
            assert!(wires.len() > 1);
            let mut joined = Vec::new();
            for (i, wire) in wires.iter().enumerate() {
                assert!(wire.len() <= crate::records::MAX_MESSAGE,
                        "wire {} over cap", wire.len());
                let msg: Value = serde_json::from_slice(wire).unwrap();
                assert_eq!(msg["id"].as_u64().unwrap(), 1 + i as u64);
                joined.extend(B64.decode(
                    msg["data"].as_str().unwrap()).unwrap());
            }
            assert_eq!(joined, data);
            assert_eq!(next_id, 1 + wires.len() as u64);
        }
        // Small input stays a single message.
        let mut next_id = 7u64;
        assert_eq!(input_wires("s1", b"hi", &mut next_id).len(), 1);
        assert_eq!(next_id, 8);
    }

    fn keypair() -> (Vec<u8>, Vec<u8>) {
        let params = "Noise_IK_25519_ChaChaPoly_SHA256".parse().unwrap();
        let kp = snow::Builder::new(params).generate_keypair().unwrap();
        (kp.private, kp.public)
    }

    /// Fake direct host: WS upgrade on /runner/v1/channel, Noise IK
    /// responder, hello -> welcome advertising a LAN endpoint.
    /// Verifies the dial carries no Authorization / subprotocol /
    /// Origin (desktop connect_direct) and that IK + records work
    /// over the direct socket exactly as over relay.
    #[test]
    fn direct_attempt_handshake_and_welcome() {
        let (host_priv, host_pub) = keypair();
        let (client_priv, _client_pub) = keypair();
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let port = listener.local_addr().unwrap().port();
        let captured = Arc::new(Mutex::new(Vec::<String>::new()));
        let server = {
            let captured = captured.clone();
            std::thread::spawn(move || {
                let (tcp, _) = listener.accept().unwrap();
                let mut ws = tungstenite::accept_hdr(tcp,
                    |req: &tungstenite::handshake::server::Request,
                     resp: tungstenite::handshake::server::Response| {
                        let mut lines = vec![req.uri().to_string()];
                        for (name, _) in req.headers() {
                            lines.push(name.as_str().to_lowercase());
                        }
                        *captured.lock().unwrap() = lines;
                        Ok(resp)
                    }).unwrap();
                // IK first frame (kind 0x01), reply kind 0x02.
                let first = loop {
                    if let Ok(Message::Binary(data)) = ws.read() { break data; }
                };
                assert_eq!(first[0], 0x01);
                let params = "Noise_IK_25519_ChaChaPoly_SHA256".parse().unwrap();
                let mut noise = snow::Builder::new(params)
                    .prologue(crate::channel::CONNECT_PROLOGUE)
                    .local_private_key(&host_priv)
                    .build_responder().unwrap();
                let mut buf = vec![0u8; 1024];
                noise.read_message(&first[1..], &mut buf).unwrap();
                let n = noise.write_message(&[], &mut buf).unwrap();
                let mut reply = vec![0x02u8];
                reply.extend_from_slice(&buf[..n]);
                ws.send(Message::Binary(reply.into())).unwrap();
                let mut records = Records::new(noise.into_transport_mode().unwrap());
                loop {
                    match ws.read() {
                        Ok(Message::Binary(frame)) => {
                            if let Ok(Some(data)) = records.receive(&frame) {
                                let msg: Value = serde_json::from_slice(&data).unwrap();
                                if msg["type"] == "hello" {
                                    let welcome = json!({"type":"welcome","version":1,
                                        "name":"Studio","runnerVersion":"0.22.0",
                                        "platform":"windows","features":[],
                                        "lan":{"address":"192.168.1.42","port":41920}});
                                    records.queue(serde_json::to_vec(&welcome).unwrap()).unwrap();
                                    while let Ok(Some(f)) = records.next_frame() {
                                        if ws.send(Message::Binary(f.into())).is_err() { return; }
                                    }
                                }
                            }
                        }
                        _ => return,
                    }
                }
            })
        };
        let pairing = Pairing {
            client_private_key: B64.encode(&client_priv),
            host_public_key: B64.encode(&host_pub),
            host_name: "Studio".into(),
        };
        // Loopback here only because the fake host is local; real
        // endpoints are LAN/Tailscale (parser rejects loopback).
        let endpoint = Endpoint { address: "127.0.0.1".into(), port, manual: false };
        let est = attempt(RouteKind::Lan, Some(endpoint), "42", "Studio", "cred",
                          Some(pairing), None,
                          Instant::now() + Duration::from_secs(5), None)
            .unwrap_or_else(|_| panic!("direct attempt should succeed"));
        assert_eq!(est.route, RouteKind::Lan);
        assert_eq!(est.welcome["name"], "Studio");
        let mut routes = NodeRoutes::default();
        assert!(routes.learn(&est.welcome));
        assert_eq!(routes.lan.as_ref().unwrap().address, "192.168.1.42");
        drop(est);
        server.join().unwrap();
        let lines = captured.lock().unwrap();
        assert_eq!(lines[0], route::DIRECT_PATH);
        for forbidden in ["authorization", "sec-websocket-protocol", "origin"] {
            assert!(!lines.iter().any(|h| h == forbidden),
                    "direct dial must not send {forbidden}: {lines:?}");
        }
    }

    #[test]
    fn direct_attempt_failure_is_neutral() {
        // A refused direct dial must not produce a NeedsPin/Dropped
        // outcome; the race falls through to the relay.
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let port = listener.local_addr().unwrap().port();
        drop(listener);
        let (client_priv, _) = keypair();
        let (_, host_pub) = keypair();
        let pairing = Pairing {
            client_private_key: B64.encode(&client_priv),
            host_public_key: B64.encode(&host_pub),
            host_name: "Studio".into(),
        };
        let endpoint = Endpoint { address: "127.0.0.1".into(), port, manual: false };
        let result = attempt(RouteKind::Lan, Some(endpoint), "42", "Studio", "cred",
                             Some(pairing), None,
                             Instant::now() + Duration::from_secs(5), None);
        assert!(matches!(result, Err(AttemptError::Neutral(_))));
    }
}

#[cfg(test)]
mod input_wire_tests {
    use super::*;

    #[test]
    fn wire_matches_value_shape() {
        for (session, data) in [
            ("s1", &b"a"[..]),
            ("sess-\"quoted\\", &b"\x1b[200~paste\x1b[201~"[..]),
            ("s", &[0u8, 1, 2, 250, 255][..]),
            ("", &b""[..]),
        ] {
            let wire = input_wire(session, data, 42);
            let parsed: Value = serde_json::from_slice(&wire).unwrap();
            assert_eq!(parsed["type"], "input");
            assert_eq!(parsed["session"], session);
            assert_eq!(parsed["id"], 42);
            assert_eq!(B64.decode(parsed["data"].as_str().unwrap())
                           .unwrap(), data);
        }
    }

    /// Before/after bench for the remote input bridge. Old path:
    /// Qt JSON+base64 is measured in tests/perf_bench.cpp (H);
    /// here the core half: parse the Qt command Value, clone it,
    /// build the companion Value, serialize. New path: raw bytes
    /// -> input_wire. Run: cargo test --release input_bench --
    /// --ignored --nocapture --test-threads=1
    #[test]
    #[ignore]
    fn input_bench() {
        use std::hint::black_box;
        for size in [1usize, 32, 4096] {
            let data = vec![b'x'; size];
            let qt_json = format!(
                "{{\"cmd\":\"input\",\"host\":\"h1\",\"session\":\"s1\",\"data\":\"{}\"}}",
                B64.encode(&data));
            let iters = if size > 1024 { 20_000 } else { 200_000 };
            crate::counting_alloc::reset();
            let t = Instant::now();
            for i in 0..iters {
                let cmd: Value =
                    serde_json::from_str(black_box(&qt_json)).unwrap();
                let mut msg = json!({"type":"input","session":"s1",
                                     "data":cmd["data"]});
                msg["id"] = json!(i as u64);
                black_box(serde_json::to_vec(&msg).unwrap());
            }
            let old_ns = t.elapsed().as_nanos() as f64 / iters as f64;
            let (old_allocs, old_bytes) =
                crate::counting_alloc::snapshot();
            crate::counting_alloc::reset();
            let t = Instant::now();
            for i in 0..iters {
                black_box(input_wire("s1", black_box(&data), i as u64));
            }
            let new_ns = t.elapsed().as_nanos() as f64 / iters as f64;
            let (new_allocs, new_bytes) =
                crate::counting_alloc::snapshot();
            println!("input core {size:5} B: old {old_ns:8.0} ns/op                       {:.1} allocs/op {} B/op | new {new_ns:8.0} ns/op                       {:.1} allocs/op {} B/op",
                     old_allocs as f64 / iters as f64,
                     old_bytes / iters,
                     new_allocs as f64 / iters as f64,
                     new_bytes / iters);
        }
    }
}
