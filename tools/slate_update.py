#!/usr/bin/env python3
"""Talk to a Trail Slate in update mode over WiFi (standard library only).

Put the slate in update mode first (Menu > Update over WiFi, or hold UP + DOWN
while it starts). Its screen shows the WiFi name, the password and the address.

    export SLATE_HOST=192.168.4.1          # or trail-slate.local, or the IP on its screen
    export SLATE_PASSWORD=lanterns         # the device password from its screen (one 8-letter word)

    python3 slate_update.py info
    python3 slate_update.py ls
    python3 slate_update.py rm /maps/hamlon.tpk
    python3 slate_update.py put ../firmware/data/maps/hamlon.tpk [--replace]
    python3 slate_update.py firmware ../firmware/.pio/build/s3zero/firmware.bin [--new-password WORD]
    python3 slate_update.py confirm
    python3 slate_update.py wifi --ssid "Network" --password-wifi "secret"   (add, up to 5)
    python3 slate_update.py wifi --forget "Network"                          (or --clear: all)
    python3 slate_update.py restart

`firmware` sends the image with its MD5, waits for the slate to restart into it
"on trial", checks that the build changed, asks you to hold UP + DOWN on the
slate (the slate refuses to keep a firmware until its buttons have been seen
working), keeps it (confirm) and then restarts the slate out of update mode.
Any failure, timeout or Ctrl-C leaves it unconfirmed, so it rolls back.
If the new firmware has a different device password (1.3.1 to 1.3.2: the
password became one 8-letter word), the slate answers 401 on trial; the helper
then says so and asks for the new password from the slate's screen (or takes
--new-password WORD) and carries on. On the slate's own hotspot the WiFi
password changes too: rejoin the hotspot with the new word while it waits.
--no-confirm leaves the choice to you; --same-build allows re-sending the build
that is already installed; --stay keeps the slate in update mode afterwards.
(http.client never sends "Expect: 100-continue", which this server ignores.)
Host and password come from --host / --password or SLATE_HOST / SLATE_PASSWORD;
if no password is given you are asked for it.
"""

import argparse
import base64
import getpass
import hashlib
import http.client
import json
import os
import sys
import time
from urllib.parse import urlencode

USER = "slate"


KEEP_LATER = ("Not confirmed. To still keep it within the trial (10 min): hold UP + DOWN on the slate for 2 s, then"
              " run `slate_update.py --password WORD confirm` with the word from its screen. Otherwise it rolls back"
              " to the previous firmware (and its old password).")


class AuthError(RuntimeError):
    """The slate refused the login (HTTP 401)."""


class Slate:
    def __init__(self, host, password, timeout=120):
        self.host = host
        self.set_password(password)
        self.timeout = timeout

    def set_password(self, password):
        self.auth = "Basic " + base64.b64encode(f"{USER}:{password}".encode()).decode()

    def _conn(self, timeout=None):
        host, _, port = self.host.partition(":")
        return http.client.HTTPConnection(host, int(port or 80), timeout=timeout or self.timeout)

    def request(self, method, path, body=None, headers=None, timeout=None):
        c = self._conn(timeout)
        h = {"Authorization": self.auth}
        h.update(headers or {})
        if body is not None and "Content-Type" not in h:
            h["Content-Type"] = "application/x-www-form-urlencoded"
        c.request(method, path, body=body, headers=h)
        r = c.getresponse()
        data = r.read().decode("utf-8", "replace")
        c.close()
        return r.status, data

    def post_form(self, url, **fields):
        return self.request("POST", url, body=urlencode(fields))

    def info(self, timeout=None):
        st, data = self.request("GET", "/api/info", timeout=timeout)
        if st == 401:
            raise AuthError("HTTP 401: the slate refused the password")
        if st != 200:
            raise RuntimeError(f"HTTP {st}: {data.strip()}")
        return json.loads(data)

    def send_file(self, path, local, headers):
        size = os.path.getsize(local)
        c = self._conn()
        c.putrequest("POST", path)
        c.putheader("Authorization", self.auth)
        c.putheader("Content-Type", "application/octet-stream")
        c.putheader("Content-Length", str(size))
        for k, v in headers.items():
            c.putheader(k, v)
        c.endheaders()
        sent = 0
        last = -1
        with open(local, "rb") as f:
            while True:
                chunk = f.read(8192)
                if not chunk:
                    break
                c.send(chunk)
                sent += len(chunk)
                pct = sent * 100 // size
                if pct // 5 != last:
                    last = pct // 5
                    print(f"\r  sent {sent // 1024} / {size // 1024} KB ({pct}%)", end="", flush=True)
        print()
        r = c.getresponse()
        data = r.read().decode("utf-8", "replace")
        c.close()
        return r.status, data


