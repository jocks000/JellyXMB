package com.vitavpn.phone

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.view.Gravity
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import java.net.Inet4Address
import java.net.NetworkInterface

class MainActivity : AppCompatActivity() {
    private lateinit var tvStatus: TextView
    private lateinit var tvVpn: TextView
    private lateinit var tvIps: TextView
    private lateinit var tvStats: TextView
    private lateinit var btnToggle: Button
    private val handler = Handler(Looper.getMainLooper())

    private val ticker = object : Runnable {
        override fun run() {
            refreshUi()
            handler.postDelayed(this, 1000)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val scroll = ScrollView(this).apply { setBackgroundColor(Color.parseColor("#0B1324")) }
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(44, 68, 44, 60)
        }
        scroll.addView(root)

        val title = TextView(this).apply {
            text = "VitaVPN Phone"
            textSize = 28f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F0F7FF"))
        }
        val subtitle = TextView(this).apply {
            text = "Partagez Tailscale ou ProtonVPN avec votre PS Vita 100% sans fil (Zero PC)"
            textSize = 14f
            setTextColor(Color.parseColor("#9CC0E8"))
            setPadding(0, 8, 0, 28)
        }
        root.addView(title)
        root.addView(subtitle)

        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(34, 30, 34, 30)
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#13203D"))
                cornerRadius = 28f
                setStroke(2, Color.parseColor("#2E5088"))
            }
        }
        tvStatus = TextView(this).apply {
            textSize = 18f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.WHITE)
        }
        tvVpn = TextView(this).apply {
            textSize = 14f
            setPadding(0, 12, 0, 0)
            setTextColor(Color.parseColor("#8FE8B5"))
        }
        tvIps = TextView(this).apply {
            textSize = 14f
            setPadding(0, 10, 0, 0)
            setTextColor(Color.parseColor("#BFD8F5"))
        }
        tvStats = TextView(this).apply {
            textSize = 13f
            setPadding(0, 10, 0, 0)
            setTextColor(Color.parseColor("#8FB0D8"))
        }
        card.addView(tvStatus)
        card.addView(tvVpn)
        card.addView(tvIps)
        card.addView(tvStats)
        root.addView(card)

        btnToggle = makeBtn("Demarrer le relais Wi-Fi PS Vita", "#1EA87C") {
            val svc = Intent(this, RelayService::class.java)
            if (RelayService.running.get()) {
                stopService(svc)
            } else {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) startForegroundService(svc)
                else startService(svc)
            }
            handler.postDelayed({ refreshUi() }, 300)
        }
        root.addView(btnToggle)

        root.addView(makeBtn("1. Ouvrir Tailscale (Connexion Google / GitHub / Apple)", "#2D7FF9") {
            openOrStore("com.tailscale.ipn", "https://login.tailscale.com/start")
        })
        root.addView(makeBtn("2. Ouvrir ProtonVPN", "#6D4AFF") {
            openOrStore("ch.protonvpn.android", "https://account.protonvpn.com")
        })
        root.addView(makeBtn("3. Activer le Partage Wi-Fi (Hotspot)", "#243A64") {
            try {
                startActivity(Intent(Settings.ACTION_WIRELESS_SETTINGS))
            } catch (_: Exception) {
                startActivity(Intent(Settings.ACTION_SETTINGS))
            }
        })

        val guide = TextView(this).apply {
            text = "\nMode d'emploi 100% Sans Fil :\n" +
                "1. Connectez-vous a Tailscale (Google) ou ProtonVPN sur ce telephone.\n" +
                "2. Activez le partage de connexion Wi-Fi et connectez la PS Vita dessus.\n" +
                "3. Appuyez sur 'Demarrer le relais Wi-Fi PS Vita' ci-dessus.\n" +
                "4. Sur la PS Vita : ouvrez VitaVPN -> CARRE (Auto-detecter) ou scannez le QR Code !"
            textSize = 13f
            setTextColor(Color.parseColor("#9AB8DC"))
            setPadding(8, 24, 8, 12)
        }
        root.addView(guide)

        setContentView(scroll)
        refreshUi()
    }

    override fun onResume() {
        super.onResume()
        handler.post(ticker)
    }

    override fun onPause() {
        handler.removeCallbacks(ticker)
        super.onPause()
    }

    private fun makeBtn(label: String, hex: String, onClick: () -> Unit): Button {
        return Button(this).apply {
            text = label
            isAllCaps = false
            textSize = 15f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.WHITE)
            gravity = Gravity.CENTER
            setPadding(28, 30, 28, 30)
            background = GradientDrawable().apply {
                setColor(Color.parseColor(hex))
                cornerRadius = 24f
            }
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = 22 }
            setOnClickListener { onClick() }
        }
    }

    private fun openOrStore(pkg: String, fallbackUrl: String) {
        val launch = packageManager.getLaunchIntentForPackage(pkg)
        if (launch != null) {
            startActivity(launch)
        } else {
            try {
                startActivity(Intent(Intent.ACTION_VIEW, Uri.parse("market://details?id=$pkg")))
            } catch (_: Exception) {
                startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(fallbackUrl)))
            }
        }
    }

    private fun isVpnActive(): Boolean {
        val cm = getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val nets = cm.allNetworks
        for (n in nets) {
            val caps = cm.getNetworkCapabilities(n) ?: continue
            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return true
        }
        return false
    }

    private fun listLocalIps(): String {
        val out = mutableListOf<String>()
        try {
            val ifaces = NetworkInterface.getNetworkInterfaces()
            while (ifaces.hasMoreElements()) {
                val iface = ifaces.nextElement()
                if (!iface.isUp || iface.isLoopback) continue
                val addrs = iface.inetAddresses
                while (addrs.hasMoreElements()) {
                    val a = addrs.nextElement()
                    if (a is Inet4Address && !a.isLoopbackAddress) {
                        out.add("${iface.name}: ${a.hostAddress}")
                    }
                }
            }
        } catch (_: Exception) {}
        return if (out.isEmpty()) "Aucune IP detectee" else out.joinToString("\n")
    }

    private fun refreshUi() {
        val on = RelayService.running.get()
        tvStatus.text = if (on) "Relais ACTIF (SOCKS5 :1055 | HTTP :8888)" else "Relais ARRETE"
        tvStatus.setTextColor(Color.parseColor(if (on) "#78FFAC" else "#FF9EA8"))
        val vpnOn = isVpnActive()
        tvVpn.text = if (vpnOn) "VPN Telephone : ACTIF (Tailscale / ProtonVPN pret !)" else "VPN Telephone : Inactif (lancez Tailscale ou ProtonVPN)"
        tvVpn.setTextColor(Color.parseColor(if (vpnOn) "#78FFAC" else "#FFD078"))
        tvIps.text = "IPs locales / Hotspot :\n${listLocalIps()}"
        val last = RelayService.lastTarget.ifEmpty { "(en attente de la PS Vita)" }
        tvStats.text = "Tunnels actifs: ${RelayService.activeTunnels.get()} | Total: ${RelayService.totalTunnels.get()} | Dernier: $last"
        btnToggle.text = if (on) "Arreter le relais Wi-Fi PS Vita" else "Demarrer le relais Wi-Fi PS Vita"
        (btnToggle.background as? GradientDrawable)?.setColor(Color.parseColor(if (on) "#C93B54" else "#1EA87C"))
    }
}
