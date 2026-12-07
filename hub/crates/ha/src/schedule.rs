//! `weather.get_forecasts` and `calendar.get_events` response bodies.
//!
//! Home Assistant returns these only when the WebSocket call sets
//! `return_response`. Forecasts are no longer copied onto the entity.

use serde_json::Value;

/// One forecast sample. `temperature_x10` is tenths of a degree (206 = 20.6).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ForecastPoint {
    pub at: String,
    pub temperature_x10: Option<i32>,
    /// Home Assistant `templow`, tenths of a degree.
    pub low_x10: Option<i32>,
    pub condition: String,
    pub precipitation: Option<u8>,
}

/// One calendar row after the service response has been read.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ParsedEvent {
    pub entity_id: String,
    pub summary: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub all_day: bool,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Ymd {
    y: i32,
    m: u32,
    d: u32,
}

/// Read `{ "<entity>": { "forecast": [ ... ] } }`.
pub fn parse_forecast_response(response: &Value) -> Vec<(String, Vec<ForecastPoint>)> {
    let Some(object) = response.as_object() else {
        return Vec::new();
    };
    let mut out = Vec::new();
    for (id, body) in object {
        let Some(list) = body.get("forecast").and_then(Value::as_array) else {
            continue;
        };
        let points = list.iter().filter_map(point_of).collect();
        out.push((id.clone(), points));
    }
    out
}

/// Read `{ "<entity>": { "events": [ ... ] } }`.
pub fn parse_events_response(response: &Value) -> Vec<ParsedEvent> {
    let Some(object) = response.as_object() else {
        return Vec::new();
    };
    let mut out = Vec::new();
    for (id, body) in object {
        let Some(list) = body.get("events").and_then(Value::as_array) else {
            continue;
        };
        for item in list {
            if let Some(event) = event_of(id, item) {
                out.push(event);
            }
        }
    }
    out
}

fn point_of(value: &Value) -> Option<ForecastPoint> {
    let at = value.get("datetime").and_then(Value::as_str)?.to_string();
    if at.is_empty() {
        return None;
    }
    Some(ForecastPoint {
        at,
        temperature_x10: value.get("temperature").and_then(tenths),
        low_x10: value.get("templow").and_then(tenths),
        condition: value
            .get("condition")
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_string(),
        precipitation: value.get("precipitation_probability").and_then(percent),
    })
}

fn event_of(entity_id: &str, value: &Value) -> Option<ParsedEvent> {
    let summary = value
        .get("summary")
        .and_then(Value::as_str)
        .unwrap_or("")
        .trim()
        .to_string();
    if summary.is_empty() {
        return None;
    }
    let start = value.get("start").and_then(Value::as_str)?;
    let end = value.get("end").and_then(Value::as_str)?;
    let (start_ms, all_day) = parse_ha_time(start)?;
    let (end_ms, _) = parse_ha_time(end)?;
    Some(ParsedEvent {
        entity_id: entity_id.to_string(),
        summary,
        start_ms,
        end_ms,
        all_day,
    })
}

pub fn tenths(value: &Value) -> Option<i32> {
    let number = value
        .as_f64()
        .or_else(|| value.as_i64().map(|n| n as f64))?;
    if !number.is_finite() {
        return None;
    }
    Some((number * 10.0).round() as i32)
}

fn percent(value: &Value) -> Option<u8> {
    let number = value
        .as_u64()
        .or_else(|| value.as_i64().filter(|n| *n >= 0).map(|n| n as u64))
        .or_else(|| value.as_f64().map(|n| n.round() as u64))?;
    u8::try_from(number).ok()
}

/// Home Assistant time: `YYYY-MM-DD` (all day, UTC midnight) or RFC3339.
pub fn parse_ha_time(text: &str) -> Option<(i64, bool)> {
    let text = text.trim();
    if !text.contains('T') {
        let date = parse_ymd(text)?;
        let days = unix_days(date)?;
        return Some((days.checked_mul(86_400_000)?, true));
    }
    let (date, rest) = text.split_once('T')?;
    let date = parse_ymd(date)?;
    let (hour, minute, second, rest) = parse_hms(rest)?;
    let offset_minutes = parse_offset(rest)?;
    let days = unix_days(date)?;
    let local_ms = days
        .checked_mul(86_400_000)?
        .checked_add(i64::from(hour) * 3_600_000)?
        .checked_add(i64::from(minute) * 60_000)?
        .checked_add(i64::from(second) * 1000)?;
    Some((
        local_ms.checked_sub(i64::from(offset_minutes) * 60_000)?,
        false,
    ))
}

