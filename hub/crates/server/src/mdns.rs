//! mDNS advertisement for `_fernanzeiger._tcp`.
//!
//! [`ServiceDaemon`] binds UDP 5353. It skips an interface it cannot send on
//! and says so only through the `log` crate, which the hub does not install.
//! So `register` succeeds even when nothing ever leaves the host (macOS Local
//! Network privacy for the launching app, a firewall). [`advertise`] therefore
//! watches the daemon's events and prints what happened, including the case
//! where no announcement went out. Unit tests build [`ServiceInfo`] and feed
//! events by hand; they do not open a socket.

use std::net::{IpAddr, SocketAddr};
use std::thread;
use std::time::{Duration, Instant};

use mdns_sd::{DaemonEvent, IfKind, Receiver, ServiceDaemon, ServiceInfo};

const SERVICE_TYPE: &str = "_fernanzeiger._tcp.local.";
const INSTANCE: &str = "Fernanzeiger";
const HOST: &str = "fernanzeiger.local.";

/// Probing takes about 750 ms, so a healthy daemon announces well inside this.
const FIRST_ANNOUNCEMENT: Duration = Duration::from_secs(5);
/// The daemon sends each goodbye twice, 120 ms apart.
const GOODBYE: Duration = Duration::from_millis(250);

/// Holds the daemon until drop, which withdraws the service with goodbye
/// packets so browsers and `NsdManager` forget it at once instead of keeping
/// it for the 75 minute PTR lifetime.
pub struct Advertisement {
    daemon: ServiceDaemon,
    fullname: String,
}

/// Publish this process on the LAN. Failure is not fatal for the HTTP server.
///
/// `bind` is the address the HTTP listener is bound to. Only addresses the
/// listener accepts are announced: an IPv4 wildcard announces IPv4 only (macOS
/// otherwise adds a dozen link-local IPv6 addresses from `utun*` and `awdl0`,
/// none of which the hub answers on), and a specific address announces just
/// that one. `enable_addr_auto` fills in the current interface addresses,
/// including a DHCP address on `192.168.178.x`.
pub fn advertise(bind: SocketAddr) -> Result<Advertisement, String> {
    let daemon = ServiceDaemon::new().map_err(|err| err.to_string())?;
    Scope::of(bind.ip()).apply(&daemon)?;
    // Monitor before register so the first announcement is not missed.
    let events = daemon.monitor().map_err(|err| err.to_string())?;
    let info = service_info(bind.port())?;
    let fullname = info.get_fullname().to_string();
    daemon.register(info).map_err(|err| err.to_string())?;
    let watcher = thread::Builder::new()
        .name("mdns-events".into())
        .spawn(move || watch(&events, FIRST_ANNOUNCEMENT, &mut |line| eprintln!("{line}")));
    if let Err(err) = watcher {
        eprintln!("mdns events are not logged: {err}");
    }
    Ok(Advertisement { daemon, fullname })
}

impl Drop for Advertisement {
    fn drop(&mut self) {
        if let Ok(done) = self.daemon.unregister(&self.fullname) {
            let _ = done.recv_timeout(GOODBYE);
            thread::sleep(GOODBYE);
        }
        if let Ok(done) = self.daemon.shutdown() {
            let _ = done.recv_timeout(GOODBYE);
        }
    }
}

pub(crate) fn service_info(port: u16) -> Result<ServiceInfo, String> {
    let info = ServiceInfo::new(
        SERVICE_TYPE,
        INSTANCE,
        HOST,
        "127.0.0.1",
        port,
        &[("path", "/frame")][..],
    )
    .map_err(|err| err.to_string())?;
    Ok(info.enable_addr_auto())
}

/// Which interface addresses to announce, derived from the listen address.
#[derive(Debug, PartialEq, Eq)]
enum Scope {
    /// `0.0.0.0`: every IPv4 address.
    Ipv4,
    /// `[::]`: every address, both families.
    Any,
    /// A specific listen address, announced alone.
    Only(IpAddr),
}

impl Scope {
    fn of(bind: IpAddr) -> Self {
        match bind {
            IpAddr::V4(ip) if ip.is_unspecified() => Self::Ipv4,
            IpAddr::V6(ip) if ip.is_unspecified() => Self::Any,
            ip => Self::Only(ip),
        }
    }

    fn apply(&self, daemon: &ServiceDaemon) -> Result<(), String> {
        match self {
            Self::Ipv4 => daemon.disable_interface(IfKind::IPv6),
            Self::Any => Ok(()),
            // Selections apply in order and the last match wins, so this also
            // lifts the default exclusion of loopback for `127.0.0.1`.
            Self::Only(ip) => daemon
                .disable_interface(IfKind::All)
                .and_then(|()| daemon.enable_interface(IfKind::Addr(*ip))),
        }
        .map_err(|err| err.to_string())
    }
}

/// Turns daemon events into log lines. `announced` flips on the first
/// announcement, which is what makes the silence warning unnecessary.
#[derive(Default)]
struct Health {
    announced: bool,
}

impl Health {
    fn on_event(&mut self, event: &DaemonEvent) -> Option<String> {
        match event {
            DaemonEvent::Announce(name, addrs) => {
                self.announced = true;
                Some(format!("mdns announced {name} on {addrs}"))
            }
            DaemonEvent::Error(err) => Some(format!("mdns error: {err}")),
            DaemonEvent::IpAdd(ip) => Some(format!("mdns address added: {ip}")),
            DaemonEvent::IpDel(ip) => Some(format!("mdns address removed: {ip}")),
            DaemonEvent::NameChange(change) => Some(format!(
                "mdns name conflict: {} is taken on this network, announcing {} instead",
                change.original, change.new_name
            )),
            _ => None,
        }
    }