def show(status, text):
    print(text.strip())
    return 0 if status == 200 else 1


def cmd_info(s, a):
    j = s.info()
    print(f"firmware {j['version']}  built {j['build']}  running {j['slot']}  (next {j['nextSlot']}, slot {j['slotSize']} bytes)")
    if j["trial"]:
        print(f"ON TRIAL: not kept yet, rolls back in about {j['trialMinutesLeft']} min unless confirmed")
    fs = j["fs"]
    if fs["mounted"]:
        print(f"storage {fs['used'] // 1024} KB used of {fs['total'] // 1024} KB, {fs['free'] // 1024} KB free")
    else:
        print("storage NOT MOUNTED (format it)")
    for f in j["files"]:
        print(f"  {f['size']:>9}  {f['path']}")
    w = j["wifi"]
    saved = w.get("saved") or []
    if isinstance(saved, str):  # firmware 1.3.1 and older: one network
        saved = [saved] if saved else []
    print(f"hotspot {w['hotspot']}; " + (f"joined {w['joined']} as {w['ip']}" if w["joined"] else "not joined to a network"))
    print(f"saved networks ({len(saved)} of {w.get('savedMax', 1)}): " + (", ".join(saved) if saved else "none"))
    b = j["battery"]
    if b["pct"] >= 0:
        print(f"battery {b['volts']:.2f} V ({b['pct']}%)")
    return 0


def cmd_ls(s, a):
    j = s.info()
    for f in j["files"]:
        print(f"{f['size']:>9}  {f['path']}")
    print(f"free {j['fs']['free']} bytes")
    return 0


def cmd_rm(s, a):
    return show(*s.post_form("/api/delete", path=a.path))


def cmd_put(s, a):
    name = a.name or os.path.basename(a.file)
    print(f"uploading {a.file} as {name} ({os.path.getsize(a.file)} bytes)")
    hdr = {"X-Name": name}
    if a.replace:
        hdr["X-Replace"] = "1"
    return show(*s.send_file("/api/upload", a.file, hdr))


def wait_for_trial(s, limit=360):
    """Polls until the slate answers running a firmware on trial.

    Returns the info dict, "auth" if the slate answers but refuses the password
    (a new firmware with a new device password), or None on timeout."""
    t0 = time.time()
    hinted = False
    time.sleep(5)
    while time.time() - t0 < limit:
        try:
            j = s.info(timeout=5)
            if j["trial"]:
                return j
            if time.time() - t0 > 45:
                return j  # answering, but not on trial: rolled back or not applied
        except AuthError:
            return "auth"
        except (OSError, http.client.HTTPException, RuntimeError, ValueError):
            pass
        if not hinted and time.time() - t0 > 60:
            hinted = True
            print("\n  no answer yet. If this computer was on the slate's own hotspot: a firmware with a new device"
                  "\n  password (1.3.1 to 1.3.2) also changes the hotspot password. Read the word off the slate's"
                  "\n  screen and rejoin its hotspot with it; this keeps waiting", end="", flush=True)
        print(".", end="", flush=True)
        time.sleep(3)
    return None


