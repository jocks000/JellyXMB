package com.vitavpn.phone

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.os.Build
import android.os.IBinder
import java.io.BufferedInputStream
import java.io.InputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

class RelayService : Service() {
    companion object {
        const val SOCKS_PORT = 1055
        const val HTTP_PORT = 8888
        const val DISCOVER_PORT = 10550
        val running = AtomicBoolean(false)
        val totalTunnels = AtomicInteger(0)
        val activeTunnels = AtomicInteger(0)
        @Volatile var lastTarget: String = ""
    }

    private val pool = Executors.newCachedThreadPool()
    private var socksSrv: ServerSocket? = null
    private var httpSrv: ServerSocket? = null
    private var udpSock: DatagramSocket? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (running.compareAndSet(false, true)) {
            startForegroundNotif()
            pool.execute { runUdpDiscovery() }
            pool.execute { runSocksServer() }
            pool.execute { runHttpServer() }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        running.set(false)
        try { socksSrv?.close() } catch (_: Exception) {}
        try { httpSrv?.close() } catch (_: Exception) {}
        try { udpSock?.close() } catch (_: Exception) {}
        pool.shutdownNow()
        super.onDestroy()
    }

    private fun startForegroundNotif() {
        val chId = "vitavpn_relay"
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val nm = getSystemService(NotificationManager::class.java)
            nm.createNotificationChannel(
                NotificationChannel(chId, "VitaVPN Wi-Fi Relay", NotificationManager.IMPORTANCE_LOW)
            )
            val n = Notification.Builder(this, chId)
                .setContentTitle("VitaVPN Phone actif")
                .setContentText("Relais SOCKS5 :$SOCKS_PORT & HTTP :$HTTP_PORT pour PS Vita")
                .setSmallIcon(android.R.drawable.stat_sys_upload_done)
                .build()
            startForeground(1055, n)
        } else {
            @Suppress("DEPRECATION")
            val n = Notification.Builder(this)
                .setContentTitle("VitaVPN Phone actif")
                .setContentText("Relais SOCKS5 :$SOCKS_PORT & HTTP :$HTTP_PORT")
                .setSmallIcon(android.R.drawable.stat_sys_upload_done)
                .build()
            startForeground(1055, n)
        }
    }

    private fun runUdpDiscovery() {
        try {
            val u = DatagramSocket(DISCOVER_PORT)
            u.reuseAddress = true
            udpSock = u
            val buf = ByteArray(256)
            while (running.get()) {
                val pkt = DatagramPacket(buf, buf.size)
                u.receive(pkt)
                val msg = String(pkt.data, 0, pkt.length, Charsets.US_ASCII)
                if (msg.startsWith("VITAVPN_DISCOVER") || msg.startsWith("VITASCALE_DISCOVER")) {
                    val rep = "VITASCALE_OK:$SOCKS_PORT:$HTTP_PORT".toByteArray(Charsets.US_ASCII)
                    u.send(DatagramPacket(rep, rep.size, pkt.address, pkt.port))
                }
            }
        } catch (_: Exception) {}
    }

    private fun runSocksServer() {
        try {
            val srv = ServerSocket()
            srv.reuseAddress = true
            srv.bind(InetSocketAddress("0.0.0.0", SOCKS_PORT))
            socksSrv = srv
            while (running.get()) {
                val client = srv.accept()
                pool.execute { handleSocks5(client) }
            }
        } catch (_: Exception) {}
    }

    private fun runHttpServer() {
        try {
            val srv = ServerSocket()
            srv.reuseAddress = true
            srv.bind(InetSocketAddress("0.0.0.0", HTTP_PORT))
            httpSrv = srv
            while (running.get()) {
                val client = srv.accept()
                pool.execute { handleHttpConnect(client) }
            }
        } catch (_: Exception) {}
    }

    private fun readExact(ins: InputStream, n: Int): ByteArray? {
        val out = ByteArray(n)
        var off = 0
        while (off < n) {
            val r = ins.read(out, off, n - off)
            if (r <= 0) return null
            off += r
        }
        return out
    }

    private fun pipe(a: Socket, b: Socket) {
        activeTunnels.incrementAndGet()
        val t1 = Thread {
            try {
                val buf = ByteArray(16384)
                val ins = a.getInputStream()
                val outs = b.getOutputStream()
                while (true) {
                    val r = ins.read(buf)
                    if (r <= 0) break
                    outs.write(buf, 0, r)
                    outs.flush()
                }
            } catch (_: Exception) {} finally {
                try { b.shutdownOutput() } catch (_: Exception) {}
            }
        }
        t1.start()
        try {
            val buf = ByteArray(16384)
            val ins = b.getInputStream()
            val outs = a.getOutputStream()
            while (true) {
                val r = ins.read(buf)
                if (r <= 0) break
                outs.write(buf, 0, r)
                outs.flush()
            }
        } catch (_: Exception) {} finally {
            try { a.close() } catch (_: Exception) {}
            try { b.close() } catch (_: Exception) {}
            activeTunnels.decrementAndGet()
        }
    }

    private fun handleSocks5(client: Socket) {
        try {
            client.soTimeout = 10000
            val ins = BufferedInputStream(client.getInputStream())
            val outs: OutputStream = client.getOutputStream()
            val hdr = readExact(ins, 2) ?: return
            if (hdr[0].toInt() != 5) return
            val nm = hdr[1].toInt() and 0xFF
            if (nm > 0) readExact(ins, nm) ?: return
            outs.write(byteArrayOf(5, 0))
            outs.flush()

            val req = readExact(ins, 4) ?: return
            if (req[0].toInt() != 5 || req[1].toInt() != 1) {
                outs.write(byteArrayOf(5, 7, 0, 1, 0, 0, 0, 0, 0, 0))
                return
            }
            val host = when (req[3].toInt() and 0xFF) {
                1 -> InetAddress.getByAddress(readExact(ins, 4) ?: return).hostAddress ?: return
                3 -> {
                    val ln = ins.read()
                    if (ln <= 0) return
                    String(readExact(ins, ln) ?: return, Charsets.UTF_8)
                }
                4 -> InetAddress.getByAddress(readExact(ins, 16) ?: return).hostAddress ?: return
                else -> return
            }
            val pb = readExact(ins, 2) ?: return
            val port = ((pb[0].toInt() and 0xFF) shl 8) or (pb[1].toInt() and 0xFF)

            val remote = Socket()
            remote.connect(InetSocketAddress(host, port), 10000)
            client.soTimeout = 0
            remote.soTimeout = 0
            outs.write(byteArrayOf(5, 0, 0, 1, 0, 0, 0, 0, 0, 0))
            outs.flush()
            totalTunnels.incrementAndGet()
            lastTarget = "$host:$port"
            pipe(client, remote)
        } catch (_: Exception) {
            try { client.close() } catch (_: Exception) {}
        }
    }

    private fun handleHttpConnect(client: Socket) {
        try {
            client.soTimeout = 10000
            val ins = BufferedInputStream(client.getInputStream())
            val outs = client.getOutputStream()
            val sb = StringBuilder()
            var prev = 0
            var c: Int
            while (ins.read().also { c = it } != -1) {
                sb.append(c.toChar())
                if (sb.endsWith("\r\n\r\n") || sb.length > 4096) break
                prev = c
            }
            val firstLine = sb.toString().lineSequence().firstOrNull() ?: return
            val parts = firstLine.split(" ")
            if (parts.size < 2 || !parts[0].equals("CONNECT", ignoreCase = true)) return
            val hp = parts[1].split(":")
            val host = hp[0]
            val port = hp.getOrNull(1)?.toIntOrNull() ?: 443
            val remote = Socket()
            remote.connect(InetSocketAddress(host, port), 10000)
            client.soTimeout = 0
            remote.soTimeout = 0
            outs.write("HTTP/1.1 200 Connection Established\r\n\r\n".toByteArray(Charsets.US_ASCII))
            outs.flush()
            totalTunnels.incrementAndGet()
            lastTarget = "$host:$port"
            pipe(client, remote)
        } catch (_: Exception) {
            try { client.close() } catch (_: Exception) {}
        }
    }
}
