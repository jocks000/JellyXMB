package com.jellyxmb.tv

object I18n {
    val languages = listOf(
        "en" to "English",
        "fr" to "Français",
        "es" to "Español",
        "pt" to "Português",
        "de" to "Deutsch",
        "it" to "Italiano",
        "nl" to "Nederlands"
    )

    private var lang = "en"

    fun setLang(code: String) {
        lang = if (languages.any { it.first == code }) code else "en"
    }

    fun getLang(): String = lang

    fun nextLang(): String {
        val idx = languages.indexOfFirst { it.first == lang }.coerceAtLeast(0)
        lang = languages[(idx + 1) % languages.size].first
        return lang
    }

    fun langDisplayName(): String = languages.firstOrNull { it.first == lang }?.second ?: "English"

    fun t(en: String, fr: String, es: String, pt: String, de: String, it: String, nl: String): String = when (lang) {
        "fr" -> fr
        "es" -> es
        "pt" -> pt
        "de" -> de
        "it" -> it
        "nl" -> nl
        else -> en
    }

    fun themeName(mode: Int): String = when (mode) {
        0 -> t("Auto (Monthly)", "Auto (Mensuel)", "Auto (Mensual)", "Auto (Mensal)", "Auto (Monatlich)", "Auto (Mensile)", "Auto (Maandelijks)")
        1 -> t("January - Silver", "Janvier - Argent", "Enero - Plata", "Janeiro - Prata", "Januar - Silber", "Gennaio - Argento", "Januari - Zilver")
        2 -> t("February - Gold", "Février - Or", "Febrero - Oro", "Fevereiro - Ouro", "Februar - Gold", "Febbraio - Oro", "Februari - Goud")
        3 -> t("March - Spring", "Mars - Printemps", "Marzo - Primavera", "Março - Primavera", "März - Frühling", "Marzo - Primavera", "Maart - Lente")
        4 -> t("April - Sakura", "Avril - Sakura", "Abril - Sakura", "Abril - Sakura", "April - Sakura", "Aprile - Sakura", "April - Sakura")
        5 -> t("May - Emerald", "Mai - Émeraude", "Mayo - Esmeralda", "Maio - Esmeralda", "Mai - Smaragd", "Maggio - Smeraldo", "Mei - Smaragd")
        6 -> t("June - Violet", "Juin - Violet", "Junio - Violeta", "Junho - Violeta", "Juni - Violett", "Giugno - Viola", "Juni - Violet")
        7 -> t("July - Cyan", "Juillet - Cyan", "Julio - Cian", "Julho - Ciano", "Juli - Cyan", "Luglio - Ciano", "Juli - Cyaan")
        8 -> t("August - Royal Blue", "Août - Bleu Royal", "Agosto - Azul Real", "Agosto - Azul Real", "August - Königsblau", "Agosto - Blu Reale", "Augustus - Koningsblauw")
        9 -> t("September - Indigo", "Septembre - Indigo", "Septiembre - Índigo", "Setembro - Índigo", "September - Indigo", "Settembre - Indaco", "September - Indigo")
        10 -> t("October - Amber", "Octobre - Ambre", "Octubre - Ámbar", "Outubro - Âmbar", "Oktober - Bernstein", "Ottobre - Ambra", "Oktober - Amber")
        11 -> t("November - Bronze", "Novembre - Bronze", "Noviembre - Bronce", "Novembro - Bronze", "November - Bronze", "Novembre - Bronzo", "November - Brons")
        12 -> t("December - Crimson", "Décembre - Carmin", "Diciembre - Carmesí", "Dezembro - Carmesim", "Dezember - Karmin", "Dicembre - Cremisi", "December - Karmijn")
        13 -> t("Classic PS3 Blue", "Bleu PS3 Classique", "Azul PS3 Clásico", "Azul PS3 Clássico", "Klassisches PS3-Blau", "Blu PS3 Classico", "Klassiek PS3-Blauw")
        else -> t("Graphite", "Graphite", "Grafito", "Grafite", "Graphit", "Grafite", "Grafiet")
    }

