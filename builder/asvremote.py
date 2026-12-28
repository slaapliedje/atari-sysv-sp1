"""asvremote - talking to a running Atari System V over the network, for
asvlive: a telnet login that runs shell commands and returns their output
and exit status, and FTP to move files both ways. Both are on every ASV
(inetd), so nothing has to be installed there first.

Only the standard library: telnetlib is gone from new Pythons, so the
telnet part is a few lines here; ftplib carries the files.
"""
import binascii, ftplib, io, os, re, socket, time

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240


class LoginError(Exception):
    pass


class Telnet:
    """one login shell (root's sh). run() sends a command and waits for the
    status line it is given, so the output in between is the command's"""

    def __init__(self, host, port=23, user="root", password="", timeout=60, log=None):
        self.log = log or (lambda *a: None)
        self.s = socket.create_connection((host, port), timeout=15)
        self.s.settimeout(0.5)
        self.buf = b""
        t = self.until(rb"login: *$", timeout)
        if t is None:
            raise LoginError("%s: no login prompt" % host)
        self.send(user)
        t = self.until(rb"(Password: *|# *|\$ *)$", 30)
        if t is None:
            raise LoginError("%s: no answer after the user name" % host)
        if t.rstrip().endswith(b":"):
            self.send(password)
            t = self.until(rb"(# *|\$ *|Login incorrect.*login: *)$", 60)
            if t is None or b"incorrect" in t:
                raise LoginError("%s: the password was not accepted" % host)
        elif password:
            self.log("(no password was asked for)")
        # a known prompt, no history of the login's chatter, and no
        # terminal games: the commands' output is what comes back
        self.send("PS1='asvlive# '; export PS1; stty -echo 2>/dev/null")
        if self.until(rb"asvlive# *$", 30) is None:
            raise LoginError("%s: no shell prompt after login" % host)
        self.buf = b""

    def send(self, line):
        self.s.sendall(line.encode("latin1") + b"\r\n")

    def _recv(self):
        try:
            d = self.s.recv(4096)
        except socket.timeout:
            return b""
        if not d:
            raise ConnectionError("the connection was closed")
        out = bytearray(); i = 0
        while i < len(d):
            c = d[i]
            if c == IAC and i + 1 < len(d):
                op = d[i + 1]
                if op in (DO, DONT, WILL, WONT) and i + 2 < len(d):
                    # refuse everything: a plain line-at-a-time session
                    self.s.sendall(bytes([IAC, WONT if op in (DO, DONT) else DONT, d[i + 2]]))
                    i += 3; continue
                if op == SB:
                    j = d.find(bytes([IAC, SE]), i)
                    i = len(d) if j < 0 else j + 2; continue
                if op == IAC:
                    out.append(IAC)
                i += 2; continue
            out.append(c); i += 1
        return bytes(out).replace(b"\r", b"")

    def until(self, pattern, timeout):
        """read until the text so far matches PATTERN (bytes regex): the text,
        or None at the timeout"""
        end = time.time() + timeout
        rx = re.compile(pattern, re.S)
        while time.time() < end:
            self.buf += self._recv()
            if rx.search(self.buf):
                t, self.buf = self.buf, b""
                return t
        return None

    def run(self, cmd, timeout=120):
        """(exit status, output) of a shell command line"""
        line = "%s; echo \"@@asvlive\"\"=$?@@\"" % cmd
        if len(line) > 250:
            # ASV's terminal line holds 256 characters; more is cut off
            raise ValueError("command too long for one line: %s" % cmd)
        self.buf = b""
        self.send(line)
        t = self.until(rb"@@asvlive=(\d+)@@\n.*asvlive# *$", timeout)
        if t is None:
            raise TimeoutError("no end of: %s" % cmd)
        m = re.search(rb"@@asvlive=(\d+)@@", t)
        out = t[:m.start()].decode("latin1")
        # the command's own echo, where the terminal still echoes
        first = out.split("\n", 1)
        if first[0].strip().endswith('@@"') and len(first) > 1:
            out = first[1]
        return int(m.group(1)), out

    def put(self, data, remote, progress=None):
        """a file through the session itself, uuencoded (no FTP needed)"""
        self.run("rm -f %s %s.uu" % (remote, remote))
        self.send("cat > %s.uu" % remote)
        time.sleep(1)
        lines = [b"begin 644 asvlive.bin"]
        for i in range(0, len(data), 45):
            lines.append(binascii.b2a_uu(data[i:i + 45], backtick=True).rstrip(b"\n"))
        lines += [b"`", b"end"]
        sent = 0
        for i in range(0, len(lines), 64):
            block = b"\r\n".join(lines[i:i + 64]) + b"\r\n"
            # (not sendall: with the socket's short timeout it gives up as
            # soon as a slow link's window is full; a real TT's is)
            view = memoryview(block); idle = time.time()
            while view:
                try:
                    k = self.s.send(view)
                    view = view[k:]; idle = time.time()
                except socket.timeout:
                    if time.time() - idle > 180:
                        raise TimeoutError("sending %s through telnet stalled" % remote)
                self.buf += self._recv()        # keep the other way flowing
            sent += len(block)
            if progress:
                progress(min(i + 64, len(lines)), len(lines))
        time.sleep(1)
        self.s.sendall(b"\x04")
        if self.until(rb"asvlive# *$", 300) is None:
            raise TimeoutError("no prompt after sending %s" % remote)
        d, n = os.path.split(remote)
        self.run("cd %s" % (d or "/"))
        rc, out = self.run("uudecode %s.uu && mv asvlive.bin %s && rm -f %s.uu && ls -l %s"
                           % (n, n, n, n), timeout=600)
        self.run("cd /")
        if rc or str(len(data)) not in out.split():
            raise IOError("sending %s through telnet failed: %s" % (remote, out.strip()))

    def get(self, remote):
        rc, out = self.run("uuencode %s asvlive.bin" % remote, timeout=600)
        if rc:
            raise IOError("cannot read %s: %s" % (remote, out.strip()))
        data = bytearray(); on = False
        for l in out.splitlines():
            if l.startswith("begin "):
                on = True; continue
            if l.strip() == "end":
                break
            if on and l:
                try:
                    data += binascii.a2b_uu(l.encode("latin1"))
                except binascii.Error:
                    data += binascii.a2b_uu(l.encode("latin1").rstrip() + b" " * 4)
        return bytes(data)

    def close(self):
        try:
            self.send("exit")
            time.sleep(0.5)
        except OSError:
            pass
        self.s.close()


