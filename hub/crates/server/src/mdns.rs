//! mDNS advertisement for `_fernanzeiger._tcp`.
//!
//! [`ServiceDaemon`] binds UDP 5353. Unit tests build [`ServiceInfo`] only.

use mdns_sd::{ServiceDaemon, ServiceInfo};

const SERVICE_TYPE: &str = "_fernanzeiger._tcp.local.";
const INSTANCE: &str = "Fernanzeiger";
const HOST: &str = "fernanzeiger.local.";

/// Holds the daemon until drop, which withdraws the service.
pub struct Advertisement {
    _daemon: ServiceDaemon,
}

/// Publish this process on the LAN. Failure is not fatal for the HTTP server.
///
/// `enable_addr_auto` fills in the current interface addresses, including a
/// DHCP address on `192.168.178.x`.
pub fn advertise(port: u16) -> Result<Advertisement, String> {
    let daemon = ServiceDaemon::new().map_err(|err| err.to_string())?;
    let info = service_info(port)?;
    daemon.register(info).map_err(|err| err.to_string())?;
    Ok(Advertisement { _daemon: daemon })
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

#[cfg(test)]
mod tests {
    use super::*;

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
}
