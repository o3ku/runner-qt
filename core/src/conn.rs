//! Per-host connection thread + presence thread. Blocking I/O,
//! mirroring iOS HostConnection/HostPresenceService behavior:
//! 15s companion ping, reconnect backoff capped at 60s, no polling
//! beyond that (hub-communication principle).
use crate::channel::{ChannelError, ConnectClient, PairingClient};
use crate::records::Records;
use crate::{emit, with_state, Pairing};
use base64::{engine::general_purpose::STANDARD as B64, Engine};
use serde_json::{json, Value};
use std::collections::HashMap;
use std::io::ErrorKind;
use std::sync::mpsc::{Receiver, RecvTimeoutError};
use std::time::{Duration, Instant};
use tungstenite::client::IntoClientRequest;
use tungstenite::Message;

pub enum HostCmd {
    Pair(String),
    /// Companion message without id; tag correlates the result event.
    Send(Value, String),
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

fn open_relay(path_and_query: &str, credential: &str, protocol: &str) -> Result<Ws, String> {
    let url = format!("wss://{}{}", crate::api::WS_HOST, path_and_query);
    let mut req = url.into_client_request().map_err(|e| e.to_string())?;
    let headers = req.headers_mut();
    headers.insert("Authorization", format!("Bearer {credential}").parse().unwrap());
    headers.insert("Sec-WebSocket-Protocol", protocol.parse().unwrap());
    let (ws, _) = tungstenite::connect(req).map_err(|e| e.to_string())?;
    Ok(ws)
}

fn recv_frame(ws: &mut Ws, deadline: Instant) -> Result<Vec<u8>, String> {
    loop {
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

fn host_event(host: &str, state: &str, message: &str) {
    emit(json!({"event":"hostState","host":host,"state":state,"message":message}));
}

pub fn host_thread(host_id: String, host_name: String, credential: String, rx: Receiver<HostCmd>) {
    let mut attempt: u32 = 0;
    let mut pending_pin: Option<String> = None;
    loop {
        let pairing = with_state(|s| s.pairings.get(&host_id).cloned());
        if pairing.is_none() && pending_pin.is_none() {
            host_event(&host_id, "needsPin", "");
            match rx.recv() {
                Ok(HostCmd::Pair(pin)) => pending_pin = Some(pin),
                Ok(HostCmd::Shutdown) | Err(_) => return,
                Ok(HostCmd::Send(_, _)) => continue,
            }
        }
        host_event(&host_id, if pending_pin.is_some() { "pairing" } else { "connecting" }, "");
        match run_channel(&host_id, &host_name, &credential, pairing, pending_pin.take(), &rx) {
            ChannelOutcome::Shutdown => return,
            ChannelOutcome::NeedsPin(msg) => {
                host_event(&host_id, "needsPin", &msg);
                attempt = 0;
            }
            ChannelOutcome::Paused => {
                host_event(&host_id, "paused", "");
                // Wait for an explicit command before reconnecting.
                match rx.recv() {
                    Ok(HostCmd::Shutdown) | Err(_) => return,
                    Ok(HostCmd::Pair(pin)) => pending_pin = Some(pin),
                    Ok(HostCmd::Send(_, _)) => {}
                }
                attempt = 0;
            }
            ChannelOutcome::Dropped(msg) => {
                attempt += 1;
                host_event(&host_id, "reconnecting", &msg);
                let cap = 60f64.min(2f64.powi(attempt as i32 - 1));
                let delay = cap * (0.5 + 0.5 * rand::random::<f64>());
                match rx.recv_timeout(Duration::from_secs_f64(delay)) {
                    Ok(HostCmd::Shutdown) => return,
                    Ok(HostCmd::Pair(pin)) => pending_pin = Some(pin),
                    Ok(HostCmd::Send(_, _)) => {}
                    Err(RecvTimeoutError::Disconnected) => return,
                    Err(RecvTimeoutError::Timeout) => {}
                }
            }
        }
    }
}

enum ChannelOutcome { Shutdown, NeedsPin(String), Paused, Dropped(String) }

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

fn run_channel(host_id: &str, host_name: &str, credential: &str,
               pairing: Option<Pairing>, pin: Option<String>,
               rx: &Receiver<HostCmd>) -> ChannelOutcome {
    let mut ws = match open_relay(&format!("/relay/client?host={host_id}"), credential, "runner-client.v1") {
        Ok(ws) => ws,
        Err(e) => return ChannelOutcome::Dropped(e),
    };
    set_nonblocking(&ws, true);
    let deadline = Instant::now() + Duration::from_secs(30);

    // Handshake: pairing (XXpsk3+CPace) or reconnect (IK).
    let mut new_pairing: Option<Pairing> = None;
    let transport = if let Some(pin) = &pin {
        let client_priv = crate::random_bytes(32);
        let sid: [u8; 16] = crate::random_bytes(16).try_into().unwrap();
        let scalar: [u8; 32] = crate::random_bytes(32).try_into().unwrap();
        let (client, frame) = match PairingClient::start(&client_priv, pin, sid, &scalar) {
            Ok(v) => v,
            Err(e) => return ChannelOutcome::NeedsPin(e.to_string()),
        };
        if ws.send(Message::Binary(frame.into())).is_err() {
            return ChannelOutcome::Dropped("send failed".into());
        }
        let reply = match recv_frame(&mut ws, deadline) {
            Ok(f) => f,
            Err(e) => return ChannelOutcome::Dropped(e),
        };
        let device_name = crate::device_name();
        match client.finish(&reply, &device_name) {
            Ok((transport, finish, host_key)) => {
                if ws.send(Message::Binary(finish.into())).is_err() {
                    return ChannelOutcome::Dropped("send failed".into());
                }
                new_pairing = Some(Pairing {
                    client_private_key: B64.encode(&client_priv),
                    host_public_key: B64.encode(&host_key),
                    host_name: host_name.to_string(),
                });
                transport
            }
            Err(ChannelError::Reject(r)) => return reject_message(&r, true),
            Err(e) => return ChannelOutcome::NeedsPin(e.to_string()),
        }
    } else {
        let pairing = pairing.expect("pairing or pin");
        let client_priv = B64.decode(&pairing.client_private_key).unwrap_or_default();
        let host_pub = B64.decode(&pairing.host_public_key).unwrap_or_default();
        let (client, frame) = match ConnectClient::start(&client_priv, &host_pub) {
            Ok(v) => v,
            Err(e) => return ChannelOutcome::Dropped(e.to_string()),
        };
        if ws.send(Message::Binary(frame.into())).is_err() {
            return ChannelOutcome::Dropped("send failed".into());
        }
        let reply = match recv_frame(&mut ws, deadline) {
            Ok(f) => f,
            Err(e) => return ChannelOutcome::Dropped(e),
        };
        match client.accept(&reply) {
            Ok(t) => t,
            Err(ChannelError::Reject(r)) => return reject_message(&r, false),
            Err(e) => return ChannelOutcome::Dropped(e.to_string()),
        }
    };

    let mut records = Records::new(transport);
    let mut next_id: u64 = 1;
    let mut pending_tags: HashMap<u64, String> = HashMap::new();
    let mut send_msg = |records: &mut Records, mut msg: Value, tag: &str,
                        pending: &mut HashMap<u64, String>| -> Result<(), String> {
        msg["id"] = json!(next_id);
        if !tag.is_empty() { pending.insert(next_id, tag.to_string()); }
        next_id += 1;
        records.queue(serde_json::to_vec(&msg).unwrap())
    };

    // Hello, then wait for welcome (first decrypted data proves pairing).
    let hello = json!({"type":"hello","versions":[1],"client":"qt",
                       "build": concat!("RunnerQt-", env!("CARGO_PKG_VERSION"))});
    if records.queue(serde_json::to_vec(&hello).unwrap()).is_err() {
        return ChannelOutcome::Dropped("queue hello".into());
    }
    let mut welcomed = false;
    let mut snapshot_buf: Vec<u8> = Vec::new();
    let mut snapshot_meta = json!({});
    while !welcomed {
        if drain(&mut ws, &mut records).is_err() { return ChannelOutcome::Dropped("send".into()); }
        let frame = match recv_frame(&mut ws, deadline) {
            Ok(f) => f,
            Err(e) => return ChannelOutcome::Dropped(e),
        };
        match records.receive(&frame) {
            Ok(Some(data)) => {
                if let Ok(msg) = serde_json::from_slice::<Value>(&data) {
                    if msg["type"] == "welcome" {
                        welcomed = true;
                        emit(json!({"event":"welcome","host":host_id,
                                    "name":msg["name"],"features":msg["features"]}));
                    } else if msg["type"] == "error" {
                        return ChannelOutcome::Dropped(format!("[{}] {}",
                            msg["code"].as_str().unwrap_or(""), msg["message"].as_str().unwrap_or("")));
                    } else {
                        dispatch(host_id, &msg, &mut pending_tags, &mut snapshot_buf, &mut snapshot_meta);
                    }
                }
            }
            Ok(None) => {}
            Err(e) => return ChannelOutcome::Dropped(e),
        }
        let _ = records.flush_credit(true).map(|f| f.map(|f| ws.send(Message::Binary(f.into()))));
    }
    if let Some(p) = new_pairing {
        with_state(|s| { s.pairings.insert(host_id.to_string(), p); s.save(); });
    }
    host_event(host_id, "connected", "");
    let _ = send_msg(&mut records, json!({"type":"overview"}), "overview", &mut pending_tags);

    let mut last_ping = Instant::now();
    let mut pong_deadline: Option<Instant> = None;
    let mut credit_flush_at: Option<Instant> = None;
    loop {
        // Commands from UI.
        loop {
            match rx.try_recv() {
                Ok(HostCmd::Send(msg, tag)) => {
                    let _ = send_msg(&mut records, msg, &tag, &mut pending_tags);
                }
                Ok(HostCmd::Pair(_)) => {} // already connected
                Ok(HostCmd::Shutdown) => return ChannelOutcome::Shutdown,
                Err(_) => break,
            }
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
            let _ = send_msg(&mut records, json!({"type":"ping"}), "", &mut pending_tags);
        }
        if let Some(d) = pong_deadline {
            if Instant::now() > d { return ChannelOutcome::Dropped("ping timeout".into()); }
        }
        match ws.read() {
            Ok(Message::Binary(frame)) => match records.receive(&frame) {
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
            },
            Ok(Message::Ping(p)) => { let _ = ws.send(Message::Pong(p)); }
            Ok(Message::Close(_)) => return ChannelOutcome::Dropped("closed by relay".into()),
            Ok(_) => {}
            Err(tungstenite::Error::Io(e)) if e.kind() == ErrorKind::WouldBlock => {
                std::thread::sleep(Duration::from_millis(15));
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
                snapshot_buf.extend(data);
            }
            if msg["more"].as_bool() != Some(true) {
                let mut ev = snapshot_meta.clone();
                ev["event"] = json!("snapshot");
                ev["host"] = json!(host_id);
                ev["data"] = json!(B64.encode(&*snapshot_buf));
                snapshot_buf.clear();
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
    let mut ws = open_relay("/relay/host", credential, "runner-relay.v1").ok()?;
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
