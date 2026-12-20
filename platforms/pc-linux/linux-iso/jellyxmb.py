#!/usr/bin/env python3
import cairo
import gi
import json
import math
import os
import random
import subprocess
import sys
import threading
import time
import urllib.request
from datetime import datetime

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
gi.require_version("GdkPixbuf", "2.0")
from gi.repository import Gdk, GLib, Gtk

VW, VH = 1920.0, 1080.0
ASSET_ROOT = "/usr/local/share/jellyxmb/assets"
if not os.path.isdir(ASSET_ROOT):
    ASSET_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../../../assets"))

CFG_DIR = os.path.expanduser("~/.config/jellyxmb")
CFG_PATH = os.path.join(CFG_DIR, "config.json")

PALETTES = [
    (20, 68, 142, 8, 24, 66, 155, 208, 255),
    (112, 122, 134, 48, 54, 64, 220, 230, 245),
    (154, 132, 32, 76, 60, 12, 255, 232, 140),
    (58, 138, 48, 22, 68, 24, 175, 245, 165),
    (166, 72, 114, 82, 26, 56, 255, 190, 220),
    (22, 126, 78, 8, 56, 38, 145, 245, 200),
    (98, 58, 154, 42, 20, 78, 210, 175, 255),
    (24, 136, 166, 8, 60, 86, 155, 238, 255),
    (22, 76, 168, 8, 30, 86, 155, 205, 255),
    (68, 52, 148, 28, 18, 74, 185, 172, 255),
    (168, 114, 28, 84, 48, 10, 255, 215, 135),
    (118, 74, 44, 54, 30, 16, 235, 190, 155),
    (148, 26, 38, 68, 8, 16, 255, 160, 172),
    (20, 68, 142, 8, 24, 66, 155, 208, 255),
    (46, 50, 58, 16, 18, 22, 195, 205, 220),
]

LANGS = [
    ("en", "English"),
    ("fr", "Français"),
    ("es", "Español"),
    ("pt", "Português"),
    ("de", "Deutsch"),
    ("it", "Italiano"),
    ("nl", "Nederlands"),
]

