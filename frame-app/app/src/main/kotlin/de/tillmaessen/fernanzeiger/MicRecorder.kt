package de.tillmaessen.fernanzeiger

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.util.Log
import java.io.File
import java.io.IOException

/**
 * Debug recording: 16 kHz PCM16 for about four seconds.
 *
 * [sourceName] is one of MIC, VOICE_RECOGNITION, CAMCORDER, VOICE_COMMUNICATION,
 * or DEFAULT. [channels] is 1 or 2. Call only after
 * [Manifest.permission.RECORD_AUDIO] is granted. The AC levels and the WAV path
 * are written to logcat under [MicLevels.TAG].
 */
object MicRecorder {
    fun record(
        context: Context,
        sourceName: String = "MIC",
        channels: Int = 1,
        wavFile: File? = null,
        stillRunning: () -> Boolean = { true },
    ): String {
        val source = MicLevels.normalizeSource(sourceName)
        val channelCount = MicLevels.normalizeChannels(channels)
        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            return publish(MicLevels.denied(source, channelCount))
        }
        return recordGranted(context, source, channelCount, wavFile, stillRunning)
    }

    private fun recordGranted(
        context: Context,
        source: String,
        channelCount: Int,
        wavFile: File?,
        stillRunning: () -> Boolean,
    ): String {
        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            return publish(MicLevels.denied(source, channelCount))
        }
        val mask = channelMask(channelCount)
        val minBuffer = AudioRecord.getMinBufferSize(
            MicLevels.SAMPLE_RATE_HZ,
            mask,
            AudioFormat.ENCODING_PCM_16BIT,
        )
        if (minBuffer <= 0) {
            return fail(source, channelCount)
        }
        val bufferBytes = maxOf(minBuffer, MicLevels.SAMPLE_RATE_HZ * channelCount * 2)
        val recorder = try {
            AudioRecord(
                audioSource(source),
                MicLevels.SAMPLE_RATE_HZ,
                mask,
                AudioFormat.ENCODING_PCM_16BIT,
                bufferBytes,
            )
        } catch (_: IllegalArgumentException) {
            return fail(source, channelCount)
        }
        try {
            if (recorder.state != AudioRecord.STATE_INITIALIZED) {
                return fail(source, channelCount)
            }
            val pcm = ShortArray(MicLevels.recordedSamples(channelCount))
            var filled = 0
            try {
                recorder.startRecording()
            } catch (_: IllegalStateException) {
                return fail(source, channelCount)
            }
            while (filled < pcm.size && stillRunning()) {
                val read = recorder.read(pcm, filled, pcm.size - filled)
                if (read <= 0) {
                    break
                }
                filled += read
            }
            val levels = MicLevels.measure(pcm, filled, channelCount)
            val wavPath = saveWav(wavFile, pcm, filled, channelCount)
            Log.i(MicLevels.TAG, MicLevels.format(true, levels, source, channelCount))
            Log.i(MicLevels.TAG, "wav=$wavPath")
            return MicLevels.display(true, levels, source, channelCount)
        } finally {
            if (recorder.recordingState == AudioRecord.RECORDSTATE_RECORDING) {
                try {
                    recorder.stop()
                } catch (_: IllegalStateException) {
                    // Already stopped.
                }
            }
            recorder.release()
        }
    }

    private fun saveWav(file: File?, pcm: ShortArray, length: Int, channels: Int): String {
        if (file == null) {
            return "unavailable"
        }
        return try {
            file.parentFile?.mkdirs()
            MicWav.write(file, pcm, length, channels, MicLevels.SAMPLE_RATE_HZ)
            file.absolutePath
        } catch (_: IOException) {
            "unavailable"
        }
    }

    private fun audioSource(name: String): Int {
        return when (name) {
            "VOICE_RECOGNITION" -> MediaRecorder.AudioSource.VOICE_RECOGNITION
            "CAMCORDER" -> MediaRecorder.AudioSource.CAMCORDER
            "VOICE_COMMUNICATION" -> MediaRecorder.AudioSource.VOICE_COMMUNICATION
            "DEFAULT" -> MediaRecorder.AudioSource.DEFAULT
            else -> MediaRecorder.AudioSource.MIC
        }
    }

    private fun channelMask(channels: Int): Int {
        return if (channels == 2) AudioFormat.CHANNEL_IN_STEREO else AudioFormat.CHANNEL_IN_MONO
    }

    private fun fail(source: String, channels: Int): String {
        Log.i(MicLevels.TAG, MicLevels.format(false, null, source, channels))
        return MicLevels.display(false, null, source, channels)
    }

    private fun publish(line: String): String {
        Log.i(MicLevels.TAG, line)
        return line
    }
}
