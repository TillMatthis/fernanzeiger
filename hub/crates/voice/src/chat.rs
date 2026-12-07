//! `ChatBrain` port: provider-neutral OpenAI-compatible outside LLM.
//!
//! Grok is only Till's default (base URL / model / keyword). Cloud gets **text**
//! only — never audio. See `docs/voice-plan.md` ChatBrain + Hybrid C.

use std::fmt;
use std::future::Future;
use std::time::Duration;

use serde::{Deserialize, Serialize};
use serde_json::json;

/// Default entry phrase (Till); override via config.
pub const DEFAULT_CHAT_KEYWORD: &str = "Frag Grok";

/// Default xAI chat model id (Till); any OpenAI-compatible model string works.
pub const DEFAULT_CHAT_MODEL: &str = "grok-3";

/// Default OpenAI-compatible base (Till's xAI).
pub const DEFAULT_CHAT_BASE_URL: &str = "https://api.x.ai/v1";

/// One chat message in a Session follow-up window.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ChatMessage {
    pub role: String,
    pub content: String,
}

impl ChatMessage {
    pub fn system(content: impl Into<String>) -> Self {
        Self {
            role: "system".into(),
            content: content.into(),
        }
    }

    pub fn user(content: impl Into<String>) -> Self {
        Self {
            role: "user".into(),
            content: content.into(),
        }
    }

    pub fn assistant(content: impl Into<String>) -> Self {
        Self {
            role: "assistant".into(),
            content: content.into(),
        }
    }
}

/// Provider-neutral ChatBrain settings (env / secrets).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ChatConfig {
    pub base_url: String,
    pub model: String,
    pub api_key: String,
    pub system_prompt: String,
    pub timeout: Duration,
    /// Entry phrase; default [`DEFAULT_CHAT_KEYWORD`].
    pub keyword: String,
}

impl ChatConfig {
    /// Read optional ChatBrain settings. Returns `None` when base URL or API key is missing.
    ///
    /// - `FERNANZEIGER_CHAT_BASE_URL` — OpenAI-compatible root (e.g. `https://api.x.ai/v1`)
    /// - `FERNANZEIGER_CHAT_API_KEY` — bearer secret
    /// - `FERNANZEIGER_CHAT_MODEL` — default `grok-3`
    /// - `FERNANZEIGER_CHAT_SYSTEM` — optional system prompt
    /// - `FERNANZEIGER_CHAT_TIMEOUT_MS` — default `30000`
    /// - `FERNANZEIGER_CHAT_KEYWORD` — default `Frag Grok`
    pub fn from_env() -> Option<Self> {
        let base_url = std::env::var("FERNANZEIGER_CHAT_BASE_URL")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| DEFAULT_CHAT_BASE_URL.to_string());
        let api_key = std::env::var("FERNANZEIGER_CHAT_API_KEY")
            .ok()
            .filter(|v| !v.is_empty())?;
        let model = std::env::var("FERNANZEIGER_CHAT_MODEL")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| DEFAULT_CHAT_MODEL.to_string());
        let system_prompt = std::env::var("FERNANZEIGER_CHAT_SYSTEM")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| {
                "Du bist ein hilfreicher Hausassistent. Antworte kurz auf Deutsch.".into()
            });
        let timeout_ms = std::env::var("FERNANZEIGER_CHAT_TIMEOUT_MS")
            .ok()
            .and_then(|v| v.parse().ok())
            .unwrap_or(30_000_u64);
        let keyword = std::env::var("FERNANZEIGER_CHAT_KEYWORD")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| DEFAULT_CHAT_KEYWORD.to_string());
        Some(Self {
            base_url: trim_trailing_slash(&base_url),
            model,
            api_key,
            system_prompt,
            timeout: Duration::from_millis(timeout_ms),
            keyword,
        })
    }
}

fn trim_trailing_slash(url: &str) -> String {
    url.trim().trim_end_matches('/').to_string()
}

/// Request for one ChatBrain completion.
#[derive(Debug, Clone)]
pub struct ChatRequest<'a> {
    pub messages: &'a [ChatMessage],
}

/// Reply text from ChatBrain.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ChatReply {
    pub text: String,
}

/// Failure from a [`ChatBrain`].
#[derive(Debug)]
pub enum ChatError {
    NotConfigured,
    Connect(String),
    TimedOut,
    Protocol(String),
    Api(String),
}

impl fmt::Display for ChatError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::NotConfigured => write!(f, "chat not configured"),
            Self::Connect(text) => write!(f, "chat connect: {text}"),
            Self::TimedOut => write!(f, "chat timed out"),
            Self::Protocol(text) => write!(f, "chat protocol: {text}"),
            Self::Api(text) => write!(f, "chat api: {text}"),
        }
    }
}

impl std::error::Error for ChatError {}

/// Swap-out outside LLM (OpenAI-compatible HTTP today).
pub trait ChatBrain: Send + Sync {
    fn name(&self) -> &'static str;

    fn complete(
        &self,
        request: ChatRequest<'_>,
    ) -> impl Future<Output = Result<ChatReply, ChatError>> + Send;
}