    fun catServer() = t("Server", "Serveur", "Servidor", "Servidor", "Server", "Server", "Server")
    fun catResume() = t("Resume", "Reprendre", "Reanudar", "Retomar", "Fortsetzen", "Riprendi", "Hervatten")
    fun catMovies() = t("Movies", "Films", "Películas", "Filmes", "Filme", "Film", "Films")
    fun catTvShows() = t("TV Shows", "Séries", "Series", "Séries", "Serien", "Serie TV", "Series")
    fun catMusic() = t("Music", "Musique", "Música", "Música", "Musik", "Musica", "Muziek")
    fun catSettings() = t("Settings", "Paramètres", "Ajustes", "Definições", "Einstellungen", "Impostazioni", "Instellingen")
    fun offline() = t("Offline", "Hors ligne", "Sin conexión", "Offline", "Offline", "Offline", "Offline")
    fun hintSelect() = t("Select", "Sélectionner", "Seleccionar", "Selecionar", "Auswählen", "Seleziona", "Selecteren")
    fun hintRefresh() = t("Refresh", "Actualiser", "Actualizar", "Atualizar", "Aktualisieren", "Aggiorna", "Vernieuwen")
    fun pressContinue() = t("Press OK / Enter to continue", "Appuyez sur OK / Entrée pour continuer", "Pulsa OK para continuar", "Prima OK para continuar", "OK drücken zum Fortfahren", "Premi OK per continuare", "Druk op OK om door te gaan")
    fun recoveryTitle() = t("JellyXMB Safe Mode  -  Jellyfin Server Setup", "Mode sans échec JellyXMB  -  Configuration Jellyfin", "Modo seguro JellyXMB  -  Servidor Jellyfin", "Modo de segurança JellyXMB  -  Servidor Jellyfin", "JellyXMB Sicherheitsmodus  -  Jellyfin-Einrichtung", "Modalità provvisoria JellyXMB  -  Server Jellyfin", "JellyXMB Veilige modus  -  Jellyfin-instelling")
    fun recoverySub() = t("Configure your Jellyfin instance using the Android TV keyboard.", "Configurez votre serveur Jellyfin avec le clavier Android TV.", "Configura tu servidor Jellyfin con el teclado de Android TV.", "Configura o teu servidor Jellyfin com o teclado Android TV.", "Richte deinen Jellyfin-Server mit der Android TV-Tastatur ein.", "Configura il server Jellyfin con la tastiera Android TV.", "Stel je Jellyfin-server in met het Android TV-toetsenbord.")
    fun srvConnect() = t("Connect / Refresh Jellyfin", "Connexion / Actualiser Jellyfin", "Conectar / Actualizar Jellyfin", "Ligar / Atualizar Jellyfin", "Jellyfin verbinden / aktualisieren", "Connetti / Aggiorna Jellyfin", "Jellyfin verbinden / vernieuwen")
    fun srvRecovery() = t("Configure Server (Safe Mode)", "Configurer le serveur (Mode Recovery)", "Configurar servidor (Modo seguro)", "Configurar servidor (Modo de segurança)", "Server einrichten (Abgesicherter Modus)", "Configura server (Modalità provvisoria)", "Server instellen (Veilige modus)")
    fun srvQuit() = t("Quit JellyXMB", "Quitter JellyXMB", "Salir de JellyXMB", "Sair do JellyXMB", "JellyXMB beenden", "Esci da JellyXMB", "JellyXMB afsluiten")
    fun noItems() = t("No items in this library.", "Aucun élément dans cette bibliothèque.", "No hay elementos en esta biblioteca.", "Sem itens nesta biblioteca.", "Keine Einträge in dieser Bibliothek.", "Nessun elemento in questa libreria.", "Geen items in deze bibliotheek.")
    fun connectFirst() = t("Connect to your Jellyfin server first.", "Connectez-vous d'abord à votre serveur Jellyfin.", "Conéctate primero a tu servidor Jellyfin.", "Liga-te primeiro ao teu servidor Jellyfin.", "Verbinde dich zuerst mit deinem Jellyfin-Server.", "Connettiti prima al tuo server Jellyfin.", "Maak eerst verbinding met je Jellyfin-server.")
    fun demoVisTitle() = t("PS3 Visualizers (1080p Demo)", "Visualiseurs PS3 (Démo 1080p)", "Visualizadores PS3 (Demo 1080p)", "Visualizadores PS3 (Demo 1080p)", "PS3-Visualisierungen (1080p Demo)", "Visualizzatori PS3 (Demo 1080p)", "PS3-visualisaties (1080p Demo)")
    fun demoVisSub() = t("Gaia HD  |  Canyon  |  XMB Ribbons", "Gaia HD  |  Canyon  |  Rubans XMB", "Gaia HD  |  Canyon  |  Cintas XMB", "Gaia HD  |  Canyon  |  Fitas XMB", "Gaia HD  |  Canyon  |  XMB-Bänder", "Gaia HD  |  Canyon  |  Nastri XMB", "Gaia HD  |  Canyon  |  XMB-linten")
    fun warnLine1() = t("WARNING: The developer of this client does not condone piracy.", "AVERTISSEMENT : Le développeur de ce client ne cautionne pas le piratage.", "AVISO: El desarrollador de este cliente no aprueba la piratería.", "AVISO: O programador deste cliente não apoia a pirataria.", "WARNUNG: Der Entwickler dieses Clients billigt keine Piraterie.", "AVVISO: Lo sviluppatore di questo client non approva la pirateria.", "WAARSCHUWING: De ontwikkelaar van deze client keurt piraterij niet goed.")
    fun warnLine2() = t("However, you are legally warned that you are about to enjoy this app way too much.", "Vous êtes légalement prévenu que vous allez beaucoup trop aimer cette application.", "Quedas legalmente avisado de que vas a disfrutar demasiado esta aplicación.", "Está legalmente avisado de que vai gostar demasiado desta aplicação.", "Du wirst jedoch gewarnt, dass dir diese App viel zu sehr gefallen wird.", "Sei tuttavia legalmente avvisato che questa app ti piacerà fin troppo.", "Je bent echter gewaarschuwd dat je deze app veel te leuk gaat vinden.")
    fun cancel() = t("Cancel", "Annuler", "Cancelar", "Cancelar", "Abbrechen", "Annulla", "Annuleren")
    fun on() = t("On", "Activés", "Activado", "Ligado", "An", "Attivi", "Aan")
    fun off() = t("Off", "Désactivés", "Desactivado", "Desligado", "Aus", "Disattivi", "Uit")
    fun yes() = t("Yes", "Oui", "Sí", "Sim", "Ja", "Sì", "Ja")
    fun no() = t("No", "Non", "No", "Não", "Nein", "No", "Nee")
    fun none() = t("(none)", "(aucun)", "(ninguno)", "(nenhum)", "(keine)", "(nessuno)", "(geen)")
}
