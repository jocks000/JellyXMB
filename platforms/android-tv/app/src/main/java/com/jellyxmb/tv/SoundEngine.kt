package com.jellyxmb.tv

import android.content.Context
import android.media.AudioAttributes
import android.media.MediaPlayer
import android.media.SoundPool

enum class XmbSnd(val path: String) {
    CURSOR("sounds/snd_cursor.wav"),
    DECIDE("sounds/snd_decide.wav"),
    CANCEL("sounds/snd_cancel.wav"),
    CATEGORY_DECIDE("sounds/snd_category_decide.wav"),
    OPTION("sounds/snd_option.wav"),
    SYSTEM_OK("sounds/snd_system_ok.wav"),
    SYSTEM_NG("sounds/snd_system_ng.wav"),
    ERROR("sounds/snd_error.wav")
}

class SoundEngine(private val ctx: Context, var enabled: Boolean) {
    private val pool: SoundPool
    private val ids = HashMap<XmbSnd, Int>()

    init {
        val attrs = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_MEDIA)
            .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
            .build()
        pool = SoundPool.Builder().setMaxStreams(4).setAudioAttributes(attrs).build()
        for (s in XmbSnd.entries) {
            try {
                ctx.assets.openFd(s.path).use { afd -> ids[s] = pool.load(afd, 1) }
            } catch (_: Exception) {
            }
        }
    }

    fun play(snd: XmbSnd) {
        if (!enabled) return
        val id = ids[snd] ?: return
        pool.play(id, 1f, 1f, 1, 0, 1f)
    }

    fun playAssetOnce(assetPath: String) {
        if (!enabled) return
        try {
            val mp = MediaPlayer()
            ctx.assets.openFd(assetPath).use { afd ->
                mp.setDataSource(afd.fileDescriptor, afd.startOffset, afd.length)
            }
            mp.setOnCompletionListener { it.release() }
            mp.setOnErrorListener { player, _, _ -> player.release(); true }
            mp.prepare()
            mp.start()
        } catch (_: Exception) {
        }
    }

    fun release() {
        pool.release()
    }
}
