package com.jellyxmb.tv

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import org.json.JSONObject
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL

enum class JfItemType { UNKNOWN, MOVIE, SERIES, SEASON, EPISODE, AUDIO, ALBUM, FOLDER }

data class JfItem(
    val id: String = "",
    val imageItemId: String = "",
    val primaryImageTag: String = "",
    val name: String = "",
    val subtitle: String = "",
    val overview: String = "",
    val videoCodec: String = "",
    val audioCodec: String = "",
    val videoWidth: Int = 0,
    val videoHeight: Int = 0,
    val runtimeTicks: Long = 0,
    val type: JfItemType = JfItemType.UNKNOWN,
    val hasPrimaryImage: Boolean = false
)

data class JfView(val id: String, val name: String, val collectionType: String)

data class JfStatus(
    var connected: Boolean = false,
    var serverName: String = "",
    var serverVersion: String = "",
    var lastError: String = ""
)

data class PlaybackTarget(
    val url: String,
    val directPlay: Boolean,
    val itemId: String,
    val mediaSourceId: String,
    val playSessionId: String
)

object JellyfinClient {
    private fun base(cfg: JellyXMBConfig): String = cfg.serverUrl.trimEnd('/')

    fun authHeader(cfg: JellyXMBConfig): String {
        val tok = if (cfg.accessToken.isNotEmpty()) ", Token=\"${cfg.accessToken}\"" else ""
        return "MediaBrowser Client=\"JellyXMB\", Device=\"Android TV\", DeviceId=\"${cfg.deviceId}\", Version=\"1.0.0\"$tok"
    }

    private fun request(cfg: JellyXMBConfig, path: String, postBody: String? = null, method: String? = null): Pair<Int, String> {
        val conn = (URL("${base(cfg)}$path").openConnection() as HttpURLConnection).apply {
            connectTimeout = 6000
            readTimeout = 10000
            requestMethod = method ?: if (postBody != null) "POST" else "GET"
            val ah = authHeader(cfg)
            setRequestProperty("Authorization", ah)
            setRequestProperty("X-Emby-Authorization", ah)
            setRequestProperty("Accept", "application/json")
            if (cfg.accessToken.isNotEmpty()) setRequestProperty("X-Emby-Token", cfg.accessToken)
            if (postBody != null) {
                doOutput = true
                setRequestProperty("Content-Type", "application/json")
                OutputStreamWriter(outputStream, Charsets.UTF_8).use { it.write(postBody) }
            }
        }
        return try {
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else conn.errorStream
            val body = stream?.bufferedReader()?.use { it.readText() } ?: ""
            code to body
        } finally {
            conn.disconnect()
        }
    }

    fun ping(cfg: JellyXMBConfig, status: JfStatus): Boolean = try {
        val (code, body) = request(cfg, "/System/Info/Public")
        if (code == 200 && body.isNotEmpty()) {
            val j = JSONObject(body)
            status.connected = true
            status.serverName = j.optString("ServerName", "Jellyfin")
            status.serverVersion = j.optString("Version", "")
            status.lastError = ""
            true
        } else {
            status.connected = false
            status.lastError = "HTTP $code"
            false
        }
    } catch (e: Exception) {
        status.connected = false
        status.lastError = e.message ?: "Network error"
        false
    }

    fun authenticate(cfg: JellyXMBConfig, status: JfStatus): Boolean = try {
        val payload = JSONObject().put("Username", cfg.username).put("Pw", cfg.password).toString()
        val (code, body) = request(cfg, "/Users/AuthenticateByName", payload)
        if (code == 200 && body.isNotEmpty()) {
            val j = JSONObject(body)
            cfg.accessToken = j.optString("AccessToken", "")
            cfg.userId = j.optJSONObject("User")?.optString("Id", "") ?: ""
            status.lastError = ""
            cfg.accessToken.isNotEmpty() && cfg.userId.isNotEmpty()
        } else {
            status.lastError = "Auth HTTP $code"
            false
        }
    } catch (e: Exception) {
        status.lastError = e.message ?: "Auth error"
        false
    }

    fun getViews(cfg: JellyXMBConfig): List<JfView> = try {
        val (code, body) = request(cfg, "/Users/${cfg.userId}/Views")
        if (code != 200) emptyList() else {
            val arr = JSONObject(body).optJSONArray("Items") ?: return emptyList()
            (0 until arr.length()).map { i ->
                val o = arr.getJSONObject(i)
                JfView(o.optString("Id"), o.optString("Name"), o.optString("CollectionType"))
            }
        }
    } catch (_: Exception) {
        emptyList()
    }

