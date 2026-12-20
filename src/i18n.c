#include "i18n.h"

#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <string.h>
#include <strings.h>

static JellyXMBLang g_lang = LANG_EN;

static const char *kLangCodes[LANG_COUNT] = {
    [LANG_FR] = "fr",
    [LANG_EN] = "en",
    [LANG_ES] = "es",
    [LANG_PT] = "pt",
    [LANG_DE] = "de",
    [LANG_IT] = "it",
    [LANG_NL] = "nl",
};

static const char *kLangNames[LANG_COUNT] = {
    [LANG_FR] = "Francais",
    [LANG_EN] = "English",
    [LANG_ES] = "Espanol",
    [LANG_PT] = "Portugues",
    [LANG_DE] = "Deutsch",
    [LANG_IT] = "Italiano",
    [LANG_NL] = "Nederlands",
};

static const char *kStrings[LANG_COUNT][STR_COUNT] = {
    [LANG_FR] = {
        [STR_APP_OFFLINE]         = "Hors ligne",
        [STR_PRESS_X_CONTINUE]    = "Appuyez sur X pour continuer",

        [STR_REC_TITLE_FIRST]     = "Safe Mode  -  Configuration initiale",
        [STR_REC_TITLE_EDIT]      = "Safe Mode  -  Configuration serveur",
        [STR_REC_SUBTITLE]        = "Selectionnez une option pour configurer votre serveur Jellyfin.",
        [STR_REC_OPT_SERVER]      = "1.  Adresse du serveur Jellyfin",
        [STR_REC_OPT_USER]        = "2.  Nom d'utilisateur",
        [STR_REC_OPT_PASS]        = "3.  Mot de passe",
        [STR_REC_OPT_LANG]        = "4.  Langue / Language",
        [STR_REC_OPT_CONNECT]     = "5.  Tester la connexion et demarrer le XMB",
        [STR_REC_OPT_OFFLINE]     = "6.  Continuer hors ligne",
        [STR_REC_EMPTY]           = "(vide)",
        [STR_REC_UNSET]           = "(non defini)",
        [STR_REC_CONNECTING]      = "Connexion au serveur Jellyfin en cours...",
        [STR_REC_ERR_CONNECT]     = "Echec de connexion : %.180s",
        [STR_REC_ERR_AUTH]        = "Serveur joint (%.60s), authentification refusee : %.100s",
        [STR_REC_HINT_CONFIRM]    = "Valider / Editer",
        [STR_REC_HINT_BACK]       = "Retour au XMB",
        [STR_IME_TITLE_SERVER]    = "Adresse du serveur Jellyfin (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Nom d'utilisateur Jellyfin",
        [STR_IME_TITLE_PASS]      = "Mot de passe Jellyfin",

        [STR_CAT_SERVER]          = "Serveur",
        [STR_CAT_RESUME]          = "Continuer",
        [STR_CAT_MOVIES]          = "Films",
        [STR_CAT_TVSHOWS]         = "Series",
        [STR_CAT_MUSIC]           = "Musique",
        [STR_CAT_SETTINGS]        = "Parametres",

        [STR_SRV_CONNECT]         = "Connexion / Actualiser Jellyfin",
        [STR_SRV_CONNECT_OV]      = "Teste la connexion au serveur Jellyfin et recharge vos bibliotheques.",
        [STR_SRV_RECOVERY]        = "Configurer le serveur (Mode Recovery)",
        [STR_SRV_RECOVERY_SUB]    = "URL, utilisateur, mot de passe et langue",
        [STR_SRV_RECOVERY_OV]     = "Ouvre l'ecran PS3 Safe Mode avec le clavier systeme PS Vita.",
        [STR_SRV_USER_FMT]        = "Utilisateur actif : %.120s",
        [STR_SRV_TOKEN_OK]        = "Token X-Emby-Token enregistre",
        [STR_SRV_TOKEN_NONE]      = "Non authentifie",
        [STR_SRV_CONFIG_OV]       = "Configuration enregistree dans ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "Quitter JellyXMB",
        [STR_SRV_QUIT_SUB]        = "Retour au LiveArea",

        [STR_SET_LANG_FMT]        = "Langue : %s",
        [STR_SET_LANG_SUB]        = "Appuyez sur X pour changer (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "Theme XMB : %s",
        [STR_SET_THEME_SUB]       = "Couleur mensuelle PS3 automatique ou manuelle (X)",
        [STR_SET_SOUNDS_FMT]      = "Sons XMB : %s",
        [STR_SET_SOUNDS_SUB]      = "Effets sonores PS3 48 kHz",
        [STR_SET_DP_FMT]          = "Direct Play prioritaire : %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC sans transcodage",
        [STR_SET_BITRATE_FMT]     = "Bitrate max transcodage : %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Appuyez sur X pour alterner (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "Actives",
        [STR_OFF]                 = "Desactives",
        [STR_YES]                 = "Oui",
        [STR_NO]                  = "Non",

        [STR_MUSIC_DEMO_TITLE]    = "Visualizers PS3 (Demo Ambient)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Terre)  |  Canyon  |  Rubans XMB",
        [STR_MUSIC_DEMO_OV]       = "Lance le lecteur audio avec les 3 visualizers classiques de la PS3 reactifs au son en temps reel.",
        [STR_VIS_GAIA]            = "Visualizer : Gaia (Terre)",
        [STR_VIS_CANYON]          = "Visualizer : Canyon",
        [STR_VIS_CLASSIC]         = "Visualizer : Rubans XMB",
        [STR_MUSIC_CONTROLS]      = "[X] Pause   [Carre] Changer Visualizer   [Triangle] HUD   [O] Retour",
        [STR_MUSIC_CONNECTING]    = "Chargement du flux audio...",

        [STR_XMB_NO_ITEMS]        = "Aucun contenu trouve.",
        [STR_XMB_CONNECT_FIRST]   = "Connectez-vous depuis l'onglet Serveur.",
        [STR_XMB_EMPTY_FOLDER]    = "Aucun element dans ce dossier",
        [STR_XMB_UNREACHABLE_FMT] = "Serveur injoignable (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Echec d'authentification Jellyfin",
        [STR_XMB_CONNECTED_FMT]   = "Connecte a %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Selectionner",
        [STR_HINT_REFRESH]        = "Actualiser",

        [STR_PLAYER_BUFFERING]    = "Mise en memoire tampon...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (720p H.264)",
        [STR_PLAYER_TRANSCODE]    = "Transcodage 720p",
        [STR_PLAYER_CONTROLS]     = "[X] Pause   [L/R] -/+15s   [Triangle] HUD   [O] Retour",
    },

    [LANG_EN] = {
        [STR_APP_OFFLINE]         = "Offline",
        [STR_PRESS_X_CONTINUE]    = "Press X to continue",

        [STR_REC_TITLE_FIRST]     = "Safe Mode  -  Initial Setup",
        [STR_REC_TITLE_EDIT]      = "Safe Mode  -  Server Setup",
        [STR_REC_SUBTITLE]        = "Select an option to configure your Jellyfin server.",
        [STR_REC_OPT_SERVER]      = "1.  Jellyfin Server Address",
        [STR_REC_OPT_USER]        = "2.  Username",
        [STR_REC_OPT_PASS]        = "3.  Password",
        [STR_REC_OPT_LANG]        = "4.  Language",
        [STR_REC_OPT_CONNECT]     = "5.  Test Connection and Launch XMB",
        [STR_REC_OPT_OFFLINE]     = "6.  Continue Offline",
        [STR_REC_EMPTY]           = "(empty)",
        [STR_REC_UNSET]           = "(not set)",
        [STR_REC_CONNECTING]      = "Connecting to Jellyfin server...",
        [STR_REC_ERR_CONNECT]     = "Connection failed: %.180s",
        [STR_REC_ERR_AUTH]        = "Reached %.60s, authentication failed: %.100s",
        [STR_REC_HINT_CONFIRM]    = "Select / Edit",
        [STR_REC_HINT_BACK]       = "Back to XMB",
        [STR_IME_TITLE_SERVER]    = "Jellyfin Server URL (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Jellyfin Username",
        [STR_IME_TITLE_PASS]      = "Jellyfin Password",

        [STR_CAT_SERVER]          = "Server",
        [STR_CAT_RESUME]          = "Continue",
        [STR_CAT_MOVIES]          = "Movies",
        [STR_CAT_TVSHOWS]         = "TV Shows",
        [STR_CAT_MUSIC]           = "Music",
        [STR_CAT_SETTINGS]        = "Settings",

        [STR_SRV_CONNECT]         = "Connect / Refresh Jellyfin",
        [STR_SRV_CONNECT_OV]      = "Tests connection to your Jellyfin server and refreshes your libraries.",
        [STR_SRV_RECOVERY]        = "Configure Server (Recovery Mode)",
        [STR_SRV_RECOVERY_SUB]    = "Server URL, credentials and language",
        [STR_SRV_RECOVERY_OV]     = "Opens the PS3 Safe Mode screen with the native PS Vita system keyboard.",
        [STR_SRV_USER_FMT]        = "Active user: %.120s",
        [STR_SRV_TOKEN_OK]        = "X-Emby-Token saved",
        [STR_SRV_TOKEN_NONE]      = "Not signed in",
        [STR_SRV_CONFIG_OV]       = "Settings are saved in ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "Quit JellyXMB",
        [STR_SRV_QUIT_SUB]        = "Return to LiveArea",

        [STR_SET_LANG_FMT]        = "Language: %s",
        [STR_SET_LANG_SUB]        = "Press X to cycle (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "XMB Theme: %s",
        [STR_SET_THEME_SUB]       = "PS3 automatic monthly color or custom (press X)",
        [STR_SET_SOUNDS_FMT]      = "XMB Sounds: %s",
        [STR_SET_SOUNDS_SUB]      = "PS3 48 kHz navigation SFX",
        [STR_SET_DP_FMT]          = "Prefer Direct Play: %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC without transcoding",
        [STR_SET_BITRATE_FMT]     = "Max transcode bitrate: %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Press X to cycle (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "On",
        [STR_OFF]                 = "Off",
        [STR_YES]                 = "Yes",
        [STR_NO]                  = "No",

        [STR_MUSIC_DEMO_TITLE]    = "PS3 Visualizers (Ambient Demo)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Earth)  |  Canyon  |  XMB Ribbons",
        [STR_MUSIC_DEMO_OV]       = "Launches the audio player with all 3 classic PS3 audio-reactive visualizers in real time.",
        [STR_VIS_GAIA]            = "Visualizer: Gaia (Earth)",
        [STR_VIS_CANYON]          = "Visualizer: Canyon",
        [STR_VIS_CLASSIC]         = "Visualizer: XMB Ribbons",
        [STR_MUSIC_CONTROLS]      = "[X] Pause   [Square] Switch Visualizer   [Triangle] HUD   [O] Back",
        [STR_MUSIC_CONNECTING]    = "Buffering audio stream...",

        [STR_XMB_NO_ITEMS]        = "No items found.",
        [STR_XMB_CONNECT_FIRST]   = "Connect from the Server tab first.",
        [STR_XMB_EMPTY_FOLDER]    = "No items in this folder",
        [STR_XMB_UNREACHABLE_FMT] = "Server unreachable (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Jellyfin authentication failed",
        [STR_XMB_CONNECTED_FMT]   = "Connected to %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Select",
        [STR_HINT_REFRESH]        = "Refresh",

        [STR_PLAYER_BUFFERING]    = "Buffering...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (720p H.264)",
        [STR_PLAYER_TRANSCODE]    = "720p Transcode",
        [STR_PLAYER_CONTROLS]     = "[X] Pause   [L/R] -/+15s   [Triangle] HUD   [O] Back",
    },

    [LANG_ES] = {
        [STR_APP_OFFLINE]         = "Sin conexion",
        [STR_PRESS_X_CONTINUE]    = "Pulsa X para continuar",

        [STR_REC_TITLE_FIRST]     = "Modo Seguro  -  Configuracion inicial",
        [STR_REC_TITLE_EDIT]      = "Modo Seguro  -  Configurar servidor",
        [STR_REC_SUBTITLE]        = "Selecciona una opcion para configurar tu servidor Jellyfin.",
        [STR_REC_OPT_SERVER]      = "1.  Direccion del servidor Jellyfin",
        [STR_REC_OPT_USER]        = "2.  Nombre de usuario",
        [STR_REC_OPT_PASS]        = "3.  Contrasena",
        [STR_REC_OPT_LANG]        = "4.  Idioma / Language",
        [STR_REC_OPT_CONNECT]     = "5.  Probar conexion e iniciar XMB",
        [STR_REC_OPT_OFFLINE]     = "6.  Continuar sin conexion",
        [STR_REC_EMPTY]           = "(vacio)",
        [STR_REC_UNSET]           = "(sin definir)",
        [STR_REC_CONNECTING]      = "Conectando con el servidor Jellyfin...",
        [STR_REC_ERR_CONNECT]     = "Error de conexion: %.180s",
        [STR_REC_ERR_AUTH]        = "Servidor %.60s alcanzado, error de acceso: %.100s",
        [STR_REC_HINT_CONFIRM]    = "Seleccionar / Editar",
        [STR_REC_HINT_BACK]       = "Volver al XMB",
        [STR_IME_TITLE_SERVER]    = "URL del servidor Jellyfin (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Usuario de Jellyfin",
        [STR_IME_TITLE_PASS]      = "Contrasena de Jellyfin",

        [STR_CAT_SERVER]          = "Servidor",
        [STR_CAT_RESUME]          = "Continuar",
        [STR_CAT_MOVIES]          = "Peliculas",
        [STR_CAT_TVSHOWS]         = "Series",
        [STR_CAT_MUSIC]           = "Musica",
        [STR_CAT_SETTINGS]        = "Ajustes",

        [STR_SRV_CONNECT]         = "Conectar / Actualizar Jellyfin",
        [STR_SRV_CONNECT_OV]      = "Prueba la conexion con tu servidor Jellyfin y actualiza tus bibliotecas.",
        [STR_SRV_RECOVERY]        = "Configurar servidor (Modo Seguro)",
        [STR_SRV_RECOVERY_SUB]    = "URL, usuario, contrasena e idioma",
        [STR_SRV_RECOVERY_OV]     = "Abre la pantalla estilo PS3 Safe Mode con el teclado del sistema PS Vita.",
        [STR_SRV_USER_FMT]        = "Usuario activo: %.120s",
        [STR_SRV_TOKEN_OK]        = "Token X-Emby-Token guardado",
        [STR_SRV_TOKEN_NONE]      = "No autenticado",
        [STR_SRV_CONFIG_OV]       = "Ajustes guardados en ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "Salir de JellyXMB",
        [STR_SRV_QUIT_SUB]        = "Volver a LiveArea",

        [STR_SET_LANG_FMT]        = "Idioma: %s",
        [STR_SET_LANG_SUB]        = "Pulsa X para cambiar (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "Tema XMB: %s",
        [STR_SET_THEME_SUB]       = "Color mensual PS3 automatico o manual (pulsa X)",
        [STR_SET_SOUNDS_FMT]      = "Sonidos XMB: %s",
        [STR_SET_SOUNDS_SUB]      = "Efectos de sonido PS3 48 kHz",
        [STR_SET_DP_FMT]          = "Priorizar Direct Play: %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC sin transcodificar",
        [STR_SET_BITRATE_FMT]     = "Bitrate max transcodificacion: %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Pulsa X para alternar (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "Activados",
        [STR_OFF]                 = "Desactivados",
        [STR_YES]                 = "Si",
        [STR_NO]                  = "No",

        [STR_MUSIC_DEMO_TITLE]    = "Visualizadores PS3 (Demo Ambiental)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Tierra)  |  Canyon  |  Ondas XMB",
        [STR_MUSIC_DEMO_OV]       = "Inicia el reproductor con los 3 visualizadores clasicos de PS3 reactivos al sonido.",
        [STR_VIS_GAIA]            = "Visualizador: Gaia (Tierra)",
        [STR_VIS_CANYON]          = "Visualizador: Canyon",
        [STR_VIS_CLASSIC]         = "Visualizador: Ondas XMB",
        [STR_MUSIC_CONTROLS]      = "[X] Pausa   [Cuadrado] Visualizador   [Triangulo] HUD   [O] Volver",
        [STR_MUSIC_CONNECTING]    = "Cargando flujo de audio...",

        [STR_XMB_NO_ITEMS]        = "No se encontro contenido.",
        [STR_XMB_CONNECT_FIRST]   = "Conectate primero desde la pestana Servidor.",
        [STR_XMB_EMPTY_FOLDER]    = "No hay elementos en esta carpeta",
        [STR_XMB_UNREACHABLE_FMT] = "Servidor inaccesible (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Error de autenticacion en Jellyfin",
        [STR_XMB_CONNECTED_FMT]   = "Conectado a %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Seleccionar",
        [STR_HINT_REFRESH]        = "Actualizar",

        [STR_PLAYER_BUFFERING]    = "Cargando bufer...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (H.264)",
        [STR_PLAYER_TRANSCODE]    = "Transcodificacion Vita",
        [STR_PLAYER_CONTROLS]     = "[X] Pausa   [L/R] -/+15s   [Triangulo] HUD   [O] Volver",
    },

    [LANG_PT] = {
        [STR_APP_OFFLINE]         = "Offline",
        [STR_PRESS_X_CONTINUE]    = "Prima X para continuar",

        [STR_REC_TITLE_FIRST]     = "Modo de Seguranca  -  Configuracao inicial",
        [STR_REC_TITLE_EDIT]      = "Modo de Seguranca  -  Configurar servidor",
        [STR_REC_SUBTITLE]        = "Selecione uma opcao para configurar o servidor Jellyfin.",
        [STR_REC_OPT_SERVER]      = "1.  Endereco do servidor Jellyfin",
        [STR_REC_OPT_USER]        = "2.  Nome de utilizador",
        [STR_REC_OPT_PASS]        = "3.  Palavra-passe",
        [STR_REC_OPT_LANG]        = "4.  Idioma / Language",
        [STR_REC_OPT_CONNECT]     = "5.  Testar ligacao e iniciar XMB",
        [STR_REC_OPT_OFFLINE]     = "6.  Continuar offline",
        [STR_REC_EMPTY]           = "(vazio)",
        [STR_REC_UNSET]           = "(nao definido)",
        [STR_REC_CONNECTING]      = "A ligar ao servidor Jellyfin...",
        [STR_REC_ERR_CONNECT]     = "Falha na ligacao: %.180s",
        [STR_REC_ERR_AUTH]        = "Servidor %.60s encontrado, falha no login: %.100s",
        [STR_REC_HINT_CONFIRM]    = "Selecionar / Editar",
        [STR_REC_HINT_BACK]       = "Voltar ao XMB",
        [STR_IME_TITLE_SERVER]    = "URL do servidor Jellyfin (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Utilizador Jellyfin",
        [STR_IME_TITLE_PASS]      = "Palavra-passe Jellyfin",

        [STR_CAT_SERVER]          = "Servidor",
        [STR_CAT_RESUME]          = "Continuar",
        [STR_CAT_MOVIES]          = "Filmes",
        [STR_CAT_TVSHOWS]         = "Series",
        [STR_CAT_MUSIC]           = "Musica",
        [STR_CAT_SETTINGS]        = "Definicoes",

        [STR_SRV_CONNECT]         = "Ligar / Atualizar Jellyfin",
        [STR_SRV_CONNECT_OV]      = "Testa a ligacao ao servidor Jellyfin e atualiza as suas bibliotecas.",
        [STR_SRV_RECOVERY]        = "Configurar servidor (Modo Seguro)",
        [STR_SRV_RECOVERY_SUB]    = "URL, utilizador, palavra-passe e idioma",
        [STR_SRV_RECOVERY_OV]     = "Abre o ecra estilo PS3 Safe Mode com o teclado do sistema PS Vita.",
        [STR_SRV_USER_FMT]        = "Utilizador ativo: %.120s",
        [STR_SRV_TOKEN_OK]        = "Token X-Emby-Token guardado",
        [STR_SRV_TOKEN_NONE]      = "Nao autenticado",
        [STR_SRV_CONFIG_OV]       = "Definicoes guardadas em ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "Sair do JellyXMB",
        [STR_SRV_QUIT_SUB]        = "Voltar ao LiveArea",

        [STR_SET_LANG_FMT]        = "Idioma: %s",
        [STR_SET_LANG_SUB]        = "Prima X para mudar (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "Tema XMB: %s",
        [STR_SET_THEME_SUB]       = "Cor mensal PS3 automatica ou manual (prima X)",
        [STR_SET_SOUNDS_FMT]      = "Sons XMB: %s",
        [STR_SET_SOUNDS_SUB]      = "Efeitos sonoros PS3 48 kHz",
        [STR_SET_DP_FMT]          = "Preferir Direct Play: %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC sem transcodificacao",
        [STR_SET_BITRATE_FMT]     = "Bitrate max transcodificacao: %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Prima X para alternar (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "Ligados",
        [STR_OFF]                 = "Desligados",
        [STR_YES]                 = "Sim",
        [STR_NO]                  = "Nao",

        [STR_MUSIC_DEMO_TITLE]    = "Visualizadores PS3 (Demo Ambiente)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Terra)  |  Canyon  |  Ondas XMB",
        [STR_MUSIC_DEMO_OV]       = "Abre o leitor de audio com os 3 visualizadores classicos da PS3 reativos ao som.",
        [STR_VIS_GAIA]            = "Visualizador: Gaia (Terra)",
        [STR_VIS_CANYON]          = "Visualizador: Canyon",
        [STR_VIS_CLASSIC]         = "Visualizador: Ondas XMB",
        [STR_MUSIC_CONTROLS]      = "[X] Pausa   [Quadrado] Visualizador   [Triangulo] HUD   [O] Voltar",
        [STR_MUSIC_CONNECTING]    = "A carregar fluxo de audio...",

        [STR_XMB_NO_ITEMS]        = "Nenhum conteudo encontrado.",
        [STR_XMB_CONNECT_FIRST]   = "Ligue-se primeiro no separador Servidor.",
        [STR_XMB_EMPTY_FOLDER]    = "Pasta vazia",
        [STR_XMB_UNREACHABLE_FMT] = "Servidor inacessivel (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Falha na autenticacao Jellyfin",
        [STR_XMB_CONNECTED_FMT]   = "Ligado a %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Selecionar",
        [STR_HINT_REFRESH]        = "Atualizar",

        [STR_PLAYER_BUFFERING]    = "A carregar buffer...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (H.264)",
        [STR_PLAYER_TRANSCODE]    = "Transcodificacao Vita",
        [STR_PLAYER_CONTROLS]     = "[X] Pausa   [L/R] -/+15s   [Triangulo] HUD   [O] Voltar",
    },

    [LANG_DE] = {
        [STR_APP_OFFLINE]         = "Offline",
        [STR_PRESS_X_CONTINUE]    = "Druecke X zum Fortfahren",

        [STR_REC_TITLE_FIRST]     = "Abgesicherter Modus  -  Ersteinrichtung",
        [STR_REC_TITLE_EDIT]      = "Abgesicherter Modus  -  Server einrichten",
        [STR_REC_SUBTITLE]        = "Waehle eine Option, um deinen Jellyfin-Server einzurichten.",
        [STR_REC_OPT_SERVER]      = "1.  Jellyfin-Serveradresse",
        [STR_REC_OPT_USER]        = "2.  Benutzername",
        [STR_REC_OPT_PASS]        = "3.  Passwort",
        [STR_REC_OPT_LANG]        = "4.  Sprache / Language",
        [STR_REC_OPT_CONNECT]     = "5.  Verbindung testen und XMB starten",
        [STR_REC_OPT_OFFLINE]     = "6.  Offline fortfahren",
        [STR_REC_EMPTY]           = "(leer)",
        [STR_REC_UNSET]           = "(nicht gesetzt)",
        [STR_REC_CONNECTING]      = "Verbinde mit Jellyfin-Server...",
        [STR_REC_ERR_CONNECT]     = "Verbindung fehlgeschlagen: %.180s",
        [STR_REC_ERR_AUTH]        = "Server %.60s erreicht, Login fehlgeschlagen: %.100s",
        [STR_REC_HINT_CONFIRM]    = "Auswaehlen / Bearbeiten",
        [STR_REC_HINT_BACK]       = "Zurueck zum XMB",
        [STR_IME_TITLE_SERVER]    = "Jellyfin Server-URL (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Jellyfin Benutzername",
        [STR_IME_TITLE_PASS]      = "Jellyfin Passwort",

        [STR_CAT_SERVER]          = "Server",
        [STR_CAT_RESUME]          = "Weiterschauen",
        [STR_CAT_MOVIES]          = "Filme",
        [STR_CAT_TVSHOWS]         = "Serien",
        [STR_CAT_MUSIC]           = "Musik",
        [STR_CAT_SETTINGS]        = "Einstellungen",

        [STR_SRV_CONNECT]         = "Jellyfin verbinden / aktualisieren",
        [STR_SRV_CONNECT_OV]      = "Testet die Verbindung zum Jellyfin-Server und laedt deine Mediatheken.",
        [STR_SRV_RECOVERY]        = "Server einrichten (Recovery-Modus)",
        [STR_SRV_RECOVERY_SUB]    = "URL, Zugangsdaten und Sprache",
        [STR_SRV_RECOVERY_OV]     = "Oeffnet den PS3-Safe-Mode-Bildschirm mit der PS Vita-Systemtastatur.",
        [STR_SRV_USER_FMT]        = "Aktiver Benutzer: %.120s",
        [STR_SRV_TOKEN_OK]        = "X-Emby-Token gespeichert",
        [STR_SRV_TOKEN_NONE]      = "Nicht angemeldet",
        [STR_SRV_CONFIG_OV]       = "Konfiguration gespeichert in ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "JellyXMB beenden",
        [STR_SRV_QUIT_SUB]        = "Zurueck zur LiveArea",

        [STR_SET_LANG_FMT]        = "Sprache: %s",
        [STR_SET_LANG_SUB]        = "Druecke X zum Wechseln (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "XMB-Design: %s",
        [STR_SET_THEME_SUB]       = "Automatische PS3-Monatsfarbe oder manuell (X)",
        [STR_SET_SOUNDS_FMT]      = "XMB-Toene: %s",
        [STR_SET_SOUNDS_SUB]      = "PS3 48 kHz Soundeffekte",
        [STR_SET_DP_FMT]          = "Direct Play bevorzugen: %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC ohne Transkodierung",
        [STR_SET_BITRATE_FMT]     = "Max. Transcode-Bitrate: %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Druecke X zum Wechseln (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "Ein",
        [STR_OFF]                 = "Aus",
        [STR_YES]                 = "Ja",
        [STR_NO]                  = "Nein",

        [STR_MUSIC_DEMO_TITLE]    = "PS3-Visualisierer (Ambient-Demo)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Erde)  |  Canyon  |  XMB-Wellen",
        [STR_MUSIC_DEMO_OV]       = "Startet den Audioplayer mit allen 3 klassischen PS3-Visualisierern in Echtzeit.",
        [STR_VIS_GAIA]            = "Visualisierer: Gaia (Erde)",
        [STR_VIS_CANYON]          = "Visualisierer: Canyon",
        [STR_VIS_CLASSIC]         = "Visualisierer: XMB-Wellen",
        [STR_MUSIC_CONTROLS]      = "[X] Pause   [Viereck] Visualisierer   [Dreieck] HUD   [O] Zurueck",
        [STR_MUSIC_CONNECTING]    = "Audiostream wird geladen...",

        [STR_XMB_NO_ITEMS]        = "Keine Inhalte gefunden.",
        [STR_XMB_CONNECT_FIRST]   = "Zuerst im Tab Server verbinden.",
        [STR_XMB_EMPTY_FOLDER]    = "Dieser Ordner ist leer",
        [STR_XMB_UNREACHABLE_FMT] = "Server nicht erreichbar (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Jellyfin-Anmeldung fehlgeschlagen",
        [STR_XMB_CONNECTED_FMT]   = "Verbunden mit %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Auswaehlen",
        [STR_HINT_REFRESH]        = "Aktualisieren",

        [STR_PLAYER_BUFFERING]    = "Puffern...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (720p H.264)",
        [STR_PLAYER_TRANSCODE]    = "720p Transcode",
        [STR_PLAYER_CONTROLS]     = "[X] Pause   [L/R] -/+15s   [Dreieck] HUD   [O] Zurueck",
    },

    [LANG_IT] = {
        [STR_APP_OFFLINE]         = "Offline",
        [STR_PRESS_X_CONTINUE]    = "Premi X per continuare",

        [STR_REC_TITLE_FIRST]     = "Modalita Provvisoria  -  Configurazione",
        [STR_REC_TITLE_EDIT]      = "Modalita Provvisoria  -  Server",
        [STR_REC_SUBTITLE]        = "Seleziona un'opzione per configurare il tuo server Jellyfin.",
        [STR_REC_OPT_SERVER]      = "1.  Indirizzo server Jellyfin",
        [STR_REC_OPT_USER]        = "2.  Nome utente",
        [STR_REC_OPT_PASS]        = "3.  Password",
        [STR_REC_OPT_LANG]        = "4.  Lingua / Language",
        [STR_REC_OPT_CONNECT]     = "5.  Testa connessione e avvia XMB",
        [STR_REC_OPT_OFFLINE]     = "6.  Continua offline",
        [STR_REC_EMPTY]           = "(vuoto)",
        [STR_REC_UNSET]           = "(non impostato)",
        [STR_REC_CONNECTING]      = "Connessione al server Jellyfin...",
        [STR_REC_ERR_CONNECT]     = "Connessione fallita: %.180s",
        [STR_REC_ERR_AUTH]        = "Server %.60s raggiunto, accesso negato: %.100s",
        [STR_REC_HINT_CONFIRM]    = "Seleziona / Modifica",
        [STR_REC_HINT_BACK]       = "Torna al XMB",
        [STR_IME_TITLE_SERVER]    = "URL server Jellyfin (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Nome utente Jellyfin",
        [STR_IME_TITLE_PASS]      = "Password Jellyfin",

        [STR_CAT_SERVER]          = "Server",
        [STR_CAT_RESUME]          = "Continua",
        [STR_CAT_MOVIES]          = "Film",
        [STR_CAT_TVSHOWS]         = "Serie TV",
        [STR_CAT_MUSIC]           = "Musica",
        [STR_CAT_SETTINGS]        = "Impostazioni",

        [STR_SRV_CONNECT]         = "Connetti / Aggiorna Jellyfin",
        [STR_SRV_CONNECT_OV]      = "Verifica la connessione al server Jellyfin e aggiorna le librerie.",
        [STR_SRV_RECOVERY]        = "Configura server (Modalita Recovery)",
        [STR_SRV_RECOVERY_SUB]    = "URL, credenziali e lingua",
        [STR_SRV_RECOVERY_OV]     = "Apre la schermata PS3 Safe Mode con la tastiera di sistema PS Vita.",
        [STR_SRV_USER_FMT]        = "Utente attivo: %.120s",
        [STR_SRV_TOKEN_OK]        = "Token X-Emby-Token salvato",
        [STR_SRV_TOKEN_NONE]      = "Non autenticato",
        [STR_SRV_CONFIG_OV]       = "Impostazioni salvate in ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "Esci da JellyXMB",
        [STR_SRV_QUIT_SUB]        = "Torna a LiveArea",

        [STR_SET_LANG_FMT]        = "Lingua: %s",
        [STR_SET_LANG_SUB]        = "Premi X per cambiare (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "Tema XMB: %s",
        [STR_SET_THEME_SUB]       = "Colore mensile PS3 automatico o manuale (X)",
        [STR_SET_SOUNDS_FMT]      = "Suoni XMB: %s",
        [STR_SET_SOUNDS_SUB]      = "Effetti sonori PS3 48 kHz",
        [STR_SET_DP_FMT]          = "Preferisci Direct Play: %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC senza transcodifica",
        [STR_SET_BITRATE_FMT]     = "Bitrate max transcodifica: %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Premi X per alternare (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "Attivi",
        [STR_OFF]                 = "Disattivi",
        [STR_YES]                 = "Si",
        [STR_NO]                  = "No",

        [STR_MUSIC_DEMO_TITLE]    = "Visualizzatori PS3 (Demo Ambient)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Terra)  |  Canyon  |  Onde XMB",
        [STR_MUSIC_DEMO_OV]       = "Avvia il lettore audio con i 3 visualizzatori classici PS3 reattivi al suono.",
        [STR_VIS_GAIA]            = "Visualizzatore: Gaia (Terra)",
        [STR_VIS_CANYON]          = "Visualizzatore: Canyon",
        [STR_VIS_CLASSIC]         = "Visualizzatore: Onde XMB",
        [STR_MUSIC_CONTROLS]      = "[X] Pausa   [Quadrato] Visualizzatore   [Triangolo] HUD   [O] Indietro",
        [STR_MUSIC_CONNECTING]    = "Caricamento flusso audio...",

        [STR_XMB_NO_ITEMS]        = "Nessun contenuto trovato.",
        [STR_XMB_CONNECT_FIRST]   = "Connettiti prima dalla scheda Server.",
        [STR_XMB_EMPTY_FOLDER]    = "Cartella vuota",
        [STR_XMB_UNREACHABLE_FMT] = "Server irraggiungibile (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Autenticazione Jellyfin fallita",
        [STR_XMB_CONNECTED_FMT]   = "Connesso a %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Seleziona",
        [STR_HINT_REFRESH]        = "Aggiorna",

        [STR_PLAYER_BUFFERING]    = "Caricamento buffer...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (H.264)",
        [STR_PLAYER_TRANSCODE]    = "Transcodifica Vita",
        [STR_PLAYER_CONTROLS]     = "[X] Pausa   [L/R] -/+15s   [Triangolo] HUD   [O] Indietro",
    },

    [LANG_NL] = {
        [STR_APP_OFFLINE]         = "Offline",
        [STR_PRESS_X_CONTINUE]    = "Druk op X om door te gaan",

        [STR_REC_TITLE_FIRST]     = "Veilige Modus  -  Eerste installatie",
        [STR_REC_TITLE_EDIT]      = "Veilige Modus  -  Server instellen",
        [STR_REC_SUBTITLE]        = "Selecteer een optie om je Jellyfin-server in te stellen.",
        [STR_REC_OPT_SERVER]      = "1.  Jellyfin-serveradres",
        [STR_REC_OPT_USER]        = "2.  Gebruikersnaam",
        [STR_REC_OPT_PASS]        = "3.  Wachtwoord",
        [STR_REC_OPT_LANG]        = "4.  Taal / Language",
        [STR_REC_OPT_CONNECT]     = "5.  Verbinding testen en XMB starten",
        [STR_REC_OPT_OFFLINE]     = "6.  Offline doorgaan",
        [STR_REC_EMPTY]           = "(leeg)",
        [STR_REC_UNSET]           = "(niet ingesteld)",
        [STR_REC_CONNECTING]      = "Verbinden met Jellyfin-server...",
        [STR_REC_ERR_CONNECT]     = "Verbinding mislukt: %.180s",
        [STR_REC_ERR_AUTH]        = "Server %.60s bereikt, aanmelden mislukt: %.100s",
        [STR_REC_HINT_CONFIRM]    = "Selecteren / Bewerken",
        [STR_REC_HINT_BACK]       = "Terug naar XMB",
        [STR_IME_TITLE_SERVER]    = "Jellyfin Server-URL (http://...:8096)",
        [STR_IME_TITLE_USER]      = "Jellyfin Gebruikersnaam",
        [STR_IME_TITLE_PASS]      = "Jellyfin Wachtwoord",

        [STR_CAT_SERVER]          = "Server",
        [STR_CAT_RESUME]          = "Verder kijken",
        [STR_CAT_MOVIES]          = "Films",
        [STR_CAT_TVSHOWS]         = "Series",
        [STR_CAT_MUSIC]           = "Muziek",
        [STR_CAT_SETTINGS]        = "Instellingen",

        [STR_SRV_CONNECT]         = "Verbinden / Jellyfin vernieuwen",
        [STR_SRV_CONNECT_OV]      = "Test de verbinding met je Jellyfin-server en vernieuwt je bibliotheken.",
        [STR_SRV_RECOVERY]        = "Server instellen (Recovery-modus)",
        [STR_SRV_RECOVERY_SUB]    = "URL, inloggegevens en taal",
        [STR_SRV_RECOVERY_OV]     = "Opent het PS3 Safe Mode-scherm met het PS Vita-systeemtoetsenbord.",
        [STR_SRV_USER_FMT]        = "Actieve gebruiker: %.120s",
        [STR_SRV_TOKEN_OK]        = "X-Emby-Token opgeslagen",
        [STR_SRV_TOKEN_NONE]      = "Niet aangemeld",
        [STR_SRV_CONFIG_OV]       = "Instellingen opgeslagen in ux0:data/JellyXMB/config.json.",
        [STR_SRV_QUIT]            = "JellyXMB afsluiten",
        [STR_SRV_QUIT_SUB]        = "Terug naar LiveArea",

        [STR_SET_LANG_FMT]        = "Taal: %s",
        [STR_SET_LANG_SUB]        = "Druk op X om te wisselen (FR/EN/ES/PT/DE/IT/NL)",
        [STR_SET_THEME_FMT]       = "XMB-thema: %s",
        [STR_SET_THEME_SUB]       = "Automatische PS3-maandkleur of handmatig (X)",
        [STR_SET_SOUNDS_FMT]      = "XMB-geluiden: %s",
        [STR_SET_SOUNDS_SUB]      = "PS3 48 kHz geluidseffecten",
        [STR_SET_DP_FMT]          = "Direct Play voorkeur: %s",
        [STR_SET_DP_SUB]          = "H.264 <= 720p + AAC zonder transcodering",
        [STR_SET_BITRATE_FMT]     = "Max. transcode-bitrate: %d Mbps",
        [STR_SET_BITRATE_SUB]     = "Druk op X om te wisselen (2 / 4 / 6 / 8 Mbps)",
        [STR_ON]                  = "Aan",
        [STR_OFF]                 = "Uit",
        [STR_YES]                 = "Ja",
        [STR_NO]                  = "Nee",

        [STR_MUSIC_DEMO_TITLE]    = "PS3 Visualizers (Ambient Demo)",
        [STR_MUSIC_DEMO_SUB]      = "Gaia (Aarde)  |  Canyon  |  XMB-golven",
        [STR_MUSIC_DEMO_OV]       = "Start de audiospeler met alle 3 klassieke PS3-visualizers op het ritme van de muziek.",
        [STR_VIS_GAIA]            = "Visualizer: Gaia (Aarde)",
        [STR_VIS_CANYON]          = "Visualizer: Canyon",
        [STR_VIS_CLASSIC]         = "Visualizer: XMB-golven",
        [STR_MUSIC_CONTROLS]      = "[X] Pauze   [Vierkant] Visualizer   [Driehoek] HUD   [O] Terug",
        [STR_MUSIC_CONNECTING]    = "Audiostream laden...",

        [STR_XMB_NO_ITEMS]        = "Geen inhoud gevonden.",
        [STR_XMB_CONNECT_FIRST]   = "Verbind eerst via het tabblad Server.",
        [STR_XMB_EMPTY_FOLDER]    = "Geen items in deze map",
        [STR_XMB_UNREACHABLE_FMT] = "Server onbereikbaar (%.150s)",
        [STR_XMB_AUTH_FAILED]     = "Jellyfin-authenticatie mislukt",
        [STR_XMB_CONNECTED_FMT]   = "Verbonden met %.100s (v%.24s)",
        [STR_HINT_SELECT]         = "Selecteren",
        [STR_HINT_REFRESH]        = "Vernieuwen",

        [STR_PLAYER_BUFFERING]    = "Bufferen...",
        [STR_PLAYER_DIRECT_PLAY]  = "Direct Play (720p H.264)",
        [STR_PLAYER_TRANSCODE]    = "720p Transcode",
        [STR_PLAYER_CONTROLS]     = "[X] Pauze   [L/R] -/+15s   [Driehoek] HUD   [O] Terug",
    },
};