    fn on_silence(&self, waited: Duration) -> Option<String> {
        if self.announced {
            return None;
        }
        Some(format!(
            "mdns announced nothing in {} s, so frames cannot discover this hub. \
             Check that this host may send UDP 5353 multicast: on macOS allow the app \
             that started the hub under System Settings > Privacy & Security > Local \
             Network; elsewhere check the firewall. In Docker use host networking on a \
             Linux host. Or set a manual ws:// URL on the frame",
            waited.as_secs()
        ))
    }
}

/// Read events until the daemon shuts down. Warns once if nothing is announced
/// within `first`; a later announcement (a network that comes up late) is
/// still logged.
fn watch(events: &Receiver<DaemonEvent>, first: Duration, log: &mut dyn FnMut(String)) {
    let mut health = Health::default();
    let started = Instant::now();
    let mut warned = false;
    loop {
        let wait = if warned || health.announced {
            Duration::from_secs(3600)
        } else {
            first.saturating_sub(started.elapsed())
        };
        match events.recv_timeout(wait) {
            Ok(event) => {
                if let Some(line) = health.on_event(&event) {
                    log(line);
                }
            }
            Err(_) if events.is_disconnected() => return,
            Err(_) => {
                warned = true;
                if let Some(line) = health.on_silence(started.elapsed()) {
                    log(line);
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use mdns_sd::DnsNameChange;
    use std::net::{Ipv4Addr, Ipv6Addr};

    #[test]
    fn the_service_points_at_the_frame_socket() {
        let info = service_info(8787).unwrap();
        assert_eq!(info.get_type(), SERVICE_TYPE);
        assert_eq!(info.get_port(), 8787);
        let path = info
            .get_properties()
            .get("path")
            .map(|property| property.val_str());
        assert_eq!(path, Some("/frame"));
    }

    #[test]
    fn the_listen_address_picks_what_is_announced() {
        let lan = IpAddr::V4(Ipv4Addr::new(192, 168, 178, 86));
        assert_eq!(Scope::of(Ipv4Addr::UNSPECIFIED.into()), Scope::Ipv4);
        assert_eq!(Scope::of(Ipv6Addr::UNSPECIFIED.into()), Scope::Any);
        assert_eq!(Scope::of(lan), Scope::Only(lan));
        assert_eq!(
            Scope::of(Ipv4Addr::LOCALHOST.into()),
            Scope::Only(Ipv4Addr::LOCALHOST.into())
        );
    }

    fn announce() -> DaemonEvent {
        DaemonEvent::Announce(
            "Fernanzeiger._fernanzeiger._tcp.local.".into(),
            "fernanzeiger.local.:192.168.178.86".into(),
        )
    }

    #[test]
    fn an_announcement_is_logged_and_ends_the_silence_warning() {
        let mut health = Health::default();
        assert!(health.on_silence(FIRST_ANNOUNCEMENT).is_some());
        let line = health.on_event(&announce()).unwrap();
        assert!(line.contains("192.168.178.86"), "{line}");
        assert_eq!(health.on_silence(FIRST_ANNOUNCEMENT), None);
    }

    #[test]
    fn the_silence_warning_says_what_to_check() {
        let line = Health::default()
            .on_silence(Duration::from_secs(5))
            .unwrap();
        assert!(line.contains("announced nothing in 5 s"), "{line}");
        assert!(line.contains("Local Network"), "{line}");
        assert!(line.contains("manual ws:// URL"), "{line}");
    }

    #[test]
    fn a_name_conflict_names_both_names() {
        let mut health = Health::default();
        let change = DnsNameChange {
            original: "Fernanzeiger._fernanzeiger._tcp.local.".into(),
            new_name: "Fernanzeiger (2)._fernanzeiger._tcp.local.".into(),
            rr_type: mdns_sd::RRType::SRV,
            intf_name: "en0".into(),
        };
        let line = health.on_event(&DaemonEvent::NameChange(change)).unwrap();
        assert!(line.contains("Fernanzeiger (2)"), "{line}");
        assert!(!health.announced);
    }

    #[test]
    fn address_changes_are_logged_and_responses_are_not() {
        let mut health = Health::default();
        let ip: IpAddr = Ipv4Addr::new(192, 168, 178, 86).into();
        assert!(health.on_event(&DaemonEvent::IpAdd(ip)).is_some());
        assert!(health.on_event(&DaemonEvent::IpDel(ip)).is_some());
        assert_eq!(health.on_event(&DaemonEvent::Respond(ip)), None);
    }

    #[test]
    fn watch_warns_once_when_nothing_is_announced_and_still_logs_a_late_announcement() {
        let (sender, receiver) = flume::unbounded();
        let mut lines = Vec::new();
        let late = thread::spawn(move || {
            thread::sleep(Duration::from_millis(300));
            sender.send(announce()).unwrap();
            // Dropping the sender ends `watch`.
        });
        watch(&receiver, Duration::from_millis(100), &mut |line| {
            lines.push(line)
        });
        late.join().unwrap();
        assert_eq!(lines.len(), 2, "{lines:?}");
        assert!(lines[0].contains("announced nothing"), "{lines:?}");
        assert!(lines[1].starts_with("mdns announced"), "{lines:?}");
    }

    #[test]
    fn watch_stays_quiet_when_the_announcement_comes_in_time() {
        let (sender, receiver) = flume::unbounded();
        sender.send(announce()).unwrap();
        drop(sender);
        let mut lines = Vec::new();
        watch(&receiver, Duration::from_millis(100), &mut |line| {
            lines.push(line)
        });
        assert_eq!(lines.len(), 1, "{lines:?}");
        assert!(lines[0].starts_with("mdns announced"), "{lines:?}");
    }
}
