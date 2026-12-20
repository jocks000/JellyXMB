package com.jellyxmb.tv

import android.content.Intent
import android.os.Bundle
import android.text.InputType
import android.view.View
import android.view.WindowManager
import android.widget.EditText
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity

class MainActivity : AppCompatActivity() {
    private lateinit var cfg: JellyXMBConfig
    private lateinit var sound: SoundEngine
    private lateinit var xmbView: XmbRendererView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        hideSystemUi()

        cfg = JellyXMBConfig.load(filesDir)
        I18n.setLang(cfg.language)
        sound = SoundEngine(this, cfg.enableXmbSounds)

        xmbView = XmbRendererView(
            context = this,
            cfg = cfg,
            sound = sound,
            onRequestInput = { title, initial, isPassword, cb ->
                val edit = EditText(this).apply {
                    setText(initial)
                    setSelection(initial.length)
                    inputType = if (isPassword) {
                        InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
                    } else {
                        InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
                    }
                }
                AlertDialog.Builder(this)
                    .setTitle(title)
                    .setView(edit)
                    .setPositiveButton("OK") { _, _ ->
                        cb(edit.text.toString())
                        hideSystemUi()
                        xmbView.requestFocus()
                    }
                    .setNegativeButton(I18n.cancel()) { _, _ ->
                        hideSystemUi()
                        xmbView.requestFocus()
                    }
                    .show()
            },
            onLaunchVideo = { title, target ->
                val intent = Intent(this, VideoPlayerActivity::class.java).apply {
                    putExtra("title", title)
                    putExtra("url", target.url)
                    putExtra("direct_play", target.directPlay)
                    putExtra("item_id", target.itemId)
                    putExtra("ms_id", target.mediaSourceId)
                    putExtra("play_sid", target.playSessionId)
                }
                startActivity(intent)
            },
            onQuit = { finish() }
        )

        setContentView(xmbView)
        xmbView.requestFocus()
    }

    override fun onResume() {
        super.onResume()
        hideSystemUi()
        xmbView.requestFocus()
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
        xmbView.shutdown()
        sound.release()
        super.onDestroy()
    }
}
