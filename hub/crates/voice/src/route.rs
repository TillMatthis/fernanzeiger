//! Free-speech turn after STT: Hybrid C routing + gate + Session.
//!
//! Flow: keyword → ChatBrain; else HouseBrain; on miss → Router → gate →
//! execute / confirm / reject. Critical actions always confirm.

use std::time::Instant;

use crate::chat::{strip_chat_keyword, ChatBrain, ChatMessage, ChatRequest};
use crate::house::HouseOutcome;
use crate::pipeline::{normalize_reply_pcm, HouseTurnError, NO_MATCH_DE};
use crate::router::{
    apply_gate, is_affirmative, is_negative, GateDecision, RouterEngine, RouterRequest, CANNOT_DE,
};
use crate::session::{ListenState, VoiceSession, CHAT_PROMPT_DE};
use crate::tools::{map_tool_to_ha_service, HaToolEntity, ToolCall};
use crate::tts::{TtsEngine, TtsRequest};

/// Which path produced the spoken reply (for logs / Step 6 metrics).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RoutePath {
    EmptyTranscript,
    ConfirmYes,
    ConfirmNo,
    ConfirmRetry,
    ChatKeyword,
    ChatFollowUp,
    HouseSuccess,
    HouseFailed,
    NeedleExecute,
    NeedleConfirm,
    NeedleReject,
    NeedleUnavailable,
}

/// Result of a routed free-speech turn (panel-ready PCM + Session side effects applied).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RoutedTurnResult {
    pub transcript: String,
    pub reply_text: String,
    pub reply_pcm: Vec<u8>,
    pub reply_rate: u32,
    pub matched: bool,
    pub house_miss: bool,
    pub path: RoutePath,
    pub mode: &'static str,
}

/// Injected HA tool execution (HouseBrain tool path).
pub struct HaToolExec {
    pub domain: String,
    pub service: String,
    pub entity_id: String,
    pub data: serde_json::Value,
}

/// Callbacks for one routed turn (tests inject fakes; server wires HA / Needle / Chat).
pub struct RouteDeps<'a, R, C, H, E>
where
    R: RouterEngine,
    C: ChatBrain,
{
    pub router: Option<&'a mut R>,
    pub chat: Option<&'a C>,
    pub chat_keyword: &'a str,
    pub now: Instant,
    pub now_minutes: u32,
    /// HA entities for Needle `room` → `entity_id` resolution (from [`crate::tools::ToolBag`]).
    pub tool_entities: &'a [HaToolEntity],
    pub house: H,
    pub exec_tool: E,
}

