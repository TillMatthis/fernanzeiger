#![forbid(unsafe_code)]

use std::fs;
use std::path::PathBuf;

use fernanzeiger_proto::{accept_inbound, decode_message, Accept, Message, CALL_SERVICE};
use serde_json::Value;

const FIXTURES: &[&str] = &[
    "ack.json",
    "ack_ok.json",
    "alert.json",
    "assistant.json",
    "calendar.json",
    "command.json",
    "config.json",
    "entity_delta.json",
    "error.json",
    "event.json",
    "forecast.json",
    "hello.json",
    "message_ack.json",
    "message_clear.json",
    "message_show.json",
    "pair.json",
    "paired.json",
    "pairing_expired.json",
    "pairing_failed.json",
    "pairing_pending.json",
    "play_sound.json",
    "snapshot.json",
    "speak_done.json",
    "speak_start.json",
    "theme.json",
];

fn fixtures_dir() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../protocol/fixtures")
}

#[test]
fn directory_contains_one_fixture_per_message() {
    let mut found = fs::read_dir(fixtures_dir())
        .unwrap()
        .map(|entry| entry.unwrap().file_name().into_string().unwrap())
        .filter(|name| name.ends_with(".json"))
        .collect::<Vec<_>>();
    found.sort();
    let expected: Vec<String> = FIXTURES.iter().map(|name| (*name).to_string()).collect();
    assert_eq!(found, expected);
}

#[test]
fn every_fixture_round_trips() {
    for name in FIXTURES {
        let text = fs::read_to_string(fixtures_dir().join(name)).unwrap();
        let original: Value = serde_json::from_str(&text).unwrap();
        let decoded = decode_message(&text).unwrap_or_else(|err| panic!("{name}: {err}"));
        let encoded = serde_json::to_value(decoded.to_envelope()).unwrap();
        assert_eq!(encoded, original, "{name}");
        assert_eq!(decoded.message.type_name(), fixture_type(name), "{name}");
    }
}

#[test]
fn version_mismatch_reply_matches_the_error_fixture() {
    let inbound = r#"{"t":"hello","v":2,"seq":9,"body":{"ignored":true}}"#;
    let Accept::Reject(envelope) = accept_inbound(inbound, 1) else {
        panic!("v2 must be rejected");
    };
    let expected: Value =
        serde_json::from_str(&fs::read_to_string(fixtures_dir().join("error.json")).unwrap())
            .unwrap();
    assert_eq!(serde_json::to_value(envelope).unwrap(), expected);
}

#[test]
fn command_fixture_is_call_service() {
    let text = fs::read_to_string(fixtures_dir().join("command.json")).unwrap();
    let Accept::Message(decoded) = accept_inbound(&text, 1) else {
        panic!("command fixture rejected");
    };
    let Message::Command(command) = decoded.message else {
        panic!("not a command");
    };
    assert_eq!(command.name, CALL_SERVICE);
    assert_eq!(command.entity_id, "light.kitchen");
    assert_eq!(command.data["brightness_pct"], 40);
}

#[test]
fn hub_inbound_rejects_hub_to_frame_fixtures() {
    for name in FIXTURES {
        let text = fs::read_to_string(fixtures_dir().join(name)).unwrap();
        let from_frame = matches!(
            *name,
            "hello.json" | "command.json" | "event.json" | "message_ack.json" | "pair.json"
        );
        match accept_inbound(&text, 1) {
            Accept::Message(_) => assert!(from_frame, "{name} should be frame-to-hub"),
            Accept::Reject(envelope) => {
                assert!(!from_frame, "{name} should be accepted");
                let body = envelope.body.expect("error body");
                assert_eq!(body["code"], "wrong_direction");
            }
        }
    }
}

fn fixture_type(name: &str) -> &str {
    match name {
        "ack_ok.json" => "ack",
        other => other.strip_suffix(".json").expect("json fixture"),
    }
}