/// OpenAI-compatible `/chat/completions` client.
#[derive(Debug, Clone)]
pub struct OpenAiCompatibleChat {
    config: ChatConfig,
    client: reqwest::Client,
}

impl OpenAiCompatibleChat {
    pub fn new(config: ChatConfig) -> Result<Self, ChatError> {
        let client = reqwest::Client::builder()
            .timeout(config.timeout)
            .build()
            .map_err(|err| ChatError::Connect(err.to_string()))?;
        Ok(Self { config, client })
    }

    pub fn config(&self) -> &ChatConfig {
        &self.config
    }

    pub fn keyword(&self) -> &str {
        &self.config.keyword
    }
}

impl ChatBrain for OpenAiCompatibleChat {
    fn name(&self) -> &'static str {
        "openai-compatible"
    }

    async fn complete(&self, request: ChatRequest<'_>) -> Result<ChatReply, ChatError> {
        let url = format!("{}/chat/completions", self.config.base_url);
        let mut messages: Vec<ChatMessage> = Vec::with_capacity(request.messages.len() + 1);
        if !self.config.system_prompt.is_empty() {
            messages.push(ChatMessage::system(&self.config.system_prompt));
        }
        messages.extend(request.messages.iter().cloned());
        let body = json!({
            "model": self.config.model,
            "messages": messages,
        });
        let response = self
            .client
            .post(&url)
            .bearer_auth(&self.config.api_key)
            .json(&body)
            .send()
            .await
            .map_err(|err| {
                if err.is_timeout() {
                    ChatError::TimedOut
                } else {
                    ChatError::Connect(err.to_string())
                }
            })?;
        let status = response.status();
        let value: serde_json::Value = response
            .json()
            .await
            .map_err(|err| ChatError::Protocol(err.to_string()))?;
        if !status.is_success() {
            let message = value
                .pointer("/error/message")
                .and_then(|v| v.as_str())
                .unwrap_or("request failed");
            return Err(ChatError::Api(format!("{status}: {message}")));
        }
        let text = value
            .pointer("/choices/0/message/content")
            .and_then(|v| v.as_str())
            .map(str::trim)
            .filter(|t| !t.is_empty())
            .ok_or_else(|| ChatError::Protocol("missing choices[0].message.content".into()))?
            .to_string();
        Ok(ChatReply { text })
    }
}

/// If `text` starts with the configured keyword (case-insensitive), return the remainder.
///
/// - `"Frag Grok, wie spät?"` → `Some("wie spät?")`
/// - `"Frag Grok"` alone → `Some("")` (enter follow-up / say „Ja?“)
/// - no keyword → `None`
pub fn strip_chat_keyword<'a>(text: &'a str, keyword: &str) -> Option<&'a str> {
    let trimmed = text.trim();
    if keyword.trim().is_empty() {
        return None;
    }
    let lower = trimmed.to_lowercase();
    let key = keyword.trim().to_lowercase();
    if !lower.starts_with(&key) {
        return None;
    }
    let rest = trimmed[keyword.trim().len()..].trim_start();
    let rest = rest.trim_start_matches([',', ':', '-', '—']).trim_start();
    Some(rest)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn strips_keyword_with_question() {
        assert_eq!(
            strip_chat_keyword("Frag Grok, wie spät ist es?", "Frag Grok"),
            Some("wie spät ist es?")
        );
    }

    #[test]
    fn strips_keyword_alone() {
        assert_eq!(strip_chat_keyword("Frag Grok", "Frag Grok"), Some(""));
    }

    #[test]
    fn no_keyword() {
        assert_eq!(strip_chat_keyword("Licht aus", "Frag Grok"), None);
    }

    #[test]
    fn keyword_case_insensitive() {
        assert_eq!(
            strip_chat_keyword("frag grok hallo", "Frag Grok"),
            Some("hallo")
        );
    }

    #[tokio::test]
    async fn openai_compatible_parses_reply() {
        let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        tokio::spawn(async move {
            let (mut socket, _) = listener.accept().await.unwrap();
            use tokio::io::{AsyncReadExt, AsyncWriteExt};
            let mut buf = vec![0_u8; 4096];
            let _ = socket.read(&mut buf).await;
            let body = br#"{"choices":[{"message":{"role":"assistant","content":"Hallo"}}]}"#;
            let header = format!(
                "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                body.len()
            );
            socket.write_all(header.as_bytes()).await.unwrap();
            socket.write_all(body).await.unwrap();
        });

        let chat = OpenAiCompatibleChat::new(ChatConfig {
            base_url: format!("http://{addr}/v1"),
            model: "test".into(),
            api_key: "k".into(),
            system_prompt: "sys".into(),
            timeout: Duration::from_secs(5),
            keyword: DEFAULT_CHAT_KEYWORD.into(),
        })
        .unwrap();
        let messages = [ChatMessage::user("hi")];
        let reply = chat
            .complete(ChatRequest {
                messages: &messages,
            })
            .await
            .unwrap();
        assert_eq!(reply.text, "Hallo");
        assert_eq!(chat.name(), "openai-compatible");
    }
}
