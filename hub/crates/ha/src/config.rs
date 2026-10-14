//! `FERNANZEIGER_HA_URL` and `FERNANZEIGER_HA_TOKEN`.

use std::env;

/// Where the hub dials Home Assistant, and the long-lived token.
///
/// Debug output redacts the token.
pub struct HaConfig {
    pub(crate) url: String,
    pub(crate) token: String,
}

impl std::fmt::Debug for HaConfig {
    fn fmt(&self, formatter: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        formatter
            .debug_struct("HaConfig")
            .field("url", &self.url)
            .field("token", &"<redacted>")
            .finish()
    }
}

impl HaConfig {
    /// Both variables must be non-empty. `None` means the hub serves an empty snapshot.
    pub fn from_env() -> Option<Self> {
        let url = env::var("FERNANZEIGER_HA_URL").ok()?;
        let token = env::var("FERNANZEIGER_HA_TOKEN").ok()?;
        Self::from_parts(&url, &token)
    }

    pub fn from_parts(url: &str, token: &str) -> Option<Self> {
        let url = normalize_ha_url(url)?;
        let token = token.trim();
        if token.is_empty() {
            return None;
        }
        Some(Self {
            url,
            token: token.to_string(),
        })
    }

    pub fn url(&self) -> &str {
        &self.url
    }
}

/// `http(s)` becomes `ws(s)` and gains `/api/websocket` when that path is missing.
///
/// A `ws` or `wss` URL is kept as written, so a non-default path still works.
pub fn normalize_ha_url(raw: &str) -> Option<String> {
    let raw = raw.trim();
    if raw.is_empty() {
        return None;
    }
    if raw.starts_with("ws://") || raw.starts_with("wss://") {
        let rest = raw.split_once("://").map(|(_, rest)| rest).unwrap_or("");
        if rest.is_empty() || rest.starts_with('/') {
            return None;
        }
        return Some(raw.to_string());
    }
    let (scheme, rest) = if let Some(rest) = raw.strip_prefix("https://") {
        ("wss", rest)
    } else if let Some(rest) = raw.strip_prefix("http://") {
        ("ws", rest)
    } else {
        return None;
    };
    if rest.is_empty() || rest.starts_with('/') {
        return None;
    }
    Some(format!("{scheme}://{}", ensure_api_path(rest)))
}

fn ensure_api_path(rest: &str) -> String {
    let (without_query, query) = match rest.split_once('?') {
        Some((path, query)) => (path, Some(query)),
        None => (rest, None),
    };
    let path = if without_query.ends_with("/api/websocket") {
        without_query.to_string()
    } else if without_query.ends_with('/') {
        format!("{without_query}api/websocket")
    } else {
        format!("{without_query}/api/websocket")
    };
    match query {
        Some(query) => format!("{path}?{query}"),
        None => path,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn http_urls_gain_the_websocket_path() {
        assert_eq!(
            normalize_ha_url("http://ha.local:8123"),
            Some("ws://ha.local:8123/api/websocket".to_string())
        );
        assert_eq!(
            normalize_ha_url("https://ha.local/api/websocket"),
            Some("wss://ha.local/api/websocket".to_string())
        );
        assert_eq!(
            normalize_ha_url("http://ha.local:8123/"),
            Some("ws://ha.local:8123/api/websocket".to_string())
        );
        assert_eq!(
            normalize_ha_url("ws://ha.local:8123/api/websocket"),
            Some("ws://ha.local:8123/api/websocket".to_string())
        );
        assert_eq!(normalize_ha_url("  "), None);
        assert_eq!(normalize_ha_url("ftp://ha.local"), None);
    }

    #[test]
    fn empty_token_is_not_configured() {
        assert!(HaConfig::from_parts("http://ha.local:8123", "  ").is_none());
        let config = HaConfig::from_parts("http://ha.local:8123", "secret").unwrap();
        assert_eq!(config.url(), "ws://ha.local:8123/api/websocket");
        assert!(!format!("{config:?}").contains("secret"));
    }
}
