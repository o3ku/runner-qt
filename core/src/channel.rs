//! Channel handshake, client side. Port of RunnerCore/Channel.swift.
//! Frames: kind byte + body; one WebSocket binary frame = one channel frame.
use crate::cpace::Cpace;
use snow::{Builder, HandshakeState, TransportState};

pub const PAIR_PROLOGUE: &[u8] = b"runner-pair-v1";
pub const CONNECT_PROLOGUE: &[u8] = b"runner-connect-v1";
const MAX_FRAME: usize = 65_536;

#[derive(Debug)]
pub enum ChannelError {
    Reject(String),
    BadHandshake(String),
}
impl std::fmt::Display for ChannelError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self { Self::Reject(r) => write!(f, "reject:{r}"), Self::BadHandshake(m) => write!(f, "bad handshake: {m}") }
    }
}

pub fn frame(kind: u8, body: &[u8]) -> Vec<u8> {
    let mut out = vec![kind];
    out.extend_from_slice(body);
    out
}

pub fn frame_body(frame: &[u8], expecting: u8) -> Result<&[u8], String> {
    if frame.len() > MAX_FRAME || frame.is_empty() { return Err("bad frame".into()); }
    if frame[0] == 0x07 {
        return Err(format!("reject:{}", String::from_utf8_lossy(&frame[1..])));
    }
    if frame[0] != expecting { return Err("unexpected frame kind".into()); }
    Ok(&frame[1..])
}

fn body_or_reject(frame: &[u8], expecting: u8) -> Result<&[u8], ChannelError> {
    if frame.len() > MAX_FRAME || frame.is_empty() {
        return Err(ChannelError::BadHandshake("bad frame".into()));
    }
    if frame[0] == 0x07 {
        return Err(ChannelError::Reject(String::from_utf8_lossy(&frame[1..]).into_owned()));
    }
    if frame[0] != expecting {
        return Err(ChannelError::BadHandshake("unexpected kind".into()));
    }
    Ok(&frame[1..])
}

fn write_msg(hs: &mut HandshakeState, payload: &[u8]) -> Result<Vec<u8>, ChannelError> {
    let mut buf = vec![0u8; payload.len() + 512];
    let n = hs.write_message(payload, &mut buf)
        .map_err(|e| ChannelError::BadHandshake(e.to_string()))?;
    buf.truncate(n);
    Ok(buf)
}
fn read_msg(hs: &mut HandshakeState, msg: &[u8]) -> Result<Vec<u8>, ChannelError> {
    let mut buf = vec![0u8; msg.len() + 512];
    let n = hs.read_message(msg, &mut buf)
        .map_err(|e| ChannelError::BadHandshake(e.to_string()))?;
    buf.truncate(n);
    Ok(buf)
}

/// PIN pairing (initiator): Noise XXpsk3, psk = CPace ISK[..32].
pub struct PairingClient {
    noise: HandshakeState,
    cpace: Cpace,
    sid: [u8; 16],
}
impl PairingClient {
    pub fn start(static_priv: &[u8], pin: &str, sid: [u8; 16], scalar_source: &[u8; 32])
        -> Result<(Self, Vec<u8>), ChannelError> {
        let params = "Noise_XXpsk3_25519_ChaChaPoly_SHA256".parse()
            .map_err(|e: snow::Error| ChannelError::BadHandshake(e.to_string()))?;
        let mut noise = Builder::new(params)
            .prologue(PAIR_PROLOGUE)
            .local_private_key(static_priv)
            .build_initiator()
            .map_err(|e| ChannelError::BadHandshake(e.to_string()))?;
        let cpace = Cpace::new(pin.as_bytes(), PAIR_PROLOGUE, &sid, scalar_source)
            .map_err(|_| ChannelError::BadHandshake("cpace".into()))?;
        let first = write_msg(&mut noise, &[])?;
        let mut body = sid.to_vec();
        body.extend(cpace.share);
        body.extend(first);
        Ok((Self { noise, cpace, sid }, frame(0x03, &body)))
    }

    pub fn finish(mut self, reply: &[u8], device_name: &str)
        -> Result<(TransportState, Vec<u8>, Vec<u8>), ChannelError> {
        let body = body_or_reject(reply, 0x04)?;
        if body.len() != 128 { return Err(ChannelError::BadHandshake("pairReply size".into())); }
        let peer: [u8; 32] = body[..32].try_into().unwrap();
        let isk = self.cpace.isk(&peer, &self.sid, true)
            .map_err(|_| ChannelError::BadHandshake("cpace isk".into()))?;
        read_msg(&mut self.noise, &body[32..])?;
        self.noise.set_psk(3, &isk[..32])
            .map_err(|e| ChannelError::BadHandshake(e.to_string()))?;
        let payload = serde_json::json!({"name": device_name}).to_string();
        let finish = write_msg(&mut self.noise, payload.as_bytes())?;
        let host_key = self.noise.get_remote_static()
            .filter(|k| k.len() == 32)
            .ok_or_else(|| ChannelError::BadHandshake("no host key".into()))?
            .to_vec();
        let transport = self.noise.into_transport_mode()
            .map_err(|e| ChannelError::BadHandshake(e.to_string()))?;
        Ok((transport, frame(0x05, &finish), host_key))
    }
}

/// Reconnect (initiator): Noise IK with the paired host key.
pub struct ConnectClient { noise: HandshakeState }
impl ConnectClient {
    pub fn start(static_priv: &[u8], host_pub: &[u8]) -> Result<(Self, Vec<u8>), ChannelError> {
        let params = "Noise_IK_25519_ChaChaPoly_SHA256".parse()
            .map_err(|e: snow::Error| ChannelError::BadHandshake(e.to_string()))?;
        let mut noise = Builder::new(params)
            .prologue(CONNECT_PROLOGUE)
            .local_private_key(static_priv)
            .remote_public_key(host_pub)
            .build_initiator()
            .map_err(|e| ChannelError::BadHandshake(e.to_string()))?;
        let first = write_msg(&mut noise, &[])?;
        Ok((Self { noise }, frame(0x01, &first)))
    }
    pub fn accept(mut self, reply: &[u8]) -> Result<TransportState, ChannelError> {
        let body = body_or_reject(reply, 0x02)?;
        if body.len() != 48 { return Err(ChannelError::BadHandshake("accept size".into())); }
        read_msg(&mut self.noise, body)?;
        self.noise.into_transport_mode()
            .map_err(|e| ChannelError::BadHandshake(e.to_string()))
    }
}
