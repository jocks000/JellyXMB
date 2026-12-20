package com.jellyxmb.tv

import android.graphics.Color
import android.os.Bundle
import android.view.KeyEvent
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.datasource.DefaultHttpDataSource
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.source.DefaultMediaSourceFactory
import androidx.media3.ui.PlayerView
import java.util.concurrent.Executors

class VideoPlayerActivity : AppCompatActivity() {
    private var player: ExoPlayer? = null
    private lateinit var playerView: PlayerView
    private lateinit var titleView: TextView
    private val netExec = Executors.newSingleThreadExecutor()
    private var itemId = ""
    private var msId = ""
    private var playSid = ""

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        hideSystemUi()

        val root = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        playerView = PlayerView(this).apply {
            useController = true
            controllerAutoShow = true
            controllerShowTimeoutMs = 4000
            setBackgroundColor(Color.BLACK)
        }
        root.addView(playerView, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        val title = intent.getStringExtra("title") ?: ""
        val mode = if (intent.getBooleanExtra("direct_play", false)) "1080p  |  Direct Play" else "1080p  |  Transcode"
        titleView = TextView(this).apply {
            text = "$title   ($mode)"
            setTextColor(Color.argb(230, 240, 246, 255))
            textSize = 18f
            setPadding(36, 24, 36, 16)
            setBackgroundColor(Color.argb(135, 0, 0, 0))
        }
        root.addView(titleView, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.WRAP_CONTENT))
        setContentView(root)

        val url = intent.getStringExtra("url") ?: ""
        if (url.isEmpty()) {
            finish()
            return
        }
        itemId = intent.getStringExtra("item_id") ?: ""
        msId = intent.getStringExtra("ms_id") ?: ""
        playSid = intent.getStringExtra("play_sid") ?: ""

        val cfg = JellyXMBConfig.load(filesDir)
        val headers = HashMap<String, String>()
        headers["Authorization"] = JellyfinClient.authHeader(cfg)
        headers["X-Emby-Authorization"] = JellyfinClient.authHeader(cfg)
        if (cfg.accessToken.isNotEmpty()) headers["X-Emby-Token"] = cfg.accessToken

        val httpFactory = DefaultHttpDataSource.Factory()
            .setAllowCrossProtocolRedirects(true)
            .setDefaultRequestProperties(headers)
        val msFactory = DefaultMediaSourceFactory(this).setDataSourceFactory(httpFactory)

        val exo = ExoPlayer.Builder(this).setMediaSourceFactory(msFactory).build()
        player = exo
        playerView.player = exo
        exo.addListener(object : Player.Listener {
            override fun onPlayerError(error: PlaybackException) {
                titleView.text = "Playback error: ${error.errorCodeName}"
                titleView.visibility = View.VISIBLE
            }
            override fun onPlaybackStateChanged(state: Int) {
                if (state == Player.STATE_ENDED) finish()
            }
        })
        exo.setMediaItem(MediaItem.fromUri(url))
        exo.prepare()
        exo.playWhenReady = true
        netExec.execute { JellyfinClient.reportSession(cfg, itemId, msId, playSid, true) }
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent?): Boolean {
        val exo = player
        if (exo != null) {
            when (keyCode) {
                KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_BUTTON_A -> {
                    if (exo.isPlaying) exo.pause() else exo.play()
                    playerView.showController()
                    return true
                }
                KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MEDIA_FAST_FORWARD, KeyEvent.KEYCODE_BUTTON_R1 -> {
                    exo.seekTo((exo.currentPosition + 15_000L).coerceAtMost(exo.duration.coerceAtLeast(0L)))
                    playerView.showController()
                    return true
                }
                KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_MEDIA_REWIND, KeyEvent.KEYCODE_BUTTON_L1 -> {
                    exo.seekTo((exo.currentPosition - 15_000L).coerceAtLeast(0L))
                    playerView.showController()
                    return true
                }
                KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_ESCAPE -> {
                    finish()
                    return true
                }
            }
        }
        return super.onKeyDown(keyCode, event)
    }

    @Suppress("DEPRECATION")
    private fun hideSystemUi() {
        window.decorView.systemUiVisibility = (
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                View.SYSTEM_UI_FLAG_FULLSCREEN or
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            )
    }

    override fun onDestroy() {
        val cfg = JellyXMBConfig.load(filesDir)
        netExec.execute { JellyfinClient.reportSession(cfg, itemId, msId, playSid, false) }
        player?.release()
        player = null
        netExec.shutdown()
        super.onDestroy()
    }
}
