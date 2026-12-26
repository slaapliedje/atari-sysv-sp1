#!/usr/bin/env python3
"""asvgui.py - the sp1 patcher in a window (Qt, through PySide6).

    pip install PySide6        # or the system's pyside6 package
    python3 asvgui.py

Pick a base image and where the new one goes, tick the features, set
their options, press Build. "Update a running ASV..." adds features to a
system already running on the network instead (asvlive.py). Features another one needs are ticked for
you. The build itself is asvbuild.py, run as a separate process; the
window shows its log and the command line it ran, which can be pasted
into a terminal to build the same image again.
"""
import os, shlex, subprocess, sys, tempfile, time
from math import gcd

# Qt 6 needs Windows 10 version 1809 or later; on an older one it only says
# "no Qt platform plugin could be initialized". The frozen program shows an
# exception's text in a window (it has no ctypes for a message box of ours)
if sys.platform == "win32" and sys.getwindowsversion().build < 17763:
    raise RuntimeError("ASV Patcher's window needs Windows 10 version 1809 or later, or Windows 11; "
                       "this is build %d. Please run Windows Update." % sys.getwindowsversion().build)

from PySide6.QtCore import QProcess, QProcessEnvironment, QSettings, QStandardPaths, Qt, QTimer
from PySide6.QtGui import QFont, QTextCursor
from PySide6.QtWidgets import (QApplication, QCheckBox, QComboBox, QDialog, QFileDialog, QFormLayout,
                               QGroupBox, QHBoxLayout, QLabel, QLineEdit, QListWidget,
                               QListWidgetItem, QMainWindow, QMessageBox, QPlainTextEdit, QProgressBar,
                               QPushButton, QSplitter, QTextBrowser, QVBoxLayout, QWidget)

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from asvbuild import bundle_dir, load_features, default_hatari      # noqa: E402

ASPECTS = {(4, 3): "4:3", (5, 4): "5:4", (16, 10): "16:10", (8, 5): "16:10", (16, 9): "16:9",
           (85, 48): "16:9", (683, 384): "16:9"}


# the net feature's fixed-address fields used to come filled in with
# Hatari's SLIRP addresses; a saved copy of those is not the user's choice
OLD_DEFAULTS = {("net", "ip", "10.0.2.15"), ("net", "gateway", "10.0.2.2"), ("net", "dns", "10.0.2.3")}


def open_settings():
    """the saved picks, in a plain text file: asv-patcher.ini in the patcher's
    own folder (nothing in the Windows registry or anywhere else on the PC);
    in the user's settings folder if that folder cannot be written, or when
    run from a development tree.  The first run of a bundle takes over what
    an older patcher kept in the system's own store, and empties that"""
    b = bundle_dir()
    path = None
    if b:
        top = os.path.dirname(os.path.dirname(b))
        path = os.path.join(top, "asv-patcher.ini")
        try:
            open(path, "a").close()
        except OSError:
            path = None
    if not path:
        d = QStandardPaths.writableLocation(QStandardPaths.GenericConfigLocation)
        path = os.path.join(d, "sp1", "asv-patcher.ini")
    fresh = not os.path.isfile(path) or os.path.getsize(path) == 0
    s = QSettings(path, QSettings.IniFormat)
    if fresh:
        old = QSettings("sp1", "asvpatcher")
        for k in old.allKeys():
            v = old.value(k)
            if k == "values" and isinstance(v, dict):
                for n, opts in v.items():
                    for o, x in (opts or {}).items():
                        s.setValue("opt/%s/%s" % (n, o), str(x))
            elif isinstance(v, (str, list)) and not (b and k == "hatari"):
                s.setValue(k, v)
        if b:
            old.clear()
        s.sync()
    return s


