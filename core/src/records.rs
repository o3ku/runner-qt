//! Records layer over Noise transport. Port of RunnerCore/Records.swift.
use snow::TransportState;

pub const INITIAL_CREDIT: usize = 512 * 1024;
pub const CREDIT_THRESHOLD: usize = 64 * 1024;
pub const MAX_MESSAGE: usize = 1024 * 1024;
const MAX_RECORD_BODY: usize = 65_518;
pub const KIND_DATA: u8 = 0x06;

pub struct Records {
    transport: TransportState,
    send_credit: usize,
    receive_credit: usize,
    owed_credit: usize,
    incoming: Vec<u8>,
    outgoing: std::collections::VecDeque<Vec<u8>>,
    outgoing_offset: usize,
}

impl Records {
    pub fn new(transport: TransportState) -> Self {
        Self { transport, send_credit: INITIAL_CREDIT, receive_credit: INITIAL_CREDIT,
               owed_credit: 0, incoming: Vec::new(), outgoing: Default::default(), outgoing_offset: 0 }
    }
    pub fn queue(&mut self, message: Vec<u8>) -> Result<(), String> {
        if message.len() > MAX_MESSAGE { return Err("message too large".into()); }
        self.outgoing.push_back(message);
        Ok(())
    }
    fn encrypt_frame(&mut self, record: &[u8]) -> Result<Vec<u8>, String> {
        let mut buf = vec![0u8; record.len() + 16];
        let n = self.transport.write_message(record, &mut buf).map_err(|e| e.to_string())?;
        buf.truncate(n);
        let mut frame = vec![KIND_DATA];
        frame.extend(buf);
        Ok(frame)
    }
    fn credit_frame(&mut self) -> Result<Vec<u8>, String> {
        let n = self.owed_credit;
        self.owed_credit = 0;
        self.receive_credit += n;
        let mut record = vec![2u8];
        record.extend((n as u32).to_be_bytes());
        self.encrypt_frame(&record)
    }
    pub fn pending_credit(&self) -> usize { self.owed_credit }
    pub fn flush_credit(&mut self, force: bool) -> Result<Option<Vec<u8>>, String> {
        if self.owed_credit > 0 && (force || self.owed_credit >= CREDIT_THRESHOLD) {
            Ok(Some(self.credit_frame()?))
        } else { Ok(None) }
    }
    pub fn next_frame(&mut self) -> Result<Option<Vec<u8>>, String> {
        if self.owed_credit >= CREDIT_THRESHOLD {
            return Ok(Some(self.credit_frame()?));
        }
        let Some(message) = self.outgoing.front() else { return Ok(None) };
        let left = message.len() - self.outgoing_offset;
        if left > 0 && self.send_credit == 0 { return Ok(None); }
        let n = left.min(MAX_RECORD_BODY).min(self.send_credit);
        let end = n == left;
        let mut record = vec![if end { 1 } else { 0 }];
        record.extend_from_slice(&message[self.outgoing_offset..self.outgoing_offset + n]);
        self.outgoing_offset += n;
        self.send_credit -= n;
        if end { self.outgoing.pop_front(); self.outgoing_offset = 0; }
        Ok(Some(self.encrypt_frame(&record)?))
    }
    /// Feed one channel frame; returns a complete message on `end`.
    pub fn receive(&mut self, frame: &[u8]) -> Result<Option<Vec<u8>>, String> {
        let body = crate::channel::frame_body(frame, KIND_DATA)?;
        let mut buf = vec![0u8; body.len()];
        let n = self.transport.read_message(body, &mut buf).map_err(|e| e.to_string())?;
        buf.truncate(n);
        let Some((&kind, bytes)) = buf.split_first() else { return Err("empty record".into()) };
        match kind {
            0 | 1 => {
                if bytes.len() > self.receive_credit || self.incoming.len() + bytes.len() > MAX_MESSAGE {
                    return Err("credit exceeded".into());
                }
                self.receive_credit -= bytes.len();
                self.incoming.extend_from_slice(bytes);
                self.owed_credit += bytes.len();
                if kind == 0 { Ok(None) } else { Ok(Some(std::mem::take(&mut self.incoming))) }
            }
            2 => {
                if bytes.len() != 4 { return Err("bad credit".into()); }
                let n = u32::from_be_bytes(bytes.try_into().unwrap()) as usize;
                if n == 0 || n > INITIAL_CREDIT - self.send_credit { return Err("bad credit amount".into()); }
                self.send_credit += n;
                Ok(None)
            }
            _ => Err("bad record kind".into()),
        }
    }
}