JellyXMBLang i18n_detect_system_lang(void) {
    int sys_lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys_lang) < 0) {
        return LANG_EN;
    }
    switch (sys_lang) {
        case SCE_SYSTEM_PARAM_LANG_FRENCH:        return LANG_FR;
        case SCE_SYSTEM_PARAM_LANG_SPANISH:       return LANG_ES;
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT:
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR: return LANG_PT;
        case SCE_SYSTEM_PARAM_LANG_GERMAN:        return LANG_DE;
        case SCE_SYSTEM_PARAM_LANG_ITALIAN:       return LANG_IT;
        case SCE_SYSTEM_PARAM_LANG_DUTCH:         return LANG_NL;
        case SCE_SYSTEM_PARAM_LANG_ENGLISH_US:
        case SCE_SYSTEM_PARAM_LANG_ENGLISH_GB:
        default:                                  return LANG_EN;
    }
}

JellyXMBLang i18n_lang_from_code(const char *code) {
    if (!code || !code[0]) {
        return LANG_EN;
    }
    if (strcasecmp(code, "auto") == 0) {
        return i18n_detect_system_lang();
    }
    for (int i = 0; i < LANG_COUNT; i++) {
        if (strcasecmp(code, kLangCodes[i]) == 0) return (JellyXMBLang)i;
    }
    return LANG_EN;
}

