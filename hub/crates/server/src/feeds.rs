//! Periodic weather forecasts and calendar events for connected frames.
//!
//! Home Assistant no longer stores the forecast on the entity. The hub calls
//! `weather.get_forecasts` and `calendar.get_events` and pushes the result.

use std::sync::{Arc, RwLock};
use std::time::Duration;

use fernanzeiger_core::Backend;
use fernanzeiger_ha::{parse_forecast_response, ForecastPoint, ParsedEvent};
use fernanzeiger_proto::{
    CalendarEvent, CalendarFeed, Deci, Forecast, ForecastReport, ForecastSlot,
};
use serde_json::json;
use tokio::sync::broadcast;

const SUCCESS_WAIT: Duration = Duration::from_secs(15 * 60);
const RETRY_WAIT: Duration = Duration::from_secs(60);
const EVENT_CAP: usize = 16;

#[derive(Clone)]
pub(crate) struct Feeds {
    inner: Arc<RwLock<State>>,
    notes: broadcast::Sender<u64>,
}

struct State {
    generation: u64,
    forecast: Forecast,
    calendar: CalendarFeed,
    /// Aborts the previous poll task when the entity set changes.
    poller: Option<tokio::task::AbortHandle>,
}

impl Feeds {
    pub(crate) fn new() -> Self {
        let (notes, _) = broadcast::channel(EVENT_CAP);
        Self {
            inner: Arc::new(RwLock::new(State {
                generation: 0,
                forecast: Forecast {
                    reports: Vec::new(),
                },
                calendar: CalendarFeed { events: Vec::new() },
                poller: None,
            })),
            notes,
        }
    }

    pub(crate) fn subscribe(&self) -> broadcast::Receiver<u64> {
        self.notes.subscribe()
    }

    pub(crate) fn current(&self) -> (u64, Forecast, CalendarFeed) {
        let state = self.inner.read().expect("feeds");
        (
            state.generation,
            state.forecast.clone(),
            state.calendar.clone(),
        )
    }

    /// Poll Home Assistant until the task is dropped with the process. A second
    /// call replaces the previous poll task (template changes can move the ids).
    pub(crate) fn follow(
        &self,
        backend: std::sync::Arc<dyn Backend>,
        weather: Vec<String>,
        calendars: Vec<String>,
    ) {
        if weather.is_empty() && calendars.is_empty() {
            return;
        }
        if let Some(handle) = self.inner.write().expect("feeds").poller.take() {
            handle.abort();
        }
        let feeds = self.clone();
        let task = tokio::spawn(async move {
            loop {
                let ok = refresh(&feeds, backend.as_ref(), &weather, &calendars).await;
                let wait = if ok { SUCCESS_WAIT } else { RETRY_WAIT };
                tokio::time::sleep(wait).await;
            }
        });
        self.inner.write().expect("feeds").poller = Some(task.abort_handle());
    }
}

async fn refresh(
    feeds: &Feeds,
    backend: &dyn Backend,
    weather: &[String],
    calendars: &[String],
) -> bool {
    let mut ok = true;
    let mut reports = Vec::new();
    let now = backend.weather_now();
    let previous = feeds.current();
    for id in weather {
        let current = now.iter().find(|item| item.id == *id);
        let daily_result = forecast(backend, id, "daily").await;
        let hourly_result = forecast(backend, id, "hourly").await;
        if daily_result.is_err() && hourly_result.is_err() {
            ok = false;
            if let Some(kept) = previous
                .1
                .reports
                .iter()
                .find(|report| report.entity_id == *id)
            {
                reports.push(kept.clone());
                continue;
            }
        }
        if daily_result.is_err() || hourly_result.is_err() {
            ok = false;
        }
        let daily = daily_result.unwrap_or_default();
        let hourly = hourly_result.unwrap_or_default();
        reports.push(ForecastReport {
            entity_id: id.clone(),
            condition: current
                .map(|item| item.condition.clone())
                .unwrap_or_default(),
            temperature: current
                .and_then(|item| item.temperature_x10)
                .map(Deci::from_x10),
            unit: current.map(|item| item.unit.clone()),
            daily: daily.into_iter().take(7).map(slot).collect(),
            hourly: hourly.into_iter().take(24).map(slot).collect(),
        });
    }
    let events = if calendars.is_empty() {
        Vec::new()
    } else {
        match events(backend, calendars).await {
            Ok(events) => events,
            Err(_) => {
                ok = false;
                previous.2.events.clone()
            }
        }
    };
    let mut state = feeds.inner.write().expect("feeds");
    state.generation = state.generation.saturating_add(1);
    state.forecast = Forecast { reports };
    state.calendar = CalendarFeed { events };
    let generation = state.generation;
    drop(state);
    let _ = feeds.notes.send(generation);
    ok
}

async fn forecast(
    backend: &dyn Backend,
    entity_id: &str,
    kind: &str,
) -> Result<Vec<ForecastPoint>, String> {
    let response = backend
        .call_service_response(
            "weather",
            "get_forecasts",
            &[entity_id],
            json!({ "type": kind }),
        )
        .await?;
    Ok(parse_forecast_response(&response)
        .into_iter()
        .find(|(id, _)| id == entity_id)
        .map(|(_, points)| points)
        .unwrap_or_default())
}

async fn events(backend: &dyn Backend, calendars: &[String]) -> Result<Vec<CalendarEvent>, String> {
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|duration| duration.as_millis() as i64)
        .unwrap_or(0);
    let start = now.saturating_sub(7 * 86_400_000);
    let end = now.saturating_add(8 * 86_400_000);
    let ids: Vec<&str> = calendars.iter().map(String::as_str).collect();
    let response = backend
        .call_service_response(
            "calendar",
            "get_events",
            &ids,
            json!({
                "start_date_time": rfc3339_utc(start),
                "end_date_time": rfc3339_utc(end),
            }),
        )
        .await?;
    Ok(fernanzeiger_ha::parse_events_response(&response)
        .into_iter()
        .map(event)
        .collect())
}

fn slot(point: ForecastPoint) -> ForecastSlot {
    ForecastSlot {
        at: point.at,
        temperature: point.temperature_x10.map(Deci::from_x10),
        low: point.low_x10.map(Deci::from_x10),
        condition: point.condition,
        precipitation: point.precipitation,
    }
}

fn event(event: ParsedEvent) -> CalendarEvent {
    CalendarEvent {
        entity_id: event.entity_id,
        summary: event.summary,
        start_ms: event.start_ms,
        end_ms: event.end_ms,
        all_day: event.all_day,
    }
}

fn rfc3339_utc(ms: i64) -> String {
    let secs = ms.div_euclid(1000);
    let days = secs.div_euclid(86_400);
    let time = secs.rem_euclid(86_400);
    let (y, m, d) = civil_from_days(days);
    let hour = time / 3600;
    let minute = (time % 3600) / 60;
    let second = time % 60;
    format!("{y:04}-{m:02}-{d:02}T{hour:02}:{minute:02}:{second:02}Z")
}

fn civil_from_days(days: i64) -> (i32, u32, u32) {
    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = (z - era * 146_097) as u64;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146_096) / 365;
    let y = yoe as i64 + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = if m <= 2 { y + 1 } else { y };
    (y as i32, m as u32, d as u32)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn utc_epoch_formats_as_zulu() {
        assert_eq!(rfc3339_utc(0), "1970-01-01T00:00:00Z");
        assert_eq!(rfc3339_utc(1_792_074_600_000), "2026-10-15T14:30:00Z");
    }
}
