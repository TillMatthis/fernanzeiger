package de.tillmaessen.fernanzeiger

enum class LinkStatus(val label: String) {
    Connecting(FrameLabels.CONNECTING),
    Connected(FrameLabels.CONNECTED),
    Disconnected(FrameLabels.DISCONNECTED),
}