I18N = {
    "en": {
        "cat_srv": "Server", "cat_res": "Resume", "cat_mov": "Movies", "cat_tv": "TV Shows",
        "cat_mus": "Music", "cat_set": "Settings", "offline": "Offline", "none": "(none)",
        "auth_ok": "Authenticated", "auth_no": "Not signed in", "on": "On", "off": "Off",
        "yes": "Yes", "no": "No", "local": "Local SSD / SD",
        "srv_conn": "Connect / Refresh Jellyfin",
        "srv_conn_ov": "Test Jellyfin connection and reload your libraries.",
        "srv_rec": "Configure Server (Safe Mode)", "srv_rec_sub": "URL, credentials & language",
        "srv_rec_ov": "Configure server address, account and display language.",
        "srv_user": "Active user",
        "srv_inst": "Install JellyXMBOS to SSD / SD (5 Go + Data)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Writable User Partition",
        "srv_inst_ov": "Install JellyXMBOS onto SSD, NVMe, SD or USB with persistent user storage.",
        "srv_kde": "Return to KDE Desktop", "srv_kde_sub": "Exit JellyXMB fullscreen to KDE Plasma",
        "srv_kde_ov": "Relaunch JellyXMB anytime from the KDE desktop icon.",
        "set_lang": "Language", "set_lang_sub": "Press Enter to cycle 7 languages",
        "set_theme": "XMB Theme", "set_theme_sub": "Auto monthly or fixed PS3 color",
        "set_snd": "XMB Sounds", "set_snd_sub": "PS3 navigation audio",
        "set_dp": "Direct Play (1080p)", "set_dp_sub": "Hardware direct playback when compatible",
        "set_br": "Max Bitrate", "set_br_sub": "1080p streaming ceiling",
        "vis_demo": "PS3 Visualizers (1080p Demo)", "vis_sub": "Gaia HD  |  Canyon  |  XMB Ribbons",
        "vis_ov": "Full 1080p PS3 music visualizers.",
        "warn1": "WARNING: The developer of this client does not condone piracy.",
        "warn2": "However, you are legally warned that you are about to enjoy this app way too much.",
        "press_cont": "Press Enter to continue",
        "rec_title": "JellyXMB Safe Mode  -  Jellyfin Server Setup",
        "rec_url": "1.  Jellyfin Server URL:   ", "rec_user": "2.  Username:   ",
        "rec_pass": "3.  Password:   ", "rec_lang": "4.  Language:   ",
        "rec_test": "5.  Test Connection & Save", "rec_go": "6.  Continue to JellyXMB XMB",
        "hint": "Enter: Select   |   Esc: Back   |   F5: Refresh   |   F11: Fullscreen   |   KDE Plasma 1080p",
        "vis_hint": "Visualizer: {}  (Left/Right, Esc=Back)",
        "toast_ok": "Connected: {}", "toast_err": "Offline: {}", "toast_no_player": "No video player found",
        "back_item": ".. Back", "themes": [
            "Auto (Monthly)", "January - Silver", "February - Gold", "March - Spring",
            "April - Sakura", "May - Emerald", "June - Violet", "July - Cyan",
            "August - Royal Blue", "September - Indigo", "October - Amber", "November - Bronze",
            "December - Crimson", "Classic PS3 Blue", "Graphite",
        ],
    },
    "fr": {
        "cat_srv": "Serveur", "cat_res": "Reprendre", "cat_mov": "Films", "cat_tv": "Séries",
        "cat_mus": "Musique", "cat_set": "Paramètres", "offline": "Hors ligne", "none": "(aucun)",
        "auth_ok": "Authentifié", "auth_no": "Non connecté", "on": "Activés", "off": "Désactivés",
        "yes": "Oui", "no": "Non", "local": "SSD / SD local",
        "srv_conn": "Connexion / Actualiser Jellyfin",
        "srv_conn_ov": "Teste la connexion Jellyfin et recharge vos bibliothèques.",
        "srv_rec": "Configurer le serveur (Mode Recovery)", "srv_rec_sub": "URL, identifiants et langue",
        "srv_rec_ov": "Configure l'adresse du serveur, le compte et la langue.",
        "srv_user": "Utilisateur actif",
        "srv_inst": "Installer JellyXMBOS sur SSD / SD (5 Go + Data)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Partition Utilisateur",
        "srv_inst_ov": "Installe JellyXMBOS sur SSD, NVMe, SD ou USB avec partition utilisateur modifiable.",
        "srv_kde": "Retour au bureau KDE", "srv_kde_sub": "Quitter le plein écran vers KDE Plasma",
        "srv_kde_ov": "Relancez JellyXMB à tout moment depuis l'icône sur le bureau KDE.",
        "set_lang": "Langue", "set_lang_sub": "Appuyez sur Entrée pour choisir parmi 7 langues",
        "set_theme": "Thème XMB", "set_theme_sub": "Auto mensuel ou couleur PS3 fixe",
        "set_snd": "Sons XMB", "set_snd_sub": "Effets sonores PS3",
        "set_dp": "Lecture directe (1080p)", "set_dp_sub": "Lecture matérielle directe si compatible",
        "set_br": "Débit max", "set_br_sub": "Plafond de streaming 1080p",
        "vis_demo": "Visualiseurs PS3 (Démo 1080p)", "vis_sub": "Gaia HD  |  Canyon  |  Rubans XMB",
        "vis_ov": "Visualiseurs audio PS3 en 1080p.",
        "warn1": "AVERTISSEMENT : Le développeur de ce client ne cautionne pas le piratage.",
        "warn2": "Vous êtes légalement prévenu que vous allez beaucoup trop aimer cette application.",
        "press_cont": "Appuyez sur Entrée pour continuer",
        "rec_title": "Mode sans échec JellyXMB  -  Configuration Jellyfin",
        "rec_url": "1.  URL du serveur Jellyfin :   ", "rec_user": "2.  Nom d'utilisateur :   ",
        "rec_pass": "3.  Mot de passe :   ", "rec_lang": "4.  Langue :   ",
        "rec_test": "5.  Tester la connexion et enregistrer", "rec_go": "6.  Continuer vers le XMB JellyXMB",
        "hint": "Entrée : Sélectionner   |   Échap : Retour   |   F5 : Actualiser   |   F11 : Plein écran   |   KDE Plasma 1080p",
        "vis_hint": "Visualiseur : {}  (Gauche/Droite, Échap=Retour)",
        "toast_ok": "Connecté : {}", "toast_err": "Hors ligne : {}", "toast_no_player": "Aucun lecteur vidéo trouvé",
        "back_item": ".. Retour", "themes": [
            "Auto (Mensuel)", "Janvier - Argent", "Février - Or", "Mars - Printemps",
            "Avril - Sakura", "Mai - Émeraude", "Juin - Violet", "Juillet - Cyan",
            "Août - Bleu Royal", "Septembre - Indigo", "Octobre - Ambre", "Novembre - Bronze",
            "Décembre - Carmin", "Bleu PS3 Classique", "Graphite",
        ],
    },
    "es": {
        "cat_srv": "Servidor", "cat_res": "Reanudar", "cat_mov": "Películas", "cat_tv": "Series",
        "cat_mus": "Música", "cat_set": "Ajustes", "offline": "Sin conexión", "none": "(ninguno)",
        "auth_ok": "Autenticado", "auth_no": "Sin sesión", "on": "Activado", "off": "Desactivado",
        "yes": "Sí", "no": "No", "local": "SSD / SD local",
        "srv_conn": "Conectar / Actualizar Jellyfin",
        "srv_conn_ov": "Prueba la conexión Jellyfin y recarga tus bibliotecas.",
        "srv_rec": "Configurar servidor (Modo seguro)", "srv_rec_sub": "URL, credenciales e idioma",
        "srv_rec_ov": "Configura la dirección del servidor, cuenta e idioma.",
        "srv_user": "Usuario activo",
        "srv_inst": "Instalar JellyXMBOS en SSD / SD (5 Go + Datos)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Partición de usuario",
        "srv_inst_ov": "Instala JellyXMBOS en SSD, NVMe, SD o USB con partición modificable.",
        "srv_kde": "Volver al escritorio KDE", "srv_kde_sub": "Salir de pantalla completa a KDE Plasma",
        "srv_kde_ov": "Relanza JellyXMB en cualquier momento desde el icono del escritorio.",
        "set_lang": "Idioma", "set_lang_sub": "Pulsa Intro para cambiar entre 7 idiomas",
        "set_theme": "Tema XMB", "set_theme_sub": "Mensual automático o color PS3 fijo",
        "set_snd": "Sonidos XMB", "set_snd_sub": "Audio de navegación PS3",
        "set_dp": "Reproducción directa (1080p)", "set_dp_sub": "Reproducción por hardware cuando sea compatible",
        "set_br": "Tasa máxima", "set_br_sub": "Límite de streaming 1080p",
        "vis_demo": "Visualizadores PS3 (Demo 1080p)", "vis_sub": "Gaia HD  |  Canyon  |  Cintas XMB",
        "vis_ov": "Visualizadores musicales PS3 en 1080p.",
        "warn1": "AVISO: El desarrollador de este cliente no aprueba la piratería.",
        "warn2": "Quedas legalmente avisado de que vas a disfrutar demasiado esta aplicación.",
        "press_cont": "Pulsa Intro para continuar",
        "rec_title": "Modo seguro JellyXMB  -  Servidor Jellyfin",
        "rec_url": "1.  URL del servidor Jellyfin:   ", "rec_user": "2.  Usuario:   ",
        "rec_pass": "3.  Contraseña:   ", "rec_lang": "4.  Idioma:   ",
        "rec_test": "5.  Probar conexión y guardar", "rec_go": "6.  Continuar a JellyXMB XMB",
        "hint": "Intro: Seleccionar   |   Esc: Atrás   |   F5: Actualizar   |   F11: Pantalla completa   |   KDE Plasma 1080p",
        "vis_hint": "Visualizador: {}  (Izq/Der, Esc=Atrás)",
        "toast_ok": "Conectado: {}", "toast_err": "Sin conexión: {}", "toast_no_player": "No se encontró reproductor",
        "back_item": ".. Atrás", "themes": [
            "Auto (Mensual)", "Enero - Plata", "Febrero - Oro", "Marzo - Primavera",
            "Abril - Sakura", "Mayo - Esmeralda", "Junio - Violeta", "Julio - Cian",
            "Agosto - Azul Real", "Septiembre - Índigo", "Octubre - Ámbar", "Noviembre - Bronce",
            "Diciembre - Carmesí", "Azul PS3 Clásico", "Grafito",
        ],
    },
    "pt": {
        "cat_srv": "Servidor", "cat_res": "Retomar", "cat_mov": "Filmes", "cat_tv": "Séries",
        "cat_mus": "Música", "cat_set": "Definições", "offline": "Offline", "none": "(nenhum)",
        "auth_ok": "Autenticado", "auth_no": "Não autenticado", "on": "Ligado", "off": "Desligado",
        "yes": "Sim", "no": "Não", "local": "SSD / SD local",
        "srv_conn": "Ligar / Atualizar Jellyfin",
        "srv_conn_ov": "Testa a ligação Jellyfin e recarrega as bibliotecas.",
        "srv_rec": "Configurar servidor (Modo de segurança)", "srv_rec_sub": "URL, credenciais e idioma",
        "srv_rec_ov": "Configura o endereço do servidor, conta e idioma.",
        "srv_user": "Utilizador ativo",
        "srv_inst": "Instalar JellyXMBOS em SSD / SD (5 Go + Dados)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Partição de utilizador",
        "srv_inst_ov": "Instala JellyXMBOS em SSD, NVMe, SD ou USB com partição editável.",
        "srv_kde": "Voltar ao ambiente KDE", "srv_kde_sub": "Sair de ecrã inteiro para o KDE Plasma",
        "srv_kde_ov": "Abra o JellyXMB a qualquer momento pelo ícone no ambiente de trabalho.",
        "set_lang": "Idioma", "set_lang_sub": "Prima Enter para alternar entre 7 idiomas",
        "set_theme": "Tema XMB", "set_theme_sub": "Mensal automático ou cor PS3 fixa",
        "set_snd": "Sons XMB", "set_snd_sub": "Áudio de navegação PS3",
        "set_dp": "Reprodução direta (1080p)", "set_dp_sub": "Reprodução direta por hardware",
        "set_br": "Taxa máxima", "set_br_sub": "Limite de streaming 1080p",
        "vis_demo": "Visualizadores PS3 (Demo 1080p)", "vis_sub": "Gaia HD  |  Canyon  |  Fitas XMB",
        "vis_ov": "Visualizadores musicais PS3 em 1080p.",
        "warn1": "AVISO: O programador deste cliente não apoia a pirataria.",
        "warn2": "Está legalmente avisado de que vai gostar demasiado desta aplicação.",
        "press_cont": "Prima Enter para continuar",
        "rec_title": "Modo de segurança JellyXMB  -  Servidor Jellyfin",
        "rec_url": "1.  URL do servidor Jellyfin:   ", "rec_user": "2.  Utilizador:   ",
        "rec_pass": "3.  Palavra-passe:   ", "rec_lang": "4.  Idioma:   ",
        "rec_test": "5.  Testar ligação e guardar", "rec_go": "6.  Continuar para o JellyXMB XMB",
        "hint": "Enter: Selecionar   |   Esc: Voltar   |   F5: Atualizar   |   F11: Ecrã inteiro   |   KDE Plasma 1080p",
        "vis_hint": "Visualizador: {}  (Esq/Dir, Esc=Voltar)",
        "toast_ok": "Ligado: {}", "toast_err": "Offline: {}", "toast_no_player": "Nenhum leitor de vídeo encontrado",
        "back_item": ".. Voltar", "themes": [
            "Auto (Mensal)", "Janeiro - Prata", "Fevereiro - Ouro", "Março - Primavera",
            "Abril - Sakura", "Maio - Esmeralda", "Junho - Violeta", "Julho - Ciano",
            "Agosto - Azul Real", "Setembro - Índigo", "Outubro - Âmbar", "Novembro - Bronze",
            "Dezembro - Carmesim", "Azul PS3 Clássico", "Grafite",
        ],
    },
    "de": {
        "cat_srv": "Server", "cat_res": "Fortsetzen", "cat_mov": "Filme", "cat_tv": "Serien",
        "cat_mus": "Musik", "cat_set": "Einstellungen", "offline": "Offline", "none": "(keine)",
        "auth_ok": "Angemeldet", "auth_no": "Nicht angemeldet", "on": "An", "off": "Aus",
        "yes": "Ja", "no": "Nein", "local": "Lokale SSD / SD",
        "srv_conn": "Jellyfin verbinden / aktualisieren",
        "srv_conn_ov": "Testet die Jellyfin-Verbindung und lädt Bibliotheken neu.",
        "srv_rec": "Server einrichten (Abgesicherter Modus)", "srv_rec_sub": "URL, Zugangsdaten & Sprache",
        "srv_rec_ov": "Konfiguriert Serveradresse, Konto und Anzeigesprache.",
        "srv_user": "Aktiver Benutzer",
        "srv_inst": "JellyXMBOS auf SSD / SD installieren (5 Go + Daten)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Schreibbare Benutzerpartition",
        "srv_inst_ov": "Installiert JellyXMBOS auf SSD, NVMe, SD oder USB mit Benutzerpartition.",
        "srv_kde": "Zum KDE-Desktop zurückkehren", "srv_kde_sub": "Vollbild zu KDE Plasma verlassen",
        "srv_kde_ov": "JellyXMB jederzeit über das KDE-Desktop-Symbol neu starten.",
        "set_lang": "Sprache", "set_lang_sub": "Enter drücken um zwischen 7 Sprachen zu wechseln",
        "set_theme": "XMB-Design", "set_theme_sub": "Monatlich automatisch oder feste PS3-Farbe",
        "set_snd": "XMB-Töne", "set_snd_sub": "PS3-Navigationssounds",
        "set_dp": "Direktwiedergabe (1080p)", "set_dp_sub": "Hardware-Direktwiedergabe falls kompatibel",
        "set_br": "Max. Bitrate", "set_br_sub": "1080p-Streaming-Limit",
        "vis_demo": "PS3-Visualisierungen (1080p Demo)", "vis_sub": "Gaia HD  |  Canyon  |  XMB-Bänder",
        "vis_ov": "PS3-Musikvisualisierungen in 1080p.",
        "warn1": "WARNUNG: Der Entwickler dieses Clients billigt keine Piraterie.",
        "warn2": "Du wirst jedoch gewarnt, dass dir diese App viel zu sehr gefallen wird.",
        "press_cont": "Enter drücken zum Fortfahren",
        "rec_title": "JellyXMB Sicherheitsmodus  -  Jellyfin-Einrichtung",
        "rec_url": "1.  Jellyfin-Server-URL:   ", "rec_user": "2.  Benutzername:   ",
        "rec_pass": "3.  Passwort:   ", "rec_lang": "4.  Sprache:   ",
        "rec_test": "5.  Verbindung testen & speichern", "rec_go": "6.  Weiter zu JellyXMB XMB",
        "hint": "Enter: Auswählen   |   Esc: Zurück   |   F5: Aktualisieren   |   F11: Vollbild   |   KDE Plasma 1080p",
        "vis_hint": "Visualisierung: {}  (Links/Rechts, Esc=Zurück)",
        "toast_ok": "Verbunden: {}", "toast_err": "Offline: {}", "toast_no_player": "Kein Videoplayer gefunden",
        "back_item": ".. Zurück", "themes": [
            "Auto (Monatlich)", "Januar - Silber", "Februar - Gold", "März - Frühling",
            "April - Sakura", "Mai - Smaragd", "Juni - Violett", "Juli - Cyan",
            "August - Königsblau", "September - Indigo", "Oktober - Bernstein", "November - Bronze",
            "Dezember - Karmin", "Klassisches PS3-Blau", "Graphit",
        ],
    },
    "it": {
        "cat_srv": "Server", "cat_res": "Riprendi", "cat_mov": "Film", "cat_tv": "Serie TV",
        "cat_mus": "Musica", "cat_set": "Impostazioni", "offline": "Offline", "none": "(nessuno)",
        "auth_ok": "Autenticato", "auth_no": "Non connesso", "on": "Attivi", "off": "Disattivi",
        "yes": "Sì", "no": "No", "local": "SSD / SD locale",
        "srv_conn": "Connetti / Aggiorna Jellyfin",
        "srv_conn_ov": "Verifica la connessione Jellyfin e ricarica le librerie.",
        "srv_rec": "Configura server (Modalità provvisoria)", "srv_rec_sub": "URL, credenziali e lingua",
        "srv_rec_ov": "Configura l'indirizzo del server, account e lingua.",
        "srv_user": "Utente attivo",
        "srv_inst": "Installa JellyXMBOS su SSD / SD (5 Go + Dati)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Partizione utente",
        "srv_inst_ov": "Installa JellyXMBOS su SSD, NVMe, SD o USB con partizione utente.",
        "srv_kde": "Torna al desktop KDE", "srv_kde_sub": "Esci dallo schermo intero verso KDE Plasma",
        "srv_kde_ov": "Rilancia JellyXMB in qualsiasi momento dall'icona sul desktop.",
        "set_lang": "Lingua", "set_lang_sub": "Premi Invio per cambiare tra 7 lingue",
        "set_theme": "Tema XMB", "set_theme_sub": "Mensile automatico o colore PS3 fisso",
        "set_snd": "Suoni XMB", "set_snd_sub": "Audio di navigazione PS3",
        "set_dp": "Riproduzione diretta (1080p)", "set_dp_sub": "Riproduzione hardware diretta",
        "set_br": "Bitrate massimo", "set_br_sub": "Limite streaming 1080p",
        "vis_demo": "Visualizzatori PS3 (Demo 1080p)", "vis_sub": "Gaia HD  |  Canyon  |  Nastri XMB",
        "vis_ov": "Visualizzatori musicali PS3 in 1080p.",
        "warn1": "AVVISO: Lo sviluppatore di questo client non approva la pirateria.",
        "warn2": "Sei tuttavia legalmente avvisato che questa app ti piacerà fin troppo.",
        "press_cont": "Premi Invio per continuare",
        "rec_title": "Modalità provvisoria JellyXMB  -  Server Jellyfin",
        "rec_url": "1.  URL server Jellyfin:   ", "rec_user": "2.  Nome utente:   ",
        "rec_pass": "3.  Password:   ", "rec_lang": "4.  Lingua:   ",
        "rec_test": "5.  Testa connessione e salva", "rec_go": "6.  Continua a JellyXMB XMB",
        "hint": "Invio: Seleziona   |   Esc: Indietro   |   F5: Aggiorna   |   F11: Schermo intero   |   KDE Plasma 1080p",
        "vis_hint": "Visualizzatore: {}  (Sin/Des, Esc=Indietro)",
        "toast_ok": "Connesso: {}", "toast_err": "Offline: {}", "toast_no_player": "Nessun lettore video trovato",
        "back_item": ".. Indietro", "themes": [
            "Auto (Mensile)", "Gennaio - Argento", "Febbraio - Oro", "Marzo - Primavera",
            "Aprile - Sakura", "Maggio - Smeraldo", "Giugno - Viola", "Luglio - Ciano",
            "Agosto - Blu Reale", "Settembre - Indaco", "Ottobre - Ambra", "Novembre - Bronzo",
            "Dicembre - Cremisi", "Blu PS3 Classico", "Grafite",
        ],
    },
    "nl": {
        "cat_srv": "Server", "cat_res": "Hervatten", "cat_mov": "Films", "cat_tv": "Series",
        "cat_mus": "Muziek", "cat_set": "Instellingen", "offline": "Offline", "none": "(geen)",
        "auth_ok": "Ingelogd", "auth_no": "Niet ingelogd", "on": "Aan", "off": "Uit",
        "yes": "Ja", "no": "Nee", "local": "Lokale SSD / SD",
        "srv_conn": "Jellyfin verbinden / vernieuwen",
        "srv_conn_ov": "Test de Jellyfin-verbinding en herlaad je bibliotheken.",
        "srv_rec": "Server instellen (Veilige modus)", "srv_rec_sub": "URL, inloggegevens & taal",
        "srv_rec_ov": "Stel serveradres, account en weergavetaal in.",
        "srv_user": "Actieve gebruiker",
        "srv_inst": "JellyXMBOS op SSD / SD installeren (5 Go + Data)",
        "srv_inst_sub": "1 Go EFI + 4 Go OS + Beschrijfbare gebruikerspartitie",
        "srv_inst_ov": "Installeert JellyXMBOS op SSD, NVMe, SD of USB met gebruikersopslag.",
        "srv_kde": "Terug naar KDE-bureaublad", "srv_kde_sub": "Volledig scherm verlaten naar KDE Plasma",
        "srv_kde_ov": "Start JellyXMB op elk moment opnieuw via het bureaubladpictogram.",
        "set_lang": "Taal", "set_lang_sub": "Druk op Enter om 7 talen te wisselen",
        "set_theme": "XMB-thema", "set_theme_sub": "Maandelijks automatisch of vaste PS3-kleur",
        "set_snd": "XMB-geluiden", "set_snd_sub": "PS3-navigatiegeluiden",
        "set_dp": "Direct afspelen (1080p)", "set_dp_sub": "Hardware direct afspelen indien ondersteund",
        "set_br": "Max. bitrate", "set_br_sub": "1080p-streaminglimiet",
        "vis_demo": "PS3-visualisaties (1080p Demo)", "vis_sub": "Gaia HD  |  Canyon  |  XMB-linten",
        "vis_ov": "PS3-muziekvisualisaties in 1080p.",
        "warn1": "WAARSCHUWING: De ontwikkelaar van deze client keurt piraterij niet goed.",
        "warn2": "Je bent echter gewaarschuwd dat je deze app veel te leuk gaat vinden.",
        "press_cont": "Druk op Enter om door te gaan",
        "rec_title": "JellyXMB Veilige modus  -  Jellyfin-instelling",
        "rec_url": "1.  Jellyfin-server-URL:   ", "rec_user": "2.  Gebruikersnaam:   ",
        "rec_pass": "3.  Wachtwoord:   ", "rec_lang": "4.  Taal:   ",
        "rec_test": "5.  Verbinding testen & opslaan", "rec_go": "6.  Doorgaan naar JellyXMB XMB",
        "hint": "Enter: Selecteren   |   Esc: Terug   |   F5: Vernieuwen   |   F11: Volledig scherm   |   KDE Plasma 1080p",
        "vis_hint": "Visualisatie: {}  (Links/Rechts, Esc=Terug)",
        "toast_ok": "Verbonden: {}", "toast_err": "Offline: {}", "toast_no_player": "Geen videospeler gevonden",
        "back_item": ".. Terug", "themes": [
            "Auto (Maandelijks)", "Januari - Zilver", "Februari - Goud", "Maart - Lente",
            "April - Sakura", "Mei - Smaragd", "Juni - Violet", "Juli - Cyaan",
            "Augustus - Koningsblauw", "September - Indigo", "Oktober - Amber", "November - Brons",
            "December - Karmijn", "Klassiek PS3-Blauw", "Grafiet",
        ],
    },
}


