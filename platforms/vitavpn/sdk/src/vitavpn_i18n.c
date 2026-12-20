#include "vitavpn/i18n.h"

static VvpnLang g_lang = VVPN_LANG_EN;

static const char *const g_codes[VVPN_LANG_COUNT] = { "en", "fr", "pt", "es" };

static const char *const g_strings[VVPN_LANG_COUNT][VVPN_STR_COUNT] = {
    {
        "VitaVPN  -  100% Standalone PS Vita VPN",
        "Native Tailscale ts2021 + WireGuard: ZERO PC or phone required after setup!",
        "Status: INSTALLED",
        "Status: NOT INSTALLED",
        "Which VPN would you like to install?",
        "Tailscale  (100% Standalone - Google / GitHub / Apple)",
        "Built-in ts2021 Noise_IK + WireGuard: official Tailscale QR, ZERO PC after login!",
        "ProtonVPN / WireGuard  (100% Standalone on Vita)",
        "Native WireGuard engine in vitavpn.suprx: ZERO PC or phone needed after setup!",
        "Install ProtonVPN + Tailscale  (Recommended)",
        "Installs plugins & opens Tailscale login (switch anytime in Settings -> Network -> VPN)",
        "ProtonVPN / WireGuard QR Portal  (paste .conf)",
        "Opens http://<vita>:8099 to paste your WireGuard .conf from your phone",
        "Uninstall VitaVPN",
        "Removes vitavpn.suprx and the Settings -> Network -> VPN menu",
        "VitaVPN  -  ProtonVPN / WireGuard (QR)",
        "VitaVPN  -  100% Standalone Tailscale (OAuth)",
        "One-time ProtonVPN / WireGuard setup",
        "1. Scan this QR Code with your phone (same Wi-Fi).",
        "2. Paste your WireGuard .conf (ProtonVPN, Mullvad, NordLynx...).",
        "3. Close your phone! Press SQUARE to test the WireGuard handshake.",
        "Waiting for a WireGuard .conf pasted from your phone",
        "WIREGUARD HANDSHAKE OK (100% standalone!)",
        "No WireGuard reply. Check your .conf PrivateKey / PublicKey / Endpoint.",
        "Official Tailscale QR (OAuth)",
        "1. Scan this QR Code with your phone.",
        "2. Sign in with Google, GitHub, Apple, or Microsoft.",
        "3. Tap 'Connect': PS Vita receives its 100.x IP & peers automatically!",
        "Waiting for Tailscale approval (Followup active)...",
        "Once approved, your phone is NEVER needed again.",
        "Encrypted Noise_IK handshake with controlplane.tailscale.com...",
        "TAILSCALE ACTIVE",
        "Synced Tailnet devices - D-Pad: select, SQUARE: test WireGuard, TRIANGLE: re-sync:",
        "Press TRIANGLE to sign in with Google / GitHub / Apple.",
        "START: Reboot -> Settings -> Network -> VPN",
        "D-Pad: Select   X: Install   SELECT: Lang (EN/FR/PT/ES)   START: Reboot   O: Exit",
        "SQUARE: Test WireGuard   SELECT: Lang   START: Reboot   O: Back",
        "TRIANGLE: Sync Tailscale   SQUARE: Test WireGuard   SELECT: Lang   START: Reboot   O: Back",
        "VPN",
        "Enable VPN",
        "Choose VPN",
        "Tailscale Sign In (Google / GitHub / Apple)",
        "Configure ProtonVPN / WireGuard (QR)",
        "Advanced Options",
        "Bypass Local Network (LAN)",
        "Failed to copy to ur0:tai/ (enable Unsafe Homebrew in HENkaku Settings).",
        "VitaVPN uninstalled from ur0:tai/. Press START to reboot.",
        "English"
    },
    {
        "VitaVPN  -  VPN 100% Autonome PS Vita",
        "Tailscale ts2021 + WireGuard natifs : ZERO PC ni telephone requis apres setup !",
        "Statut : INSTALLE",
        "Statut : NON INSTALLE",
        "Quel VPN voulez-vous installer ?",
        "Tailscale  (100% Autonome - Google / GitHub / Apple)",
        "Client ts2021 Noise_IK + WireGuard embarque : QR officiel Tailscale, ZERO PC apres login !",
        "ProtonVPN / WireGuard  (100% Autonome sur la Vita)",
        "Moteur WireGuard natif dans vitavpn.suprx : ZERO PC ni tel apres configuration !",
        "Installer ProtonVPN + Tailscale  (Recommande)",
        "Installe les plugins et ouvre Tailscale (bascule dans Parametres -> Reseau -> VPN)",
        "Portail QR ProtonVPN / WireGuard  (coller .conf)",
        "Ouvre http://<vita>:8099 pour coller votre .conf WireGuard depuis votre tel",
        "Desinstaller VitaVPN",
        "Retire vitavpn.suprx et le menu Parametres -> Reseau -> VPN",
        "VitaVPN  -  ProtonVPN / WireGuard (QR)",
        "VitaVPN  -  Tailscale 100% Autonome (OAuth)",
        "Configuration unique ProtonVPN / WireGuard",
        "1. Scannez ce QR Code avec votre telephone (meme Wi-Fi).",
        "2. Collez votre .conf WireGuard (ProtonVPN, Mullvad, NordLynx...).",
        "3. Fermez votre tel ! Appuyez sur CARRE pour tester le handshake.",
        "En attente d'une config WireGuard (.conf) collee depuis votre telephone",
        "HANDSHAKE WIREGUARD OK (100% autonome !)",
        "Pas de reponse WireGuard. Verifiez PrivateKey / PublicKey / Endpoint.",
        "QR Officiel Tailscale (OAuth)",
        "1. Scannez ce QR Code avec votre telephone.",
        "2. Connectez-vous avec Google, GitHub, Apple ou Microsoft.",
        "3. Cliquez 'Connect' : la PS Vita recoit son IP 100.x et ses peers !",
        "En attente de validation Tailscale (Followup actif)...",
        "Une fois valide, votre telephone n'est PLUS JAMAIS necessaire.",
        "Negociation Noise_IK chiffree avec controlplane.tailscale.com...",
        "TAILSCALE ACTIF",
        "Appareils Tailnet synchronises - D-Pad: choisir, CARRE: tester WG, TRIANGLE: re-sync :",
        "Appuyez sur TRIANGLE pour connecter Google / GitHub / Apple.",
        "START : Redemarrer -> Parametres -> Reseau -> VPN",
        "D-Pad: Choisir   X: Installer   SELECT: Langue (FR)   START: Redemarrer   O: Quitter",
        "CARRE: Test WireGuard   SELECT: Langue   START: Redemarrer   O: Retour",
        "TRIANGLE: Sync Tailscale   CARRE: Test WireGuard   SELECT: Langue   START: Redemarrer   O: Retour",
        "VPN",
        "Activer le VPN",
        "Choisir VPN",
        "Connexion Tailscale (Google / GitHub / Apple)",
        "Configurer ProtonVPN / WireGuard (QR)",
        "Options avancees",
        "Ignorer le reseau local (LAN)",
        "Erreur copie ur0:tai/ (activez Unsafe Homebrew dans HENkaku).",
        "VitaVPN desinstalle de ur0:tai/. Appuyez sur START pour redemarrer.",
        "Francais"
    },
    {
        "VitaVPN  -  VPN 100% Autonomo PS Vita",
        "Tailscale ts2021 + WireGuard nativos: ZERO PC ou telemovel apos configuracao!",
        "Estado: INSTALADO",
        "Estado: NAO INSTALADO",
        "Qual VPN deseja instalar?",
        "Tailscale  (100% Autonomo - Google / GitHub / Apple)",
        "Cliente ts2021 Noise_IK + WireGuard nativo: QR oficial Tailscale, ZERO PC apos login!",
        "ProtonVPN / WireGuard  (100% Autonomo na Vita)",
        "Motor WireGuard nativo em vitavpn.suprx: ZERO PC ou telemovel apos configurar!",
        "Instalar ProtonVPN + Tailscale  (Recomendado)",
        "Instala os plugins e abre Tailscale (troque em Definicoes -> Rede -> VPN)",
        "Portal QR ProtonVPN / WireGuard  (colar .conf)",
        "Abre http://<vita>:8099 para colar o seu .conf WireGuard pelo telemovel",
        "Desinstalar VitaVPN",
        "Remove vitavpn.suprx e o menu Definicoes -> Rede -> VPN",
        "VitaVPN  -  ProtonVPN / WireGuard (QR)",
        "VitaVPN  -  Tailscale 100% Autonomo (OAuth)",
        "Configuracao unica ProtonVPN / WireGuard",
        "1. Leia este QR Code com o seu telemovel (mesmo Wi-Fi).",
        "2. Cole o seu .conf WireGuard (ProtonVPN, Mullvad, NordLynx...).",
        "3. Feche o telemovel! Prima QUADRADO para testar o handshake WireGuard.",
        "A aguardar um ficheiro WireGuard (.conf) colado do telemovel",
        "HANDSHAKE WIREGUARD OK (100% autonomo!)",
        "Sem resposta WireGuard. Verifique PrivateKey / PublicKey / Endpoint.",
        "QR Oficial Tailscale (OAuth)",
        "1. Leia este QR Code com o seu telemovel.",
        "2. Entre com Google, GitHub, Apple ou Microsoft.",
        "3. Toque em 'Connect': a PS Vita recebe o IP 100.x e os peers automaticamente!",
        "A aguardar aprovacao Tailscale (Followup ativo)...",
        "Depois de aprovado, o telemovel NUNCA mais e necessario.",
        "Negociacao Noise_IK encriptada com controlplane.tailscale.com...",
        "TAILSCALE ATIVO",
        "Dispositivos Tailnet sincronizados - D-Pad: escolher, QUADRADO: testar WG, TRIANGULO: sync:",
        "Prima TRIANGULO para entrar com Google / GitHub / Apple.",
        "START: Reiniciar -> Definicoes -> Rede -> VPN",
        "D-Pad: Escolher   X: Instalar   SELECT: Idioma (PT)   START: Reiniciar   O: Sair",
        "QUADRADO: Testar WireGuard   SELECT: Idioma   START: Reiniciar   O: Voltar",
        "TRIANGULO: Sync Tailscale   QUADRADO: Testar WG   SELECT: Idioma   START: Reiniciar   O: Voltar",
        "VPN",
        "Ativar VPN",
        "Escolher VPN",
        "Entrar no Tailscale (Google / GitHub / Apple)",
        "Configurar ProtonVPN / WireGuard (QR)",
        "Opcoes avancadas",
        "Ignorar rede local (LAN)",
        "Erro ao copiar para ur0:tai/ (ative Unsafe Homebrew no HENkaku).",
        "VitaVPN desinstalado de ur0:tai/. Prima START para reiniciar.",
        "Portugues"
    },
    {
        "VitaVPN  -  VPN 100% Autonomo PS Vita",
        "Tailscale ts2021 + WireGuard nativos: CERO PC ni movil tras configurar!",
        "Estado: INSTALADO",
        "Estado: NO INSTALADO",
        "Que VPN deseas instalar?",
        "Tailscale  (100% Autonomo - Google / GitHub / Apple)",
        "Cliente ts2021 Noise_IK + WireGuard integrado: QR oficial Tailscale, CERO PC tras login!",
        "ProtonVPN / WireGuard  (100% Autonomo en Vita)",
        "Motor WireGuard nativo en vitavpn.suprx: CERO PC ni movil tras configurar!",
        "Instalar ProtonVPN + Tailscale  (Recomendado)",
        "Instala los plugins y abre Tailscale (cambia en Ajustes -> Red -> VPN)",
        "Portal QR ProtonVPN / WireGuard  (pegar .conf)",
        "Abre http://<vita>:8099 para pegar tu .conf WireGuard desde el movil",
        "Desinstalar VitaVPN",
        "Elimina vitavpn.suprx y el menu Ajustes -> Red -> VPN",
        "VitaVPN  -  ProtonVPN / WireGuard (QR)",
        "VitaVPN  -  Tailscale 100% Autonomo (OAuth)",
        "Configuracion unica ProtonVPN / WireGuard",
        "1. Escanea este codigo QR con tu movil (mismo Wi-Fi).",
        "2. Pega tu .conf WireGuard (ProtonVPN, Mullvad, NordLynx...).",
        "3. Cierra tu movil! Pulsa CUADRADO para probar el handshake WireGuard.",
        "Esperando un archivo WireGuard (.conf) pegado desde tu movil",
        "HANDSHAKE WIREGUARD OK (100% autonomo!)",
        "Sin respuesta WireGuard. Revisa PrivateKey / PublicKey / Endpoint.",
        "QR Oficial Tailscale (OAuth)",
        "1. Escanea este codigo QR con tu movil.",
        "2. Inicia sesion con Google, GitHub, Apple o Microsoft.",
        "3. Pulsa 'Connect': la PS Vita recibe su IP 100.x y sus peers automaticamente!",
        "Esperando aprobacion de Tailscale (Followup activo)...",
        "Una vez aprobado, tu movil NO volvera a hacer falta.",
        "Negociacion Noise_IK cifrada con controlplane.tailscale.com...",
        "TAILSCALE ACTIVO",
        "Dispositivos Tailnet sincronizados - D-Pad: elegir, CUADRADO: probar WG, TRIANGULO: sync:",
        "Pulsa TRIANGULO para iniciar sesion con Google / GitHub / Apple.",
        "START: Reiniciar -> Ajustes -> Red -> VPN",
        "D-Pad: Elegir   X: Instalar   SELECT: Idioma (ES)   START: Reiniciar   O: Salir",
        "CUADRADO: Probar WireGuard   SELECT: Idioma   START: Reiniciar   O: Volver",
        "TRIANGULO: Sync Tailscale   CUADRADO: Probar WG   SELECT: Idioma   START: Reiniciar   O: Volver",
        "VPN",
        "Activar VPN",
        "Elegir VPN",
        "Iniciar Tailscale (Google / GitHub / Apple)",
        "Configurar ProtonVPN / WireGuard (QR)",
        "Opciones avanzadas",
        "Omitir red local (LAN)",
        "Error al copiar en ur0:tai/ (activa Unsafe Homebrew en HENkaku).",
        "VitaVPN desinstalado de ur0:tai/. Pulsa START para reiniciar.",
        "Espanol"
    }
};

