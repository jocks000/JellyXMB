#!/usr/bin/env python3
import gi
import json
import os
import subprocess
import threading

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GLib, Gtk


def detect_live_disk():
    for mp in ("/run/live/medium", "/lib/live/mount/medium", "/cdrom"):
        try:
            src = subprocess.check_output(["findmnt", "-no", "SOURCE", mp], text=True).strip()
            if src.startswith("/dev/"):
                pk = subprocess.check_output(["lsblk", "-no", "PKNAME", src], text=True).strip()
                return f"/dev/{pk}" if pk else src
        except Exception:
            pass
    return ""


def list_target_disks():
    live_dev = detect_live_disk()
    disks = []
    try:
        out = subprocess.check_output(
            ["lsblk", "-J", "-b", "-d", "-o", "NAME,PATH,SIZE,MODEL,TRAN,TYPE,RM"],
            text=True,
        )
        data = json.loads(out)
        for d in data.get("blockdevices", []):
            if d.get("type") != "disk":
                continue
            path = d.get("path", "")
            size_b = int(d.get("size") or 0)
            if not path or path == live_dev or size_b < 5_600_000_000:
                continue
            size_gb = size_b / (1024 ** 3)
            tran = (d.get("tran") or ("sd/mmc" if "mmcblk" in path else "disk")).upper()
            model = (d.get("model") or "Storage Drive").strip()
            disks.append((path, f"{path}  —  {model}  [{tran}, {size_gb:.1f} Go]"))
    except Exception:
        pass
    return disks


