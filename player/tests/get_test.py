#!/usr/bin/env python3
"""Tests mpctube-get with a pretend yt-dlp and no internet: get_test.py PROGRAM FOLDER VIDEO.mp4
The pretend one does something else for each video id. FOLDER is ours to fill."""
import http.client, json, os, shutil, signal, socket, stat, subprocess, sys, threading, time

prog, top, video = (os.path.abspath(a) for a in sys.argv[1:4])
bad = 0
def check(ok, what):
    global bad
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    bad += not ok

FAKE = r'''#!/usr/bin/python3 -I
import os, sys, time, shutil, subprocess
a, me = sys.argv[1:], os.path.realpath(sys.argv[0])
new = b"#NEW" in open(me, "rb").read()[-40:]
mode = open("%(top)s/update").read().strip()
if a[-1] == "--version": print("2026.12.24" if new else "2026.12.12"); sys.exit(1 if mode == "broken" and new else 0)
if a[-1] == "-U":
    if me.startswith("%(top)s"): sys.exit("ERROR: it would have changed the plugin's own file")
    if mode == "offline": print("ERROR: Failed to resolve 'github.com'", file=sys.stderr); sys.exit(1)
    if mode != "none": open(me, "a").write("\n#NEW\n")
    sys.exit(0)
vid = a[-1].split("v=")[1]
open("%(top)s/calls", "a").write(repr(a) + "\n")
sound = any("ba[" in x for x in a)   # the second pass asks for the sound on its own
def die(w): print("ERROR: [youtube] " + vid + ": " + w, file=sys.stderr); sys.exit(1)
def tell(secs="1", size=None, live="not_live", title="A title"):
    print("[youtube] looking", file=sys.stderr); print("TUBE", secs, size if size is not None else len(data), live, title, file=sys.stderr, flush=True)
def send(d): sys.stdout.buffer.write(d); sys.stdout.buffer.flush()
data = open("%(video)s", "rb").read()
k = vid.rstrip("_")
if sound:   # whatever the video did, its sound is a small file of its own, unless it has none
    if k == "nosound": die("Requested format is not available")
    tell(title="sound", size=4096); send(b"M4A!" * 1024); sys.exit(0)
if k in ("good", "nosound"): tell(title="Night Drive" if k == "good" else "No sound"); send(data)
elif k == "slow":
    tell(title="Slow one")
    for i in range(60): send(data[len(data) * i // 60:len(data) * (i + 1) // 60]); time.sleep(.05)
elif k == "forever":
    subprocess.Popen(["/bin/sleep", "987"]); tell(title="Forever", size=10**8)
    while True: send(b"x" * 1000); time.sleep(.02)
elif k == "nosize": tell(size="NA", secs="NA", live="NA", title="No size"); send(data)
elif k == "odd": tell(title='../..//a\\b: "What?" <x> | \x07 $HOME `ls` \U0001F525 \u00fcber' + "\u00e9" * 80 + " ..."); send(data)
elif k == "empty": tell(title="???"); send(data)
elif k == "dots": tell(title="..hidden"); send(data)
elif k == "html": tell(title="<img src=x onerror=alert(1)> \"q\""); send(data)
elif k == "long": tell(secs="901"); send(data)
elif k == "live": tell(secs="NA", live="is_live"); send(data)
elif k == "huge": tell(size=10**16); send(data)
elif k == "half": tell(); send(data[:len(data) * 2 // 3])
elif k == "brk": tell(); send(data[:9999]); die("Connection reset by peer")
elif k == "none": die("Video unavailable")
elif k == "signin": die("Sign in to confirm you're not a bot")
elif k == "offline": die("Unable to download webpage: Failed to resolve 'www.youtube.com'")
elif k == "format": die("Requested format is not available")
elif k == "change": die("Some new trouble on this page")
elif k == "mute": time.sleep(60)
elif k == "noise": sys.stderr.write("x" * 100000 + "\n"); tell(title="Noisy"); send(data)
elif k == "crash": os.kill(os.getpid(), 9)   # 9, not a crash signal: SIGSEGV makes macOS pop a "Python quit unexpectedly" dialog every run, and get.c cannot tell the two apart
else: die("Video unavailable")
'''

