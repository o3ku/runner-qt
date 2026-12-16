//! Connect JSON API (hub). Same calls as iOS RunnerAPI.swift.
use base64::{engine::general_purpose::STANDARD as B64, Engine};
use serde_json::{json, Value};

pub const ORIGIN: &str = "https://runner.yeelinks.com.cn";
pub const WS_HOST: &str = "runner.yeelinks.com.cn";

pub fn host_info() -> Value {
    let hostname = std::env::var("COMPUTERNAME")
        .or_else(|_| std::env::var("HOSTNAME"))
        .unwrap_or_else(|_| "RunnerQt".into());
    json!({
        "hostname": hostname.chars().take(80).collect::<String>(),
        "platform": if cfg!(windows) { "windows" } else { "linux" },
        "arch": if cfg!(target_arch = "aarch64") { "arm64" } else { "x64" },
        "osVersion": if cfg!(windows) { "Windows" } else { "Linux" },
        "runnerVersion": concat!("runner-qt-", env!("CARGO_PKG_VERSION")),
    })
}

fn post(service: &str, method: &str, body: Value, credential: Option<&str>) -> Result<Value, String> {
    let url = format!("{ORIGIN}/api/runner_server.v1.{service}/{method}");
    let mut req = ureq::post(&url).timeout(std::time::Duration::from_secs(30));
    if let Some(c) = credential {
        req = req.set("Authorization", &format!("Bearer {c}"));
    }
    match req.send_json(body) {
        Ok(resp) => resp.into_json().map_err(|e| e.to_string()),
        Err(ureq::Error::Status(code, resp)) => {
            let v: Value = resp.into_json().unwrap_or_default();
            Err(format!("HTTP {code}: {}", v["message"].as_str().unwrap_or("")))
        }
        Err(e) => Err(e.to_string()),
    }
}

pub fn start_enrollment(identity_public: &[u8]) -> Result<Value, String> {
    post("HostEnrollmentService", "StartEnrollment",
         json!({"host": host_info(), "hostKey": B64.encode(identity_public)}), None)
}
pub fn poll_enrollment(device_code: &str) -> Result<Value, String> {
    post("HostEnrollmentService", "PollEnrollment", json!({"deviceCode": device_code}), None)
}
pub fn list_hosts(credential: &str) -> Result<Value, String> {
    post("HostClientService", "ListAccountHosts", json!({}), Some(credential))
}