/// Finish a free-speech turn after STT already produced `transcript`.
///
/// Mutates `session` (confirm / chat follow-up). Speaks via `tts`.
pub async fn finish_routed_turn<T, R, C, H, HF, E, EF>(
    transcript: String,
    tts: &T,
    session: &mut VoiceSession,
    mut deps: RouteDeps<'_, R, C, H, E>,
) -> Result<RoutedTurnResult, HouseTurnError>
where
    T: TtsEngine,
    R: RouterEngine,
    C: ChatBrain,
    H: Fn(String) -> HF,
    HF: std::future::Future<Output = Result<HouseOutcome, String>> + Send,
    E: Fn(HaToolExec) -> EF,
    EF: std::future::Future<Output = Result<String, String>> + Send,
{
    session.expire_followup_if_needed(deps.now);

    if transcript.trim().is_empty() {
        return speak(
            transcript,
            NO_MATCH_DE,
            false,
            false,
            RoutePath::EmptyTranscript,
            "house",
            tts,
        )
        .await;
    }

    // --- Pending confirmation (ja / nein) ---
    if session.listen == ListenState::AwaitingConfirm {
        if is_affirmative(&transcript) {
            if let Some(call) = session.take_pending_confirm() {
                return execute_call(transcript, call, tts, session, &deps, RoutePath::ConfirmYes)
                    .await;
            }
        } else if is_negative(&transcript) {
            session.clear_confirm();
            return speak(
                transcript,
                "Okay, abgebrochen",
                false,
                false,
                RoutePath::ConfirmNo,
                "house",
                tts,
            )
            .await;
        } else if let Some(call) = session.pending_confirm().cloned() {
            let prompt = if crate::router::is_critical_call(&call) {
                format!("Sicher? Soll ich {}?", call.confirm_label())
            } else {
                format!("Meinst du {}?", call.confirm_label())
            };
            return speak(
                transcript,
                &prompt,
                false,
                false,
                RoutePath::ConfirmRetry,
                "house",
                tts,
            )
            .await;
        }
    }

    // --- Chat keyword or open follow-up ---
    let keyword_rest = strip_chat_keyword(&transcript, deps.chat_keyword)
        .map(|rest| rest.to_string());
    let in_followup = session.in_chat_followup(deps.now);
    if keyword_rest.is_some() || in_followup {
        if !session.allows_chat(deps.now_minutes) && !in_followup {
            return speak(
                transcript,
                "Im Moment ist Ruhezeit. Frag mich später nochmal.",
                false,
                false,
                RoutePath::ChatKeyword,
                "house",
                tts,
            )
            .await;
        }
        let path = if keyword_rest.is_some() {
            RoutePath::ChatKeyword
        } else {
            RoutePath::ChatFollowUp
        };
        let question = keyword_rest
            .as_deref()
            .unwrap_or(transcript.as_str())
            .trim()
            .to_string();
        if question.is_empty() {
            session.open_chat_followup(deps.now);
            return speak(
                transcript,
                CHAT_PROMPT_DE,
                true,
                false,
                path,
                "external",
                tts,
            )
            .await;
        }
        return run_chat(transcript, &question, tts, session, &deps, path).await;
    }

    // --- HouseBrain first ---
    let outcome = match (deps.house)(transcript.clone()).await {
        Ok(outcome) => outcome,
        Err(_) => HouseOutcome::Failed {
            code: "conversation".into(),
            speech: NO_MATCH_DE.to_string(),
        },
    };

    if outcome.is_success() {
        let reply = non_empty_speech(outcome.speech());
        return speak(
            transcript,
            &reply,
            true,
            false,
            RoutePath::HouseSuccess,
            "house",
            tts,
        )
        .await;
    }

    if !outcome.is_miss() {
        let reply = non_empty_speech(outcome.speech());
        return speak(
            transcript,
            &reply,
            false,
            false,
            RoutePath::HouseFailed,
            "house",
            tts,
        )
        .await;
    }

    // --- HA miss → Needle router ---
    let Some(router) = deps.router.as_deref_mut() else {
        eprintln!(
            "voice Router: Unavailable reason=no_router_handle transcript={transcript:?}"
        );
        let reply = non_empty_speech(outcome.speech());
        return speak(
            transcript,
            &reply,
            false,
            true,
            RoutePath::NeedleUnavailable,
            "house",
            tts,
        )
        .await;
    };

    let suggestion = match router.route(RouterRequest {
        text: transcript.as_str(),
    }) {
        Ok(s) => s,
        Err(err) => {
            // CachedRouter surfaces precompute failures here (slot empty, cactus, join).
            eprintln!(
                "voice Router: Unavailable reason=route_err err={err} transcript={transcript:?}"
            );
            return speak(
                transcript,
                CANNOT_DE,
                false,
                true,
                RoutePath::NeedleUnavailable,
                "house",
                tts,
            )
            .await;
        }
    };

    match apply_gate(&suggestion) {
        GateDecision::Reject { speech } => {
            let reason = if suggestion.primary_call().is_none() {
                "empty_calls"
            } else {
                "low_confidence"
            };
            eprintln!(
                "voice Router: gate Reject reason={reason} conf={:.3} grounded={} calls={}",
                suggestion.confidence,
                suggestion.grounded,
                format_calls(&suggestion.calls)
            );
            speak(
                transcript,
                &speech,
                false,
                true,
                RoutePath::NeedleReject,
                "house",
                tts,
            )
            .await
        }
        GateDecision::Confirm { call, prompt } => {
            eprintln!(
                "voice Router: gate Confirm conf={:.3} grounded={} call={}",
                suggestion.confidence,
                suggestion.grounded,
                format_call(&call)
            );
            session.await_confirm(call);
            speak(
                transcript,
                &prompt,
                false,
                true,
                RoutePath::NeedleConfirm,
                "house",
                tts,
            )
            .await
        }
        GateDecision::Execute(call) => {
            eprintln!(
                "voice Router: gate Execute conf={:.3} grounded={} call={}",
                suggestion.confidence,
                suggestion.grounded,
                format_call(&call)
            );
            execute_call(
                transcript,
                call,
                tts,
                session,
                &deps,
                RoutePath::NeedleExecute,
            )
            .await
        }
    }
}