class Ftp:
    """FTP as root: passive mode first (a PC behind its own firewall), else
    active (an ftpd without PASV, or a NAT such as the emulator's)"""

    def __init__(self, host, port=21, user="root", password="", log=None, telnet=None):
        self.log = log or (lambda *a: None)
        self.host, self.port, self.user, self.password = host, port, user, password
        self.f = None
        self.passive = True
        self.telnet = telnet        # the fallback when FTP will not log in
        self.via_telnet = False

    def _usable(self):
        """False (use telnet) when FTP cannot log in: ASV's ftpd refuses an
        empty password, which a stock system's root has"""
        if self.via_telnet:
            return False
        try:
            self._open()
            return True
        except (OSError, ftplib.Error, LoginError) as e:
            if self.telnet is None:
                raise
            self.log("FTP will not log in (%s); sending through telnet instead (slower)" % e)
            self.via_telnet = True
            return False

    def _open(self):
        if self.f is not None:
            return self.f
        f = ftplib.FTP()
        f.connect(self.host, self.port, timeout=60)
        try:
            f.login(self.user, self.password)
        except ftplib.error_perm as e:
            raise LoginError("ftp: %s" % e)
        f.voidcmd("TYPE I")
        back = os.environ.get("ASVLIVE_FTP_PORT_HOST")
        if back:
            # behind a NAT (the emulator's), the address it can reach us at
            def makeport(f=f, back=back):
                sock = socket.create_server(("", 0))
                f.sendport(back, sock.getsockname()[1])
                if f.timeout is not None:
                    sock.settimeout(f.timeout)
                return sock
            f.makeport = makeport
        self.f = f
        return f

    def _xfer(self, fn, fallback):
        for attempt in (0, 1):
            f = self._open()
            f.set_pasv(self.passive)
            try:
                return fn(f)
            except (OSError, ftplib.Error) as e:
                try:
                    f.close()
                except OSError:
                    pass
                self.f = None
                if attempt or not self.passive:
                    if self.telnet is None:
                        raise
                    self.log("ftp: no data connection either way (%s); using telnet instead" % e)
                    self.via_telnet = True
                    return fallback()
                self.log("ftp: passive mode did not work (%s); trying active" % e)
                self.passive = False

    def put(self, local, remote):
        if not self._usable():
            last = [0]
            def prog(i, n):
                if i * 10 // n != last[0]:
                    last[0] = i * 10 // n; self.log("  %d%%" % (last[0] * 10))
            return self.telnet.put(open(local, "rb").read(), remote, prog)
        last = [0]
        def prog(i, n):
            if i * 10 // n != last[0]:
                last[0] = i * 10 // n; self.log("  %d%%" % (last[0] * 10))
        with open(local, "rb") as src:
            self._xfer(lambda f: (src.seek(0), f.storbinary("STOR " + remote, src, 8192)),
                       lambda: self.telnet.put(open(local, "rb").read(), remote, prog))


    def get(self, remote):
        if not self._usable():
            return self.telnet.get(remote)
        out = io.BytesIO()
        def fetch(f):
            out.seek(0); out.truncate()
            f.retrbinary("RETR " + remote, out.write, 8192)
        r = self._xfer(fetch, lambda: self.telnet.get(remote))
        return r if isinstance(r, bytes) else out.getvalue()

    def close(self):
        if self.f is not None:
            try:
                self.f.quit()
            except (OSError, ftplib.Error):
                pass
            self.f = None