def ask_new_password(s, a):
    """The trial firmware refused the old password: get the new one and log in with it.

    Returns the info dict, or None (then nothing is confirmed and it rolls back)."""
    print("The slate is back and answering, but it refuses the password you used (HTTP 401).")
    print("The new firmware uses a NEW device password (since 1.3.2 one plain 8-letter word).")
    print("Read it off the slate's screen (line \"Password\").")
    candidate = a.new_password
    for _ in range(4):
        if not candidate:
            if not sys.stdin.isatty():
                print("no terminal to ask for the new password on (pass --new-password WORD next time).")
                print(KEEP_LATER)
                return None
            candidate = input("new device password from the slate's screen: ").strip()
            if not candidate:
                continue
        s.set_password(candidate)
        try:
            j = s.info(timeout=10)
        except AuthError:
            print(f"the slate refused \"{candidate}\" too; check the screen again")
            candidate = None
            continue
        except (OSError, http.client.HTTPException, RuntimeError, ValueError) as e:
            print(f"no answer from the slate ({e}); trying again")
            time.sleep(3)
            continue
        print(f"logged in with the new password. Use it from now on, e.g. export SLATE_PASSWORD={candidate}")
        return j
    print("giving up on the login.")
    print(KEEP_LATER)
    return None


def wait_for_armed(s, j):
    """Asks for UP + DOWN on the slate and waits until the slate reports it."""
    if j.get("armed"):
        return True
    limit = max(30, (j.get("trialMinutesLeft") or 10) * 60)
    print("Now let go of the buttons, then hold UP + DOWN together on the slate for 2 seconds", end="", flush=True)
    t0 = time.time()
    while time.time() - t0 < limit:
        time.sleep(2)
        try:
            j = s.info(timeout=5)
        except (OSError, http.client.HTTPException, RuntimeError, ValueError):
            print("?", end="", flush=True)
            continue
        if not j["trial"]:
            print("\nthe slate is no longer on trial (rolled back or restarted): not confirming")
            return False
        if j.get("armed"):
            print("\nbuttons seen on the slate")
            return True
        print(".", end="", flush=True)
    print("\nUP + DOWN were not seen in time: not confirming, it will roll back")
    return False


def cmd_firmware(s, a):
    data = open(a.file, "rb").read()
    md5 = hashlib.md5(data).hexdigest()
    try:
        before = s.info()
    except Exception as e:  # noqa: BLE001
        print(f"cannot reach the slate: {e}")
        return 1
    if before["trial"]:
        print("the slate is running a firmware on trial: confirm it (or let it roll back) first")
        return 1
    print(f"slate runs {before['version']} built {before['build']} on {before['slot']}")
    print(f"uploading {a.file} ({len(data)} bytes, MD5 {md5}) to {before['nextSlot']}")
    st, text = s.send_file("/api/firmware", a.file, {"X-MD5": md5})
    print(text.strip())
    if st != 200:
        return 1
    print("waiting for the slate to restart into the new firmware", end="", flush=True)
    j = wait_for_trial(s)
    print()
    if j == "auth":
        j = ask_new_password(s, a)
        if j is None:
            return 1
    if j is None:
        print("no answer from the slate. Check its screen; on the hotspot, make sure this computer rejoined it.")
        return 1
    if not j["trial"]:
        print(f"the slate is back on {j['version']} built {j['build']} and NOT on trial: the new firmware was rolled back or not applied")
        return 1
    print(f"new firmware {j['version']} built {j['build']} is running on trial on {j['slot']}")
    if (j["version"], j["build"]) == (before["version"], before["build"]) and not a.same_build:
        print("its version and build time are the same as before the upload: not confirming (it will roll back).")
        print("Bump TS_FW_VERSION / rebuild, or pass --same-build if re-sending the same build is intended.")
        return 1
    if a.no_confirm:
        print("not confirming (--no-confirm): run `confirm` to keep it, otherwise it rolls back")
        return 0
    if not wait_for_armed(s, j):
        return 1
    st, text = s.post_form("/api/confirm")
    print(text.strip())
    if st != 200:
        print("not confirmed: it will roll back")
        return 1
    if not a.stay:
        show(*s.post_form("/api/restart"))
    return 0