def load_cfg():
    d = {
        "server_url": "http://192.168.1.100:8096",
        "username": "",
        "password": "",
        "access_token": "",
        "user_id": "",
        "device_id": "jellyxmb-kde-1080p",
        "language": "en",
        "max_video_bitrate": 12000000,
        "theme_mode": 0,
        "enable_sounds": True,
        "prefer_direct_play": True,
        "first_boot_done": False,
    }
    try:
        with open(CFG_PATH, "r", encoding="utf-8") as f:
            d.update(json.load(f))
    except Exception:
        pass
    if d.get("language") not in I18N:
        d["language"] = "en"
    return d


def save_cfg(cfg):
    try:
        os.makedirs(CFG_DIR, exist_ok=True)
        with open(CFG_PATH, "w", encoding="utf-8") as f:
            json.dump(cfg, f)
    except Exception:
        pass


def play_wav(rel, enabled):
    if not enabled:
        return
    p = os.path.join(ASSET_ROOT, rel)
    if not os.path.isfile(p):
        return
    for cmd in (["paplay", p], ["pw-play", p], ["aplay", "-q", p]):
        try:
            subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return
        except Exception:
            pass


def load_surface(rel):
    p = os.path.join(ASSET_ROOT, rel)
    if not os.path.isfile(p):
        return None
    try:
        return cairo.ImageSurface.create_from_png(p)
    except Exception:
        return None


