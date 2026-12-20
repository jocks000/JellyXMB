package com.jellyxmb.tv

import android.content.Context
import android.graphics.*
import android.media.MediaPlayer
import android.view.KeyEvent
import android.view.View
import java.text.SimpleDateFormat
import java.util.*
import java.util.concurrent.Executors
import kotlin.math.*

private enum class UiScreen { COLDBOOT, WARNING, RECOVERY, XMB, GAMEBOOT, MUSIC }

class XmbRendererView(
    context: Context,
    private val cfg: JellyXMBConfig,
    private val sound: SoundEngine,
    private val onRequestInput: (title: String, initial: String, isPassword: Boolean, cb: (String) -> Unit) -> Unit,
    private val onLaunchVideo: (title: String, target: PlaybackTarget) -> Unit,
    private val onQuit: () -> Unit
) : View(context) {

    private val vw = 1920f
    private val vh = 1080f

    private val bgExec = Executors.newSingleThreadExecutor()
    private val posterExec = Executors.newSingleThreadExecutor()

    private val fontRegular: Typeface = loadFont("fonts/xmb_regular.ttf")
    private val fontBold: Typeface = loadFont("fonts/xmb_bold.ttf")
    private val fontLight: Typeface = loadFont("fonts/xmb_light.ttf")

    private val icons = HashMap<String, Bitmap>()
    private var gamebootLogo: Bitmap? = null
    private var sparkBmp: Bitmap? = null

    private var screen = UiScreen.COLDBOOT
    private var phaseTime = 0f
    private var waveTime = 0f
    private var lastFrameNs = System.nanoTime()

    private val status = JfStatus()
    private val categories = arrayOf("cat_network", "icon_play_circle", "cat_movies", "cat_tvshows", "cat_music", "cat_settings")
    private val items = Array(6) { mutableListOf<JfItem>() }
    private val navStack = Array(6) { ArrayDeque<Pair<List<JfItem>, Int>>() }
    private val selItem = IntArray(6)
    private var activeCat = 0
    private var catScrollX = 0f
    private var itemScrollY = 0f

    private var recoverySel = 0
    private var recoveryFirstBoot = false
    private var recoveryFeedback = ""
    private var recoveryErr = false

    private var toastMsg = ""
    private var toastTimer = 0f

    @Volatile private var cachedPoster: Bitmap? = null
    @Volatile private var cachedPosterId = ""

    private var gbTitle = ""
    @Volatile private var gbTarget: PlaybackTarget? = null

    private var musicTitle = ""
    private var musicSub = ""
    private var musicVis = 0
    private var musicTime = 0f
    private var musicPlayer: MediaPlayer? = null
    private var musicPaused = false
    private var gaiaBmp: Bitmap? = null
    private var cloudBmp: Bitmap? = null
    private var sunDiskBmp: Bitmap? = null
    private var canyonNmBmp: Bitmap? = null
    private var linesIridBmp: Bitmap? = null

    private data class Pal(val tr: Float, val tg: Float, val tb: Float, val br: Float, val bg: Float, val bb: Float, val wr: Float, val wg: Float, val wb: Float)
    private val palettes = arrayOf(
        Pal(20f, 68f, 142f, 8f, 24f, 66f, 155f, 208f, 255f),
        Pal(112f, 122f, 134f, 48f, 54f, 64f, 220f, 230f, 245f),
        Pal(154f, 132f, 32f, 76f, 60f, 12f, 255f, 232f, 140f),
        Pal(58f, 138f, 48f, 22f, 68f, 24f, 175f, 245f, 165f),
        Pal(166f, 72f, 114f, 82f, 26f, 56f, 255f, 190f, 220f),
        Pal(22f, 126f, 78f, 8f, 56f, 38f, 145f, 245f, 200f),
        Pal(98f, 58f, 154f, 42f, 20f, 78f, 210f, 175f, 255f),
        Pal(24f, 136f, 166f, 8f, 60f, 86f, 155f, 238f, 255f),
        Pal(22f, 76f, 168f, 8f, 30f, 86f, 155f, 205f, 255f),
        Pal(68f, 52f, 148f, 28f, 18f, 74f, 185f, 172f, 255f),
        Pal(168f, 114f, 28f, 84f, 48f, 10f, 255f, 215f, 135f),
        Pal(118f, 74f, 44f, 54f, 30f, 16f, 235f, 190f, 155f),
        Pal(148f, 26f, 38f, 68f, 8f, 16f, 255f, 160f, 172f),
        Pal(20f, 68f, 142f, 8f, 24f, 66f, 155f, 208f, 255f),
        Pal(46f, 50f, 58f, 16f, 18f, 22f, 195f, 205f, 220f)
    )
    private var curPal = resolveTargetPal()

    private class Particle(var x: Float, var y: Float, var vx: Float, var vy: Float, var sz: Float, var alpha: Float, var phase: Float, var speed: Float)
    private val rng = Random(0x56495441L)
    private val particles = Array(64) { spawnParticle(true) }

    private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val txtPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val wavePath = Path()
    private val tmpRect = RectF()
    private val clockFmt = SimpleDateFormat("dd/MM  HH:mm", Locale.US)
    private var clockStr = clockFmt.format(Date())
    private var clockSec = System.currentTimeMillis() / 1000L

    init {
        isFocusable = true
        isFocusableInTouchMode = true
        loadAssets()
        populateStaticMenus()
        sound.playAssetOnce("sounds/coldboot.wav")
        buildGaiaTexture()
    }

    private fun loadFont(path: String): Typeface = try {
        Typeface.createFromAsset(context.assets, path)
    } catch (_: Exception) {
        Typeface.SANS_SERIF
    }

    private fun loadBmp(path: String): Bitmap? = try {
        context.assets.open(path).use { BitmapFactory.decodeStream(it) }
    } catch (_: Exception) {
        null
    }

    private fun loadAssets() {
        val map = mapOf(
            "cat_network" to "icons/xmb/cat_network.png",
            "cat_movies" to "icons/xmb/cat_movies.png",
            "cat_tvshows" to "icons/xmb/cat_tvshows.png",
            "cat_music" to "icons/xmb/cat_music.png",
            "icon_play_circle" to "icons/xmb/icon_play_circle.png",
            "cat_settings" to "icons/xmb/cat_settings.png",
            "icon_folder" to "icons/xmb/icon_folder.png",
            "icon_refresh" to "icons/xmb/icon_refresh.png",
            "icon_auth" to "icons/xmb/icon_auth.png",
            "icon_wrench" to "icons/xmb/icon_wrench.png",
            "icon_sound_settings" to "icons/xmb/icon_sound_settings.png",
            "icon_video_settings" to "icons/xmb/icon_video_settings.png",
            "icon_power" to "icons/xmb/icon_power.png",
            "jellyfin_logo" to "icons/ui/jellyfin_logo.png",
            "btn_cross" to "icons/ui/btn_cross.png",
            "btn_circle" to "icons/ui/btn_circle.png",
            "btn_triangle" to "icons/ui/btn_triangle.png"
        )
        for ((k, p) in map) loadBmp(p)?.let { icons[k] = it }
        sparkBmp = loadBmp("icons/ui/particle_spark.png")
        gamebootLogo = loadBmp("icons/ui/gameboot_logo.png")
    }

    private fun resolveTargetPal(): Pal {
        val m = cfg.themeMode
        if (m == 0) {
            val cal = Calendar.getInstance()
            val month = (cal.get(Calendar.MONTH) + 1).coerceIn(1, 12)
            val hour = cal.get(Calendar.HOUR_OF_DAY)
            val p = palettes[month]
            return if (hour >= 21 || hour < 6) {
                Pal(p.tr * 0.72f, p.tg * 0.72f, p.tb * 0.72f, p.br * 0.65f, p.bg * 0.65f, p.bb * 0.65f, p.wr, p.wg, p.wb)
            } else p
        }
        return palettes[m.coerceIn(1, palettes.size - 1)]
    }

    private fun spawnParticle(randomX: Boolean): Particle {
        val d = rng.nextInt(3)
        val dk = 0.5f + d * 0.35f
        return Particle(
            x = if (randomX) rng.nextFloat() * vw else -40f - rng.nextFloat() * 80f,
            y = 50f + rng.nextFloat() * (vh - 100f),
            vx = (18f + rng.nextFloat() * 34f) * dk,
            vy = (-12f - rng.nextFloat() * 20f) * dk,
            sz = (18f + rng.nextFloat() * 36f) * dk,
            alpha = (0.20f + rng.nextFloat() * 0.45f) * (0.65f + d * 0.18f),
            phase = rng.nextFloat() * 6.283f,
            speed = 1.1f + rng.nextFloat() * 2.1f
        )
    }

    private fun buildGaiaTexture() {
        gaiaBmp = loadBmp("visualizers/gaia_earth.png")
        cloudBmp = loadBmp("visualizers/gaia_clouds.png")
        sunDiskBmp = loadBmp("visualizers/earth_disk.png")
        canyonNmBmp = loadBmp("visualizers/canyon_normalmap.png")
        linesIridBmp = loadBmp("visualizers/lines_iridescent.png")
    }

    private fun populateStaticMenus() {
        items[0].clear()
        items[0].add(JfItem(name = I18n.srvConnect(), subtitle = cfg.serverUrl, overview = I18n.t("Test Jellyfin connection and reload your libraries.", "Teste la connexion au serveur Jellyfin et recharge vos bibliothèques.", "Prueba la conexión Jellyfin y recarga tus bibliotecas.", "Testa a ligação Jellyfin e recarrega as bibliotecas.", "Testet die Jellyfin-Verbindung und lädt Bibliotheken neu.", "Verifica la connessione Jellyfin e ricarica le librerie.", "Test de Jellyfin-verbinding en herlaad je bibliotheken.")))
        items[0].add(JfItem(name = I18n.srvRecovery(), subtitle = I18n.t("Server URL, credentials & language", "URL du serveur, identifiants et langue", "URL, credenciales e idioma", "URL, credenciais e idioma", "Server-URL, Zugangsdaten & Sprache", "URL server, credenziali e lingua", "Server-URL, inloggegevens & taal"), overview = I18n.recoverySub()))
        items[0].add(JfItem(name = "${I18n.t("Active user", "Utilisateur actif", "Usuario activo", "Utilizador ativo", "Aktiver Benutzer", "Utente attivo", "Actieve gebruiker")}: ${cfg.username.ifEmpty { I18n.none() }}", subtitle = if (cfg.accessToken.isNotEmpty()) I18n.t("Authenticated", "Authentifié", "Autenticado", "Autenticado", "Angemeldet", "Autenticato", "Ingelogd") else I18n.t("Not signed in", "Non connecté", "Sin sesión", "Não autenticado", "Nicht angemeldet", "Non connesso", "Niet ingelogd")))
        items[0].add(JfItem(name = I18n.srvQuit(), subtitle = I18n.t("Exit to Android TV Home", "Quitter vers l'accueil Android TV", "Salir al inicio de Android TV", "Sair para o ecrã Android TV", "Zu Android TV Home zurückkehren", "Torna alla home Android TV", "Terug naar Android TV-startscherm")))

        items[5].clear()
        items[5].add(JfItem(name = "${I18n.t("Language", "Langue", "Idioma", "Idioma", "Sprache", "Lingua", "Taal")}: ${I18n.langDisplayName()}", subtitle = I18n.t("Press OK to switch language", "Appuyez sur OK pour changer de langue", "Pulsa OK para cambiar idioma", "Prima OK para mudar idioma", "OK drücken um Sprache zu wechseln", "Premi OK per cambiare lingua", "Druk op OK om taal te wijzigen")))
        items[5].add(JfItem(name = "${I18n.t("XMB Theme", "Thème XMB", "Tema XMB", "Tema XMB", "XMB-Design", "Tema XMB", "XMB-thema")}: ${I18n.themeName(cfg.themeMode)}", subtitle = I18n.t("Monthly automatic or fixed PS3 color", "Couleur mensuelle auto ou thème PS3 fixe", "Color mensual automático o fijo PS3", "Cor mensal automática ou fixa PS3", "Monatlich automatisch oder feste PS3-Farbe", "Mensile automatico o colore PS3 fisso", "Maandelijks automatisch of vaste PS3-kleur")))
        items[5].add(JfItem(name = "${I18n.t("XMB Sounds", "Sons XMB", "Sonidos XMB", "Sons XMB", "XMB-Töne", "Suoni XMB", "XMB-geluiden")}: ${if (cfg.enableXmbSounds) I18n.on() else I18n.off()}", subtitle = I18n.t("Authentic PS3 navigation SFX", "Effets sonores PS3 officiels", "Sonidos de navegación PS3", "Sons de navegação PS3", "PS3-Navigationssounds", "Suoni di navigazione PS3", "PS3-navigatiegeluiden")))
        items[5].add(JfItem(name = "${I18n.t("Direct Play", "Lecture directe", "Reproducción directa", "Reprodução direta", "Direktwiedergabe", "Riproduzione diretta", "Direct afspelen")}: ${if (cfg.preferDirectPlay) I18n.yes() else I18n.no()}", subtitle = I18n.t("Up to 1080p hardware decode", "Décodage matériel jusqu'en 1080p", "Decodificación hardware 1080p", "Descodificação hardware 1080p", "Hardware-Dekodierung bis 1080p", "Decodifica hardware fino a 1080p", "Hardware-decodering tot 1080p")))
        items[5].add(JfItem(name = "${I18n.t("Max Bitrate", "Débit max", "Tasa máxima", "Taxa máxima", "Max. Bitrate", "Bitrate massimo", "Max. bitrate")}: ${cfg.maxVideoBitrate / 1_000_000} Mbps", subtitle = I18n.t("1080p streaming quality ceiling", "Plafond de qualité streaming 1080p", "Límite de calidad streaming 1080p", "Limite de qualidade streaming 1080p", "1080p-Streaming-Limit", "Limite qualità streaming 1080p", "1080p-streaminglimiet")))

        if (items[4].isEmpty()) {
            items[4].add(JfItem(id = "__PS3_VIS_DEMO__", name = I18n.demoVisTitle(), subtitle = I18n.demoVisSub(), overview = I18n.t("Launch the 1080p PS3 music visualizers.", "Lance les visualiseurs audio PS3 en 1080p.", "Inicia los visualizadores musicales PS3 1080p.", "Inicia os visualizadores musicais PS3 1080p.", "Startet die PS3-Musikvisualisierungen in 1080p.", "Avvia i visualizzatori musicali PS3 1080p.", "Start de PS3-muziekvisualisaties in 1080p."), type = JfItemType.AUDIO))
        } else if (items[4][0].id == "__PS3_VIS_DEMO__") {
            items[4][0] = items[4][0].copy(name = I18n.demoVisTitle(), subtitle = I18n.demoVisSub())
        }
    }

    private fun showToast(msg: String) {
        toastMsg = msg
        toastTimer = 3.2f
    }

    private fun connectAndSync() {
        bgExec.execute {
            if (!JellyfinClient.ping(cfg, status)) {
                post {
                    sound.play(XmbSnd.SYSTEM_NG)
                    showToast("${I18n.offline()}: ${status.lastError}")
                }
                return@execute
            }
            if (cfg.accessToken.isEmpty() || cfg.userId.isEmpty()) {
                if (!JellyfinClient.authenticate(cfg, status)) {
                    post {
                        sound.play(XmbSnd.SYSTEM_NG)
                        showToast(status.lastError)
                    }
                    return@execute
                }
                cfg.save(context.filesDir)
            }
            val resume = JellyfinClient.getResume(cfg)
            val views = JellyfinClient.getViews(cfg)
            var movies = emptyList<JfItem>()
            var tv = emptyList<JfItem>()
            var music = emptyList<JfItem>()
            for (v in views) {
                when (v.collectionType.lowercase()) {
                    "movies" -> if (movies.isEmpty()) movies = JellyfinClient.getItems(cfg, v.id)
                    "tvshows" -> if (tv.isEmpty()) tv = JellyfinClient.getItems(cfg, v.id)
                    "music" -> if (music.isEmpty()) music = JellyfinClient.getItems(cfg, v.id)
                }
            }
            post {
                items[1].clear(); items[1].addAll(resume)
                items[2].clear(); items[2].addAll(movies)
                items[3].clear(); items[3].addAll(tv)
                items[4].clear(); items[4].addAll(music)
                populateStaticMenus()
                for (c in 0 until 6) if (selItem[c] >= items[c].size) selItem[c] = 0
                refreshPoster()
                sound.play(XmbSnd.SYSTEM_OK)
                showToast("${status.serverName} (${status.serverVersion})")
            }
        }
    }

    private fun refreshPoster() {
        if (activeCat == 0 || activeCat == 5 || items[activeCat].isEmpty()) {
            cachedPoster = null
            cachedPosterId = ""
            return
        }
        val it = items[activeCat][selItem[activeCat].coerceIn(0, items[activeCat].lastIndex)]
        if (cachedPosterId == it.id) return
        cachedPoster = null
        cachedPosterId = it.id
        if (!it.hasPrimaryImage) return
        val targetId = it.id
        posterExec.execute {
            val bmp = JellyfinClient.fetchPoster(cfg, it)
            if (cachedPosterId == targetId) cachedPoster = bmp
        }
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent?): Boolean {
        when (screen) {
            UiScreen.COLDBOOT -> {
                if (phaseTime > 1.2f && isConfirmKey(keyCode)) {
                    screen = UiScreen.WARNING
                    phaseTime = 0f
                    return true
                }
            }
            UiScreen.WARNING -> {
                if (phaseTime > 0.8f && isConfirmKey(keyCode)) {
                    sound.play(XmbSnd.DECIDE)
                    enterAfterBoot()
                    return true
                }
            }
            UiScreen.RECOVERY -> return handleRecoveryKey(keyCode)
            UiScreen.GAMEBOOT -> {
                if (phaseTime > 0.35f && keyCode == KeyEvent.KEYCODE_BUTTON_START) {
                    finishGameboot()
                    return true
                }
            }
            UiScreen.MUSIC -> return handleMusicKey(keyCode)
            UiScreen.XMB -> return handleXmbKey(keyCode)
        }
        return super.onKeyDown(keyCode, event)
    }

    private fun isConfirmKey(k: Int) = k == KeyEvent.KEYCODE_DPAD_CENTER || k == KeyEvent.KEYCODE_ENTER || k == KeyEvent.KEYCODE_BUTTON_A
    private fun isBackKey(k: Int) = k == KeyEvent.KEYCODE_BACK || k == KeyEvent.KEYCODE_BUTTON_B || k == KeyEvent.KEYCODE_ESCAPE

    private fun enterAfterBoot() {
        if (!cfg.firstBootDone) {
            recoveryFirstBoot = true
            recoverySel = 0
            recoveryFeedback = ""
            screen = UiScreen.RECOVERY
        } else {
            screen = UiScreen.XMB
            connectAndSync()
        }
    }

    private fun handleRecoveryKey(k: Int): Boolean {
        when (k) {
            KeyEvent.KEYCODE_DPAD_UP -> { recoverySel = (recoverySel + 5) % 6; sound.play(XmbSnd.CURSOR); return true }
            KeyEvent.KEYCODE_DPAD_DOWN -> { recoverySel = (recoverySel + 1) % 6; sound.play(XmbSnd.CURSOR); return true }
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT -> if (recoverySel == 3) {
                cfg.language = I18n.nextLang()
                I18n.setLang(cfg.language)
                sound.play(XmbSnd.CURSOR)
                populateStaticMenus()
                return true
            }
            else -> if (isConfirmKey(k)) {
                sound.play(XmbSnd.DECIDE)
                when (recoverySel) {
                    0 -> onRequestInput("Jellyfin Server URL", cfg.serverUrl, false) { v -> cfg.serverUrl = v.trim(); cfg.accessToken = ""; cfg.userId = "" }
                    1 -> onRequestInput("Username", cfg.username, false) { v -> cfg.username = v.trim(); cfg.accessToken = ""; cfg.userId = "" }
                    2 -> onRequestInput("Password", cfg.password, true) { v -> cfg.password = v; cfg.accessToken = ""; cfg.userId = "" }
                    3 -> { cfg.language = I18n.nextLang(); I18n.setLang(cfg.language); populateStaticMenus() }
                    4 -> {
                        recoveryFeedback = I18n.t("Connecting to Jellyfin...", "Connexion à Jellyfin...", "Conectando a Jellyfin...", "A ligar a Jellyfin...", "Verbinde mit Jellyfin...", "Connessione a Jellyfin...", "Verbinden met Jellyfin...")
                        recoveryErr = false
                        bgExec.execute {
                            val ok = JellyfinClient.ping(cfg, status) && (cfg.username.isEmpty() || JellyfinClient.authenticate(cfg, status))
                            post {
                                if (ok) {
                                    cfg.firstBootDone = true
                                    cfg.save(context.filesDir)
                                    sound.play(XmbSnd.SYSTEM_OK)
                                    screen = UiScreen.XMB
                                    connectAndSync()
                                } else {
                                    sound.play(XmbSnd.SYSTEM_NG)
                                    recoveryErr = true
                                    recoveryFeedback = status.lastError
                                }
                            }
                        }
                    }
                    5 -> {
                        cfg.firstBootDone = true
                        cfg.save(context.filesDir)
                        screen = UiScreen.XMB
                        connectAndSync()
                    }
                }
                return true
            } else if (isBackKey(k) && !recoveryFirstBoot) {
                sound.play(XmbSnd.CANCEL)
                screen = UiScreen.XMB
                return true
            }
        }
        return false
    }

    private fun handleXmbKey(k: Int): Boolean {
        val list = items[activeCat]
        when (k) {
            KeyEvent.KEYCODE_DPAD_LEFT -> if (activeCat > 0) {
                activeCat--; itemScrollY = selItem[activeCat].toFloat(); sound.play(XmbSnd.CURSOR); refreshPoster(); return true
            }
            KeyEvent.KEYCODE_DPAD_RIGHT -> if (activeCat < 5) {
                activeCat++; itemScrollY = selItem[activeCat].toFloat(); sound.play(XmbSnd.CURSOR); refreshPoster(); return true
            }
            KeyEvent.KEYCODE_DPAD_UP -> if (list.isNotEmpty() && selItem[activeCat] > 0) {
                selItem[activeCat]--; sound.play(XmbSnd.CURSOR); refreshPoster(); return true
            }
            KeyEvent.KEYCODE_DPAD_DOWN -> if (list.isNotEmpty() && selItem[activeCat] < list.lastIndex) {
                selItem[activeCat]++; sound.play(XmbSnd.CURSOR); refreshPoster(); return true
            }
            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_MENU -> {
                sound.play(XmbSnd.OPTION); connectAndSync(); return true
            }
            else -> if (isBackKey(k) && navStack[activeCat].isNotEmpty()) {
                val (prevList, prevSel) = navStack[activeCat].removeLast()
                items[activeCat].clear(); items[activeCat].addAll(prevList)
                selItem[activeCat] = prevSel; itemScrollY = prevSel.toFloat()
                sound.play(XmbSnd.CANCEL); refreshPoster()
                return true
            } else if (isConfirmKey(k)) {
                handleXmbSelect()
                return true
            }
        }
        return false
    }

    private fun handleXmbSelect() {
        val idx = selItem[activeCat]
        if (activeCat == 0) {
            when (idx) {
                0 -> { sound.play(XmbSnd.CATEGORY_DECIDE); connectAndSync() }
                1 -> { sound.play(XmbSnd.CATEGORY_DECIDE); recoveryFirstBoot = false; recoverySel = 0; recoveryFeedback = ""; screen = UiScreen.RECOVERY }
                3 -> { sound.play(XmbSnd.DECIDE); onQuit() }
            }
            return
        }
        if (activeCat == 5) {
            sound.play(XmbSnd.DECIDE)
            when (idx) {
                0 -> { cfg.language = I18n.nextLang(); I18n.setLang(cfg.language) }
                1 -> cfg.themeMode = (cfg.themeMode + 1) % 15
                2 -> { cfg.enableXmbSounds = !cfg.enableXmbSounds; sound.enabled = cfg.enableXmbSounds }
                3 -> cfg.preferDirectPlay = !cfg.preferDirectPlay
                4 -> {
                    val mbps = cfg.maxVideoBitrate / 1_000_000
                    cfg.maxVideoBitrate = (if (mbps >= 20) 4 else mbps + 4) * 1_000_000
                }
            }
            cfg.save(context.filesDir)
            populateStaticMenus()
            return
        }
        val list = items[activeCat]
        if (list.isEmpty()) { sound.play(XmbSnd.ERROR); return }
        val it = list[idx]
        when (it.type) {
            JfItemType.MOVIE, JfItemType.EPISODE -> {
                sound.play(XmbSnd.DECIDE)
                gbTitle = it.name
                gbTarget = null
                phaseTime = 0f
                screen = UiScreen.GAMEBOOT
                sound.playAssetOnce("sounds/gameboot.wav")
                bgExec.execute {
                    gbTarget = JellyfinClient.resolvePlayback(cfg, it)
                }
            }
            JfItemType.AUDIO -> {
                sound.play(XmbSnd.DECIDE)
                startMusicPlayer(it)
            }
            else -> {
                sound.play(XmbSnd.CATEGORY_DECIDE)
                val targetCat = activeCat
                val prevSnapshot = ArrayList(items[targetCat])
                val prevSel = selItem[targetCat]
                bgExec.execute {
                    val sub = JellyfinClient.getItems(cfg, it.id)
                    post {
                        if (sub.isNotEmpty()) {
                            navStack[targetCat].addLast(prevSnapshot to prevSel)
                            items[targetCat].clear(); items[targetCat].addAll(sub)
                            selItem[targetCat] = 0; itemScrollY = 0f
                            refreshPoster()
                        } else {
                            showToast(I18n.noItems())
                        }
                    }
                }
            }
        }
    }

    private fun finishGameboot() {
        screen = UiScreen.XMB
        val tgt = gbTarget
        if (tgt != null) onLaunchVideo(gbTitle, tgt)
    }

    private fun startMusicPlayer(it: JfItem) {
        musicTitle = it.name
        musicSub = it.subtitle
        musicTime = 0f
        musicPaused = false
        screen = UiScreen.MUSIC
        stopMusicPlayback()
        if (it.id != "__PS3_VIS_DEMO__") {
            val url = JellyfinClient.buildAudioUrl(cfg, it)
            try {
                musicPlayer = MediaPlayer().apply {
                    setDataSource(url)
                    setOnPreparedListener { mp -> mp.start() }
                    prepareAsync()
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun stopMusicPlayback() {
        musicPlayer?.let {
            try { it.stop() } catch (_: Exception) {}
            try { it.release() } catch (_: Exception) {}
        }
        musicPlayer = null
    }

    private fun handleMusicKey(k: Int): Boolean {
        when {
            isBackKey(k) -> { stopMusicPlayback(); sound.play(XmbSnd.CANCEL); screen = UiScreen.XMB; return true }
            k == KeyEvent.KEYCODE_DPAD_RIGHT || k == KeyEvent.KEYCODE_BUTTON_X -> { musicVis = (musicVis + 1) % 3; sound.play(XmbSnd.CURSOR); return true }
            k == KeyEvent.KEYCODE_DPAD_LEFT -> { musicVis = (musicVis + 2) % 3; sound.play(XmbSnd.CURSOR); return true }
            isConfirmKey(k) -> {
                musicPaused = !musicPaused
                musicPlayer?.let { if (musicPaused) it.pause() else it.start() }
                return true
            }
        }
        return false
    }

    override fun onDraw(canvas: Canvas) {
        val now = System.nanoTime()
        val dt = ((now - lastFrameNs) / 1e9f).coerceIn(0.001f, 0.05f)
        lastFrameNs = now
        phaseTime += dt
        waveTime += dt
        if (toastTimer > 0f) toastTimer -= dt

        val tgt = resolveTargetPal()
        val lk = (dt * 4f).coerceAtMost(1f)
        curPal = Pal(
            curPal.tr + (tgt.tr - curPal.tr) * lk, curPal.tg + (tgt.tg - curPal.tg) * lk, curPal.tb + (tgt.tb - curPal.tb) * lk,
            curPal.br + (tgt.br - curPal.br) * lk, curPal.bg + (tgt.bg - curPal.bg) * lk, curPal.bb + (tgt.bb - curPal.bb) * lk,
            curPal.wr + (tgt.wr - curPal.wr) * lk, curPal.wg + (tgt.wg - curPal.wg) * lk, curPal.wb + (tgt.wb - curPal.wb) * lk
        )

        canvas.save()
        canvas.scale(width / vw, height / vh)

        when (screen) {
            UiScreen.COLDBOOT -> drawColdboot(canvas, dt)
            UiScreen.WARNING -> drawWarning(canvas, dt)
            UiScreen.RECOVERY -> drawRecovery(canvas)
            UiScreen.XMB -> drawXmb(canvas, dt)
            UiScreen.GAMEBOOT -> drawGameboot(canvas, dt)
            UiScreen.MUSIC -> drawMusic(canvas, dt)
        }

        canvas.restore()
        postInvalidateOnAnimation()
    }

    private fun drawPs3Bg(c: Canvas, dt: Float, bright: Float) {
        paint.shader = LinearGradient(
            0f, 0f, 0f, vh,
            Color.rgb((curPal.tr * bright).toInt(), (curPal.tg * bright).toInt(), (curPal.tb * bright).toInt()),
            Color.rgb((curPal.br * bright).toInt(), (curPal.bg * bright).toInt(), (curPal.bb * bright).toInt()),
            Shader.TileMode.CLAMP
        )
        c.drawRect(0f, 0f, vw, vh, paint)
        paint.shader = null

        val wr = curPal.wr.toInt()
        val wg = curPal.wg.toInt()
        val wb = curPal.wb.toInt()

        for (layer in 0 until 3) {
            val amp = 56f + layer * 26f
            val freq = 0.0019f + layer * 0.0005f
            val spd = 0.60f + layer * 0.20f
            val baseY = 510f + layer * 54f
            val bandH = 115f + layer * 32f
            val alpha = ((42 - layer * 9) * bright).toInt().coerceIn(0, 255)

            wavePath.reset()
            val segs = 64
            val step = vw / segs
            for (i in 0..segs) {
                val x = i * step
                val y = baseY + sin(x * freq + waveTime * spd + layer * 1.1f) * amp + cos(x * 0.0011f - waveTime * 0.36f) * 28f
                if (i == 0) wavePath.moveTo(x, y) else wavePath.lineTo(x, y)
            }
            for (i in segs downTo 0) {
                val x = i * step
                val y = baseY + sin(x * freq + waveTime * spd + layer * 1.1f) * amp + cos(x * 0.0011f - waveTime * 0.36f) * 28f
                wavePath.lineTo(x, y + bandH + sin(x * 0.0012f + waveTime * 0.4f) * 24f)
            }
            wavePath.close()
            paint.shader = LinearGradient(
                0f, baseY - amp, 0f, baseY + amp + bandH,
                intArrayOf(Color.argb(0, wr, wg, wb), Color.argb(alpha, wr, wg, wb), Color.argb(0, wr, wg, wb)),
                floatArrayOf(0f, 0.28f, 1f),
                Shader.TileMode.CLAMP
            )
            c.drawPath(wavePath, paint)
            paint.shader = null
        }

        val sp = sparkBmp
        for (p in particles) {
            p.x += p.vx * dt
            p.y += (p.vy + sin(waveTime * 0.9f + p.phase) * 10f) * dt
            if (p.x > vw + 50f || p.y < -50f) {
                val np = spawnParticle(false)
                p.x = np.x; p.y = np.y; p.vx = np.vx; p.vy = np.vy; p.sz = np.sz; p.alpha = np.alpha
            }
            val tw = 0.52f + 0.48f * sin(waveTime * p.speed + p.phase)
            val a = (p.alpha * tw * bright * 255f).toInt().coerceIn(0, 255)
            if (a < 4) continue
            if (sp != null) {
                paint.alpha = a
                val r = p.sz * 0.5f
                c.drawBitmap(sp, null, RectF(p.x - r, p.y - r, p.x + r, p.y + r), paint)
            }
        }
        paint.alpha = 255
    }

    private fun drawBrandLogo(c: Canvas, x: Float, y: Float, iconSz: Float, txtSz: Float, alpha: Float) {
        val a = (alpha.coerceIn(0f, 1f) * 220f).toInt()
        if (a <= 2) return
        var tx = x
        icons["jellyfin_logo"]?.let {
            paint.alpha = a
            c.drawBitmap(it, null, RectF(x, y, x + iconSz, y + iconSz), paint)
            paint.alpha = 255
            tx = x + iconSz * 1.24f
        }
        txtPaint.typeface = fontRegular
        txtPaint.textSize = txtSz
        txtPaint.color = Color.argb(a, 245, 250, 255)
        c.drawText("JellyXMB", tx, y + iconSz * 0.78f, txtPaint)
    }

    private fun drawColdboot(c: Canvas, dt: Float) {
        val dur = 4.6f
        if (phaseTime >= dur) { screen = UiScreen.WARNING; phaseTime = 0f; return }
        val bgFade = (phaseTime / 1.1f).coerceIn(0f, 1f)
        val lIn = ((phaseTime - 0.6f) / 1.1f).coerceIn(0f, 1f)
        val lOut = ((dur - phaseTime) / 0.85f).coerceIn(0f, 1f)
        drawPs3Bg(c, dt, bgFade)
        drawBrandLogo(c, vw * 0.5f - 260f, vh * 0.5f - 58f + (1f - lIn) * 14f, 112f, 92f, lIn * lOut)
    }

    private fun drawWarning(c: Canvas, dt: Float) {
        val dur = 5.0f
        if (phaseTime >= dur) { enterAfterBoot(); return }
        val a = (phaseTime / 0.65f).coerceIn(0f, 1f) * ((dur - phaseTime) / 0.65f).coerceIn(0f, 1f)
        drawPs3Bg(c, dt, 0.42f)
        paint.color = Color.argb(175, 0, 4, 12)
        c.drawRect(0f, 0f, vw, vh, paint)

        val la = (a * 95f).toInt()
        paint.color = Color.argb(la, 220, 232, 255)
        c.drawRect(280f, 345f, vw - 280f, 347f, paint)
        c.drawRect(280f, 730f, vw - 280f, 732f, paint)
        drawBrandLogo(c, vw * 0.5f - 140f, 230f, 56f, 48f, a * 0.88f)

        drawWrappedText(c, fontRegular, 300f, 445f, vw - 600f, 64f, 40f, Color.argb((a * 240f).toInt(), 240, 244, 252), "${I18n.warnLine1()} ${I18n.warnLine2()}", true)

        if (phaseTime > 0.8f) {
            val pulse = 0.55f + 0.45f * sin(phaseTime * 3.5f)
            txtPaint.typeface = fontLight
            txtPaint.textSize = 32f
            txtPaint.color = Color.argb((a * pulse * 215f).toInt(), 205, 220, 245)
            val h = I18n.pressContinue()
            c.drawText(h, (vw - txtPaint.measureText(h)) * 0.5f, 860f, txtPaint)
        }
    }

    private fun drawRecovery(c: Canvas) {
        paint.color = Color.rgb(6, 7, 10)
        c.drawRect(0f, 0f, vw, vh, paint)
        paint.color = Color.argb(180, 140, 148, 162)
        c.drawRect(110f, 152f, vw - 110f, 154f, paint)
        c.drawRect(110f, vh - 120f, vw - 110f, vh - 118f, paint)

        txtPaint.typeface = fontBold
        txtPaint.textSize = 44f
        txtPaint.color = Color.rgb(240, 244, 252)
        c.drawText(I18n.recoveryTitle(), 110f, 122f, txtPaint)

        txtPaint.typeface = fontRegular
        txtPaint.textSize = 30f
        txtPaint.color = Color.rgb(168, 178, 195)
        c.drawText(I18n.recoverySub(), 110f, 210f, txtPaint)

        val rows = arrayOf(
            "1.  ${I18n.t("Jellyfin Server URL", "URL du serveur Jellyfin", "URL del servidor Jellyfin", "URL do servidor Jellyfin", "Jellyfin-Server-URL", "URL server Jellyfin", "Jellyfin-server-URL")}:   ${cfg.serverUrl}",
            "2.  ${I18n.t("Username", "Nom d'utilisateur", "Usuario", "Utilizador", "Benutzername", "Nome utente", "Gebruikersnaam")}:   ${cfg.username.ifEmpty { I18n.none() }}",
            "3.  ${I18n.t("Password", "Mot de passe", "Contraseña", "Palavra-passe", "Passwort", "Password", "Wachtwoord")}:   ${if (cfg.password.isEmpty()) I18n.none() else "••••••••"}",
            "4.  ${I18n.t("Language", "Langue", "Idioma", "Idioma", "Sprache", "Lingua", "Taal")}:   < ${I18n.langDisplayName()} >",
            "5.  ${I18n.t("Test Connection & Save", "Tester la connexion et enregistrer", "Probar conexión y guardar", "Testar ligação e guardar", "Verbindung testen & speichern", "Testa connessione e salva", "Verbinding testen & opslaan")}",
            "6.  ${I18n.t("Continue to JellyXMB XMB", "Continuer vers le XMB JellyXMB", "Continuar a JellyXMB XMB", "Continuar para o JellyXMB XMB", "Weiter zu JellyXMB XMB", "Continua a JellyXMB XMB", "Doorgaan naar JellyXMB XMB")}"
        )
        for (i in rows.indices) {
            val y = 320f + i * 92f
            val sel = (i == recoverySel)
            if (sel) {
                paint.color = Color.argb(38, 255, 255, 255)
                c.drawRect(110f, y - 50f, vw - 110f, y + 26f, paint)
            }
            txtPaint.typeface = if (sel) fontBold else fontRegular
            txtPaint.textSize = if (sel) 36f else 32f
            txtPaint.color = if (sel) Color.WHITE else Color.rgb(185, 194, 210)
            c.drawText(rows[i], 145f, y, txtPaint)
        }

        if (recoveryFeedback.isNotEmpty()) {
            txtPaint.typeface = fontRegular
            txtPaint.textSize = 30f
            txtPaint.color = if (recoveryErr) Color.rgb(255, 130, 130) else Color.rgb(135, 235, 165)
            c.drawText(recoveryFeedback, 110f, vh - 160f, txtPaint)
        }
    }

    private fun drawXmb(c: Canvas, dt: Float) {
        val catErr = activeCat - catScrollX
        catScrollX = if (abs(catErr) < 0.001f) activeCat.toFloat() else catScrollX + catErr * (dt * 12f).coerceAtMost(1f)
        val tgtY = if (items[activeCat].isNotEmpty()) selItem[activeCat].toFloat() else 0f
        val itemErr = tgtY - itemScrollY
        itemScrollY = if (abs(itemErr) < 0.001f) tgtY else itemScrollY + itemErr * (dt * 13f).coerceAtMost(1f)

        drawPs3Bg(c, dt, 1f)
        drawBrandLogo(c, 52f, 26f, 56f, 44f, 0.92f)

        txtPaint.typeface = fontRegular
        txtPaint.textSize = 32f
        txtPaint.color = Color.argb(215, 185, 222, 255)
        c.drawText(if (status.connected) status.serverName else I18n.offline(), 304f, 68f, txtPaint)

        txtPaint.textSize = 36f
        txtPaint.color = Color.argb(232, 236, 244, 255)
        val nowSec = System.currentTimeMillis() / 1000L
        if (nowSec != clockSec) { clockSec = nowSec; clockStr = clockFmt.format(Date(nowSec * 1000L)) }
        c.drawText(clockStr, vw - txtPaint.measureText(clockStr) - 64f, 68f, txtPaint)

        val catLabels = arrayOf(I18n.catServer(), I18n.catResume(), I18n.catMovies(), I18n.catTvShows(), I18n.catMusic(), I18n.catSettings())
        val anchorX = 370f
        val catY = 224f
        val catStep = 264f

        for (i in 0 until 6) {
            val cx = anchorX + (i - catScrollX) * catStep
            if (cx < -160f || cx > vw + 160f) continue
            val d = abs(i - catScrollX)
            var f = if (d < 1f) 1f - d else 0f
            f = f * f * (3f - 2f * f)
            val sz = 104f + 62f * f
            val a = (135f + 120f * f).toInt()
            icons[categories[i]]?.let {
                paint.alpha = a
                tmpRect.set(cx - sz * 0.5f, catY - sz * 0.5f, cx + sz * 0.5f, catY + sz * 0.5f)
                c.drawBitmap(it, null, tmpRect, paint)
                paint.alpha = 255
            }
            if (f > 0.08f) {
                txtPaint.typeface = fontBold
                txtPaint.textSize = 36f
                txtPaint.color = Color.argb((f * 255f).toInt(), 255, 255, 255)
                val tw = txtPaint.measureText(catLabels[i])
                c.drawText(catLabels[i], cx - tw * 0.5f, catY + 114f, txtPaint)
            }
        }

        val list = items[activeCat]
        val focusY = 510f
        val rowStep = 122f

        if (list.isEmpty()) {
            txtPaint.typeface = fontRegular
            txtPaint.textSize = 38f
            txtPaint.color = Color.argb(200, 215, 232, 250)
            c.drawText(if (status.connected) I18n.noItems() else I18n.connectFirst(), anchorX - 48f, focusY, txtPaint)
        } else {
            val pulse = 0.5f + 0.5f * sin(waveTime * 2.7f)
            paint.color = Color.argb((24 + pulse * 12).toInt(), 255, 255, 255)
            c.drawRect(anchorX - 84f, focusY - 54f, anchorX + 828f, focusY + 54f, paint)
            paint.color = Color.argb((54 + pulse * 28).toInt(), 255, 255, 255)
            c.drawRect(anchorX - 84f, focusY - 54f, anchorX + 828f, focusY - 52f, paint)
            c.drawRect(anchorX - 84f, focusY + 52f, anchorX + 828f, focusY + 54f, paint)

            for (i in list.indices) {
                val y = focusY + (i - itemScrollY) * rowStep
                if (y < 352f || y > vh - 104f) continue
                val edgeA = when {
                    y < 428f -> ((y - 352f) / 76f).coerceIn(0f, 1f)
                    y > vh - 180f -> ((vh - 104f - y) / 76f).coerceIn(0f, 1f)
                    else -> 1f
                }
                val rd = abs(i - itemScrollY)
                var rf = if (rd < 1f) 1f - rd else 0f
                rf = rf * rf * (3f - 2f * rf)
                val sel = (i == selItem[activeCat])
                val it = list[i]

                val iconKey = when {
                    activeCat == 0 -> arrayOf("icon_refresh", "icon_wrench", "icon_auth", "icon_power").getOrElse(i) { "icon_folder" }
                    activeCat == 5 -> arrayOf("cat_network", "cat_settings", "icon_sound_settings", "icon_video_settings", "icon_wrench").getOrElse(i) { "icon_wrench" }
                    it.type == JfItemType.MOVIE || it.type == JfItemType.EPISODE -> "cat_movies"
                    it.type == JfItemType.AUDIO || it.type == JfItemType.ALBUM -> "cat_music"
                    else -> "icon_folder"
                }
                icons[iconKey]?.let { ico ->
                    val isz = 64f + 22f * rf
                    paint.alpha = ((145f + 110f * rf) * edgeA).toInt()
                    tmpRect.set(anchorX - 32f - isz * 0.5f, y - isz * 0.5f, anchorX - 32f + isz * 0.5f, y + isz * 0.5f)
                    c.drawBitmap(ico, null, tmpRect, paint)
                    paint.alpha = 255
                }

                txtPaint.typeface = if (sel) fontBold else fontRegular
                txtPaint.textSize = if (sel) 40f else 34f
                txtPaint.color = Color.argb(((172f + 83f * rf) * edgeA).toInt(), 255, 255, 255)
                c.drawText(it.name, anchorX + 44f, y - 4f, txtPaint)

                if (rf > 0.15f && it.subtitle.isNotEmpty()) {
                    txtPaint.typeface = fontRegular
                    txtPaint.textSize = 28f
                    txtPaint.color = Color.argb((215f * rf * edgeA).toInt(), 195, 224, 255)
                    c.drawText(it.subtitle, anchorX + 44f, y + 36f, txtPaint)
                }
            }

            val cur = list[selItem[activeCat].coerceIn(0, list.lastIndex)]
            paint.color = Color.argb(132, 4, 14, 28)
            c.drawRect(1276f, 336f, 1864f, 966f, paint)
            paint.color = Color.argb(30, 255, 255, 255)
            c.drawRect(1276f, 336f, 1864f, 338f, paint)
            c.drawRect(1276f, 964f, 1864f, 966f, paint)

            val poster = cachedPoster
            if (poster != null) {
                val sc = min(368f / poster.width, 380f / poster.height)
                val dw = poster.width * sc
                val dh = poster.height * sc
                val px = 1276f + (588f - dw) * 0.5f
                val py = 360f + (380f - dh) * 0.5f
                c.drawBitmap(poster, null, RectF(px, py, px + dw, py + dh), paint)
            } else {
                val fk = when (activeCat) {
                    0 -> "jellyfin_logo"
                    5 -> "cat_settings"
                    4 -> "cat_music"
                    3 -> "cat_tvshows"
                    else -> "cat_movies"
                }
                icons[fk]?.let { ico ->
                    paint.alpha = 210
                    c.drawBitmap(ico, null, RectF(1570f - 92f, 444f, 1570f + 92f, 628f), paint)
                    paint.alpha = 255
                }
            }

            if (cur.overview.isNotEmpty()) {
                drawWrappedText(c, fontRegular, 1312f, 772f, 516f, 42f, 28f, Color.argb(232, 232, 240, 252), cur.overview, false)
            }
        }

        paint.color = Color.argb(140, 0, 0, 0)
        c.drawRect(0f, vh - 84f, vw, vh, paint)
        paint.color = Color.argb(26, 255, 255, 255)
        c.drawRect(0f, vh - 84f, vw, vh - 82f, paint)
        icons["btn_cross"]?.let { c.drawBitmap(it, null, RectF(56f, vh - 62f, 96f, vh - 22f), paint) }
        txtPaint.typeface = fontRegular
        txtPaint.textSize = 32f
        txtPaint.color = Color.argb(240, 242, 246, 255)
        c.drawText(I18n.hintSelect(), 110f, vh - 30f, txtPaint)
        icons["btn_triangle"]?.let { c.drawBitmap(it, null, RectF(360f, vh - 62f, 400f, vh - 22f), paint) }
        c.drawText(I18n.hintRefresh(), 414f, vh - 30f, txtPaint)

        if (toastTimer > 0f && toastMsg.isNotEmpty()) {
            paint.color = Color.argb(225, 10, 28, 64)
            c.drawRect(vw - 820f, vh - 172f, vw - 48f, vh - 102f, paint)
            txtPaint.textSize = 30f
            txtPaint.color = Color.WHITE
            c.drawText(toastMsg, vw - 792f, vh - 126f, txtPaint)
        }
    }

    private fun drawGameboot(c: Canvas, dt: Float) {
        if (phaseTime >= 2.22f) { finishGameboot(); return }
        if (phaseTime < 0.50f) {
            val u = phaseTime / 0.50f
            val inv = 1f - u
            drawPs3Bg(c, dt * 3f, inv * inv)
            paint.color = Color.argb((u * u * 255f).toInt(), 0, 0, 0)
            c.drawRect(0f, 0f, vw, vh, paint)
            val flash = sin(u * PI.toFloat())
            val sw = vw * (0.25f + u * 0.95f)
            val sx = (vw - sw) * 0.5f
            paint.color = Color.argb((flash * 145f).toInt(), 240, 248, 255)
            c.drawRect(sx, vh * 0.5f - 2f, sx + sw, vh * 0.5f + 2f, paint)
            paint.color = Color.argb((flash * flash * 46f).toInt(), 225, 238, 255)
            c.drawRect(0f, 0f, vw, vh, paint)
        } else {
            paint.color = Color.BLACK
            c.drawRect(0f, 0f, vw, vh, paint)
            var scale = 1f
            var alpha = 0f
            var ta = 0f
            when {
                phaseTime < 1.363f -> {
                    val u = (phaseTime - 0.50f) / 0.863f
                    val inv = 1f - u
                    val ease = 1f - inv * inv * inv
                    scale = 0.938f + 0.062f * ease
                    alpha = ease
                    ta = ((phaseTime - 0.65f) / 0.60f).coerceIn(0f, 1f)
                }
                phaseTime < 1.720f -> { scale = 1f; alpha = 1f; ta = 1f }
                phaseTime < 1.894f -> {
                    val u = (phaseTime - 1.720f) / 0.174f
                    val ease = u * u
                    scale = 1f + 0.284f * ease
                    alpha = 1f - ease
                    ta = 1f - ease
                }
            }
            if (alpha > 0.004f) {
                val cx = vw * 0.5f
                val cy = vh * 0.5f - 36f
                gamebootLogo?.let { lg ->
                    val dw = 920f * scale
                    val dh = (920f * lg.height / lg.width) * scale
                    paint.alpha = (alpha * 255f).toInt()
                    tmpRect.set(cx - dw * 0.5f, cy - dh * 0.5f, cx + dw * 0.5f, cy + dh * 0.5f)
                    c.drawBitmap(lg, null, tmpRect, paint)
                    paint.alpha = 255
                }
                if (ta > 0.01f) {
                    val lw = 480f * scale
                    paint.color = Color.argb((ta * 80f).toInt(), 215, 230, 255)
                    c.drawRect(cx - lw * 0.5f, cy + 110f, cx + lw * 0.5f, cy + 112f, paint)
                    txtPaint.typeface = fontLight
                    txtPaint.textSize = 36f
                    txtPaint.color = Color.argb((ta * 200f).toInt(), 226, 234, 246)
                    c.drawText(gbTitle, cx - txtPaint.measureText(gbTitle) * 0.5f, cy + 166f, txtPaint)
                    val m = if (gbTarget?.directPlay == true) "1080p  |  Direct Play" else "1080p  |  Transcode"
                    txtPaint.textSize = 26f
                    txtPaint.color = Color.argb((ta * 130f).toInt(), 165, 185, 215)
                    c.drawText(m, cx - txtPaint.measureText(m) * 0.5f, cy + 210f, txtPaint)
                }
            }
        }
    }

    private fun drawMusic(c: Canvas, dt: Float) {
        if (!musicPaused) musicTime += dt
        when (musicVis) {
            0 -> {
                paint.shader = LinearGradient(0f, 0f, 0f, vh, Color.rgb(2, 5, 14), Color.rgb(8, 16, 36), Shader.TileMode.CLAMP)
                c.drawRect(0f, 0f, vw, vh, paint)
                paint.shader = null
                val r = 352f + 10f * sin(musicTime * 2.0f)
                val cx = vw * 0.5f
                val cy = vh * 0.46f
                sunDiskBmp?.let { sd ->
                    paint.alpha = 85
                    tmpRect.set(cx - r * 1.26f, cy - r * 1.26f, cx + r * 1.26f, cy + r * 1.26f)
                    c.drawBitmap(sd, null, tmpRect, paint)
                    paint.alpha = 170
                    tmpRect.set(210f, 90f, 470f, 350f)
                    c.drawBitmap(sd, null, tmpRect, paint)
                    paint.alpha = 255
                }
                gaiaBmp?.let { g ->
                    c.save()
                    val clip = Path().apply { addCircle(cx, cy, r, Path.Direction.CW) }
                    c.clipPath(clip)
                    val ew = r * 4f
                    val off = (musicTime * 48f) % ew
                    for (k in -1..1) {
                        tmpRect.set(cx - r - off + k * ew, cy - r, cx - r - off + (k + 1) * ew, cy + r)
                        c.drawBitmap(g, null, tmpRect, paint)
                    }
                    cloudBmp?.let { cl ->
                        paint.alpha = 200
                        val coff = (musicTime * 68f) % ew
                        for (k in -1..1) {
                            tmpRect.set(cx - r - coff + k * ew, cy - r, cx - r - coff + (k + 1) * ew, cy + r)
                            c.drawBitmap(cl, null, tmpRect, paint)
                        }
                        paint.alpha = 255
                    }
                    paint.shader = RadialGradient(cx - r * 0.35f, cy - r * 0.28f, r * 1.45f, Color.argb(0, 0, 0, 0), Color.argb(215, 0, 4, 16), Shader.TileMode.CLAMP)
                    c.drawCircle(cx, cy, r, paint)
                    paint.shader = null
                    c.restore()
                }
            }
            1 -> {
                paint.shader = LinearGradient(0f, 0f, 0f, vh, Color.rgb(18, 8, 28), Color.rgb(148, 56, 36), Shader.TileMode.CLAMP)
                c.drawRect(0f, 0f, vw, vh, paint)
                paint.shader = null
                canyonNmBmp?.let { nm ->
                    paint.alpha = 65
                    val tw = 480f
                    val oy = (musicTime * 150f) % tw
                    for (row in -1..2) {
                        for (col in 0..4) {
                            tmpRect.set(col * tw, 410f + row * tw + oy, (col + 1) * tw, 410f + (row + 1) * tw + oy)
                            c.drawBitmap(nm, null, tmpRect, paint)
                        }
                    }
                    paint.alpha = 255
                }
                for (l in 0 until 5) {
                    val base = 510f + l * 92f
                    val col = Color.rgb(42 + l * 22, 18 + l * 10, 26 + l * 6)
                    wavePath.reset()
                    wavePath.moveTo(0f, vh)
                    for (x in 0..96) {
                        val px = x * 20f
                        val py = base - abs(sin(px * 0.0025f + musicTime * (0.4f + l * 0.15f) + l)) * (95f + l * 18f)
                        wavePath.lineTo(px, py)
                    }
                    wavePath.lineTo(vw, vh); wavePath.close()
                    paint.color = col
                    c.drawPath(wavePath, paint)
                }
            }
            else -> {
                drawPs3Bg(c, dt * 1.8f, 1f)
                linesIridBmp?.let { ir ->
                    paint.alpha = 46
                    tmpRect.set(0f, 0f, vw, vh)
                    c.drawBitmap(ir, null, tmpRect, paint)
                    paint.alpha = 255
                }
            }
        }

        paint.color = Color.argb(150, 0, 0, 0)
        c.drawRect(0f, vh - 150f, vw, vh, paint)
        txtPaint.typeface = fontBold
        txtPaint.textSize = 40f
        txtPaint.color = Color.WHITE
        c.drawText(musicTitle, 64f, vh - 86f, txtPaint)
        val visNames = arrayOf("Gaia HD (earth.qrc)", "Canyon (canyon.qrc)", "XMB Ribbons (lines.qrc)")
        txtPaint.typeface = fontRegular
        txtPaint.textSize = 28f
        txtPaint.color = Color.rgb(185, 215, 255)
        c.drawText("$musicSub   |   Visualizer: ${visNames[musicVis]}  (Left/Right)", 64f, vh - 38f, txtPaint)
    }

    private fun drawWrappedText(c: Canvas, tf: Typeface, x: Float, y: Float, maxW: Float, lineH: Float, sz: Float, col: Int, text: String, centered: Boolean) {
        txtPaint.typeface = tf
        txtPaint.textSize = sz
        txtPaint.color = col
        val words = text.split(" ")
        val sb = StringBuilder()
        var line = 0
        for (w in words) {
            val test = if (sb.isEmpty()) w else "$sb $w"
            if (txtPaint.measureText(test) > maxW && sb.isNotEmpty()) {
                val s = sb.toString()
                val dx = if (centered) x + (maxW - txtPaint.measureText(s)) * 0.5f else x
                c.drawText(s, dx, y + line * lineH, txtPaint)
                line++
                if (line >= 4) return
                sb.setLength(0)
                sb.append(w)
            } else {
                sb.setLength(0)
                sb.append(test)
            }
        }
        if (sb.isNotEmpty() && line < 4) {
            val s = sb.toString()
            val dx = if (centered) x + (maxW - txtPaint.measureText(s)) * 0.5f else x
            c.drawText(s, dx, y + line * lineH, txtPaint)
        }
    }

    fun shutdown() {
        stopMusicPlayback()
        bgExec.shutdownNow()
        posterExec.shutdownNow()
    }
}