def cmd_confirm(s, a):
    return show(*s.post_form("/api/confirm"))


def cmd_restart(s, a):
    return show(*s.post_form("/api/restart"))


def cmd_wifi(s, a):
    if a.clear:
        return show(*s.post_form("/api/wifi", clear="1"))
    if a.forget:
        return show(*s.post_form("/api/wifi", forget=a.forget))
    if not a.ssid:
        print("give --ssid (and --password-wifi) to add a network, --forget NAME, or --clear")
        return 1
    return show(*s.post_form("/api/wifi", ssid=a.ssid, **{"pass": a.password_wifi or ""}))


def cmd_format(s, a):
    if not a.yes:
        print("this erases every map and trail on the slate; add --yes to do it")
        return 1
    return show(*s.post_form("/api/format", really="yes"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default=os.environ.get("SLATE_HOST", "192.168.4.1"), help="address (env SLATE_HOST)")
    ap.add_argument("--password", default=os.environ.get("SLATE_PASSWORD"), help="device password (env SLATE_PASSWORD)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("info", help="firmware, storage, files, WiFi")
    sub.add_parser("ls", help="list map packs and trails")
    p = sub.add_parser("rm", help="delete a file, e.g. /maps/hamlon.tpk")
    p.add_argument("path")
    p = sub.add_parser("put", help="upload a .tpk (to /maps) or .gpx (to /trails)")
    p.add_argument("file")
    p.add_argument("--name", help="name on the slate (default: the file's name)")
    p.add_argument("--replace", action="store_true", help="delete the old file of the same name first if both do not fit")
    p = sub.add_parser("firmware", help="upload firmware.bin with MD5, wait, confirm, restart")
    p.add_argument("file")
    p.add_argument("--no-confirm", action="store_true", help="do not keep it automatically")
    p.add_argument("--stay", action="store_true", help="stay in update mode after confirming")
    p.add_argument("--same-build", action="store_true", help="allow confirming the same version/build as before")
    p.add_argument("--new-password", help="device password of the new firmware, if it changed (asked for if needed)")
    sub.add_parser("confirm", help="keep a firmware that is on trial")
    sub.add_parser("restart", help="leave update mode (a trial firmware not kept rolls back)")
    p = sub.add_parser("wifi", help="add or forget networks the slate may join in update mode (up to 5)")
    p.add_argument("--ssid", help="network to add (an existing name gets the new password; a sixth replaces the oldest)")
    p.add_argument("--password-wifi", help="that network's password (empty for an open network)")
    p.add_argument("--forget", metavar="NAME", help="forget one saved network")
    p.add_argument("--clear", action="store_true", help="forget all saved networks")
    p = sub.add_parser("format", help="erase all maps and trails (emergency)")
    p.add_argument("--yes", action="store_true")
    a = ap.parse_args()
    password = a.password or getpass.getpass("device password (the word on the slate's screen): ")
    s = Slate(a.host, password)
    fn = globals()["cmd_" + a.cmd]
    try:
        return fn(s, a)
    except (OSError, http.client.HTTPException) as e:
        print(f"error talking to {a.host}: {e}")
        return 1
    except AuthError:
        print("the slate refused the login (HTTP 401): wrong password. Since 1.3.2 the device password is one"
              " 8-letter word shown on the slate's screen (and on Menu > Status).")
        return 1
    except RuntimeError as e:
        print(e)
        return 1
    except KeyboardInterrupt:
        print("\ninterrupted: nothing was confirmed (a firmware on trial rolls back)")
        return 130


if __name__ == "__main__":
    sys.exit(main())