class InstallerWindow(Gtk.Window):
    def __init__(self):
        super().__init__(title="JellyXMBOS Installer (5 Go)")
        self.set_default_size(680, 420)
        self.set_position(Gtk.WindowPosition.CENTER)
        self.set_border_width(22)
        self.connect("destroy", Gtk.main_quit)

        css = Gtk.CssProvider()
        css.load_from_data(b"""
            window { background-color: #0b1322; color: #eef4ff; }
            label { color: #eef4ff; }
            button { background: #1d3a68; color: #ffffff; border-radius: 6px; padding: 8px 18px; }
            button:hover { background: #295294; }
            progressbar trough { min-height: 16px; background: #16233a; }
            progressbar progress { background: #5ea8ff; }
        """)
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)

        vbox = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=14)
        self.add(vbox)

        title = Gtk.Label()
        title.set_markup("<span size='x-large' weight='bold'>JellyXMBOS 1080p  —  SSD / SD / USB Installer</span>")
        title.set_xalign(0)
        vbox.pack_start(title, False, False, 0)

        info = Gtk.Label(
            label="Installs JellyXMBOS (KDE Plasma + JellyXMB 1080p fullscreen) with 3 GPT partitions:\n"
                  "  • Partition 1 : 1 Go EFI System (FAT32, UEFI GRUB + Kernel)\n"
                  "  • Partition 2 : 4 Go JellyXMBOS System (ext4 immutable OS — 5 Go OS total)\n"
                  "  • Partition 3 : All remaining space — User Data & Persistence (ext4)\n"
                  "    Stores installed apps, settings, and ~/JellyXMBData (Movies, TVShows, Music, Apps)."
        )
        info.set_xalign(0)
        vbox.pack_start(info, False, False, 0)

        row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
        self.combo = Gtk.ComboBoxText()
        row.pack_start(self.combo, True, True, 0)
        btn_ref = Gtk.Button(label="Refresh")
        btn_ref.connect("clicked", lambda *_: self.reload_disks())
        row.pack_start(btn_ref, False, False, 0)
        vbox.pack_start(row, False, False, 0)

        self.progress = Gtk.ProgressBar()
        self.progress.set_show_text(True)
        self.progress.set_text("Select a target SSD / NVMe / SD / USB drive")
        vbox.pack_start(self.progress, False, False, 4)

        self.status_lbl = Gtk.Label(label="")
        self.status_lbl.set_xalign(0)
        self.status_lbl.set_line_wrap(True)
        vbox.pack_start(self.status_lbl, True, True, 0)

        btns = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=12)
        self.btn_install = Gtk.Button(label="Install JellyXMBOS (5 Go)")
        self.btn_install.connect("clicked", self.on_install_clicked)
        btn_close = Gtk.Button(label="Close")
        btn_close.connect("clicked", lambda *_: Gtk.main_quit())
        btns.pack_end(self.btn_install, False, False, 0)
        btns.pack_end(btn_close, False, False, 0)
        vbox.pack_start(btns, False, False, 0)

        self.disks = []
        self.reload_disks()

    def reload_disks(self):
        self.combo.remove_all()
        self.disks = list_target_disks()
        if not self.disks:
            self.combo.append_text("No eligible disk (>= 5.6 Go) detected")
            self.combo.set_active(0)
            self.btn_install.set_sensitive(False)
        else:
            for _, label in self.disks:
                self.combo.append_text(label)
            self.combo.set_active(0)
            self.btn_install.set_sensitive(True)

    def on_install_clicked(self, _btn):
        idx = self.combo.get_active()
        if idx < 0 or idx >= len(self.disks):
            return
        dev, label = self.disks[idx]
        dlg = Gtk.MessageDialog(
            transient_for=self,
            flags=0,
            message_type=Gtk.MessageType.WARNING,
            buttons=Gtk.ButtonsType.YES_NO,
            text=f"Erase and install JellyXMBOS (5 Go) on {dev}?",
        )
        dlg.format_secondary_text(
            f"Target: {label}\n\nALL EXISTING DATA on {dev} will be erased to create:\n"
            "• 1 Go EFI (FAT32)\n• 4 Go JellyXMBOS System (ext4)\n• Remaining space: User Data & Persistence (ext4)"
        )
        resp = dlg.run()
        dlg.destroy()
        if resp != Gtk.ResponseType.YES:
            return

        self.btn_install.set_sensitive(False)
        self.progress.set_fraction(0.02)
        self.progress.set_text("Starting installation...")
        threading.Thread(target=self.run_install, args=(dev,), daemon=True).start()

    def run_install(self, dev):
        cmd = ["sudo", "-n", "/usr/local/sbin/jellyxmb-install-disk", dev]
        if os.geteuid() == 0:
            cmd = ["/usr/local/sbin/jellyxmb-install-disk", dev]
        elif subprocess.call(["sudo", "-n", "true"], stderr=subprocess.DEVNULL) != 0:
            cmd = ["pkexec", "/usr/local/sbin/jellyxmb-install-disk", dev]

        try:
            proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            last_line = ""
            for raw in proc.stdout:
                line = raw.strip()
                if not line:
                    continue
                last_line = line
                if line.startswith("PROGRESS:"):
                    parts = line.split(":", 2)
                    pct = max(0, min(100, int(parts[1]))) / 100.0
                    msg = parts[2] if len(parts) > 2 else ""
                    GLib.idle_add(self.update_ui, pct, msg)
                else:
                    GLib.idle_add(self.update_status, line)
            rc = proc.wait()
            if rc == 0:
                GLib.idle_add(self.finish_ui, True, "Installation finished! You can now reboot onto your SSD / SD drive.")
            else:
                GLib.idle_add(self.finish_ui, False, f"Installation failed (exit {rc}): {last_line}")
        except Exception as e:
            GLib.idle_add(self.finish_ui, False, f"Installer error: {e}")

    def update_ui(self, frac, msg):
        self.progress.set_fraction(frac)
        self.progress.set_text(f"{int(frac * 100)}%  —  {msg}")
        self.status_lbl.set_text(msg)
        return False

    def update_status(self, msg):
        self.status_lbl.set_text(msg)
        return False

    def finish_ui(self, ok, msg):
        self.progress.set_fraction(1.0 if ok else 0.0)
        self.progress.set_text("Done!" if ok else "Failed")
        self.status_lbl.set_text(msg)
        self.btn_install.set_sensitive(True)
        return False


if __name__ == "__main__":
    w = InstallerWindow()
    w.show_all()
    Gtk.main()
