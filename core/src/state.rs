//! Persisted identity/enrollment/pairings. One JSON file in the
//! per-user config dir (0600 on Unix). Never in the repo.
use base64::{engine::general_purpose::STANDARD as B64, Engine};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::path::PathBuf;

#[derive(Serialize, Deserialize, Clone)]
pub struct Pairing {
    pub client_private_key: String, // base64
    pub host_public_key: String,    // base64
    pub host_name: String,
}

fn default_true() -> bool { true }

#[derive(Serialize, Deserialize, Clone)]
pub struct State {
    /// X25519 identity private key (base64), generated on first run.
    pub identity_private_key: String,
    pub host_id: Option<String>,
    pub credential: Option<String>,
    pub account_username: Option<String>,
    pub account_display_name: Option<String>,
    #[serde(default)]
    pub pairings: HashMap<String, Pairing>,
    /// Prefer LAN/Tailscale direct routes, relay as fallback
    /// (Settings -> 连接, default on like desktop).
    #[serde(default = "default_true")]
    pub direct_enabled: bool,
    /// Connect to the local runnerd process as the 本机 node
    /// (Settings -> 连接, default on, connect-only).
    #[serde(default = "default_true")]
    pub local_enabled: bool,
    /// Learned/manual direct endpoints + last-good route per node,
    /// keyed by relay host id (same key as `pairings`).
    #[serde(default)]
    pub routes: HashMap<String, crate::route::NodeRoutes>,
}

impl Default for State {
    fn default() -> Self {
        Self {
            identity_private_key: String::new(),
            host_id: None,
            credential: None,
            account_username: None,
            account_display_name: None,
            pairings: HashMap::new(),
            direct_enabled: true,
            local_enabled: true,
            routes: HashMap::new(),
        }
    }
}

pub fn state_path() -> PathBuf {
    if let Ok(p) = std::env::var("RUNNER_QT_STATE") { return PathBuf::from(p); }
    #[cfg(windows)]
    let base = std::env::var("APPDATA").unwrap_or_else(|_| ".".into());
    #[cfg(not(windows))]
    let base = std::env::var("XDG_CONFIG_HOME")
        .unwrap_or_else(|_| format!("{}/.config", std::env::var("HOME").unwrap_or_else(|_| ".".into())));
    PathBuf::from(base).join("RunnerQt").join("state.json")
}

impl State {
    pub fn load() -> Self {
        let path = state_path();
        let mut state: State = std::fs::read(&path)
            .ok()
            .and_then(|d| serde_json::from_slice(&d).ok())
            .unwrap_or_default();
        if state.identity_private_key.is_empty() {
            state.identity_private_key = B64.encode(crate::random_bytes(32));
            state.save();
        }
        state
    }
    pub fn save(&self) {
        let path = state_path();
        if let Some(dir) = path.parent() { let _ = std::fs::create_dir_all(dir); }
        if let Ok(data) = serde_json::to_vec_pretty(self) {
            let _ = std::fs::write(&path, data);
            #[cfg(unix)]
            {
                use std::os::unix::fs::PermissionsExt;
                let _ = std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o600));
            }
        }
    }
    pub fn identity_private(&self) -> Vec<u8> {
        B64.decode(&self.identity_private_key).unwrap_or_default()
    }
    pub fn identity_public(&self) -> Vec<u8> {
        crate::x25519_public(&self.identity_private())
    }
}
