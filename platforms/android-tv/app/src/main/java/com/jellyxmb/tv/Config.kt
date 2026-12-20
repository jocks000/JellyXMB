package com.jellyxmb.tv

import org.json.JSONObject
import java.io.File

data class JellyXMBConfig(
    var serverUrl: String = "http://192.168.1.100:8096",
    var username: String = "",
    var password: String = "",
    var accessToken: String = "",
    var userId: String = "",
    var deviceId: String = "androidtv-jellyxmb-001",
    var language: String = "en",
    var maxVideoBitrate: Int = 12_000_000,
    var themeMode: Int = 0,
    var enableXmbSounds: Boolean = true,
    var preferDirectPlay: Boolean = true,
    var firstBootDone: Boolean = false
) {
    companion object {
        fun load(dir: File): JellyXMBConfig {
            val f = File(dir, "config.json")
            if (!f.exists()) return JellyXMBConfig()
            return try {
                val j = JSONObject(f.readText())
                JellyXMBConfig(
                    serverUrl = j.optString("server_url", "http://192.168.1.100:8096"),
                    username = j.optString("username", ""),
                    password = j.optString("password", ""),
                    accessToken = j.optString("access_token", ""),
                    userId = j.optString("user_id", ""),
                    deviceId = j.optString("device_id", "androidtv-jellyxmb-001"),
                    language = j.optString("language", "en"),
                    maxVideoBitrate = j.optInt("max_video_bitrate", 12_000_000),
                    themeMode = j.optInt("theme_mode", 0),
                    enableXmbSounds = j.optBoolean("enable_xmb_sounds", true),
                    preferDirectPlay = j.optBoolean("prefer_direct_play", true),
                    firstBootDone = j.optBoolean("first_boot_done", false)
                )
            } catch (_: Exception) {
                JellyXMBConfig()
            }
        }
    }

    fun save(dir: File) {
        try {
            val j = JSONObject().apply {
                put("server_url", serverUrl)
                put("username", username)
                put("password", password)
                put("access_token", accessToken)
                put("user_id", userId)
                put("device_id", deviceId)
                put("language", language)
                put("max_video_bitrate", maxVideoBitrate)
                put("theme_mode", themeMode)
                put("enable_xmb_sounds", enableXmbSounds)
                put("prefer_direct_play", preferDirectPlay)
                put("first_boot_done", firstBootDone)
            }
            File(dir, "config.json").writeText(j.toString())
        } catch (_: Exception) {
        }
    }
}