const char *i18n_lang_to_code(JellyXMBLang lang) {
    if ((unsigned)lang >= LANG_COUNT) return "en";
    return kLangCodes[lang];
}

const char *i18n_lang_display_name(JellyXMBLang lang) {
    if ((unsigned)lang >= LANG_COUNT) return "English";
    return kLangNames[lang];
}

void i18n_set_lang(JellyXMBLang lang) {
    if ((unsigned)lang < LANG_COUNT) g_lang = lang;
}

JellyXMBLang i18n_get_lang(void) {
    return g_lang;
}

const char *i18n_str(StrId id) {
    if ((unsigned)id >= STR_COUNT) return "";
    const char *s = kStrings[g_lang][id];
    return s ? s : kStrings[LANG_EN][id];
}

static const char *kThemeNamesFr[15] = {
    "Auto (Mois PS3)", "Janvier (Argent)", "Fevrier (Or)", "Mars (Vert)",
    "Avril (Sakura)", "Mai (Emeraude)", "Juin (Violet)", "Juillet (Cyan)",
    "Aout (Bleu Royal)", "Septembre (Indigo)", "Octobre (Ambre)", "Novembre (Bronze)",
    "Decembre (Cramoisi)", "Bleu Classique", "Graphite"
};
static const char *kThemeNamesEn[15] = {
    "Auto (PS3 Month)", "January (Silver)", "February (Gold)", "March (Spring)",
    "April (Sakura)", "May (Emerald)", "June (Violet)", "July (Cyan)",
    "August (Royal Blue)", "September (Indigo)", "October (Amber)", "November (Bronze)",
    "December (Crimson)", "Classic Blue", "Graphite"
};
static const char *kThemeNamesEs[15] = {
    "Auto (Mes PS3)", "Enero (Plata)", "Febrero (Oro)", "Marzo (Verde)",
    "Abril (Rosa)", "Mayo (Esmeralda)", "Junio (Violeta)", "Julio (Cian)",
    "Agosto (Azul Real)", "Septiembre (Indigo)", "Octubre (Ambar)", "Noviembre (Bronce)",
    "Diciembre (Carmesi)", "Azul Clasico", "Grafito"
};
static const char *kThemeNamesPt[15] = {
    "Auto (Mes PS3)", "Janeiro (Prata)", "Fevereiro (Ouro)", "Marco (Verde)",
    "Abril (Rosa)", "Maio (Esmeralda)", "Junho (Violeta)", "Julho (Ciano)",
    "Agosto (Azul Real)", "Setembro (Indigo)", "Outubro (Ambar)", "Novembro (Bronze)",
    "Dezembro (Carmesim)", "Azul Classico", "Grafite"
};
static const char *kThemeNamesDe[15] = {
    "Auto (PS3-Monat)", "Januar (Silber)", "Februar (Gold)", "Maerz (Gruen)",
    "April (Sakura)", "Mai (Smaragd)", "Juni (Violett)", "Juli (Cyan)",
    "August (Koenigsblau)", "September (Indigo)", "Oktober (Bernstein)", "November (Bronze)",
    "Dezember (Karmesin)", "Klassisch Blau", "Graphit"
};
static const char *kThemeNamesIt[15] = {
    "Auto (Mese PS3)", "Gennaio (Argento)", "Febbraio (Oro)", "Marzo (Verde)",
    "Aprile (Sakura)", "Maggio (Smeraldo)", "Giugno (Viola)", "Luglio (Ciano)",
    "Agosto (Blu Reale)", "Settembre (Indaco)", "Ottobre (Ambra)", "Novembre (Bronzo)",
    "Dicembre (Cremisi)", "Blu Classico", "Grafite"
};
static const char *kThemeNamesNl[15] = {
    "Auto (PS3-maand)", "Januari (Zilver)", "Februari (Goud)", "Maart (Groen)",
    "April (Sakura)", "Mei (Smaragd)", "Juni (Violet)", "Juli (Cyaan)",
    "Augustus (Koningsblauw)", "September (Indigo)", "Oktober (Amber)", "November (Brons)",
    "December (Karmozijn)", "Klassiek Blauw", "Grafiet"
};

const char *i18n_theme_name(int theme_mode) {
    if (theme_mode < 0 || theme_mode >= 15) theme_mode = 0;
    switch (g_lang) {
        case LANG_FR: return kThemeNamesFr[theme_mode];
        case LANG_ES: return kThemeNamesEs[theme_mode];
        case LANG_PT: return kThemeNamesPt[theme_mode];
        case LANG_DE: return kThemeNamesDe[theme_mode];
        case LANG_IT: return kThemeNamesIt[theme_mode];
        case LANG_NL: return kThemeNamesNl[theme_mode];
        case LANG_EN:
        default:      return kThemeNamesEn[theme_mode];
    }
}
