package de.tillmaessen.fernanzeiger

import java.io.File
import java.io.FileOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Writes a PCM16 little-endian WAV. The bytes are the raw capture, DC offset
 * included. This file has no Android types so a unit test can round-trip it.
 */
object MicWav {
    fun write(file: File, pcm: ShortArray, length: Int, channels: Int, sampleRate: Int) {
        val count = length.coerceIn(0, pcm.size)
        val channelCount = if (channels == 2) 2 else 1
        val rate = sampleRate.coerceAtLeast(1)
        val dataBytes = count * 2
        val header = ByteBuffer.allocate(44).order(ByteOrder.LITTLE_ENDIAN)
        header.put(ascii("RIFF"))
        header.putInt(36 + dataBytes)
        header.put(ascii("WAVE"))
        header.put(ascii("fmt "))
        header.putInt(16)
        header.putShort(1)
        header.putShort(channelCount.toShort())
        header.putInt(rate)
        header.putInt(rate * channelCount * 2)
        header.putShort((channelCount * 2).toShort())
        header.putShort(16)
        header.put(ascii("data"))
        header.putInt(dataBytes)
        FileOutputStream(file).use { out ->
            out.write(header.array())
            val body = ByteBuffer.allocate(dataBytes).order(ByteOrder.LITTLE_ENDIAN)
            for (index in 0 until count) {
                body.putShort(pcm[index])
            }
            out.write(body.array())
        }
    }

    private fun ascii(text: String): ByteArray = text.toByteArray(Charsets.US_ASCII)
}
