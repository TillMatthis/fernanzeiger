package de.tillmaessen.fernanzeiger

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.util.Log

/**
 * Debug recording: microphone, 16 kHz, mono, PCM16, about four seconds.
 *
 * Call only after [Manifest.permission.RECORD_AUDIO] is granted. The result is
 * also written to logcat under [MicLevels.TAG].
 */
object MicRecorder {
    fun record(context: Context, stillRunning: () -> Boolean = { true }): String {
        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            return publish("initialized=false permission=denied")
        }
        return recordGranted(context, stillRunning)
    }

    private fun recordGranted(context: Context, stillRunning: () -> Boolean): String {
        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            return publish("initialized=false permission=denied")
        }
        val minBuffer = AudioRecord.getMinBufferSize(
            MicLevels.SAMPLE_RATE_HZ,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT,
        )
        if (minBuffer <= 0) {
            return publish(MicLevels.format(initialized = false, levels = null))
        }
        val bufferBytes = maxOf(minBuffer, MicLevels.SAMPLE_RATE_HZ * 2)
        val recorder = try {
            AudioRecord(
                MediaRecorder.AudioSource.MIC,
                MicLevels.SAMPLE_RATE_HZ,
                AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT,
                bufferBytes,
            )
        } catch (_: IllegalArgumentException) {
            return publish(MicLevels.format(initialized = false, levels = null))
        }
        try {
            if (recorder.state != AudioRecord.STATE_INITIALIZED) {
                return publish(MicLevels.format(initialized = false, levels = null))
            }
            val pcm = ShortArray(MicLevels.sampleCount)
            var filled = 0
            try {
                recorder.startRecording()
            } catch (_: IllegalStateException) {
                return publish(MicLevels.format(initialized = false, levels = null))
            }
            while (filled < pcm.size && stillRunning()) {
                val read = recorder.read(pcm, filled, pcm.size - filled)
                if (read <= 0) {
                    break
                }
                filled += read
            }
            val levels = MicLevels.measure(pcm, filled)
            return publish(MicLevels.format(initialized = true, levels = levels))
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

    private fun publish(line: String): String {
        Log.i(MicLevels.TAG, line)
        return line
    }
}
