//! Home Assistant WebSocket client.
//!
//! Placeholder only. The real socket will be `tokio-tungstenite` on the tokio
//! runtime. Do not call a blocking HTTP client from async tasks.

#![forbid(unsafe_code)]

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HaEndpoint {
    url: String,
}

impl HaEndpoint {
    pub fn new(url: impl Into<String>) -> Self {
        Self { url: url.into() }
    }

    pub fn url(&self) -> &str {
        &self.url
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Link {
    /// No socket has been opened.
    Disconnected,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Client {
    endpoint: HaEndpoint,
    link: Link,
}

impl Client {
    pub fn new(endpoint: HaEndpoint) -> Self {
        Self {
            endpoint,
            link: Link::Disconnected,
        }
    }

    pub fn endpoint(&self) -> &HaEndpoint {
        &self.endpoint
    }

    pub fn link(&self) -> Link {
        self.link
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn new_client_does_not_connect() {
        let client = Client::new(HaEndpoint::new(
            "ws://homeassistant.local:8123/api/websocket",
        ));
        assert_eq!(client.link(), Link::Disconnected);
        assert_eq!(
            client.endpoint().url(),
            "ws://homeassistant.local:8123/api/websocket"
        );
    }
}