class Get:
    def __init__(self, name, **env):
        self.top = os.path.join(top, name)
        shutil.rmtree(self.top, ignore_errors=True)
        for d in ("Content", "home", "Videos", "Other"): os.makedirs(os.path.join(self.top, d))
        c = self.top + "/Content/"
        open(c + "yt-dlp", "w").write(FAKE % {"top": self.top, "video": video}); os.chmod(c + "yt-dlp", 0o755)
        shutil.copy("/usr/bin/true", c + "qjs"); open(c + "yt-dlp.version", "w").write("2026.12.12\n"); self.mode("new")
        self.log = open(self.top + "/log", "w")
        self.p = subprocess.Popen([prog, c, self.top + "/home"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log, text=True, env={"MPCTUBE_DRY": self.top, "PATH": "/usr/bin:/bin", **env})
        self.said, self.url = [], None
        threading.Thread(target=self.listen, daemon=True).start()
    def listen(self):
        for l in self.p.stdout:
            self.said.append(l.rstrip("\n"))
            if l[0] == "A": self.url = l[1:].strip() or None
    def mode(self, m): open(self.top + "/update", "w").write(m)
    def tell(self, *lines):
        for l in lines: self.p.stdin.write(l + "\n")
        self.p.stdin.flush()
    def until(self, f, secs=8):
        end = time.time() + secs
        while time.time() < end:
            if f(): return True
            time.sleep(.02)
        return False
    def open(self, folder="Videos"):
        self.tell("F" + os.path.join(self.top, folder), "O")
        self.until(lambda: self.url)
        rest = self.url.split("//")[1]
        self.host, self.code = rest.split("/"); self.port = int(self.host.split(":")[1])
        return self
    def ask(self, way, path, body=None, code=None, head={}):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        c.request(way, "/" + (self.code if code is None else code) + path, body.encode() if body is not None else None, head)
        r = c.getresponse(); t = r.read().decode(); c.close()
        return r.status, t
    def get(self, link): return self.ask("POST", "/get", link)
    def jobs(self): return json.loads(self.ask("GET", "/state")[1])["jobs"]
    def job(self, title=None): return next((j for j in self.jobs() if title is None or title in j["title"]), None)
    def ends(self, secs=8): self.until(lambda: self.jobs() and self.jobs()[0]["state"] > 2, secs); return self.jobs()[0]
    def files(self, folder="Videos"): return sorted(f for f in os.listdir(os.path.join(self.top, folder)) if not f.endswith(".m4a"))
    def sounds(self, folder="Videos"): return sorted(f for f in os.listdir(os.path.join(self.top, folder)) if f.endswith(".m4a"))
    def last(self): return next((l for l in reversed(self.said) if l[0] == "J"), "")
    def stop(self):
        self.p.stdin.close()
        try: return self.p.wait(5)
        except subprocess.TimeoutExpired: self.p.kill(); return "still there"

def vid(k): return k + "_" * (11 - len(k))
def link(k): return "https://www.youtube.com/watch?v=" + vid(k)
def ours(): return [d for d in os.listdir("/tmp") if d.startswith("mpctube-get.")]

def links():
    g = Get("links").open()
    n = 0
    for text in ("https://www.youtube.com/watch?v=%s", "youtube.com/watch?v=%s", "https://youtu.be/%s?si=AbC-dEf", "http://m.youtube.com/watch?app=desktop&v=%s&t=3s", "https://music.youtube.com/watch?v=%s&list=RDx",
                 "https://www.youtube.com/shorts/%s", "https://www.youtube.com/live/%s?feature=share", "https://www.youtube.com/embed/%s", "Look at this! https://youtu.be/%s  :)", "https://www.youtube.com/watch?list=PLabc&v=%s&index=4"):
        n += 1; v = "ok%09d" % n
        s, t = g.get(text % v)
        g.until(lambda: g.jobs()[0]["state"] == 4)
        calls = open(g.top + "/calls").read().strip().split("\n")
        check(s == 200 and len(calls) == n and calls[-1].endswith("'https://www.youtube.com/watch?v=%s']" % v) and "--no-playlist" in calls[-1], "takes " + text % "ID")
    for text in ("", "hello", "https://vimeo.com/12345", "https://notyoutube.com/watch?v=abcdefghijk", "https://www.youtube.com/watch?v=short", "https://www.youtube.com/watch?v=abcdefghijklm", "https://www.youtube.com/playlist?list=PLabcdefghijk",
                 "https://www.youtube.com/@someone", "--exec=ls", "; touch " + g.top + "/hacked", "https://youtu.be/$(touch x)"):
        s, t = g.get(text)
        check(s == 400 and "link to a YouTube video" in t, "not " + (text or "(nothing)")[:60])
    check(len(open(g.top + "/calls").read().strip().split("\n")) == n, "and none of those started yt-dlp")
    check(g.stop() == 0, "leaves when the stage does")

def fails():
    g = Get("fails", MPCTUBE_STUCK="1500").open()
    for k, say in (("long", "Too long (15 minutes at most)"), ("live", "Can't save a live stream"), ("huge", "Not enough room on the drive"), ("half", "Didn't work. Update yt-dlp?"), ("brk", "No internet connection"),
                   ("none", "That video isn't available"), ("signin", "YouTube wants a sign-in for it"), ("offline", "No internet connection"), ("format", "No version of it we can play"), ("change", "Didn't work. Update yt-dlp?"),
                   ("crash", "Didn't work. Update yt-dlp?"), ("mute", "YouTube stopped answering")):
        g.get(link(k)); j = g.ends(); g.until(lambda: say in g.last())
        check(j["state"] == 4 and j["say"] == say and len(say) <= 31 and g.last() == "J4 %d 0 %s" % (j["percent"], say), k + ": " + say)
    check(g.files() == [], "none of them left a file")
    os.rename(g.top + "/Videos", g.top + "/Gone"); g.get(link("good")); check(g.ends()["say"] == "Can't find that folder now", "a drive that's pulled out")
    os.rename(g.top + "/Gone", g.top + "/Videos"); os.chmod(g.top + "/Videos", 0o555); g.get(link("good")); g.until(lambda: g.jobs()[0]["say"] != "Can't find that folder now" and g.jobs()[0]["state"] > 2)
    check(g.jobs()[0]["say"] == "Can't write to that folder", "a folder we can't write to"); os.chmod(g.top + "/Videos", 0o755)
    g.get(link("good")); check(g.until(lambda: g.files() == ["Night Drive.mp4"]), "after all that, a good one still works")
    g.stop()

def saves():
    g = Get("saves").open()
    open(g.top + "/Videos/.mpctube-abcdefghijk.part", "w").write("x"); open(g.top + "/Videos/.mpctube-mine", "w").write("x")
    g.get(link("good")); j = g.ends()
    check(j["state"] == 3 and j["title"] == "Night Drive" and j["percent"] == 100 and open(g.top + "/Videos/Night Drive.mp4", "rb").read() == open(video, "rb").read(), "a video arrives whole, under its title")
    check(g.files() == [".mpctube-mine", "Night Drive.mp4"], "half a video from a crash is cleared away, and nothing else")
    check(g.until(lambda: g.last() == "J3 100 0 Night Drive"), "the MPC hears it's done")
    check(g.sounds() == [".Night Drive.mp4.m4a"], "its sound is kept beside it, hidden, where ready_make() looks")
    check(open(g.top + "/Videos/.Night Drive.mp4.m4a", "rb").read() == b"M4A!" * 1024, "and it is the sound that came down, whole")
    g.get(link("nosound")); check(g.until(lambda: "No sound.mp4" in g.files()), "a video whose sound won't come is still saved")
    check(g.sounds() == [".Night Drive.mp4.m4a"] and not g.files("Videos").count(".mpctube-nosound___.m4a.part"), "with no sound beside it, and nothing left half-written")
    g.get(link("good")); check(g.until(lambda: "Night Drive 2.mp4" in g.files()), "the same name again gets a number")
    for k, name in (("nosize", "No size.mp4"), ("empty", "YouTube empty______.mp4"), ("dots", "hidden.mp4"), ("noise", "Noisy.mp4")):
        g.get(link(k)); check(g.until(lambda: name in g.files()), k + " becomes " + name)
    before = set(g.files()); g.get(link("odd")); g.until(lambda: set(g.files()) - before and g.jobs()[0]["state"] == 3); name = (set(g.files()) - before).pop()
    check(not set('\\/:*?"<>|\x07') & set(name) and len(name.encode()) <= 104 and name.endswith("\u00e9.mp4") and name[0] == "a", "an odd title becomes " + name[:44] + "...")
    s, t = 0, ""; g.get(link("html")); g.until(lambda: g.jobs()[0]["state"] == 3); s, t = g.ask("GET", "/state"); check("<" not in t and "<img" in g.jobs()[0]["title"], "a title can't put anything on the phone page")
    # the folder changes during a download, and videos start playing
    g.get(link("slow")); g.until(lambda: g.jobs()[0]["state"] == 2); g.tell("F" + g.top + "/Other", "P1"); s, t = g.get(link("slow")); check(s == 200, "the same video for another folder is fine")
    check(g.get(link("slow"))[0] == 400, "but not twice for the same one"); g.tell("P0")
    check(g.until(lambda: "Slow one.mp4" in g.files() and "Slow one.mp4" in g.files("Other"), 15), "each goes in the folder that was open when it was asked for")
    check(not ours() or all(os.stat("/tmp/" + d).st_uid != os.getuid() for d in ours()) or g.until(lambda: not ours()), "no temporary files left")
    g.stop()

def queue():
    g = Get("queue").open()
    check([g.get(link("forever"))[0]] + [g.get("youtu.be/" + "%011d" % i)[0] for i in range(7)] == [200] * 8 and g.get(link("good"))[0] == 400, "eight in line, and no more")
    check(g.until(lambda: g.last().startswith("J2") and " 7 Forever" in g.last()), "the MPC hears how many wait")
    ids = {j["title"]: j["id"] for j in g.jobs()}
    g.ask("POST", "/stop", str(ids["youtu.be/00000000006"])); check(g.job("youtu.be/00000000006")["say"] == "Stopped", "stopping one that waits")
    pid = subprocess.run(["pgrep", "-f", "sleep 987"], capture_output=True, text=True).stdout.split()
    g.ask("POST", "/stop", str(ids["Forever"])); check(g.job("Forever")["say"] == "Stopped" and g.files() == [], "stopping one that runs leaves no file")
    check(pid and g.until(lambda: not subprocess.run(["pgrep", "-f", "sleep 987"], capture_output=True).stdout), "nor anything it had started")
    check(g.until(lambda: all(j["state"] == 4 for j in g.jobs())), "the others had their turn"); check(g.get(link("good"))[0] == 200 and len(g.jobs()) == 8 and g.until(lambda: g.files() == ["Night Drive.mp4"]), "and there's room again")
    # the stage goes in the middle of a download
    g.get(link("forever")); g.until(lambda: g.jobs()[0]["state"] == 2 and len(g.files()) == 2)
    check(g.stop() == 0 and g.files() == ["Night Drive.mp4"] and not subprocess.run(["pgrep", "-f", "sleep 987"], capture_output=True).stdout, "when the stage goes, everything stops and half a video is cleared away")

def page():
    g = Get("page")
    g.tell("O"); g.until(lambda: g.url); g.open.__self__; rest = g.url.split("//")[1]; g.host, g.code = rest.split("/"); g.port = int(g.host.split(":")[1])
    check(g.get(link("good")) == (400, "Pick a folder on the MPC first."), "no folder yet")
    g.tell("F" + g.top + "/Videos"); time.sleep(.1)
    s, t = g.ask("GET", ""); check(s == 200 and "Download from YouTube" in t and "<svg" in t and "--pink" in t and "TOKENS" not in t and "http" not in t.split("</svg>")[1], "the page, with nothing from elsewhere")
    check(len(g.code) == 8 and [g.ask("GET", "/state", code=c)[0] for c in ("", "abcdefgh", g.code[:7], g.code + "x")] == [404] * 4 and g.ask("POST", "/get", link("good"), code="abcdefgh")[0] == 404, "without the code there's nothing")
    check(g.until(lambda: g.said.count("S") == 1), "a phone with the right address tells the MPC the code has done its job")
    g.ask("GET", ""); g.ask("GET", "/state"); time.sleep(.2)
    check(g.said.count("S") == 1, "once, however many times the phone asks")
    check(g.get("x" * 5000)[0] == 413 and g.ask("GET", "/../../etc/passwd")[0] == 404 and g.ask("PUT", "/get", "x")[0] == 404, "too much, other files and other ways are refused")
    check(g.ask("POST", "/get", link("good"), head={"Content-Length": "-5"})[0] in (400, 413), "a length below zero")
    def raw(b):
        s = socket.create_connection(("127.0.0.1", g.port)); s.settimeout(3); s.sendall(b)
        try: return s.recv(100)
        except OSError: return b""
    check(b"400" in raw(b"\0\0\0\0\r\n\r\n") and b"404" in raw(b"nonsense\r\n\r\n"), "nonsense")
    held = [socket.create_connection(("127.0.0.1", g.port)) for _ in range(30)]
    for h in held[:15]: h.sendall(b"POST /")
    check(g.ask("GET", "/state")[0] == 200, "thirty phones that never finish asking"); [h.close() for h in held]
    out = []; ts = [threading.Thread(target=lambda: out.append(g.ask("GET", "/state")[0])) for _ in range(8)]; [t.start() for t in ts]; [t.join() for t in ts]; check(out == [200] * 8, "eight at once")
    p2 = Get("page2").open(); check(p2.port != g.port and p2.code != g.code, "another one takes the next port, with its own code"); p2.stop()
    g.get(link("slow")); g.until(lambda: g.jobs()[0]["state"] == 2); g.tell("C"); g.until(lambda: g.said[-1] == "A" or "A" in g.said)
    check("A" in g.said and g.p.poll() is None, "closing the page lets a download finish")
    def shut_out():   # refused, or another part of this test run has taken the port and doesn't know our code
        try: socket.create_connection(("127.0.0.1", g.port), timeout=2).close()
        except OSError: return True
        try: return g.ask("GET", "/state")[0] == 404
        except OSError: return True
    check(g.until(shut_out, 3), "and closes the port at once, download or no download"); check(g.until(lambda: g.p.poll() == 0) and g.files() == ["Slow one.mp4"] and g.last() == "J3 100 0 Slow one", "and then it leaves by itself")
    i = Get("idle", MPCTUBE_IDLE="700").open(); check(i.until(lambda: i.p.poll() == 0, 3) and i.said[-1] == "A", "it closes when nobody uses it")
    r = Get("rescan").open()
    check(r.ask("GET", "/state")[0] == 200 and r.until(lambda: r.said.count("S") == 1), "a phone arrives")
    r.get(link("slow")); r.until(lambda: r.jobs() and r.jobs()[0]["state"] == 2)   # a download keeps it alive across a close
    r.tell("C"); r.until(lambda: r.url is None); r.tell("O"); check(r.until(lambda: r.url), "the page opens again while a video comes down")
    r.host, r.code = r.url.split("//")[1].split("/"); r.port = int(r.host.split(":")[1])
    check(r.ask("GET", "/state")[0] == 200 and r.until(lambda: r.said.count("S") == 2), "and waits for a phone afresh, because the code is a new one"); r.stop()

def update():
    g = Get("update").open()
    def go(mode): g.mode(mode); g.ask("POST", "/update"); time.sleep(.1); return g.ends()
    j = go("offline"); check(j["say"] == "No internet connection", "updating without internet")
    j = go("broken"); check(j["say"] == "The update didn't work" and os.listdir(g.top + "/home") == [], "a new one that doesn't run isn't kept")
    j = go("none"); check(j["say"] == "yt-dlp 2026.12.12 is the newest", "nothing newer")
    open(g.top + "/home/yt-dlp-notes.txt", "w").write("x"); open(g.top + "/home/yt-dlp-2026.12.20", "w").write("old")
    os.remove(g.top + "/home/yt-dlp-2026.12.20")
    j = go("new"); check(j["state"] == 3 and j["say"] == "yt-dlp is now 2026.12.24" and sorted(os.listdir(g.top + "/home")) == ["yt-dlp-2026.12.24", "yt-dlp-notes.txt"], "a newer one is kept")
    check(json.loads(g.ask("GET", "/state")[1])["version"] == "2026.12.24" and open(g.top + "/Content/yt-dlp").read() == FAKE % {"top": g.top, "video": video}, "and used, next to the plugin's own")
    g.get(link("good")); check(g.until(lambda: g.files() == ["Night Drive.mp4"]), "it downloads"); g.stop()
    check(all(len(l.split(" ", 3)[3]) <= 31 for l in g.said if l[0] == "J"), "short enough for the MPC's page")

parts = [links, fails, saves, queue, page, update]
if len(sys.argv) > 4: next(p for p in parts if p.__name__ == sys.argv[4])(); sys.exit(bad > 0)
runs = [(p.__name__, subprocess.Popen([sys.executable, *sys.argv, p.__name__], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)) for p in parts]
for n, r in runs: out = r.communicate()[0]; print("-- " + n + "\n" + out, end=""); bad += r.returncode != 0
print("get: all good" if not bad else "get: FAILED"); sys.exit(bad > 0)