void vvpn_i18n_set_lang(VvpnLang lang) {
    if ((unsigned)lang < (unsigned)VVPN_LANG_COUNT) g_lang = lang;
}

VvpnLang vvpn_i18n_get_lang(void) {
    return g_lang;
}

VvpnLang vvpn_i18n_next_lang(void) {
    g_lang = (VvpnLang)(((unsigned)g_lang + 1u) % (unsigned)VVPN_LANG_COUNT);
    return g_lang;
}

static char ilow(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

VvpnLang vvpn_i18n_from_code(const char *iso2) {
    if (!iso2 || !iso2[0] || !iso2[1]) return VVPN_LANG_EN;
    char a = ilow(iso2[0]), b = ilow(iso2[1]);
    if (a == 'f' && b == 'r') return VVPN_LANG_FR;
    if (a == 'p' && b == 't') return VVPN_LANG_PT;
    if (a == 'e' && b == 's') return VVPN_LANG_ES;
    return VVPN_LANG_EN;
}

VvpnLang vvpn_i18n_from_vita_syslang(int sce_sys_lang) {
    if (sce_sys_lang == 2) return VVPN_LANG_FR;
    if (sce_sys_lang == 3) return VVPN_LANG_ES;
    if (sce_sys_lang == 7 || sce_sys_lang == 17) return VVPN_LANG_PT;
    return VVPN_LANG_EN;
}

const char *vvpn_i18n_lang_code(VvpnLang lang) {
    if ((unsigned)lang >= (unsigned)VVPN_LANG_COUNT) return "en";
    return g_codes[lang];
}

const char *vvpn_tr_lang(VvpnLang lang, VvpnStrId id) {
    if ((unsigned)lang >= (unsigned)VVPN_LANG_COUNT) lang = VVPN_LANG_EN;
    if ((unsigned)id >= (unsigned)VVPN_STR_COUNT) return "";
    return g_strings[lang][id];
}

const char *vvpn_tr(VvpnStrId id) {
    return vvpn_tr_lang(g_lang, id);
}