fn parse_ymd(text: &str) -> Option<Ymd> {
    let mut parts = text.split('-');
    let y: i32 = parts.next()?.parse().ok()?;
    let m: u32 = parts.next()?.parse().ok()?;
    let d: u32 = parts.next()?.parse().ok()?;
    if parts.next().is_some() || !(1..=12).contains(&m) || !(1..=31).contains(&d) {
        return None;
    }
    Some(Ymd { y, m, d })
}

fn parse_hms(text: &str) -> Option<(u32, u32, u32, &str)> {
    let hour: u32 = text.get(0..2)?.parse().ok()?;
    if text.as_bytes().get(2) != Some(&b':') {
        return None;
    }
    let minute: u32 = text.get(3..5)?.parse().ok()?;
    if text.as_bytes().get(5) != Some(&b':') {
        return None;
    }
    let second: u32 = text.get(6..8)?.parse().ok()?;
    if hour > 23 || minute > 59 || second > 60 {
        return None;
    }
    let mut rest = text.get(8..)?;
    if rest.starts_with('.') {
        let digits = rest[1..]
            .chars()
            .take_while(|ch| ch.is_ascii_digit())
            .count();
        rest = rest.get(1 + digits..)?;
    }
    Some((hour, minute, second, rest))
}

fn parse_offset(text: &str) -> Option<i32> {
    if text.is_empty() || text == "Z" || text == "z" {
        return Some(0);
    }
    let sign = match text.as_bytes().first()? {
        b'+' => 1,
        b'-' => -1,
        _ => return None,
    };
    let hour: i32 = text.get(1..3)?.parse().ok()?;
    let minute: i32 = if text.as_bytes().get(3) == Some(&b':') {
        text.get(4..6)?.parse().ok()?
    } else {
        text.get(3..5)?.parse().ok()?
    };
    Some(sign * (hour * 60 + minute))
}

/// Days since Unix epoch. Howard Hinnant's civil algorithm.
fn unix_days(date: Ymd) -> Option<i64> {
    let y = i64::from(date.y) - i64::from(date.m <= 2);
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = (y - era * 400) as u64;
    let month = if date.m > 2 { date.m - 3 } else { date.m + 9 };
    let doy = (153 * month + 2) / 5 + date.d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + u64::from(doy);
    Some(era * 146_097 + doe as i64 - 719_468)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn timed_and_all_day_events_parse() {
        let response = json!({
            "calendar.familie": {
                "events": [{
                    "summary": "Schwimmen",
                    "start": "2026-10-15T16:30:00+02:00",
                    "end": "2026-10-15T17:30:00+02:00"
                }]
            },
            "calendar.stundenplan": {
                "events": [{
                    "summary": "Schule",
                    "start": "2026-10-15",
                    "end": "2026-10-16",
                    "description": "ignored"
                }, {
                    "summary": " ",
                    "start": "2026-10-15T10:00:00Z",
                    "end": "2026-10-15T11:00:00Z"
                }]
            }
        });
        let events = parse_events_response(&response);
        assert_eq!(events.len(), 2);
        assert_eq!(events[0].summary, "Schwimmen");
        assert_eq!(events[0].start_ms, 1_792_074_600_000);
        assert!(!events[0].all_day);
        assert_eq!(events[1].entity_id, "calendar.stundenplan");
        assert!(events[1].all_day);
        assert_eq!(events[1].start_ms, 1_792_022_400_000);
    }

    #[test]
    fn zulu_matches_an_explicit_offset() {
        let zulu = parse_ha_time("2026-10-15T14:30:00Z").unwrap();
        let offset = parse_ha_time("2026-10-15T16:30:00+02:00").unwrap();
        assert_eq!(zulu, offset);
        let fraction = parse_ha_time("2026-10-15T16:30:00.000+02:00").unwrap();
        assert_eq!(fraction.0, offset.0);
    }

    #[test]
    fn forecasts_keep_condition_and_tenths() {
        let response = json!({
            "weather.forecast_home": {
                "forecast": [
                    {
                        "datetime": "2026-10-16T00:00:00+02:00",
                        "temperature": 15.2,
                        "templow": 8,
                        "condition": "rainy",
                        "precipitation_probability": 80
                    },
                    { "temperature": 10 }
                ]
            }
        });
        let parsed = parse_forecast_response(&response);
        assert_eq!(parsed.len(), 1);
        assert_eq!(parsed[0].0, "weather.forecast_home");
        assert_eq!(parsed[0].1.len(), 1);
        assert_eq!(parsed[0].1[0].temperature_x10, Some(152));
        assert_eq!(parsed[0].1[0].low_x10, Some(80));
        assert_eq!(parsed[0].1[0].condition, "rainy");
        assert_eq!(parsed[0].1[0].precipitation, Some(80));
    }

    #[test]
    fn unix_epoch_is_day_zero() {
        let (ms, all_day) = parse_ha_time("1970-01-01").unwrap();
        assert!(all_day);
        assert_eq!(ms, 0);
    }
}