fn format_call(call: &ToolCall) -> String {
    format!("{}({})", call.name, call.arguments)
}

fn format_calls(calls: &[ToolCall]) -> String {
    if calls.is_empty() {
        return "[]".into();
    }
    calls
        .iter()
        .map(format_call)
        .collect::<Vec<_>>()
        .join(", ")
}

async fn execute_call<T, R, C, H, HF, E, EF>(
    transcript: String,
    call: ToolCall,
    tts: &T,
    session: &mut VoiceSession,
    deps: &RouteDeps<'_, R, C, H, E>,
    path: RoutePath,
) -> Result<RoutedTurnResult, HouseTurnError>
where
    T: TtsEngine,
    R: RouterEngine,
    C: ChatBrain,
    H: Fn(String) -> HF,
    HF: std::future::Future<Output = Result<HouseOutcome, String>> + Send,
    E: Fn(HaToolExec) -> EF,
    EF: std::future::Future<Output = Result<String, String>> + Send,
{
    if call.name == "ask_chat" {
        let question = call
            .arguments
            .get("question")
            .and_then(|v| v.as_str())
            .unwrap_or(transcript.as_str())
            .to_string();
        if !session.allows_chat(deps.now_minutes) {
            return speak(
                transcript,
                "Im Moment ist Ruhezeit. Frag mich später nochmal.",
                false,
                true,
                path,
                "house",
                tts,
            )
            .await;
        }
        return run_chat(transcript, &question, tts, session, deps, path).await;
    }

    match map_tool_to_ha_service(&call, deps.tool_entities) {
        Ok((domain, service, entity_id, data)) => {
            let reply = match (deps.exec_tool)(HaToolExec {
                domain,
                service,
                entity_id,
                data,
            })
            .await
            {
                Ok(text) if !text.trim().is_empty() => text,
                Ok(_) => "Okay".into(),
                Err(_) => NO_MATCH_DE.to_string(),
            };
            speak(transcript, &reply, true, true, path, "house", tts).await
        }
        Err(err) => {
            eprintln!(
                "voice Router: map_tool failed call={} err={err}",
                format_call(&call)
            );
            speak(
                transcript,
                CANNOT_DE,
                false,
                true,
                RoutePath::NeedleReject,
                "house",
                tts,
            )
            .await
        }
    }
}

async fn run_chat<T, R, C, H, HF, E, EF>(
    transcript: String,
    question: &str,
    tts: &T,
    session: &mut VoiceSession,
    deps: &RouteDeps<'_, R, C, H, E>,
    path: RoutePath,
) -> Result<RoutedTurnResult, HouseTurnError>
where
    T: TtsEngine,
    R: RouterEngine,
    C: ChatBrain,
    H: Fn(String) -> HF,
    HF: std::future::Future<Output = Result<HouseOutcome, String>> + Send,
    E: Fn(HaToolExec) -> EF,
    EF: std::future::Future<Output = Result<String, String>> + Send,
{
    let Some(chat) = deps.chat else {
        return speak(
            transcript,
            "Chat ist nicht eingerichtet",
            false,
            false,
            path,
            "external",
            tts,
        )
        .await;
    };

    if session.chat_history.is_empty() {
        // System prompt is owned by the ChatBrain config; Session only keeps turns.
        session.push_chat(ChatMessage::user(question));
    } else {
        session.push_chat(ChatMessage::user(question));
    }

    let messages = session.chat_history.clone();
    let reply = match chat
        .complete(ChatRequest {
            messages: &messages,
        })
        .await
    {
        Ok(reply) => reply.text,
        Err(_) => "Das hat mit dem Chat nicht geklappt".into(),
    };
    session.push_chat(ChatMessage::assistant(&reply));
    session.open_chat_followup(deps.now);
    speak(transcript, &reply, true, false, path, "external", tts).await
}

fn non_empty_speech(speech: &str) -> String {
    let trimmed = speech.trim();
    if trimmed.is_empty() {
        NO_MATCH_DE.to_string()
    } else {
        trimmed.to_string()
    }
}