def choice_label(feature, option, value):
    """what a drop-down shows for one of an option's values"""
    if value == "":
        return "(automatic)"
    if feature == "x11" and option == "mode" and "x" in value:
        w, h = (int(x) for x in value.split("x"))
        g = gcd(w, h)
        a = ASPECTS.get((w // g, h // g))
        return "%s  (%s)" % (value, a) if a else value
    if feature == "net" and option == "mode":
        return {"dhcp": "DHCP (your router gives the address)", "static": "A fixed address"}.get(value, value)
    if feature == "kernel-ttram" and option == "ttram_mb":
        return value + " MB"
    if feature == "drivers" and option == "usb_bus":
        return {"lightning": "Lightning VME", "netusbee": "NetUSBee"}.get(value, value)
    if feature == "x11" and option == "default_wm":
        return {"olvwm-panel": "OpenLook + panel", "olvwm": "OpenLook (olvwm)", "twm": "twm", "jwm": "JWM", "mwm": "Motif (mwm)"}.get(value, value)
    return value


class Patcher(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("ASV patcher - build an Atari System V disk image")
        self.features = load_features()
        self.settings = open_settings()
        self.values = {n: {k: str(v) for k, v in f.get("options", {}).items()}
                       for n, f in self.features.items()}
        # secret options (passwords) live only here, for this session: never
        # in the saved settings, the command line shown or its arguments
        self.secrets = {n: {k: "" for k in f.get("secret", [])} for n, f in self.features.items()}
        # paths into the release bundle (its Hatari, its prebuilt files) belong
        # to this copy of the patcher: a saved one points into an older copy,
        # which may be gone or, worse, still there with the old files
        self.own = {(n, k) for n, f in self.features.items() for k in f.get("bundle", {})} \
            if bundle_dir() else set()
        for n, opts in self.values.items():
            for k in opts:
                v = self.settings.value("opt/%s/%s" % (n, k))
                if v is None or (n, k) in self.own or k in self.secrets[n]:
                    continue
                if isinstance(v, list):         # an INI value with commas in it
                    v = ", ".join(v)
                if (n, k, str(v)) in OLD_DEFAULTS:
                    continue        # a default from before 2026-12-15, not a choice
                opts[k] = str(v)
        self.proc = None
        self.current = None

        central = QWidget(); self.setCentralWidget(central)
        top = QVBoxLayout(central)

        # the images
        files = QFormLayout()
        self.base = self.path_row(files, "Base image:", "base", self.pick_base,
                                  "An ASV disk image: tenox's vanilla 1.1-06 images or the sp1 card. It is not changed.")
        self.target = QComboBox()
        for t, label in (("image", "a disk image file"),
                         ("zuluscsi", "an SD card for a ZuluSCSI"),
                         ("bluescsi", "an SD card for a BlueSCSI")):
            self.target.addItem(label, t)
        self.target.setToolTip("A disk image file for Hatari, the MiSTer or any adapter; or the files "
                               "a ZuluSCSI or BlueSCSI wants on its SD card, network device and WiFi included.")
        files.addRow("Write to:", self.target)
        self.out_paths = {"image": self.settings.value("out", "") or "",
                          "card": self.settings.value("card_out", "") or ""}
        self.out = self.path_row(files, "New image:", "out", self.pick_out,
                                 "Where the built image goes (a copy of the base with the features applied).")
        self.out_label = files.labelForField(files.itemAt(files.rowCount() - 1, QFormLayout.FieldRole).layout())
        self.ssid = QLineEdit(self.settings.value("wifi_ssid", "") or "")
        self.ssid.setToolTip("Your WiFi network's name (2.4 GHz networks only). Leave empty to fill it in later in the .ini file.")
        self.ssid.textChanged.connect(self.update_command)
        files.addRow("WiFi network:", self.ssid)
        self.password = QLineEdit(); self.password.setEchoMode(QLineEdit.Password)
        self.password.setToolTip("Its password. It goes only into the .ini file on the card; the patcher does not keep it.")
        files.addRow("WiFi password:", self.password)
        self.files_form = files
        top.addLayout(files)
        i = self.target.findData(self.settings.value("target", "image"))
        self.target.setCurrentIndex(max(i, 0))
        self.target_kind = None
        self.target.currentIndexChanged.connect(self.on_target)

        # features | details
        split = QSplitter(Qt.Horizontal)
        self.list = QListWidget()
        self.list.setMinimumWidth(340)
        picked = self.settings.value("picked") or []
        if isinstance(picked, str):
            picked = [picked]
        for n, f in self.features.items():
            it = QListWidgetItem(f["title"])
            it.setData(Qt.UserRole, n)
            it.setFlags(it.flags() | Qt.ItemIsUserCheckable)
            it.setCheckState(Qt.Checked if n in picked else Qt.Unchecked)
            self.list.addItem(it)
        self.list.itemChanged.connect(self.on_check)
        self.list.currentItemChanged.connect(lambda cur, prev: self.show_feature(cur))
        split.addWidget(self.list)

        right = QWidget(); rl = QVBoxLayout(right); rl.setContentsMargins(0, 0, 0, 0)
        self.desc = QTextBrowser()
        rl.addWidget(self.desc, 2)
        self.opt_box = QGroupBox("Options"); self.opt_form = QFormLayout(self.opt_box)
        rl.addWidget(self.opt_box)
        self.adv_box = QGroupBox("Advanced (build inputs on this computer)")
        self.adv_box.setCheckable(True); self.adv_box.setChecked(False)
        self.adv_form = QFormLayout(self.adv_box)
        self.adv_box.toggled.connect(lambda on: self.show_feature(self.list.currentItem()))
        rl.addWidget(self.adv_box)
        split.addWidget(right)
        split.setStretchFactor(1, 1)
        top.addWidget(split, 3)

        # how the build runs
        run = QGroupBox("Build tools"); rf = QFormLayout(run)
        self.tos = self.path_row(rf, "TOS 3.06 ROM:", "tos", self.pick_tos,
                                 "Your own TOS 3.06 ROM image; Hatari boots ASV with it for the steps that run inside ASV.",
                                 default="" if sys.platform == "win32" else "/usr/share/hatari/tos306us.img")
        self.hatari = self.path_row(rf, "Hatari:", "hatari", self.pick_hatari,
                                    "The Hatari with SCSI networking (github slaapliedje/hatari, branch tt-dev).",
                                    default=default_hatari())
        self.display = QComboBox()
        for d, label in (("auto", "hidden (automatic)"), ("window", "in a window"), ("dummy", "no screen at all")):
            self.display.addItem(label, d)
        i = self.display.findData(self.settings.value("display", "auto"))
        self.display.setCurrentIndex(max(i, 0))
        self.display.currentIndexChanged.connect(self.update_command)
        rf.addRow("Hatari's screen:", self.display)
        top.addWidget(run)

        # command, buttons, log
        self.cmd = QLineEdit(); self.cmd.setReadOnly(True)
        self.cmd.setToolTip("The same build from a terminal")
        top.addWidget(self.cmd)
        bl = QHBoxLayout()
        self.status = QLabel("")
        bl.addWidget(self.status, 1)
        live = QPushButton("Update a running ASV...")
        live.setToolTip("Add features to an ASV already running on your network, or update them, "
                        "without building a new image")
        live.clicked.connect(self.open_live)
        bl.addWidget(live)
        insp = QPushButton("Inspect an image...")
        insp.setToolTip("Show what an ASV image or SD card has (its features and their versions), "
                        "without booting it")
        insp.clicked.connect(self.open_inspect)
        bl.addWidget(insp)
        runb = QPushButton("Run in Hatari...")
        runb.setToolTip("Run an ASV image on this computer, or put a shortcut to it on the desktop")
        runb.clicked.connect(self.open_run)
        bl.addWidget(runb)
        self.build_btn = QPushButton("Build"); self.build_btn.clicked.connect(self.build)
        self.stop_btn = QPushButton("Stop"); self.stop_btn.clicked.connect(self.stop); self.stop_btn.setEnabled(False)
        bl.addWidget(self.build_btn); bl.addWidget(self.stop_btn)
        top.addLayout(bl)
        # one notch per finished step; the clock shows a long step is alive
        pl = QHBoxLayout()
        self.bar = QProgressBar(); self.bar.setTextVisible(False); self.bar.setRange(0, 1); self.bar.setValue(0)
        self.clock = QLabel("")
        self.clock.setMinimumWidth(self.clock.fontMetrics().horizontalAdvance("00:00:00"))
        self.clock.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
        pl.addWidget(self.bar, 1); pl.addWidget(self.clock)
        top.addLayout(pl)
        self.tick = QTimer(self); self.tick.setInterval(1000); self.tick.timeout.connect(self.show_clock)
        self.log = QPlainTextEdit(); self.log.setReadOnly(True)
        self.log.setFont(QFont("monospace")); self.log.setMaximumBlockCount(20000)
        top.addWidget(self.log, 2)

        self.resize(1000, 860)
        self.on_target()
        self.apply_requires()
        self.list.setCurrentRow(0)
        self.update_command()

    # --- helpers -------------------------------------------------------
    def path_row(self, form, label, key, picker, tip, default=""):
        saved = "" if key == "hatari" and bundle_dir() else self.settings.value(key, default)
        row = QHBoxLayout(); e = QLineEdit(saved or default)
        e.setToolTip(tip); e.textChanged.connect(self.update_command)
        b = QPushButton("Browse..."); b.clicked.connect(picker)
        row.addWidget(e, 1); row.addWidget(b)
        form.addRow(label, row)
        return e

    def pick(self, edit, title, save=False, filt="Disk images (*.img *.bin *.hda *.lz *.tar);;All files (*)"):
        start = edit.text() or os.path.expanduser("~")
        if save:
            p, _ = QFileDialog.getSaveFileName(self, title, start, filt)
        else:
            p, _ = QFileDialog.getOpenFileName(self, title, start, filt)
        if p:
            edit.setText(p)

    def pick_base(self): self.pick(self.base, "Base image")
    def card(self):
        """the adapter for an SD card, or None for an image file"""
        t = self.target.currentData()
        return None if t == "image" else t

    def on_target(self, *_):
        kind = "card" if self.card() else "image"
        if self.target_kind and self.target_kind != kind:
            self.out_paths[self.target_kind] = self.out.text()
        if self.target_kind != kind:
            self.out.setText(self.out_paths[kind])
        self.target_kind = kind
        card = kind == "card"
        self.out_label.setText("SD card:" if card else "New image:")
        self.out.setToolTip("The SD card for the adapter (FAT32 or exFAT), or a folder to copy onto it. "
                            "HD0.bin, NE4.img and the .ini go there." if card else
                            "Where the built image goes (a copy of the base with the features applied).")
        self.files_form.setRowVisible(self.ssid, card)
        self.files_form.setRowVisible(self.password, card)
        self.update_command()

    def pick_out(self):
        if self.card():
            p = QFileDialog.getExistingDirectory(self, "The SD card (or a folder)", self.out.text() or os.path.expanduser("~"))
            if p:
                self.out.setText(p)
        else:
            self.pick(self.out, "New image", save=True)
    def pick_tos(self): self.pick(self.tos, "TOS 3.06 ROM", filt="ROM images (*.img *.rom);;All files (*)")
    def pick_hatari(self): self.pick(self.hatari, "Hatari", filt="All files (*)")

    def items(self):
        return [self.list.item(i) for i in range(self.list.count())]

    def picked(self):
        """the features ticked by the user (not the ones only needed)"""
        return [it.data(Qt.UserRole) for it in self.items()
                if it.checkState() == Qt.Checked and it.data(Qt.UserRole + 1) is None]

    def needed(self):
        """every feature the build will apply, in dependency order"""
        order = []
        def add(n):
            if n in order:
                return
            for r in self.features[n].get("requires", []):
                add(r)
            order.append(n)
        for n in self.picked():
            add(n)
        return order

    def apply_requires(self):
        """tick and lock what the user's picks need; free the rest"""
        need = set(self.needed()) - set(self.picked())
        why = {}
        for n in self.needed():
            for r in self.features[n].get("requires", []):
                why.setdefault(r, []).append(self.features[n]["title"])
        self.list.blockSignals(True)
        for it in self.items():
            n = it.data(Qt.UserRole)
            if n in need:
                it.setData(Qt.UserRole + 1, "needed")
                it.setCheckState(Qt.Checked)
                it.setFlags(it.flags() & ~Qt.ItemIsUserCheckable)
                it.setToolTip("Needed by: " + ", ".join(why.get(n, [])))
                it.setForeground(Qt.darkGray)
            else:
                if it.data(Qt.UserRole + 1) is not None:
                    it.setCheckState(Qt.Unchecked)
                it.setData(Qt.UserRole + 1, None)
                it.setFlags(it.flags() | Qt.ItemIsUserCheckable)
                it.setToolTip(n)
                it.setForeground(self.list.palette().text())
        self.list.blockSignals(False)

    def on_check(self, it):
        self.apply_requires()
        self.update_command()

    # --- the feature on the right --------------------------------------
    def clear_form(self, form):
        while form.rowCount():
            form.removeRow(0)

    def show_feature(self, it):
        if it is None:
            return
        n = it.data(Qt.UserRole); f = self.features[n]
        self.current = n
        req = f.get("requires", [])
        html = "<h3>%s</h3><p>%s</p><p><small>Version %s</small></p>" % (
            f["title"], f["description"], f.get("version", 1))
        if req:
            html += "<p><i>Needs: %s</i></p>" % ", ".join(self.features[r]["title"] for r in req)
        self.desc.setHtml(html)
        self.clear_form(self.opt_form); self.clear_form(self.adv_form)
        adv = set(f.get("advanced", []))
        labels = f.get("labels", {})
        choices = f.get("choices", {})
        only_if = f.get("only_if", {})
        for k in f.get("options", {}):
            v = self.values[n][k]
            if k in only_if:            # e.g. "mode=static": shown only then
                ok, ov = only_if[k].split("=", 1)
                if self.values[n].get(ok) != ov:
                    continue
            if k in choices:
                w = QComboBox()
                vals = list(choices[k])
                if v not in vals:
                    vals.append(v)
                for c in vals:
                    w.addItem(choice_label(n, k, c), c)
                w.setCurrentIndex(vals.index(v))
                w.currentIndexChanged.connect(lambda i, n=n, k=k, w=w: self.set_value(n, k, w.itemData(i)))
                if any(c.split("=", 1)[0] == k for c in only_if.values()):
                    # other rows depend on this one: redraw once the value is in
                    w.currentIndexChanged.connect(lambda i, it=it: QTimer.singleShot(0, lambda: self.show_feature(it)))
            elif k in self.secrets[n]:
                w = QLineEdit(self.secrets[n][k]); w.setEchoMode(QLineEdit.Password)
                w.setPlaceholderText("(not saved)")
                w.textChanged.connect(lambda t, n=n, k=k: self.set_secret(n, k, t))
            else:
                w = QLineEdit(v)
                w.textChanged.connect(lambda t, n=n, k=k: self.set_value(n, k, t))
            # what the option does (feature.json "help"), then its name for
            # --set on the command line
            tip = f.get("help", {}).get(k, "")
            w.setToolTip((tip + "\n\n" if tip else "") + "On the command line: --set %s.%s=VALUE" % (n, k))
            label = labels.get(k, k.replace("_", " ")) + ":"
            if k in adv:
                if self.adv_box.isChecked():
                    self.adv_form.addRow(label, w)
            else:
                self.opt_form.addRow(label, w)
        self.opt_box.setVisible(self.opt_form.rowCount() > 0)
        self.adv_box.setVisible(bool(adv))

    def set_value(self, n, k, v):
        self.values[n][k] = v
        self.update_command()

    def set_secret(self, n, k, v):
        self.secrets[n][k] = v

    # --- the build -----------------------------------------------------
    def args(self):
        a = [os.path.join(HERE, "asvbuild.py"), "--base", self.base.text(), "--out", self.out.text(),
             "--features", ",".join(self.picked()),
             "--tos", self.tos.text(), "--hatari", self.hatari.text(),
             "--display", self.display.currentData()]
        if self.card():
            a += ["--card", self.card()]
            if self.ssid.text():
                a += ["--wifi-ssid", self.ssid.text()]
        for n in self.needed():
            for k, default in self.features[n].get("options", {}).items():
                if k in self.secrets[n]:
                    continue                # through the environment (build())
                if self.values[n][k] != str(default):
                    a += ["--set", "%s.%s=%s" % (n, k, self.values[n][k])]
        return a

    def update_command(self, *_):
        self.cmd.setText(" ".join(shlex.quote(x) for x in
                              ([sys.executable] if getattr(sys, "frozen", False) else ["python3"]) + self.args()))

    def save(self):
        s = self.settings
        self.out_paths[self.target_kind] = self.out.text()
        s.setValue("out", self.out_paths["image"]); s.setValue("card_out", self.out_paths["card"])
        s.setValue("target", self.target.currentData()); s.setValue("wifi_ssid", self.ssid.text())
        for k, e in (("base", self.base), ("tos", self.tos), ("hatari", self.hatari)):
            if not (k == "hatari" and bundle_dir()):
                s.setValue(k, e.text())
        s.setValue("picked", self.picked())
        s.remove("opt")
        for n, o in self.values.items():
            for k, v in o.items():
                if (n, k) not in self.own and k not in self.secrets[n]:
                    s.setValue("opt/%s/%s" % (n, k), v)
        s.setValue("display", self.display.currentData())

    def build(self):
        base, out = self.base.text(), self.out.text()
        problems = []
        if not os.path.isfile(base):
            problems.append("The base image does not exist.")
        card = self.card()
        if card:
            if not out:
                problems.append("Choose the SD card (or a folder to copy onto it).")
            elif not os.path.isdir(out):
                problems.append("The SD card folder does not exist: is the card in?")
        elif not out:
            problems.append("Say where the new image goes.")
        elif os.path.abspath(out) == os.path.abspath(base):
            problems.append("The new image must not be the base image.")
        elif not os.path.isdir(os.path.dirname(os.path.abspath(out))):
            problems.append("The new image's folder does not exist.")
        if not self.picked():
            problems.append("Pick at least one feature.")
        if any(self.features[n].get("guest") for n in self.needed()):
            if not os.path.isfile(self.tos.text()):
                problems.append("The TOS 3.06 ROM is needed (some features run inside ASV).")
            if not os.path.isfile(self.hatari.text()):
                problems.append("Hatari is needed (some features run inside ASV).")
        if problems:
            QMessageBox.warning(self, "Can't build yet", "\n".join(problems))
            return
        target = os.path.join(out, "HD0.bin") if card else out
        if os.path.exists(target) and QMessageBox.question(
                self, "Replace?", "%s exists. Replace it?" % target) != QMessageBox.Yes:
            return
        self.save()
        self.log.clear()
        self.proc = QProcess(self)
        self.proc.setProcessChannelMode(QProcess.MergedChannels)
        self.proc.readyReadStandardOutput.connect(self.read_output)
        self.proc.finished.connect(self.finished)
        env = QProcessEnvironment.systemEnvironment()
        env.remove("ASV_WIFI_PASSWORD")
        if card and self.password.text():
            env.insert("ASV_WIFI_PASSWORD", self.password.text())    # not on the command line
        for n, opts in self.secrets.items():
            for k, v in opts.items():
                ev = "ASV_SECRET_%s_%s" % (n.replace("-", "_").upper(), k.upper())
                env.remove(ev)
                if v and n in self.needed():
                    env.insert(ev, v)
        self.proc.setProcessEnvironment(env)
        self.proc.start(sys.executable, ["-u"] + self.args())
        self.build_btn.setEnabled(False); self.stop_btn.setEnabled(True)
        self.status.setText("Preparing the image")
        self.partial = ""; self.steps = []; self.doing = ""
        self.bar.setRange(0, 0)                 # busy until the steps are known
        self.started = time.monotonic(); self.show_clock(); self.tick.start()

    def show_clock(self):
        t = int(time.monotonic() - self.started)
        self.clock.setText("%d:%02d:%02d" % (t // 3600, t // 60 % 60, t % 60))

    def read_output(self):
        text = bytes(self.proc.readAllStandardOutput()).decode("utf-8", "replace")
        self.log.moveCursor(QTextCursor.End); self.log.insertPlainText(text); self.log.moveCursor(QTextCursor.End)
        lines = (self.partial + text).split("\n")
        self.partial = lines.pop()
        for line in lines:
            self.progress(line.rstrip("\r"))

    def progress(self, line):
        """the status line and the bar from asvbuild's and the guest's lines"""
        if "== in-ASV steps: " in line:
            self.steps = line.split("== in-ASV steps: ", 1)[1].split(", ")
            self.bar.setRange(0, len(self.steps) + 1); self.bar.setValue(1)
            self.status.setText("Starting ASV in Hatari: the first step follows in a few minutes")
            return
        if not line.startswith("== "):
            return
        w = line.strip("= ").split()
        n = len(self.steps)
        if w[:1] == ["feature"] and len(w) == 2:
            self.doing = w[1]
            at = self.steps.index(w[1]) + 1 if w[1] in self.steps else 0
            self.status.setText("Installing %s (step %d of %d). Some steps take 10 minutes or more."
                                % (w[1], at, n) if at else "Installing %s" % w[1])
        elif w[:1] == ["feature"] and w[-1:] == ["done"]:
            if w[1] in self.steps:
                self.bar.setValue(self.steps.index(w[1]) + 2)
        elif w[:1] == ["reboot"] or (w[:2] == ["asvbuild", "boot"] and w[2:3] != ["0"]):
            self.status.setText("Restarting ASV in Hatari (a few minutes)")
        elif w == ["BUILD", "DONE"]:
            self.status.setText("Finishing the image")
        elif "FAILED" in line:
            self.status.setText(line.strip("= "))

    def finished(self, code, status):
        self.build_btn.setEnabled(True); self.stop_btn.setEnabled(False)
        self.tick.stop(); self.show_clock()
        ok = code == 0 and status == QProcess.NormalExit
        if self.bar.maximum() == 0:             # no in-ASV steps, or stopped before them
            self.bar.setRange(0, 1)
        self.bar.setValue(self.bar.maximum() if ok else self.bar.value())
        done = ("Done: the SD card is ready (%s)" % self.out.text() if self.card() else "Done: %s" % self.out.text())
        self.status.setText(done if ok else "The build stopped (exit %d): see the log" % code)
        self.proc = None

    def end_build(self):
        """stop asvbuild and the Hatari under it. Killing asvbuild alone
        left its Hatari running, hidden, still writing the image: the next
        build to the same file then shared it with a second Hatari."""
        proc = self.proc
        if not proc:
            return
        if sys.platform == "win32":
            subprocess.run(["taskkill", "/PID", str(proc.processId()), "/T", "/F"],
                           capture_output=True, creationflags=0x08000000)    # no console window
        else:
            proc.terminate()                    # asvbuild stops its Hatari, then exits
        if not proc.waitForFinished(10000):
            proc.kill()

    def stop(self):
        if self.proc and QMessageBox.question(
                self, "Stop?", "Stop the build? The new image will be incomplete.") == QMessageBox.Yes:
            self.end_build()

    def closeEvent(self, ev):
        if self.proc:
            if QMessageBox.question(self, "Quit?", "A build is running. Stop it and quit?") != QMessageBox.Yes:
                ev.ignore(); return
            self.end_build()
        self.save()
        ev.accept()

    def open_live(self):
        LiveDialog(self).exec()

    def open_inspect(self):
        path, _ = QFileDialog.getOpenFileName(
            self, "Inspect an image (on an SD card, pick its HD0.bin)", self.out.text() or "",
            "Disk images (*.img *.bin *.hda);;All files (*)")
        if path:
            InspectDialog(self, path).exec()

    def open_run(self):
        path, _ = QFileDialog.getOpenFileName(
            self, "Run an ASV image in Hatari", self.out.text() or "",
            "Disk images (*.img *.bin *.hda);;All files (*)")
        if path:
            RunDialog(self, path).exec()

    def live_sets(self, order):
        """--set arguments for these features: the options set in this window"""
        a = []
        for n in order:
            for k, default in self.features[n].get("options", {}).items():
                if k in self.secrets[n]:
                    continue
                if self.values[n][k] != str(default):
                    a += ["--set", "%s.%s=%s" % (n, k, self.values[n][k])]
        return a


def html_escape(t):
    import html
    return html.escape(t)


class RunDialog(QDialog):
    """run an image in the bundled Hatari, or make a desktop shortcut (asvrun.py)"""

    def __init__(self, main, path):
        super().__init__(main)
        self.path = path; self.tos = main.tos.text(); self.hatari = main.hatari.text()
        self.setWindowTitle("Run in Hatari: " + os.path.basename(path))
        self.resize(620, 300)
        top = QVBoxLayout(self)
        t = QLabel("Hatari shows an emulated TT with a graphics card, and the image starts in it. "
                   "Your pointer is ASV's pointer.\n\n"
                   "ASV writes to the image. Before you close Hatari, shut ASV down: type "
                   "init 0 as root and wait for \"System secured for powering down.\" "
                   "To try something risky, work on a copy of the image.")
        t.setWordWrap(True); top.addWidget(t)
        self.view = QLabel(""); self.view.setWordWrap(True)
        self.view.setTextInteractionFlags(Qt.TextSelectableByMouse)
        top.addWidget(self.view, 1)
        bl = QHBoxLayout()
        self.link = QPushButton("Make a desktop shortcut"); self.link.clicked.connect(self.make_link)
        self.go = QPushButton("Run"); self.go.clicked.connect(self.run_it); self.go.setDefault(True)
        close = QPushButton("Close"); close.clicked.connect(self.accept)
        bl.addWidget(self.link); bl.addStretch(1); bl.addWidget(self.go); bl.addWidget(close)
        top.addLayout(bl)

    def start(self, *extra):
        """asvrun.py on its own: Hatari stays when the patcher is closed. What
        it says in its first seconds is shown here"""
        a = [sys.executable, "-u", os.path.join(HERE, "asvrun.py")] + list(extra)
        if self.tos:
            a += ["--tos", self.tos]
        if self.hatari and "--shortcut" not in extra:
            a += ["--hatari", self.hatari]
        kw = {"creationflags": 0x08000000} if os.name == "nt" else {"start_new_session": True}
        self.log = tempfile.TemporaryFile()
        self.child = subprocess.Popen(a + [self.path], stdout=self.log, stderr=subprocess.STDOUT,
                                      stdin=subprocess.DEVNULL, **kw)
        self.view.setText("Starting ...")
        QTimer.singleShot(3000, self.look)

    def look(self):
        self.log.seek(0)
        out = self.log.read(4000).decode("utf-8", "replace").strip()
        if self.child.poll() is None:
            out = "Running. From this computer:\n" + out if out else "Running."
        self.view.setText(out)

    def run_it(self):
        self.start()

    def make_link(self):
        self.start("--shortcut")


class InspectDialog(QDialog):
    """what an image or SD card has, read without booting it (asvinspect.py)"""

    def __init__(self, main, path):
        super().__init__(main)
        self.setWindowTitle("Inspect: " + os.path.basename(path))
        self.resize(760, 640)
        top = QVBoxLayout(self)
        self.view = QTextBrowser()
        self.view.setHtml("<p>Reading %s ...</p>" % html_escape(path))
        top.addWidget(self.view)
        close = QPushButton("Close"); close.clicked.connect(self.accept)
        bl = QHBoxLayout(); bl.addStretch(1); bl.addWidget(close); top.addLayout(bl)
        self.out = ""
        self.proc = QProcess(self)
        self.proc.setProcessChannelMode(QProcess.SeparateChannels)
        self.proc.finished.connect(self.done_reading)
        self.proc.start(sys.executable, ["-u", os.path.join(HERE, "asvinspect.py"), "--json", path])

    def done_reading(self, code, status):
        import json
        out = bytes(self.proc.readAllStandardOutput()).decode("utf-8", "replace")
        err = bytes(self.proc.readAllStandardError()).decode("utf-8", "replace").strip()
        if code != 0:
            self.view.setHtml("<p><b>Could not read it.</b></p><pre>%s</pre>" % html_escape(err or out))
            return
        i = json.loads(out)
        e = html_escape
        h = "<h3>%s</h3><p>%d MB: %s</p><table>" % (
            e(i["image"]), i["size_mb"],
            ", ".join("%s %d MB" % (f["kind"], f["size_mb"]) for f in i["filesystems"]))
        for k, label in (("hostname", "Name"), ("root_home", "Root's home"),
                         ("runlevel", "Starts in run level"), ("boot", "Boot code")):
            if i.get(k) is not None:
                h += "<tr><td>%s:&nbsp;</td><td>%s</td></tr>" % (label, e(str(i[k])))
        if i["users"]:
            h += "<tr><td>Users:&nbsp;</td><td>%s</td></tr>" % e(", ".join(i["users"]))
        if i["mounts"]:
            h += "<tr><td>Mounts:&nbsp;</td><td>%s</td></tr>" % e(", ".join(i["mounts"]))
        h += "</table>"
        if not i["record"]:
            h += ("<p><i>No feature record: a stock image, or one built before patcher 1.2 "
                  "started keeping one. Update a running ASV would offer every feature as new.</i></p>")
        have = [r for r in i["features"] if r["installed"] is not None]
        if have:
            h += "<p><b>Installed features</b></p><table cellpadding=2><tr><th align=left>Feature</th>" \
                 "<th align=left>On the image</th><th align=left>This patcher</th></tr>"
            for r in have:
                av = "-" if r["available"] is None else "version %d" % r["available"]
                newer = r["available"] is not None and r["installed"] < r["available"]
                h += "<tr><td>%s</td><td>version %d</td><td>%s%s</td></tr>" % (
                    e(r["title"]), r["installed"], av, " <b>(newer)</b>" if newer else "")
                for c in r["changes"]:
                    h += "<tr><td></td><td colspan=2><small>%d: %s</small></td></tr>" % (c["version"], e(c["text"]))
            h += "</table>"
        rest = [r["title"] for r in i["features"] if r["installed"] is None]
        if rest:
            h += "<p><b>Not installed</b></p><ul>%s</ul>" % "".join("<li>%s</li>" % e(t) for t in rest)
        self.view.setHtml(h)

    def reject(self):
        if self.proc.state() != QProcess.NotRunning:
            self.proc.kill(); self.proc.waitForFinished(2000)
        super().reject()


class LiveDialog(QDialog):
    """add or update features on a running ASV (asvlive.py)"""

    def __init__(self, main):
        super().__init__(main)
        self.main = main
        self.setWindowTitle("Update a running Atari System V")
        self.resize(900, 720)
        self.proc = None; self.info = None; self.mode = None; self.out = ""; self.after_install = False
        top = QVBoxLayout(self)
        intro = QLabel("Add features to an ASV that is already running on your network, or bring "
                       "installed ones up to date, without building a new image. The patcher logs in "
                       "as root (telnet and FTP, as every ASV has them). Use this on your own network: "
                       "both send the password unencrypted.")
        intro.setWordWrap(True); top.addWidget(intro)
        form = QFormLayout()
        self.host = QLineEdit(main.settings.value("live_host", "") or "")
        self.host.setPlaceholderText("its name or IP address, e.g. 192.168.1.50")
        form.addRow("ASV system:", self.host)
        self.pw = QLineEdit(); self.pw.setEchoMode(QLineEdit.Password)
        self.pw.setPlaceholderText("root's password (empty if root has none); not saved")
        form.addRow("Root password:", self.pw)
        top.addLayout(form)
        cl = QHBoxLayout()
        self.connect_btn = QPushButton("Connect"); self.connect_btn.clicked.connect(self.connect_to)
        self.sysinfo = QLabel("")
        cl.addWidget(self.connect_btn); cl.addWidget(self.sysinfo, 1)
        top.addLayout(cl)
        split = QSplitter(Qt.Horizontal)
        self.list = QListWidget(); self.list.setMinimumWidth(380)
        self.list.currentItemChanged.connect(lambda cur, prev: self.show_feature(cur))
        self.list.itemChanged.connect(lambda it: self.update_buttons())
        split.addWidget(self.list)
        self.desc = QTextBrowser(); split.addWidget(self.desc)
        split.setStretchFactor(1, 1)
        top.addWidget(split, 3)
        bl = QHBoxLayout()
        self.reboot = QCheckBox("Reboot the system when a feature needs it, and carry on")
        self.reboot.setChecked(True)
        self.reboot.setToolTip("Some features need a restart before the next one can go in, or to take effect. "
                               "Ticked: the patcher restarts the system and carries on. Not ticked: it stops "
                               "and tells you to restart it yourself.")
        self.status = QLabel("")
        bl.addWidget(self.reboot); bl.addWidget(self.status, 1)
        self.go = QPushButton("Install / update"); self.go.clicked.connect(self.install); self.go.setEnabled(False)
        self.go.setToolTip("Installs the ticked features on the running system. You are asked first whether "
                           "settings changed there since (host name, network address, screen mode, window "
                           "manager, time server) are kept or set to the patcher's; both versions stay on the "
                           "system, and the command asvsettings there switches between them.")
        self.stop_btn = QPushButton("Stop"); self.stop_btn.clicked.connect(self.stop); self.stop_btn.setEnabled(False)
        bl.addWidget(self.go); bl.addWidget(self.stop_btn)
        top.addLayout(bl)
        self.log = QPlainTextEdit(); self.log.setReadOnly(True)
        self.log.setFont(QFont("monospace")); self.log.setMaximumBlockCount(20000)
        top.addWidget(self.log, 2)

    def base_args(self):
        return [os.path.join(HERE, "asvlive.py"), "--host", self.host.text().strip()]

    def run(self, args, mode):
        self.mode = mode; self.out = ""
        self.proc = QProcess(self)
        self.proc.setProcessChannelMode(QProcess.MergedChannels)
        self.proc.readyReadStandardOutput.connect(self.read_output)
        self.proc.finished.connect(self.on_finished)
        env = QProcessEnvironment.systemEnvironment()
        env.remove("ASV_LIVE_PASSWORD")
        if self.pw.text():
            env.insert("ASV_LIVE_PASSWORD", self.pw.text())     # not on the command line
        for n, opts in self.main.secrets.items():
            for k, v in opts.items():
                ev = "ASV_SECRET_%s_%s" % (n.replace("-", "_").upper(), k.upper())
                env.remove(ev)
                if v:
                    env.insert(ev, v)
        self.proc.setProcessEnvironment(env)
        self.proc.start(sys.executable, ["-u"] + args)
        self.connect_btn.setEnabled(False); self.go.setEnabled(False); self.stop_btn.setEnabled(True)

    def read_output(self):
        text = bytes(self.proc.readAllStandardOutput()).decode("utf-8", "replace")
        self.out += text
        if self.mode == "install":
            self.log.moveCursor(QTextCursor.End); self.log.insertPlainText(text); self.log.moveCursor(QTextCursor.End)
            for line in text.splitlines():
                if line.startswith("== feature ") and not line.endswith("done"):
                    self.status.setText("Installing " + line[11:].strip())
                elif "rebooting" in line or "waiting for" in line:
                    self.status.setText("The system is rebooting (a few minutes)")
                elif "sending the payload" in line:
                    self.status.setText("Sending the files")

    def connect_to(self, after_install=False):
        if not self.host.text().strip():
            QMessageBox.warning(self, "No system", "Give the ASV system's name or address."); return
        self.main.settings.setValue("live_host", self.host.text().strip())
        self.list.clear(); self.desc.clear()
        self.after_install = after_install
        if not after_install:
            self.log.clear()
        self.status.setText("Done; reading the system's list again" if after_install else "Connecting...")
        self.run(self.base_args() + ["--list", "--json"], "list")

    def on_finished(self, code, status):
        self.connect_btn.setEnabled(True); self.stop_btn.setEnabled(False)
        mode, self.proc = self.mode, None
        if mode == "list":
            i = self.out.find("\n{")
            if code != 0 or i < 0:
                self.status.setText("Could not connect")
                self.log.appendPlainText(self.out)
                self.update_buttons()
                return
            import json
            self.info = json.loads(self.out[i + 1:])
            self.sysinfo.setText(self.info["system"])
            self.fill()
            self.status.setText("Done: the list shows the system as it is now." if self.after_install
                                else "Connected. Tick what to add or update.")
        else:
            ok = code == 0 and status == QProcess.NormalExit
            self.status.setText("Done." if ok else "Stopped (exit %d): see the log" % code)
            if ok:
                self.connect_to(after_install=True)     # the list as it is now
                return
        self.update_buttons()

    def fill(self):
        self.list.blockSignals(True)
        for r in self.info["features"]:
            n = r["name"]; f = self.main.features[n]
            inst, avail = r["installed"], r["available"]
            if inst is None:
                state = "not installed"
            elif inst < avail:
                state = "version %d, update to %d" % (inst, avail)
            else:
                state = "version %d, up to date" % inst
            it = QListWidgetItem("%s  (%s)" % (f["title"], state))
            it.setData(Qt.UserRole, n)
            if r["live"]:
                it.setFlags(it.flags() | Qt.ItemIsUserCheckable)
                it.setCheckState(Qt.Checked if inst is not None and inst < avail else Qt.Unchecked)
            else:
                it.setForeground(Qt.darkGray)
                it.setToolTip("Only with a new image: it changes the disk itself")
            self.list.addItem(it)
        self.list.blockSignals(False)
        self.list.setCurrentRow(0)

    def show_feature(self, it):
        if it is None or not self.info:
            return
        n = it.data(Qt.UserRole); f = self.main.features[n]
        r = next(x for x in self.info["features"] if x["name"] == n)
        html = "<h3>%s</h3><p>%s</p>" % (f["title"], f["description"])
        if r["installed"] is not None:
            html += "<p>Installed: version %d. Available: version %d.</p>" % (r["installed"], r["available"])
        if r["changes"]:
            html += "<p><b>New since the installed version:</b></p><ul>%s</ul>" % "".join(
                "<li>%d: %s</li>" % (c["version"], c["text"]) for c in r["changes"])
        if not r["live"]:
            html += "<p><i>This one changes the disk itself (its slices, boot sectors or kernel files), " \
                    "so it comes only with a new image.</i></p>"
        req = [x for x in f.get("requires", []) if not next(
            y for y in self.info["features"] if y["name"] == x)["installed"]]
        if req:
            html += "<p><i>Also installs what it needs: %s</i></p>" % ", ".join(
                self.main.features[x]["title"] for x in req)
        if f.get("options"):
            html += "<p><small>Its options are the ones set in the main window.</small></p>"
        self.desc.setHtml(html)

    def picked(self):
        return [self.list.item(i).data(Qt.UserRole) for i in range(self.list.count())
                if self.list.item(i).checkState() == Qt.Checked]

    def update_buttons(self):
        self.go.setEnabled(self.proc is None and bool(self.info) and bool(self.picked()))

    def install(self):
        p = self.picked()
        if not p:
            return
        # as a package update asks about a changed configuration file: what
        # the owner changed on the system stays unless they say otherwise
        box = QMessageBox(QMessageBox.Question, "Install?", "Install or update on %s:\n\n%s\n\nUsers logged in "
                          "to it may be interrupted%s." % (self.host.text(), "\n".join(
                              self.main.features[n]["title"] for n in p),
                              ", and it may reboot" if self.reboot.isChecked() else ""), parent=self)
        box.setInformativeText(
            "Settings changed on that system since these were installed (its name, network address, "
            "screen mode, window manager, time server...) can be kept or set to the patcher's.\n\n"
            "Either way the log shows the differences, both versions stay on the system, and "
            "the command asvsettings there switches between them.")
        keep = box.addButton("Keep its settings", QMessageBox.AcceptRole)
        dflt = box.addButton("Use the patcher's", QMessageBox.DestructiveRole)
        box.addButton(QMessageBox.Cancel)
        box.setDefaultButton(keep)
        box.exec()
        if box.clickedButton() not in (keep, dflt):
            return
        import asvbuild
        order = asvbuild.resolve(self.main.features, p)
        args = self.base_args() + ["--features", ",".join(p)] + self.main.live_sets(order)
        args += ["--settings", "defaults" if box.clickedButton() is dflt else "keep"]
        if self.reboot.isChecked():
            args.append("--reboot")
        self.log.clear()
        self.status.setText("Preparing")
        self.run(args, "install")

    def stop(self):
        if self.proc and QMessageBox.question(
                self, "Stop?", "Stop? A feature half installed on the system may need installing again.") == QMessageBox.Yes:
            if sys.platform == "win32":
                subprocess.run(["taskkill", "/PID", str(self.proc.processId()), "/T", "/F"],
                               capture_output=True, creationflags=0x08000000)
            else:
                self.proc.terminate()
            self.proc.waitForFinished(5000)

    def reject(self):
        if self.proc:
            if QMessageBox.question(self, "Close?", "Something is running. Stop it and close?") != QMessageBox.Yes:
                return
            self.proc.kill(); self.proc.waitForFinished(5000)
        super().reject()


def main():
    app = QApplication(sys.argv)
    w = Patcher(); w.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