    private fun parseItems(body: String): List<JfItem> {
        val arr = JSONObject(body).optJSONArray("Items") ?: return emptyList()
        val out = ArrayList<JfItem>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.getJSONObject(i)
            val id = o.optString("Id")
            val type = when (o.optString("Type")) {
                "Movie" -> JfItemType.MOVIE
                "Series" -> JfItemType.SERIES
                "Season" -> JfItemType.SEASON
                "Episode" -> JfItemType.EPISODE
                "Audio" -> JfItemType.AUDIO
                "MusicAlbum" -> JfItemType.ALBUM
                else -> JfItemType.FOLDER
            }
            val tags = o.optJSONObject("ImageTags")
            var imgId = ""
            var imgTag = ""
            if (tags != null && tags.has("Primary")) {
                imgId = id
                imgTag = tags.optString("Primary")
            } else if (o.has("AlbumId") && o.has("AlbumPrimaryImageTag")) {
                imgId = o.optString("AlbumId")
                imgTag = o.optString("AlbumPrimaryImageTag")
            } else if (o.has("SeriesId") && o.has("SeriesPrimaryImageTag")) {
                imgId = o.optString("SeriesId")
                imgTag = o.optString("SeriesPrimaryImageTag")
            }

            var vCodec = ""
            var aCodec = ""
            var vw = 0
            var vh = 0
            val ms = o.optJSONArray("MediaSources")?.optJSONObject(0)?.optJSONArray("MediaStreams")
            if (ms != null) {
                for (k in 0 until ms.length()) {
                    val s = ms.getJSONObject(k)
                    when (s.optString("Type")) {
                        "Video" -> if (vCodec.isEmpty()) {
                            vCodec = s.optString("Codec")
                            vw = s.optInt("Width")
                            vh = s.optInt("Height")
                        }
                        "Audio" -> if (aCodec.isEmpty()) aCodec = s.optString("Codec")
                    }
                }
            }

            val year = o.optInt("ProductionYear", 0)
            val seIdx = o.optInt("ParentIndexNumber", 0)
            val epIdx = o.optInt("IndexNumber", 0)
            val sub = buildString {
                if (type == JfItemType.EPISODE && seIdx > 0 && epIdx > 0) {
                    append(String.format("S%02dE%02d", seIdx, epIdx))
                } else if (year > 0) {
                    append(year)
                }
                if (vw > 0 && vh > 0) {
                    if (isNotEmpty()) append("  |  ")
                    append("${vw}x${vh}")
                }
                if (vCodec.isNotEmpty()) {
                    if (isNotEmpty()) append(" ")
                    append(vCodec.uppercase())
                }
            }

            out.add(
                JfItem(
                    id = id,
                    imageItemId = imgId,
                    primaryImageTag = imgTag,
                    name = o.optString("Name"),
                    subtitle = sub,
                    overview = o.optString("Overview"),
                    videoCodec = vCodec,
                    audioCodec = aCodec,
                    videoWidth = vw,
                    videoHeight = vh,
                    runtimeTicks = o.optLong("RunTimeTicks", 0L),
                    type = type,
                    hasPrimaryImage = imgId.isNotEmpty()
                )
            )
        }
        return out
    }

    fun getItems(cfg: JellyXMBConfig, parentId: String): List<JfItem> = try {
        val (code, body) = request(cfg, "/Users/${cfg.userId}/Items?ParentId=$parentId&Limit=80&SortBy=IndexNumber,SortName&SortOrder=Ascending&Fields=Overview,MediaSources,ProductionYear")
        if (code == 200) parseItems(body) else emptyList()
    } catch (_: Exception) {
        emptyList()
    }

    fun getResume(cfg: JellyXMBConfig): List<JfItem> = try {
        val (code, body) = request(cfg, "/Users/${cfg.userId}/Items/Resume?Limit=32&MediaTypes=Video&Fields=Overview,MediaSources,ProductionYear")
        if (code == 200) parseItems(body) else emptyList()
    } catch (_: Exception) {
        emptyList()
    }

    fun fetchPoster(cfg: JellyXMBConfig, item: JfItem): Bitmap? {
        if (!item.hasPrimaryImage || item.imageItemId.isEmpty()) return null
        return try {
            val tagPart = if (item.primaryImageTag.isNotEmpty()) "tag=${item.primaryImageTag}&" else ""
            val url = "${base(cfg)}/Items/${item.imageItemId}/Images/Primary?${tagPart}maxWidth=420&maxHeight=620&format=Png&api_key=${cfg.accessToken}"
            val conn = (URL(url).openConnection() as HttpURLConnection).apply {
                connectTimeout = 5000
                readTimeout = 8000
                if (cfg.accessToken.isNotEmpty()) setRequestProperty("X-Emby-Token", cfg.accessToken)
            }
            try {
                if (conn.responseCode == 200) BitmapFactory.decodeStream(conn.inputStream) else null
            } finally {
                conn.disconnect()
            }
        } catch (_: Exception) {
            null
        }
    }

    fun canDirectPlay(item: JfItem): Boolean {
        if (item.videoCodec.isEmpty()) return true
        val vc = item.videoCodec.lowercase()
        val vOk = (vc == "h264" || vc == "hevc" || vc == "h265" || vc == "vp9" || vc == "av1") && item.videoWidth in 1..1920 && item.videoHeight in 1..1080
        val ac = item.audioCodec.lowercase()
        val aOk = ac.isEmpty() || ac == "aac" || ac == "mp3" || ac == "opus" || ac == "flac" || ac == "ac3" || ac == "eac3"
        return vOk && aOk
    }

    fun resolvePlayback(cfg: JellyXMBConfig, item: JfItem): PlaybackTarget {
        var msId = item.id
        var playSid = ""
        var useDp = cfg.preferDirectPlay && canDirectPlay(item)
        try {
            val body = JSONObject()
                .put("UserId", cfg.userId)
                .put("MaxStreamingBitrate", cfg.maxVideoBitrate)
                .put("EnableDirectPlay", true)
                .put("EnableDirectStream", true)
                .put("EnableTranscoding", true)
                .toString()
            val (code, resp) = request(cfg, "/Items/${item.id}/PlaybackInfo?UserId=${cfg.userId}", body)
            if (code == 200 && resp.isNotEmpty()) {
                val j = JSONObject(resp)
                playSid = j.optString("PlaySessionId", "")
                val ms0 = j.optJSONArray("MediaSources")?.optJSONObject(0)
                if (ms0 != null) {
                    val sid = ms0.optString("Id", "")
                    if (sid.isNotEmpty()) msId = sid
                    if (ms0.has("SupportsDirectPlay") && !ms0.optBoolean("SupportsDirectPlay", true)) {
                        useDp = false
                    }
                }
            }
        } catch (_: Exception) {
        }
        val url = if (useDp) {
            "${base(cfg)}/Videos/${item.id}/stream?static=true&mediaSourceId=$msId&deviceId=${cfg.deviceId}&api_key=${cfg.accessToken}"
        } else {
            "${base(cfg)}/Videos/${item.id}/master.m3u8?mediaSourceId=$msId&playSessionId=$playSid&videoCodec=h264&audioCodec=aac" +
                "&maxWidth=1920&maxHeight=1080&videoBitRate=${cfg.maxVideoBitrate}&audioBitRate=256000" +
                "&audioChannels=2&profile=high&level=41&segmentContainer=mp4&minSegments=1" +
                "&breakOnNonKeyFrames=true&deviceId=${cfg.deviceId}&api_key=${cfg.accessToken}"
        }
        return PlaybackTarget(url, useDp, item.id, msId, playSid)
    }

    fun reportSession(cfg: JellyXMBConfig, itemId: String, msId: String, playSid: String, started: Boolean) {
        if (cfg.accessToken.isEmpty() || itemId.isEmpty()) return
        try {
            val payload = JSONObject()
                .put("ItemId", itemId)
                .put("MediaSourceId", msId.ifEmpty { itemId })
                .put("PlaySessionId", playSid)
                .toString()
            request(cfg, if (started) "/Sessions/Playing" else "/Sessions/Playing/Stopped", payload)
            if (!started && playSid.isNotEmpty()) {
                request(cfg, "/Videos/ActiveEncodings?deviceId=${cfg.deviceId}&playSessionId=$playSid", null, "DELETE")
            }
        } catch (_: Exception) {
        }
    }

    fun buildAudioUrl(cfg: JellyXMBConfig, item: JfItem): String =
        "${base(cfg)}/Audio/${item.id}/universal?UserId=${cfg.userId}&DeviceId=${cfg.deviceId}&Container=mp3,aac,flac,wav&AudioCodec=aac&api_key=${cfg.accessToken}"
}