async fn speak<T: TtsEngine>(
    transcript: String,
    reply_text: &str,
    matched: bool,
    house_miss: bool,
    path: RoutePath,
    mode: &'static str,
    tts: &T,
) -> Result<RoutedTurnResult, HouseTurnError> {
    let spoken = tts
        .synthesize(TtsRequest { text: reply_text })
        .await?;
    let (reply_pcm, reply_rate) = normalize_reply_pcm(spoken.pcm_s16le, spoken.sample_rate);
    Ok(RoutedTurnResult {
        transcript,
        reply_text: reply_text.to_string(),
        reply_pcm,
        reply_rate,
        matched,
        house_miss,
        path,
        mode,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chat::{ChatError, ChatReply, DEFAULT_CHAT_KEYWORD};
    use crate::house::HouseMissCode;
    use crate::piper::PiperTts;
    use crate::router::RouterSuggestion;
    use crate::tools::ToolCall;
    use serde_json::json;
    use std::sync::Mutex;
    use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
    use tokio::net::TcpListener;

    struct FakeRouter {
        suggestion: RouterSuggestion,
    }

    impl RouterEngine for FakeRouter {
        fn name(&self) -> &'static str {
            "fake"
        }
        fn route(&mut self, _: RouterRequest<'_>) -> Result<RouterSuggestion, crate::router::RouterError> {
            Ok(self.suggestion.clone())
        }
    }

    struct FakeChat {
        reply: String,
    }

    impl ChatBrain for FakeChat {
        fn name(&self) -> &'static str {
            "fake-chat"
        }
        async fn complete(&self, _: ChatRequest<'_>) -> Result<ChatReply, ChatError> {
            Ok(ChatReply {
                text: self.reply.clone(),
            })
        }
    }

    async fn looping_piper() -> PiperTts {
        let tts_l = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = tts_l.local_addr().unwrap();
        tokio::spawn(async move {
            loop {
                let Ok((mut socket, _)) = tts_l.accept().await else {
                    break;
                };
                {
                    let mut reader = BufReader::new(&mut socket);
                    let mut line = String::new();
                    let _ = reader.read_line(&mut line).await;
                }
                let _ = socket
                    .write_all(b"{\"type\":\"audio-start\",\"data\":{\"rate\":16000,\"width\":2,\"channels\":1}}\n")
                    .await;
                let _ = socket
                    .write_all(b"{\"type\":\"audio-chunk\",\"data\":{\"rate\":16000,\"width\":2,\"channels\":1},\"payload_length\":5}\n")
                    .await;
                let _ = socket.write_all(b"REPLY").await;
                let _ = socket
                    .write_all(b"{\"type\":\"audio-stop\",\"data\":{}}\n")
                    .await;
            }
        });
        PiperTts::new(addr.ip().to_string(), addr.port())
    }

    #[tokio::test]
    async fn keyword_goes_to_chat() {
        let mut session = VoiceSession::new("f");
        let chat = FakeChat {
            reply: "Es ist drei".into(),
        };
        let house = |_: String| async {
            panic!("house must not run on chat keyword");
        };
        let exec = |_: HaToolExec| async { Ok("Okay".into()) };
        let tts = looping_piper().await;
        let result = finish_routed_turn(
            "Frag Grok, wie spät?".into(),
            &tts,
            &mut session,
            RouteDeps {
                router: None::<&mut FakeRouter>,
                chat: Some(&chat),
                chat_keyword: DEFAULT_CHAT_KEYWORD,
                now: Instant::now(),
                now_minutes: 12 * 60,
                tool_entities: &[],
                house: &house,
                exec_tool: &exec,
            },
        )
        .await
        .unwrap();
        assert_eq!(result.path, RoutePath::ChatKeyword);
        assert_eq!(result.mode, "external");
        assert_eq!(result.reply_text, "Es ist drei");
        assert!(session.in_chat_followup(Instant::now()));
    }

    #[tokio::test]
    async fn miss_then_high_confidence_executes_tool() {
        let tts = looping_piper().await;
        let mut session = VoiceSession::new("f");
        let chat = FakeChat {
            reply: "x".into(),
        };
        let mut router = FakeRouter {
            suggestion: RouterSuggestion {
                calls: vec![ToolCall::new(
                    "light_set",
                    json!({"entity_id": "light.kueche", "on": false}),
                )],
                confidence: 0.95,
                grounded: true,
                reasoning: None,
            },
        };
        let executed = Mutex::new(None);
        let house = |_: String| async {
            Ok(HouseOutcome::Miss {
                code: HouseMissCode::NoIntentMatch,
                speech: NO_MATCH_DE.into(),
            })
        };
        let exec = |tool: HaToolExec| {
            let executed = &executed;
            async move {
                *executed.lock().unwrap() = Some(tool.entity_id.clone());
                Ok("Okay, Licht ist aus".into())
            }
        };
        let result = finish_routed_turn(
            "Mach das Küchenlicht aus".into(),
            &tts,
            &mut session,
            RouteDeps {
                router: Some(&mut router),
                chat: Some(&chat),
                chat_keyword: DEFAULT_CHAT_KEYWORD,
                now: Instant::now(),
                now_minutes: 12 * 60,
                tool_entities: &[],
                house: &house,
                exec_tool: &exec,
            },
        )
        .await
        .unwrap();
        assert_eq!(result.path, RoutePath::NeedleExecute);
        assert!(result.matched);
        assert_eq!(*executed.lock().unwrap(), Some("light.kueche".into()));
    }

    #[tokio::test]
    async fn miss_room_only_call_resolves_entity() {
        let tts = looping_piper().await;
        let mut session = VoiceSession::new("f");
        let chat = FakeChat {
            reply: "x".into(),
        };
        let entities = [crate::tools::HaToolEntity {
            id: "light.kueche".into(),
            domain: "light".into(),
            name: "Küche".into(),
            device_class: None,
        }];
        let mut router = FakeRouter {
            suggestion: RouterSuggestion {
                calls: vec![ToolCall::new(
                    "light_set",
                    json!({"room": "Küche", "on": false}),
                )],
                confidence: 0.95,
                grounded: true,
                reasoning: None,
            },
        };
        let executed = Mutex::new(None);
        let house = |_: String| async {
            Ok(HouseOutcome::Miss {
                code: HouseMissCode::NoIntentMatch,
                speech: NO_MATCH_DE.into(),
            })
        };
        let exec = |tool: HaToolExec| {
            let executed = &executed;
            async move {
                *executed.lock().unwrap() = Some(tool.entity_id.clone());
                Ok("Okay".into())
            }
        };
        let result = finish_routed_turn(
            "Licht in der Küche ausschalten.".into(),
            &tts,
            &mut session,
            RouteDeps {
                router: Some(&mut router),
                chat: Some(&chat),
                chat_keyword: DEFAULT_CHAT_KEYWORD,
                now: Instant::now(),
                now_minutes: 12 * 60,
                tool_entities: &entities,
                house: &house,
                exec_tool: &exec,
            },
        )
        .await
        .unwrap();
        assert_eq!(result.path, RoutePath::NeedleExecute);
        assert_eq!(*executed.lock().unwrap(), Some("light.kueche".into()));
    }

    #[tokio::test]
    async fn critical_always_confirms() {
        let tts = looping_piper().await;
        let mut session = VoiceSession::new("f");
        let chat = FakeChat {
            reply: "x".into(),
        };
        let mut router = FakeRouter {
            suggestion: RouterSuggestion {
                calls: vec![ToolCall::new(
                    "lock_set",
                    json!({"entity_id": "lock.haustuer", "locked": false}),
                )],
                confidence: 1.0,
                grounded: true,
                reasoning: None,
            },
        };
        let house = |_: String| async {
            Ok(HouseOutcome::Miss {
                code: HouseMissCode::NoIntentMatch,
                speech: NO_MATCH_DE.into(),
            })
        };
        let exec = |_: HaToolExec| async {
            panic!("must not execute before confirm");
        };
        let result = finish_routed_turn(
            "Tür aufschließen".into(),
            &tts,
            &mut session,
            RouteDeps {
                router: Some(&mut router),
                chat: Some(&chat),
                chat_keyword: DEFAULT_CHAT_KEYWORD,
                now: Instant::now(),
                now_minutes: 12 * 60,
                tool_entities: &[],
                house: &house,
                exec_tool: &exec,
            },
        )
        .await
        .unwrap();
        assert_eq!(result.path, RoutePath::NeedleConfirm);
        assert_eq!(session.listen, ListenState::AwaitingConfirm);
        assert!(result.reply_text.starts_with("Sicher?"));
    }
}