class JellyXMBApp(Gtk.Window):
    def __init__(self, fullscreen):
        super().__init__(title="JellyXMB 1080p")
        self.cfg = load_cfg()
        self.fullscreen_mode = fullscreen
        self.set_default_size(1280, 720)
        self.override_background_color(Gtk.StateFlags.NORMAL, Gdk.RGBA(0, 0, 0, 1))
        if fullscreen:
            self.fullscreen()

        self.da = Gtk.DrawingArea()
        self.da.connect("draw", self.on_draw)
        self.add(self.da)
        self.connect("key-press-event", self.on_key)
        self.connect("destroy", Gtk.main_quit)

        self.icons = {}
        icon_map = {
            "cat_network": "icons/xmb/cat_network.png",
            "cat_resume": "icons/xmb/icon_play_circle.png",
            "cat_movies": "icons/xmb/cat_movies.png",
            "cat_tvshows": "icons/xmb/cat_tvshows.png",
            "cat_music": "icons/xmb/cat_music.png",
            "cat_settings": "icons/xmb/cat_settings.png",
            "icon_folder": "icons/xmb/icon_folder.png",
            "icon_refresh": "icons/xmb/icon_refresh.png",
            "icon_auth": "icons/xmb/icon_auth.png",
            "icon_wrench": "icons/xmb/icon_wrench.png",
            "icon_sound": "icons/xmb/icon_sound_settings.png",
            "icon_video": "icons/xmb/icon_video_settings.png",
            "icon_power": "icons/xmb/icon_power.png",
            "jellyfin": "icons/ui/jellyfin_logo.png",
            "spark": "icons/ui/particle_spark.png",
            "gameboot": "icons/ui/gameboot_logo.png",
            "gaia_earth": "visualizers/gaia_earth.png",
            "gaia_clouds": "visualizers/gaia_clouds.png",
            "earth_disk": "visualizers/earth_disk.png",
            "canyon_nm": "visualizers/canyon_normalmap.png",
            "lines_irid": "visualizers/lines_iridescent.png",
        }
        for k, rel in icon_map.items():
            s = load_surface(rel)
            if s:
                self.icons[k] = s

        self.screen = "COLDBOOT"
        self.phase_t = 0.0
        self.wave_t = 0.0
        self.last_t = time.monotonic()
        self.clock_sec = 0
        self.clock_str = datetime.now().strftime("%d/%m  %H:%M")
        self.cur_pal = list(self.target_pal())

        self.rng = random.Random(0x56495441)
        self.particles = [self.spawn_particle(True) for _ in range(48)]

        self.connected = False
        self.srv_name = ""
        self.last_err = ""
        self.items = [[] for _ in range(6)]
        self.nav_stack = [[] for _ in range(6)]
        self.sel = [0] * 6
        self.active_cat = 0
        self.cat_scroll = 0.0
        self.item_scroll = 0.0
        self.poster_surf = None
        self.poster_id = ""
        self.poster_delay = 0
        self.toast = ""
        self.toast_t = 0.0

        self.rec_sel = 0
        self.rec_edit = False
        self.rec_first = False

        self.gb_title = ""
        self.gb_url = ""
        self.gb_item_id = ""
        self.gb_ms_id = ""
        self.gb_play_sid = ""
        self.gb_local = False

        self.mus_title = ""
        self.mus_sub = ""
        self.mus_vis = 0
        self.mus_t = 0.0

        self.ensure_user_dirs()
        self.populate_static()
        play_wav("sounds/coldboot.wav", self.cfg["enable_sounds"])
        GLib.timeout_add(16, self.on_tick)

    def L(self, key):
        return I18N.get(self.cfg.get("language", "en"), I18N["en"])[key]

    def ensure_user_dirs(self):
        base = os.path.expanduser("~/JellyXMBData")
        for sub in ("Movies", "TVShows", "Music", "Apps", "Downloads"):
            try:
                os.makedirs(os.path.join(base, sub), exist_ok=True)
            except Exception:
                pass

    def scan_local_media(self, subdir, exts, media_type):
        root = os.path.expanduser(os.path.join("~/JellyXMBData", subdir))
        out = []
        if not os.path.isdir(root):
            return out
        try:
            for fn in sorted(os.listdir(root)):
                full = os.path.join(root, fn)
                if os.path.isfile(full) and os.path.splitext(fn)[1].lower() in exts:
                    out.append({
                        "id": "local:" + full,
                        "name": os.path.splitext(fn)[0],
                        "sub": self.L("local"),
                        "ov": full,
                        "type": media_type,
                        "local_path": full,
                    })
        except Exception:
            pass
        return out

    def target_pal(self):
        m = self.cfg.get("theme_mode", 0)
        if m == 0:
            now = datetime.now()
            p = list(PALETTES[max(1, min(12, now.month))])
            if now.hour >= 21 or now.hour < 6:
                p[0] *= 0.72; p[1] *= 0.72; p[2] *= 0.72
                p[3] *= 0.65; p[4] *= 0.65; p[5] *= 0.65
            return p
        return list(PALETTES[max(1, min(len(PALETTES) - 1, m))])

    def spawn_particle(self, rx):
        d = self.rng.randint(0, 2)
        dk = 0.5 + d * 0.35
        return [
            self.rng.random() * VW if rx else -40.0 - self.rng.random() * 80.0,
            50.0 + self.rng.random() * (VH - 100.0),
            (18.0 + self.rng.random() * 34.0) * dk,
            (-12.0 - self.rng.random() * 20.0) * dk,
            (18.0 + self.rng.random() * 36.0) * dk,
            (0.20 + self.rng.random() * 0.45) * (0.65 + d * 0.18),
            self.rng.random() * 6.283,
            1.1 + self.rng.random() * 2.1,
        ]

    def populate_static(self):
        lang_name = dict(LANGS).get(self.cfg["language"], "English")
        tname = self.L("themes")[self.cfg["theme_mode"] % len(PALETTES)]
        self.items[0] = [
            {"id": "s0", "name": self.L("srv_conn"), "sub": self.cfg["server_url"], "ov": self.L("srv_conn_ov"), "type": "sys"},
            {"id": "s1", "name": self.L("srv_rec"), "sub": self.L("srv_rec_sub"), "ov": self.L("srv_rec_ov"), "type": "sys"},
            {"id": "s2", "name": f"{self.L('srv_user')}: {self.cfg['username'] or self.L('none')}", "sub": self.L("auth_ok") if self.cfg["access_token"] else self.L("auth_no"), "ov": "", "type": "sys"},
            {"id": "s3", "name": self.L("srv_inst"), "sub": self.L("srv_inst_sub"), "ov": self.L("srv_inst_ov"), "type": "sys"},
            {"id": "s4", "name": self.L("srv_kde"), "sub": self.L("srv_kde_sub"), "ov": self.L("srv_kde_ov"), "type": "sys"},
        ]
        self.items[5] = [
            {"id": "p0", "name": f"{self.L('set_lang')}: {lang_name}", "sub": self.L("set_lang_sub"), "ov": "", "type": "set"},
            {"id": "p1", "name": f"{self.L('set_theme')}: {tname}", "sub": self.L("set_theme_sub"), "ov": "", "type": "set"},
            {"id": "p2", "name": f"{self.L('set_snd')}: {self.L('on') if self.cfg['enable_sounds'] else self.L('off')}", "sub": self.L("set_snd_sub"), "ov": "", "type": "set"},
            {"id": "p3", "name": f"{self.L('set_dp')}: {self.L('yes') if self.cfg['prefer_direct_play'] else self.L('no')}", "sub": self.L("set_dp_sub"), "ov": "", "type": "set"},
            {"id": "p4", "name": f"{self.L('set_br')}: {self.cfg['max_video_bitrate'] // 1000000} Mbps", "sub": self.L("set_br_sub"), "ov": "", "type": "set"},
        ]
        vid_exts = (".mp4", ".mkv", ".avi", ".webm", ".mov", ".m4v")
        aud_exts = (".mp3", ".flac", ".wav", ".ogg", ".m4a")
        local_movies = self.scan_local_media("Movies", vid_exts, "Movie")
        local_tv = self.scan_local_media("TVShows", vid_exts, "Episode")
        local_music = self.scan_local_media("Music", aud_exts, "Audio")
        if not self.nav_stack[2]:
            self.items[2] = [x for x in self.items[2] if not x.get("local_path")] + local_movies
        if not self.nav_stack[3]:
            self.items[3] = [x for x in self.items[3] if not x.get("local_path")] + local_tv
        if not self.nav_stack[4]:
            self.items[4] = [x for x in self.items[4] if not x.get("local_path") and x.get("id") != "__DEMO__"] + local_music
            if not self.items[4]:
                self.items[4] = [{"id": "__DEMO__", "name": self.L("vis_demo"), "sub": self.L("vis_sub"), "ov": self.L("vis_ov"), "type": "Audio"}]

    def jf_req(self, path, post=None, method=None):
        base = self.cfg["server_url"].rstrip("/")
        tok = self.cfg.get("access_token", "")
        auth = f'MediaBrowser Client="JellyXMB", Device="JellyXMBOS KDE", DeviceId="{self.cfg["device_id"]}", Version="1.0.0"'
        if tok:
            auth += f', Token="{tok}"'
        hdrs = {"Accept": "application/json", "Authorization": auth, "X-Emby-Authorization": auth}
        if tok:
            hdrs["X-Emby-Token"] = tok
        data = None
        if post is not None:
            data = json.dumps(post).encode("utf-8")
            hdrs["Content-Type"] = "application/json"
        req = urllib.request.Request(base + path, data=data, headers=hdrs, method=method or ("POST" if post is not None else "GET"))
        with urllib.request.urlopen(req, timeout=8) as resp:
            raw = resp.read().decode("utf-8")
            return resp.status, (json.loads(raw) if raw.strip() else {})

    def connect_sync(self):
        def worker():
            try:
                _, info = self.jf_req("/System/Info/Public")
                self.srv_name = info.get("ServerName", "Jellyfin")
                self.connected = True
                if (not self.cfg["access_token"] or not self.cfg["user_id"]) and self.cfg["username"]:
                    _, ar = self.jf_req("/Users/AuthenticateByName", {"Username": self.cfg["username"], "Pw": self.cfg["password"]})
                    self.cfg["access_token"] = ar.get("AccessToken", "")
                    self.cfg["user_id"] = ar.get("User", {}).get("Id", "")
                    save_cfg(self.cfg)
                uid = self.cfg["user_id"]
                if uid:
                    self.nav_stack = [[] for _ in range(6)]
                    _, res = self.jf_req(f"/Users/{uid}/Items/Resume?Limit=32&MediaTypes=Video&Fields=Overview,ProductionYear")
                    self.items[1] = self.parse_items(res)
                    _, vw = self.jf_req(f"/Users/{uid}/Views")
                    self.items[2], self.items[3], self.items[4] = [], [], []
                    for v in vw.get("Items", []):
                        ct = (v.get("CollectionType") or "").lower()
                        dst = 2 if ct == "movies" else (3 if ct == "tvshows" else (4 if ct == "music" else -1))
                        if dst > 0 and not self.items[dst]:
                            _, ir = self.jf_req(f"/Users/{uid}/Items?ParentId={v['Id']}&Limit=80&SortBy=SortName&SortOrder=Ascending&Fields=Overview,ProductionYear")
                            self.items[dst] = self.parse_items(ir)
                GLib.idle_add(self.on_sync_done, True, self.L("toast_ok").format(self.srv_name))
            except Exception as e:
                self.connected = False
                self.last_err = str(e)
                GLib.idle_add(self.on_sync_done, False, self.L("toast_err").format(self.last_err[:42]))

        threading.Thread(target=worker, daemon=True).start()

    def parse_items(self, data):
        out = []
        for o in data.get("Items", []):
            tags = o.get("ImageTags") or {}
            img_id = o.get("Id", "") if "Primary" in tags else (o.get("SeriesId") or o.get("AlbumId") or "")
            img_tag = tags.get("Primary") or o.get("SeriesPrimaryImageTag") or o.get("AlbumPrimaryImageTag") or ""
            yr = o.get("ProductionYear")
            ep_idx = o.get("IndexNumber")
            se_idx = o.get("ParentIndexNumber")
            sub = str(yr) if yr else ""
            if o.get("Type") == "Episode" and se_idx and ep_idx:
                sub = f"S{se_idx:02d}E{ep_idx:02d}"
            out.append({
                "id": o.get("Id", ""),
                "name": o.get("Name", ""),
                "sub": sub,
                "ov": o.get("Overview", ""),
                "type": o.get("Type", ""),
                "img_id": img_id,
                "img_tag": img_tag,
            })
        return out

    def on_sync_done(self, ok, msg):
        self.populate_static()
        play_wav("sounds/snd_system_ok.wav" if ok else "sounds/snd_system_ng.wav", self.cfg["enable_sounds"])
        self.toast = msg
        self.toast_t = 3.2
        self.poster_delay = 1
        return False

    def drill_into(self, parent_item):
        cat = self.active_cat
        uid = self.cfg.get("user_id", "")
        if not uid:
            return
        self.nav_stack[cat].append((list(self.items[cat]), self.sel[cat]))

        def worker():
            try:
                _, ir = self.jf_req(f"/Users/{uid}/Items?ParentId={parent_item['id']}&Limit=120&SortBy=IndexNumber,SortName&SortOrder=Ascending&Fields=Overview,ProductionYear")
                children = [{"id": "__BACK__", "name": self.L("back_item"), "sub": parent_item["name"], "ov": "", "type": "Back"}] + self.parse_items(ir)
                GLib.idle_add(self.apply_drill, cat, children)
            except Exception:
                GLib.idle_add(self.pop_drill, cat)

        threading.Thread(target=worker, daemon=True).start()

    def apply_drill(self, cat, children):
        self.items[cat] = children
        self.sel[cat] = 1 if len(children) > 1 else 0
        self.item_scroll = float(self.sel[cat])
        self.poster_delay = 2
        return False

    def pop_drill(self, cat):
        if self.nav_stack[cat]:
            prev_items, prev_sel = self.nav_stack[cat].pop()
            self.items[cat] = prev_items
            self.sel[cat] = prev_sel
            self.item_scroll = float(prev_sel)
            self.poster_delay = 2
            play_wav("sounds/snd_cancel.wav", self.cfg["enable_sounds"])
        return False

    def resolve_playback(self, item):
        base = self.cfg["server_url"].rstrip("/")
        tok = self.cfg["access_token"]
        dev = self.cfg["device_id"]
        ms_id = item["id"]
        play_sid = ""
        use_dp = self.cfg["prefer_direct_play"]
        try:
            _, info = self.jf_req(
                f"/Items/{item['id']}/PlaybackInfo?UserId={self.cfg['user_id']}",
                {
                    "UserId": self.cfg["user_id"],
                    "MaxStreamingBitrate": self.cfg["max_video_bitrate"],
                    "EnableDirectPlay": True,
                    "EnableDirectStream": True,
                    "EnableTranscoding": True,
                },
            )
            play_sid = info.get("PlaySessionId") or ""
            sources = info.get("MediaSources") or []
            if sources:
                ms_id = sources[0].get("Id") or ms_id
                if not sources[0].get("SupportsDirectPlay", True):
                    use_dp = False
        except Exception:
            pass
        if use_dp:
            url = f"{base}/Videos/{item['id']}/stream?static=true&mediaSourceId={ms_id}&deviceId={dev}&api_key={tok}"
        else:
            url = (
                f"{base}/Videos/{item['id']}/master.m3u8?mediaSourceId={ms_id}&deviceId={dev}"
                f"&playSessionId={play_sid}&videoCodec=h264&audioCodec=aac&maxWidth=1920&maxHeight=1080"
                f"&videoBitrate={self.cfg['max_video_bitrate']}&audioBitrate=256000&audioChannels=2"
                f"&segmentContainer=mp4&minSegments=1&breakOnNonKeyFrames=true&api_key={tok}"
            )
        return url, ms_id, play_sid

    def report_session(self, started, item_id, ms_id, play_sid):
        if not item_id or not self.cfg.get("access_token"):
            return
        def worker():
            try:
                path = "/Sessions/Playing" if started else "/Sessions/Playing/Stopped"
                self.jf_req(path, {"ItemId": item_id, "MediaSourceId": ms_id or item_id, "PlaySessionId": play_sid})
                if not started and play_sid:
                    self.jf_req(f"/Videos/ActiveEncodings?deviceId={self.cfg['device_id']}&playSessionId={play_sid}", method="DELETE")
            except Exception:
                pass
        threading.Thread(target=worker, daemon=True).start()

    def refresh_poster(self):
        if self.active_cat in (0, 5) or not self.items[self.active_cat]:
            self.poster_surf = None
            self.poster_id = ""
            return
        it = self.items[self.active_cat][min(self.sel[self.active_cat], len(self.items[self.active_cat]) - 1)]
        if self.poster_id == it["id"]:
            return
        self.poster_surf = None
        self.poster_id = it["id"]
        if not it.get("img_id"):
            return
        tid = it["id"]
        base = self.cfg["server_url"].rstrip("/")
        url = f"{base}/Items/{it['img_id']}/Images/Primary?tag={it.get('img_tag','')}&maxWidth=420&maxHeight=620&format=Png&api_key={self.cfg['access_token']}"

        def load_p():
            try:
                req = urllib.request.Request(url, headers={"X-Emby-Token": self.cfg["access_token"]})
                with urllib.request.urlopen(req, timeout=5) as r:
                    raw = r.read()
                tmp = "/tmp/jellyxmb_poster.png"
                with open(tmp, "wb") as f:
                    f.write(raw)
                surf = cairo.ImageSurface.create_from_png(tmp)
                if self.poster_id == tid:
                    self.poster_surf = surf
            except Exception:
                pass

        threading.Thread(target=load_p, daemon=True).start()

    def on_tick(self):
        now = time.monotonic()
        dt = max(0.001, min(0.05, now - self.last_t))
        self.last_t = now
        self.phase_t += dt
        self.wave_t += dt
        sec = int(now)
        if sec != self.clock_sec:
            self.clock_sec = sec
            self.clock_str = datetime.now().strftime("%d/%m  %H:%M")
        if self.poster_delay > 0:
            self.poster_delay -= 1
            if self.poster_delay == 0:
                self.refresh_poster()
        if self.toast_t > 0:
            self.toast_t -= dt
        tp = self.target_pal()
        lk = min(1.0, dt * 4.0)
        for i in range(9):
            self.cur_pal[i] += (tp[i] - self.cur_pal[i]) * lk
        for p in self.particles:
            p[0] += p[2] * dt
            p[1] += (p[3] + math.sin(self.wave_t * 0.9 + p[6]) * 10.0) * dt
            if p[0] > VW + 40.0 or p[1] < -40.0:
                p[:] = self.spawn_particle(False)
        if self.screen == "COLDBOOT" and self.phase_t >= 4.4:
            self.screen = "WARNING"; self.phase_t = 0.0
        elif self.screen == "WARNING" and self.phase_t >= 4.8:
            self.enter_after_boot()
        elif self.screen == "GAMEBOOT" and self.phase_t >= 2.22:
            self.screen = "XMB"
            self.launch_video(self.gb_url, self.gb_title, self.gb_item_id, self.gb_ms_id, self.gb_play_sid, self.gb_local)
        elif self.screen == "MUSIC":
            self.mus_t += dt
        self.da.queue_draw()
        return True

    def enter_after_boot(self):
        if not self.cfg["first_boot_done"]:
            self.screen = "RECOVERY"; self.rec_first = True; self.rec_sel = 0
        else:
            self.screen = "XMB"; self.connect_sync()

    def launch_video(self, url, title, item_id, ms_id, play_sid, is_local):
        if not is_local:
            self.report_session(True, item_id, ms_id, play_sid)
        tok = self.cfg.get("access_token", "")
        candidates = [
            ["mpv", "--fs", "--hwdec=auto", "--osc=yes", "--keep-open=no", "--force-window=yes", f"--force-media-title={title}"]
            + ([f"--http-header-fields=X-Emby-Token: {tok}"] if (tok and not is_local) else [])
            + [url],
            ["vlc", "--fullscreen", "--play-and-exit", url],
            ["dragonplayer", url],
            ["gst-play-1.0", url],
        ]

        def run_player():
            launched = False
            for cmd in candidates:
                try:
                    p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    launched = True
                    p.wait()
                    break
                except FileNotFoundError:
                    continue
                except Exception:
                    continue
            if not is_local:
                self.report_session(False, item_id, ms_id, play_sid)
            if not launched:
                GLib.idle_add(self.show_toast, self.L("toast_no_player"))

        threading.Thread(target=run_player, daemon=True).start()

    def show_toast(self, msg):
        self.toast = msg
        self.toast_t = 3.2
        return False

    def on_key(self, widget, ev):
        kv = ev.keyval
        name = Gdk.keyval_name(kv)
        if name == "F11":
            self.fullscreen_mode = not self.fullscreen_mode
            if self.fullscreen_mode:
                self.fullscreen()
            else:
                self.unfullscreen()
            return True

        confirm = name in ("Return", "KP_Enter", "space", "x", "X")
        back = name in ("Escape", "BackSpace", "c", "C")

        if self.screen == "RECOVERY" and self.rec_edit:
            key = ["server_url", "username", "password"][self.rec_sel]
            if name in ("Return", "KP_Enter", "Escape"):
                self.rec_edit = False
                play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"])
            elif name == "BackSpace":
                self.cfg[key] = self.cfg[key][:-1]
                self.cfg["access_token"] = ""; self.cfg["user_id"] = ""
            elif ev.string and ev.string.isprintable():
                self.cfg[key] += ev.string
                self.cfg["access_token"] = ""; self.cfg["user_id"] = ""
            return True

        if self.screen == "COLDBOOT" and self.phase_t > 1.0 and confirm:
            self.screen = "WARNING"; self.phase_t = 0.0
        elif self.screen == "WARNING" and self.phase_t > 0.6 and confirm:
            play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"])
            self.enter_after_boot()
        elif self.screen == "RECOVERY":
            if name == "Up":
                self.rec_sel = (self.rec_sel + 5) % 6; play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"])
            elif name == "Down":
                self.rec_sel = (self.rec_sel + 1) % 6; play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"])
            elif confirm:
                play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"])
                if self.rec_sel <= 2:
                    self.rec_edit = True
                elif self.rec_sel == 3:
                    codes = [c for c, _ in LANGS]
                    self.cfg["language"] = codes[(codes.index(self.cfg["language"]) + 1) % len(codes)]
                    save_cfg(self.cfg); self.populate_static()
                elif self.rec_sel in (4, 5):
                    self.cfg["first_boot_done"] = True
                    save_cfg(self.cfg)
                    self.screen = "XMB"
                    self.connect_sync()
            elif back and not self.rec_first:
                play_wav("sounds/snd_cancel.wav", self.cfg["enable_sounds"])
                self.screen = "XMB"
        elif self.screen == "XMB":
            if name == "Left" and self.active_cat > 0:
                self.active_cat -= 1; self.item_scroll = float(self.sel[self.active_cat]); play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"]); self.poster_delay = 6
            elif name == "Right" and self.active_cat < 5:
                self.active_cat += 1; self.item_scroll = float(self.sel[self.active_cat]); play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"]); self.poster_delay = 6
            elif name == "Up" and self.sel[self.active_cat] > 0:
                self.sel[self.active_cat] -= 1; play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"]); self.poster_delay = 8
            elif name == "Down" and self.sel[self.active_cat] + 1 < len(self.items[self.active_cat]):
                self.sel[self.active_cat] += 1; play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"]); self.poster_delay = 8
            elif back and self.nav_stack[self.active_cat]:
                self.pop_drill(self.active_cat)
            elif name in ("F5", "d", "D"):
                play_wav("sounds/snd_option.wav", self.cfg["enable_sounds"]); self.connect_sync()
            elif confirm:
                self.handle_xmb_select()
        elif self.screen == "MUSIC":
            if back:
                play_wav("sounds/snd_cancel.wav", self.cfg["enable_sounds"]); self.screen = "XMB"
            elif name in ("Right", "s", "S"):
                self.mus_vis = (self.mus_vis + 1) % 3; play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"])
            elif name == "Left":
                self.mus_vis = (self.mus_vis + 2) % 3; play_wav("sounds/snd_cursor.wav", self.cfg["enable_sounds"])
        return True

    def handle_xmb_select(self):
        idx = self.sel[self.active_cat]
        if self.active_cat == 0:
            if idx == 0:
                play_wav("sounds/snd_category_decide.wav", self.cfg["enable_sounds"]); self.connect_sync()
            elif idx == 1:
                play_wav("sounds/snd_category_decide.wav", self.cfg["enable_sounds"]); self.rec_first = False; self.rec_sel = 0; self.screen = "RECOVERY"
            elif idx == 3:
                play_wav("sounds/snd_category_decide.wav", self.cfg["enable_sounds"])
                try:
                    subprocess.Popen(["/usr/local/bin/jellyxmb-installer"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                except Exception:
                    pass
            elif idx == 4:
                play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"]); Gtk.main_quit()
            return
        if self.active_cat == 5:
            play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"])
            if idx == 0:
                codes = [c for c, _ in LANGS]
                self.cfg["language"] = codes[(codes.index(self.cfg["language"]) + 1) % len(codes)]
            elif idx == 1:
                self.cfg["theme_mode"] = (self.cfg["theme_mode"] + 1) % len(PALETTES)
            elif idx == 2:
                self.cfg["enable_sounds"] = not self.cfg["enable_sounds"]
            elif idx == 3:
                self.cfg["prefer_direct_play"] = not self.cfg["prefer_direct_play"]
            elif idx == 4:
                m = self.cfg["max_video_bitrate"] // 1000000
                self.cfg["max_video_bitrate"] = (4 if m >= 20 else m + 4) * 1000000
            save_cfg(self.cfg); self.populate_static()
            return
        if not self.items[self.active_cat]:
            return
        it = self.items[self.active_cat][idx]
        if it["type"] == "Back":
            self.pop_drill(self.active_cat)
            return
        if it["type"] in ("Series", "Season", "MusicAlbum", "BoxSet", "Folder"):
            play_wav("sounds/snd_category_decide.wav", self.cfg["enable_sounds"])
            self.drill_into(it)
            return
        if it["type"] in ("Movie", "Episode"):
            play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"])
            self.gb_title = it["name"]
            if it.get("local_path"):
                self.gb_local = True
                self.gb_url = it["local_path"]
                self.gb_item_id = ""
                self.gb_ms_id = ""
                self.gb_play_sid = ""
            else:
                self.gb_local = False
                self.gb_item_id = it["id"]
                self.gb_url, self.gb_ms_id, self.gb_play_sid = self.resolve_playback(it)
            self.screen = "GAMEBOOT"; self.phase_t = 0.0
            play_wav("sounds/gameboot.wav", self.cfg["enable_sounds"])
        elif it["type"] == "Audio":
            play_wav("sounds/snd_decide.wav", self.cfg["enable_sounds"])
            self.mus_title = it["name"]; self.mus_sub = it["sub"]; self.mus_t = 0.0; self.screen = "MUSIC"

    def draw_img(self, cr, surf, x, y, w, h, alpha=1.0):
        if not surf or alpha <= 0.01:
            return
        cr.save()
        cr.translate(x, y)
        cr.scale(w / surf.get_width(), h / surf.get_height())
        cr.set_source_surface(surf, 0, 0)
        cr.paint_with_alpha(alpha)
        cr.restore()

    def draw_bg(self, cr, bright):
        tr, tg, tb, br, bg, bb, wr, wg, wb = self.cur_pal
        grad = cairo.LinearGradient(0, 0, 0, VH)
        grad.add_color_stop_rgb(0, tr * bright / 255.0, tg * bright / 255.0, tb * bright / 255.0)
        grad.add_color_stop_rgb(1, br * bright / 255.0, bg * bright / 255.0, bb * bright / 255.0)
        cr.set_source(grad)
        cr.rectangle(0, 0, VW, VH)
        cr.fill()

        step = VW / 48.0
        for l in range(3):
            amp = 56.0 + l * 26.0
            freq = 0.0019 + l * 0.0005
            spd = 0.60 + l * 0.20
            by = 510.0 + l * 54.0
            bh = 110.0 + l * 32.0
            al = (0.16 - l * 0.032) * bright
            d1 = step * freq
            c1, s1 = math.cos(d1), math.sin(d1)
            a1 = self.wave_t * spd + l * 1.1
            sa, ca = math.sin(a1), math.cos(a1)
            d2 = step * 0.0011
            c2, s2 = math.cos(d2), math.sin(d2)
            a2 = -self.wave_t * 0.36
            sb, cb = math.sin(a2), math.cos(a2)
            pts = []
            for i in range(49):
                x = i * step
                y = by + sa * amp + cb * 28.0
                pts.append((x, y))
                sa, ca = sa * c1 + ca * s1, ca * c1 - sa * s1
                sb, cb = sb * c2 + cb * s2, cb * c2 - sb * s2
            cr.new_path()
            cr.move_to(pts[0][0], pts[0][1])
            for x, y in pts[1:]:
                cr.line_to(x, y)
            for x, y in reversed(pts):
                cr.line_to(x, y + bh)
            cr.close_path()
            wg_grad = cairo.LinearGradient(0, by - amp, 0, by + amp + bh)
            wg_grad.add_color_stop_rgba(0, wr / 255.0, wg / 255.0, wb / 255.0, 0.0)
            wg_grad.add_color_stop_rgba(0.26, wr / 255.0, wg / 255.0, wb / 255.0, al)
            wg_grad.add_color_stop_rgba(1, wr / 255.0, wg / 255.0, wb / 255.0, 0.0)
            cr.set_source(wg_grad)
            cr.fill()

        sp = self.icons.get("spark")
        if sp:
            for p in self.particles:
                tw = 0.52 + 0.48 * math.sin(self.wave_t * p[7] + p[6])
                a = p[5] * tw * bright
                if a >= 0.02:
                    self.draw_img(cr, sp, p[0] - p[4] * 0.5, p[1] - p[4] * 0.5, p[4], p[4], a)

    def draw_text(self, cr, x, y, text, size, rgba, bold=False, centered=False):
        cr.select_font_face("New Rodin Pro", cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD if bold else cairo.FONT_WEIGHT_NORMAL)
        cr.set_font_size(size)
        cr.set_source_rgba(*rgba)
        if centered:
            ext = cr.text_extents(text)
            x -= ext.width * 0.5
        cr.move_to(x, y)
        cr.show_text(text)

    def on_draw(self, widget, cr):
        alloc = widget.get_allocation()
        cr.scale(alloc.width / VW, alloc.height / VH)

        if self.screen == "COLDBOOT":
            bgf = max(0.0, min(1.0, self.phase_t / 1.1))
            lin = max(0.0, min(1.0, (self.phase_t - 0.6) / 1.1))
            lout = max(0.0, min(1.0, (4.4 - self.phase_t) / 0.85))
            self.draw_bg(cr, bgf)
            self.draw_img(cr, self.icons.get("gameboot"), VW * 0.5 - 420, VH * 0.5 - 92 + (1 - lin) * 16, 840, 180, lin * lout)
        elif self.screen == "WARNING":
            a = max(0.0, min(1.0, self.phase_t / 0.65)) * max(0.0, min(1.0, (4.8 - self.phase_t) / 0.65))
            self.draw_bg(cr, 0.42)
            cr.set_source_rgba(0, 0.015, 0.047, 0.69)
            cr.rectangle(0, 0, VW, VH); cr.fill()
            cr.set_source_rgba(0.86, 0.91, 1.0, a * 0.38)
            cr.rectangle(280, 345, VW - 560, 2); cr.fill()
            cr.rectangle(280, 725, VW - 560, 2); cr.fill()
            self.draw_img(cr, self.icons.get("gameboot"), VW * 0.5 - 240, 210, 480, 102, a * 0.9)
            self.draw_text(cr, VW * 0.5, 490, self.L("warn1"), 36, (0.94, 0.96, 0.99, a * 0.94), centered=True)
            self.draw_text(cr, VW * 0.5, 555, self.L("warn2"), 34, (0.94, 0.96, 0.99, a * 0.94), centered=True)
            self.draw_text(cr, VW * 0.5, 855, self.L("press_cont"), 30, (0.80, 0.86, 0.96, a * 0.82), centered=True)
        elif self.screen == "RECOVERY":
            cr.set_source_rgb(0.024, 0.027, 0.04)
            cr.rectangle(0, 0, VW, VH); cr.fill()
            self.draw_text(cr, 110, 118, self.L("rec_title"), 44, (0.94, 0.96, 0.99, 1), bold=True)
            cr.set_source_rgba(0.58, 0.62, 0.68, 0.7); cr.rectangle(110, 152, VW - 220, 2); cr.fill()
            lang_name = dict(LANGS).get(self.cfg["language"], "English")
            cur = "_" if self.rec_edit else ""
            rows = [
                f"{self.L('rec_url')}{self.cfg['server_url']}{cur if self.rec_sel == 0 else ''}",
                f"{self.L('rec_user')}{self.cfg['username'] or self.L('none')}{cur if self.rec_sel == 1 else ''}",
                f"{self.L('rec_pass')}{'••••••••' if self.cfg['password'] else self.L('none')}{cur if self.rec_sel == 2 else ''}",
                f"{self.L('rec_lang')}< {lang_name} >",
                self.L("rec_test"),
                self.L("rec_go"),
            ]
            for i, r in enumerate(rows):
                y = 310 + i * 94
                if i == self.rec_sel:
                    cr.set_source_rgba(1, 1, 1, 0.15); cr.rectangle(110, y - 50, VW - 220, 74); cr.fill()
                self.draw_text(cr, 145, y, r, 36 if i == self.rec_sel else 32, (1, 1, 1, 1) if i == self.rec_sel else (0.72, 0.76, 0.82, 1), bold=(i == self.rec_sel))
        elif self.screen == "XMB":
            ce = self.active_cat - self.cat_scroll
            self.cat_scroll = float(self.active_cat) if abs(ce) < 0.001 else self.cat_scroll + ce * 0.20
            ty = float(self.sel[self.active_cat]) if self.items[self.active_cat] else 0.0
            ie = ty - self.item_scroll
            self.item_scroll = ty if abs(ie) < 0.001 else self.item_scroll + ie * 0.22

            self.draw_bg(cr, 1.0)
            self.draw_img(cr, self.icons.get("jellyfin"), 52, 26, 56, 56, 0.92)
            self.draw_text(cr, 122, 68, "JellyXMB", 44, (0.96, 0.98, 1.0, 0.92))
            self.draw_text(cr, 304, 68, self.srv_name if self.connected else self.L("offline"), 32, (0.72, 0.87, 1.0, 0.85))
            self.draw_text(cr, VW - 270, 68, self.clock_str, 34, (0.92, 0.96, 1.0, 0.92))

            ckeys = ["cat_network", "cat_resume", "cat_movies", "cat_tvshows", "cat_music", "cat_settings"]
            clabs = [self.L("cat_srv"), self.L("cat_res"), self.L("cat_mov"), self.L("cat_tv"), self.L("cat_mus"), self.L("cat_set")]
            for i in range(6):
                cx = 370.0 + (i - self.cat_scroll) * 264.0
                if cx < -160 or cx > VW + 160:
                    continue
                d = abs(i - self.cat_scroll)
                f = (1.0 - d) if d < 1.0 else 0.0
                f = f * f * (3.0 - 2.0 * f)
                sz = 104.0 + 62.0 * f
                self.draw_img(cr, self.icons.get(ckeys[i]), cx - sz * 0.5, 224.0 - sz * 0.5, sz, sz, 0.53 + 0.47 * f)
                if f > 0.08:
                    self.draw_text(cr, cx, 338.0, clabs[i], 34, (1, 1, 1, f), bold=True, centered=True)

            lst = self.items[self.active_cat]
            fy = 510.0
            if lst:
                pulse = 0.5 + 0.5 * math.sin(self.wave_t * 2.7)
                cr.set_source_rgba(1, 1, 1, 0.09 + pulse * 0.05); cr.rectangle(286, fy - 54, 912, 108); cr.fill()
                cr.set_source_rgba(1, 1, 1, 0.25); cr.rectangle(286, fy - 54, 912, 2); cr.fill()
                cr.rectangle(286, fy + 52, 912, 2); cr.fill()
                for i, it in enumerate(lst):
                    y = fy + (i - self.item_scroll) * 122.0
                    if y < 352 or y > VH - 104:
                        continue
                    rd = abs(i - self.item_scroll)
                    rf = (1.0 - rd) if rd < 1.0 else 0.0
                    rf = rf * rf * (3.0 - 2.0 * rf)
                    sel = (i == self.sel[self.active_cat])
                    ik = "icon_folder"
                    if self.active_cat == 0:
                        ik = ["icon_refresh", "icon_wrench", "icon_auth", "icon_folder", "icon_power"][min(i, 4)]
                    elif self.active_cat == 5:
                        ik = ["cat_network", "cat_settings", "icon_sound", "icon_video", "icon_wrench"][min(i, 4)]
                    elif it["type"] in ("Movie", "Episode"):
                        ik = "cat_movies"
                    elif it["type"] == "Audio":
                        ik = "cat_music"
                    isz = 64.0 + 22.0 * rf
                    self.draw_img(cr, self.icons.get(ik), 338.0 - isz * 0.5, y - isz * 0.5, isz, isz, 0.57 + 0.43 * rf)
                    self.draw_text(cr, 414, y - 4, it["name"], 38 if sel else 32, (1, 1, 1, 0.68 + 0.32 * rf), bold=sel)
                    if rf > 0.15 and it.get("sub"):
                        self.draw_text(cr, 414, y + 36, it["sub"], 26, (0.76, 0.88, 1.0, 0.85 * rf))

                cr.set_source_rgba(0.015, 0.055, 0.11, 0.52); cr.rectangle(1276, 336, 588, 630); cr.fill()
                cr.set_source_rgba(1, 1, 1, 0.12); cr.rectangle(1276, 336, 588, 2); cr.fill()
                if self.poster_surf:
                    pw, ph = self.poster_surf.get_width(), self.poster_surf.get_height()
                    sc = min(368.0 / pw, 380.0 / ph)
                    dw, dh = pw * sc, ph * sc
                    self.draw_img(cr, self.poster_surf, 1276 + (588 - dw) * 0.5, 360 + (380 - dh) * 0.5, dw, dh, 1.0)
                else:
                    fk = {0: "jellyfin", 5: "cat_settings", 4: "cat_music", 3: "cat_tvshows"}.get(self.active_cat, "cat_movies")
                    self.draw_img(cr, self.icons.get(fk), 1478, 444, 184, 184, 0.85)
                cur = lst[min(self.sel[self.active_cat], len(lst) - 1)]
                if cur.get("ov"):
                    self.draw_text(cr, 1312, 810, cur["ov"][:42], 26, (0.90, 0.94, 0.99, 0.90))
                    if len(cur["ov"]) > 42:
                        self.draw_text(cr, 1312, 850, cur["ov"][42:84], 26, (0.90, 0.94, 0.99, 0.90))

            cr.set_source_rgba(0, 0, 0, 0.55); cr.rectangle(0, VH - 84, VW, 84); cr.fill()
            self.draw_text(cr, 56, VH - 32, self.L("hint"), 28, (0.95, 0.97, 1.0, 0.94))
            if self.toast_t > 0 and self.toast:
                cr.set_source_rgba(0.04, 0.11, 0.25, 0.88); cr.rectangle(VW - 760, VH - 170, 712, 66); cr.fill()
                self.draw_text(cr, VW - 732, VH - 126, self.toast, 28, (1, 1, 1, 1))
        elif self.screen == "GAMEBOOT":
            if self.phase_t < 0.50:
                u = self.phase_t / 0.50
                self.draw_bg(cr, (1 - u) * (1 - u))
                cr.set_source_rgba(0, 0, 0, u * u); cr.rectangle(0, 0, VW, VH); cr.fill()
                fl = math.sin(u * math.pi)
                sw = VW * (0.25 + u * 0.95)
                cr.set_source_rgba(0.94, 0.97, 1.0, fl * 0.56); cr.rectangle((VW - sw) * 0.5, VH * 0.5 - 2, sw, 4); cr.fill()
            else:
                cr.set_source_rgb(0, 0, 0); cr.rectangle(0, 0, VW, VH); cr.fill()
                sc, al = 1.0, 0.0
                if self.phase_t < 1.363:
                    u = (self.phase_t - 0.50) / 0.863; e = 1.0 - (1.0 - u) ** 3; sc = 0.938 + 0.062 * e; al = e
                elif self.phase_t < 1.720:
                    sc, al = 1.0, 1.0
                elif self.phase_t < 1.894:
                    u = (self.phase_t - 1.720) / 0.174; e = u * u; sc = 1.0 + 0.284 * e; al = 1.0 - e
                if al > 0.004:
                    dw, dh = 920.0 * sc, 196.0 * sc
                    self.draw_img(cr, self.icons.get("gameboot"), VW * 0.5 - dw * 0.5, VH * 0.5 - dh * 0.5 - 36, dw, dh, al)
                    self.draw_text(cr, VW * 0.5, VH * 0.5 + 152, self.gb_title, 34, (0.89, 0.92, 0.96, al * 0.82), centered=True)
        elif self.screen == "MUSIC":
            if self.mus_vis == 0:
                grad = cairo.LinearGradient(0, 0, 0, VH)
                grad.add_color_stop_rgb(0, 0.008, 0.018, 0.055); grad.add_color_stop_rgb(1, 0.025, 0.05, 0.13)
                cr.set_source(grad); cr.rectangle(0, 0, VW, VH); cr.fill()
                sp = self.icons.get("spark")
                if sp:
                    for p in self.particles:
                        tw = 0.45 + 0.55 * math.sin(self.mus_t * p[7] + p[6])
                        self.draw_img(cr, sp, p[0], p[1], 14.0, 14.0, tw * 0.72)
                cx, cy, r = VW * 0.5, VH * 0.46, 356.0 + 10.0 * math.sin(self.mus_t * 2.0)
                sd = self.icons.get("earth_disk")
                if sd:
                    self.draw_img(cr, sd, cx - r * 1.24, cy - r * 1.24, r * 2.48, r * 2.48, 0.22)
                    self.draw_img(cr, sd, 210, 90, 260, 260, 0.55)
                ge = self.icons.get("gaia_earth")
                gc = self.icons.get("gaia_clouds")
                if ge:
                    cr.save()
                    cr.arc(cx, cy, r, 0, 2 * math.pi)
                    cr.clip()
                    ew = r * 4.0
                    eh = r * 2.0
                    ox = -((self.mus_t * 52.0) % ew)
                    for k in (-1, 0, 1):
                        self.draw_img(cr, ge, cx - r + ox + k * ew, cy - r, ew, eh, 1.0)
                    if gc:
                        cox = -((self.mus_t * 74.0) % ew)
                        for k in (-1, 0, 1):
                            self.draw_img(cr, gc, cx - r + cox + k * ew, cy - r, ew, eh, 0.78)
                    sh = cairo.RadialGradient(cx - r * 0.36, cy - r * 0.26, r * 0.18, cx, cy, r * 1.06)
                    sh.add_color_stop_rgba(0.0, 0.95, 0.98, 1.0, 0.10)
                    sh.add_color_stop_rgba(0.55, 0.0, 0.0, 0.0, 0.0)
                    sh.add_color_stop_rgba(0.84, 0.0, 0.02, 0.08, 0.52)
                    sh.add_color_stop_rgba(1.0, 0.0, 0.01, 0.05, 0.88)
                    cr.set_source(sh); cr.arc(cx, cy, r, 0, 2 * math.pi); cr.fill()
                    rim = cairo.RadialGradient(cx, cy, r * 0.82, cx, cy, r)
                    rim.add_color_stop_rgba(0.0, 0.25, 0.65, 1.0, 0.0)
                    rim.add_color_stop_rgba(1.0, 0.35, 0.78, 1.0, 0.62)
                    cr.set_source(rim); cr.arc(cx, cy, r, 0, 2 * math.pi); cr.fill()
                    cr.restore()
            elif self.mus_vis == 1:
                c_cols = [
                    (0.35, 0.05, 0.00, 0.14, 0.20, 0.65, 1.00, 0.40, 0.00),
                    (0.46, 0.45, 0.80, 0.30, 0.68, 0.28, 1.00, 1.00, 0.80),
                    (0.00, 0.20, 0.30, 0.48, 0.28, 0.20, 0.78, 0.44, 0.69),
                    (0.08, 0.02, 0.04, 0.68, 0.56, 0.18, 0.90, 0.35, 0.12),
                ]
                cyc = (self.mus_t * 0.08) % 4.0
                p0, p1 = int(cyc) & 3, (int(cyc) + 1) & 3
                ff = cyc - int(cyc)
                cp = [c_cols[p0][j] + (c_cols[p1][j] - c_cols[p0][j]) * ff for j in range(9)]
                grad = cairo.LinearGradient(0, 0, 0, VH)
                grad.add_color_stop_rgb(0, cp[0] * 0.4, cp[1] * 0.4, cp[2] * 0.4)
                grad.add_color_stop_rgb(0.42, cp[0], cp[1], cp[2])
                grad.add_color_stop_rgb(1, cp[3] * 0.5, cp[4] * 0.5, cp[5] * 0.5)
                cr.set_source(grad); cr.rectangle(0, 0, VW, VH); cr.fill()
                cnm = self.icons.get("canyon_nm")
                if cnm:
                    cr.save()
                    cr.rectangle(0, 410, VW, VH - 410); cr.clip()
                    tw = 480.0
                    oy = (self.mus_t * 160.0) % tw
                    for row in range(-1, 3):
                        for col in range(5):
                            self.draw_img(cr, cnm, col * tw, 410 + row * tw + oy, tw, tw, 0.22)
                    cr.restore()
                for l in range(5):
                    base = 490.0 + l * 92.0
                    cr.new_path(); cr.move_to(0, VH)
                    for x in range(0, 1940, 24):
                        py = base - abs(math.sin(x * 0.0024 + self.mus_t * (0.45 + l * 0.18) + l)) * (95.0 + l * 20.0)
                        cr.line_to(x, py)
                    cr.line_to(VW, VH); cr.close_path()
                    k = 0.28 + l * 0.16
                    cr.set_source_rgba(cp[3] * k, cp[4] * k, cp[5] * k, 0.88); cr.fill()
                    cr.set_source_rgba(cp[6], cp[7], cp[8], 0.82); cr.set_line_width(3.0)
                    cr.new_path()
                    for x in range(0, 1940, 24):
                        py = base - abs(math.sin(x * 0.0024 + self.mus_t * (0.45 + l * 0.18) + l)) * (95.0 + l * 20.0)
                        if x == 0: cr.move_to(x, py)
                        else: cr.line_to(x, py)
                    cr.stroke()
            else:
                self.draw_bg(cr, 1.0)
                ir = self.icons.get("lines_irid")
                if ir:
                    self.draw_img(cr, ir, 0, 0, VW, VH, 0.18)
            cr.set_source_rgba(0, 0, 0, 0.6); cr.rectangle(0, VH - 148, VW, 148); cr.fill()
            self.draw_text(cr, 64, VH - 84, self.mus_title, 40, (1, 1, 1, 1), bold=True)
            vname = ["Gaia HD (earth.qrc)", "Canyon (canyon.qrc)", "XMB Ribbons (lines.qrc)"][self.mus_vis]
            self.draw_text(cr, 64, VH - 36, f"{self.mus_sub}   |   {self.L('vis_hint').format(vname)}", 28, (0.72, 0.85, 1.0, 0.94))
        return False


if __name__ == "__main__":
    fs = ("--fullscreen" in sys.argv) or ("-f" in sys.argv)
    app = JellyXMBApp(fs)
    app.show_all()
    Gtk.main()
