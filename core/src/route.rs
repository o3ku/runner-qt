//! Direct-route (LAN / Tailscale) endpoint model and selection
//! policy, following the desktop client (Runner 0.22,
//! docs/features/954-tailscale-remote-access.md): route priority
//! LAN -> Tailscale -> Relay, direct dials race with a 500ms head
//! start before the relay joins, LAN attempts time out after 2s
//! and Tailscale after 3s (dial + handshake + welcome).
//!
//! Endpoints are learned from the companion Welcome message
//! (`lan` / `tailscale` fields) over any route, or entered manually
//! in Settings. A manual endpoint is never overwritten by learning,
//! and a Welcome without a field does not clear a stored endpoint
//! (same rules as desktop `learn_endpoints`).
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::net::IpAddr;
use std::time::Duration;

pub const DEFAULT_DIRECT_PORT: u16 = 41920;
pub const DIRECT_PATH: &str = "/runner/v1/channel";
pub const LAN_TIMEOUT: Duration = Duration::from_secs(2);
pub const TAILSCALE_TIMEOUT: Duration = Duration::from_secs(3);
pub const RELAY_HEAD_START: Duration = Duration::from_millis(500);

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum RouteKind {
    Lan,
    Tailscale,
    Relay,
}

impl RouteKind {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Lan => "lan",
            Self::Tailscale => "tailscale",
            Self::Relay => "relay",
        }
    }
    pub fn is_direct(self) -> bool {
        self != Self::Relay
    }
    /// Priority rank; lower wins.
    pub fn rank(self) -> usize {
        match self {
            Self::Lan => 0,
            Self::Tailscale => 1,
            Self::Relay => 2,
        }
    }
    pub fn direct_timeout(self) -> Option<Duration> {
        match self {
            Self::Lan => Some(LAN_TIMEOUT),
            Self::Tailscale => Some(TAILSCALE_TIMEOUT),
            Self::Relay => None,
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Endpoint {
    pub address: String,
    pub port: u16,
    /// Entered by hand in Settings; learning must not overwrite it.
    #[serde(default)]
    pub manual: bool,
}

impl Endpoint {
    pub fn display(&self) -> String {
        if self.address.contains(':') && !self.address.starts_with('[') {
            format!("[{}]:{}", self.address, self.port)
        } else {
            format!("{}:{}", self.address, self.port)
        }
    }
    pub fn to_json(&self) -> Value {
        json!({"address": self.address, "port": self.port,
               "manual": self.manual, "display": self.display()})
    }
}

/// Per-node direct endpoints + last route that connected, persisted
/// in the state file next to the pairing (keyed by relay host id).
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct NodeRoutes {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub lan: Option<Endpoint>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub tailscale: Option<Endpoint>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub last_route: Option<RouteKind>,
}

impl NodeRoutes {
    pub fn endpoint(&self, route: RouteKind) -> Option<&Endpoint> {
        match route {
            RouteKind::Lan => self.lan.as_ref(),
            RouteKind::Tailscale => self.tailscale.as_ref(),
            RouteKind::Relay => None,
        }
    }
    pub fn has_direct(&self) -> bool {
        self.lan.is_some() || self.tailscale.is_some()
    }
    pub fn to_json(&self) -> Value {
        json!({
            "lan": self.lan.as_ref().map(|e| e.to_json()),
            "tailscale": self.tailscale.as_ref().map(|e| e.to_json()),
            "lastRoute": self.last_route.map(|r| r.as_str()),
        })
    }

    /// Learn endpoints from a Welcome message. Returns true when a
    /// stored endpoint actually changed (new or different address).
    /// Manual endpoints win; absent fields keep the stored value.
    pub fn learn(&mut self, welcome: &Value) -> bool {
        let mut changed = false;
        for (route, field) in [(RouteKind::Lan, "lan"), (RouteKind::Tailscale, "tailscale")] {
            let Some(ep) = parse_welcome_endpoint(&welcome[field]) else { continue };
            let slot = match route {
                RouteKind::Lan => &mut self.lan,
                _ => &mut self.tailscale,
            };
            if slot.as_ref().is_some_and(|cur| cur.manual) {
                continue;
            }
            if slot.as_ref() != Some(&ep) {
                *slot = Some(ep);
                changed = true;
            }
        }
        changed
    }
}

/// Routes to attempt, in priority order. Direct routes need both
/// the Settings toggle and a known endpoint; relay is always the
/// fallback for a paired node.
pub fn plan(direct_enabled: bool, routes: &NodeRoutes) -> Vec<RouteKind> {
    let mut out = Vec::new();
    if direct_enabled {
        if routes.lan.is_some() {
            out.push(RouteKind::Lan);
        }
        if routes.tailscale.is_some() {
            out.push(RouteKind::Tailscale);
        }
    }
    out.push(RouteKind::Relay);
    out
}

/// How long direct dials run alone before the relay joins the race.
/// Desktop always gives direct 500ms; we keep that, except when the
/// last connection already proved direct unavailable and relay won
/// (`last_route == Relay` with endpoints known): then the relay
/// starts immediately so repeat reconnects are not slowed, while
/// direct still races in parallel and wins if it answers first.
pub fn relay_head_start(last_route: Option<RouteKind>, has_direct: bool) -> Duration {
    if !has_direct || last_route == Some(RouteKind::Relay) {
        Duration::ZERO
    } else {
        RELAY_HEAD_START
    }
}

/// After a lower-priority route connects while a higher one is still
/// dialing, how long to wait for the higher route before committing
/// (desktop keeps a watcher and upgrades later; we cannot migrate a
/// live channel, so we take a short grace instead). Only when the
/// higher route is the one that worked last time — otherwise commit
/// at once so an unavailable direct route never delays the relay.
pub fn grace_for(winner: RouteKind, last_route: Option<RouteKind>) -> Duration {
    match (winner, last_route) {
        (RouteKind::Tailscale, Some(RouteKind::Lan)) => Duration::from_millis(300),
        (RouteKind::Relay, Some(r)) if r.is_direct() => Duration::from_millis(500),
        _ => Duration::ZERO,
    }
}

/// Parse a Welcome `lan`/`tailscale` field: {"address","port"}.
/// Invalid or loopback values are ignored (the host listener binds
/// private LAN / Tailscale addresses only, never loopback).
pub fn parse_welcome_endpoint(value: &Value) -> Option<Endpoint> {
    let address = value["address"].as_str()?.trim();
    let port = u16::try_from(value["port"].as_u64()?).ok()?;
    if port == 0 || validate_address(address).is_err() {
        return None;
    }
    Some(Endpoint { address: address.to_string(), port, manual: false })
}

/// Parse a manual Settings entry: `192.168.1.42`,
/// `192.168.1.42:41920`, `mac.tail1a2b.ts.net`,
/// `[fd7a:115c:a1e0::1]:41920`, or a bare IPv6 address. The port
/// defaults to 41920. Empty input clears the manual endpoint.
pub fn parse_manual_endpoint(input: &str) -> Result<Option<Endpoint>, String> {
    let text = input.trim();
    if text.is_empty() {
        return Ok(None);
    }
    if text.contains(char::is_whitespace) || text.contains("://") || text.contains('/') {
        return Err("只填 IP 或主机名（可带 :端口），不要带 ws:// 或路径".into());
    }
    let (address, port) = if let Some(rest) = text.strip_prefix('[') {
        let Some((addr, tail)) = rest.split_once(']') else {
            return Err("IPv6 地址括号不完整".into());
        };
        let port = match tail {
            "" => DEFAULT_DIRECT_PORT,
            _ => parse_port(tail.strip_prefix(':').ok_or("IPv6 地址后只能跟 :端口")?)?,
        };
        (addr.to_string(), port)
    } else if text.matches(':').count() == 1 {
        let (addr, port) = text.split_once(':').unwrap();
        (addr.to_string(), parse_port(port)?)
    } else {
        // No colon (IPv4 / hostname) or several (bare IPv6).
        (text.to_string(), DEFAULT_DIRECT_PORT)
    };
    validate_address(&address)?;
    Ok(Some(Endpoint { address, port, manual: true }))
}

fn parse_port(text: &str) -> Result<u16, String> {
    match text.parse::<u16>() {
        Ok(0) | Err(_) => Err("端口不正确（1-65535）".into()),
        Ok(p) => Ok(p),
    }
}

fn validate_address(address: &str) -> Result<(), String> {
    if address.is_empty() {
        return Err("地址为空".into());
    }
    if let Ok(ip) = address.parse::<IpAddr>() {
        if ip.is_loopback() {
            return Err("主机不监听回环地址；本机节点请填它的局域网或 Tailscale IP".into());
        }
        if ip.is_unspecified() {
            return Err("地址不正确".into());
        }
        return Ok(());
    }
    // Digits-and-dots that is not a valid IPv4 is a typo, not a name.
    if address.chars().all(|c| c.is_ascii_digit() || c == '.') {
        return Err("IPv4 地址不正确".into());
    }
    if address.eq_ignore_ascii_case("localhost") {
        return Err("主机不监听回环地址；本机节点请填它的局域网或 Tailscale IP".into());
    }
    let valid_label = |label: &str| {
        !label.is_empty()
            && label.len() <= 63
            && !label.starts_with('-')
            && !label.ends_with('-')
            && label.chars().all(|c| c.is_ascii_alphanumeric() || c == '-')
    };
    if address.len() > 253 || !address.split('.').all(valid_label) {
        return Err("主机名不正确（只支持 IP 或 MagicDNS 主机名）".into());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ep(address: &str, manual: bool) -> Endpoint {
        Endpoint { address: address.into(), port: DEFAULT_DIRECT_PORT, manual }
    }
    fn routes(lan: bool, ts: bool) -> NodeRoutes {
        NodeRoutes {
            lan: lan.then(|| ep("192.168.1.42", false)),
            tailscale: ts.then(|| ep("100.64.0.9", false)),
            last_route: None,
        }
    }

    #[test]
    fn plan_orders_lan_tailscale_relay() {
        assert_eq!(plan(true, &routes(true, true)),
                   [RouteKind::Lan, RouteKind::Tailscale, RouteKind::Relay]);
        assert_eq!(plan(true, &routes(false, true)),
                   [RouteKind::Tailscale, RouteKind::Relay]);
        assert_eq!(plan(true, &routes(true, false)),
                   [RouteKind::Lan, RouteKind::Relay]);
        assert_eq!(plan(true, &routes(false, false)), [RouteKind::Relay]);
        // Toggle off: relay only, endpoints irrelevant.
        assert_eq!(plan(false, &routes(true, true)), [RouteKind::Relay]);
    }

    #[test]
    fn head_start_skipped_only_when_relay_won_last() {
        assert_eq!(relay_head_start(None, true), RELAY_HEAD_START);
        assert_eq!(relay_head_start(Some(RouteKind::Lan), true), RELAY_HEAD_START);
        assert_eq!(relay_head_start(Some(RouteKind::Tailscale), true), RELAY_HEAD_START);
        assert_eq!(relay_head_start(Some(RouteKind::Relay), true), Duration::ZERO);
        assert_eq!(relay_head_start(None, false), Duration::ZERO);
    }

    #[test]
    fn grace_only_for_last_good_higher_route() {
        assert_eq!(grace_for(RouteKind::Relay, Some(RouteKind::Lan)),
                   Duration::from_millis(500));
        assert_eq!(grace_for(RouteKind::Relay, Some(RouteKind::Relay)), Duration::ZERO);
        assert_eq!(grace_for(RouteKind::Relay, None), Duration::ZERO);
        assert_eq!(grace_for(RouteKind::Tailscale, Some(RouteKind::Lan)),
                   Duration::from_millis(300));
        assert_eq!(grace_for(RouteKind::Tailscale, Some(RouteKind::Tailscale)),
                   Duration::ZERO);
        assert_eq!(grace_for(RouteKind::Lan, Some(RouteKind::Lan)), Duration::ZERO);
    }

    #[test]
    fn manual_endpoint_forms() {
        assert_eq!(parse_manual_endpoint("").unwrap(), None);
        assert_eq!(parse_manual_endpoint("  ").unwrap(), None);
        assert_eq!(parse_manual_endpoint("192.168.1.42").unwrap(),
                   Some(ep("192.168.1.42", true)));
        assert_eq!(parse_manual_endpoint(" 192.168.1.42:42000 ").unwrap(),
                   Some(Endpoint { address: "192.168.1.42".into(), port: 42000, manual: true }));
        assert_eq!(parse_manual_endpoint("mac.tail1a2b.ts.net").unwrap(),
                   Some(ep("mac.tail1a2b.ts.net", true)));
        assert_eq!(parse_manual_endpoint("mac.tail1a2b.ts.net:41920").unwrap(),
                   Some(ep("mac.tail1a2b.ts.net", true)));
        assert_eq!(parse_manual_endpoint("[fd7a:115c:a1e0::1]:41920").unwrap(),
                   Some(ep("fd7a:115c:a1e0::1", true)));
        assert_eq!(parse_manual_endpoint("fd7a:115c:a1e0::1").unwrap(),
                   Some(ep("fd7a:115c:a1e0::1", true)));
        assert_eq!(ep("fd7a::1", true).display(), "[fd7a::1]:41920");
        assert_eq!(ep("192.168.1.42", true).display(), "192.168.1.42:41920");
    }

    #[test]
    fn manual_endpoint_rejects() {
        for bad in ["127.0.0.1", "localhost", "0.0.0.0", "::1",
                    "ws://192.168.1.42:41920/runner/v1/channel",
                    "192.168.1.42/path", "192.168.1.999", "192.168.1",
                    "192.168.1.42:0", "192.168.1.42:99999", "192.168.1.42:",
                    "-bad-.example", "a b", "[fd7a::1", "[fd7a::1]x"] {
            assert!(parse_manual_endpoint(bad).is_err(), "should reject {bad}");
        }
    }

    #[test]
    fn welcome_endpoint_parsing() {
        let ok = json!({"address": "192.168.1.42", "port": 41920});
        assert_eq!(parse_welcome_endpoint(&ok), Some(ep("192.168.1.42", false)));
        let ts = json!({"address": "mac.tail1a2b.ts.net", "port": 41920});
        assert_eq!(parse_welcome_endpoint(&ts), Some(ep("mac.tail1a2b.ts.net", false)));
        for bad in [json!(null), json!({}), json!({"address": "127.0.0.1", "port": 41920}),
                    json!({"address": "192.168.1.42", "port": 0}),
                    json!({"address": "192.168.1.42"}),
                    json!({"address": "", "port": 41920})] {
            assert_eq!(parse_welcome_endpoint(&bad), None, "should ignore {bad}");
        }
    }

    #[test]
    fn learn_respects_manual_and_absent_fields() {
        let mut r = NodeRoutes::default();
        let welcome = json!({"lan": {"address": "192.168.1.42", "port": 41920},
                             "tailscale": {"address": "100.64.0.9", "port": 41920}});
        assert!(r.learn(&welcome));
        assert_eq!(r.lan, Some(ep("192.168.1.42", false)));
        // Same welcome again: no change (no reconnect loop).
        assert!(!r.learn(&welcome));
        // Absent fields do not clear.
        assert!(!r.learn(&json!({})));
        assert!(r.lan.is_some() && r.tailscale.is_some());
        // Changed address is relearned.
        assert!(r.learn(&json!({"lan": {"address": "192.168.1.50", "port": 41920}})));
        assert_eq!(r.lan, Some(ep("192.168.1.50", false)));
        // Manual endpoint is never overwritten.
        r.lan = Some(ep("10.0.0.7", true));
        assert!(!r.learn(&welcome));
        assert_eq!(r.lan, Some(ep("10.0.0.7", true)));
    }
}
