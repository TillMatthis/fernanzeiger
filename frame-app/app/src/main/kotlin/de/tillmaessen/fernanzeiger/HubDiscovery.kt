package de.tillmaessen.fernanzeiger

import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager

/**
 * Find the hub with [NsdManager]. The first resolved `_fernanzeiger._tcp` service wins.
 *
 * [NsdManager.resolveService] is deprecated at API 34 and is still the call that
 * works on API 23.
 */
@Suppress("DEPRECATION")
class HubDiscovery(
    private val nsd: NsdManager,
    private val wifi: WifiManager?,
    private val post: (Runnable) -> Unit,
    private val onUrl: (String) -> Unit,
) {
    private var lock: WifiManager.MulticastLock? = null
    private var started = false
    private var resolved = false

    fun start() {
        if (started) {
            return
        }
        started = true
        val multicast = wifi?.createMulticastLock("fernanzeiger")
        if (multicast != null) {
            multicast.setReferenceCounted(false)
            try {
                multicast.acquire()
                lock = multicast
            } catch (_: SecurityException) {
                lock = null
            }
        }
        try {
            nsd.discoverServices(HubAddress.SERVICE_TYPE, NsdManager.PROTOCOL_DNS_SD, listener)
        } catch (_: RuntimeException) {
            stop()
        }
    }

    fun stop() {
        if (started) {
            started = false
            try {
                nsd.stopServiceDiscovery(listener)
            } catch (_: IllegalArgumentException) {
                // Already stopped.
            }
        }
        val held = lock
        lock = null
        if (held != null && held.isHeld) {
            held.release()
        }
    }

    private val listener = object : NsdManager.DiscoveryListener {
        override fun onDiscoveryStarted(serviceType: String) = Unit

        override fun onDiscoveryStopped(serviceType: String) = Unit

        override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) {
            stop()
        }

        override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) = Unit

        override fun onServiceLost(service: NsdServiceInfo) = Unit

        override fun onServiceFound(service: NsdServiceInfo) {
            if (resolved || !HubAddress.sameServiceType(service.serviceType.orEmpty())) {
                return
            }
            nsd.resolveService(service, object : NsdManager.ResolveListener {
                override fun onResolveFailed(serviceInfo: NsdServiceInfo, errorCode: Int) = Unit

                override fun onServiceResolved(info: NsdServiceInfo) {
                    if (resolved) {
                        return
                    }
                    val host = info.host?.hostAddress ?: return
                    if (info.port <= 0) {
                        return
                    }
                    resolved = true
                    val path = info.attributes?.get("path")?.let { bytes ->
                        bytes.toString(Charsets.UTF_8)
                    } ?: "/frame"
                    val url = HubAddress.websocketUrl(host, info.port, path)
                    post(Runnable { onUrl(url) })
                }
            })
        }
    }
}
