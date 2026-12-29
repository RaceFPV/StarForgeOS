#!/usr/bin/env python3
"""HTTP checks against test/web/server.cpp. check.py race|threads PORT DATA_DIR"""
import gzip, http.client, json, pathlib, socket, sys, threading, time

mode, port, data = sys.argv[1], int(sys.argv[2]), pathlib.Path(sys.argv[3])
failures = 0


def ok(cond, what):
    global failures
    failures += not cond
    if not cond or mode == "race":
        print(("ok   " if cond else "FAIL ") + what)


def req(method, path, body=None, headers=None):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
    c.request(method, path, body, headers or {})
    r = c.getresponse()
    out = r.status, r.read(), {k.lower(): v for k, v in r.getheaders()}
    c.close()
    return out


def get(path):
    status, body, _ = req("GET", path)
    return status, json.loads(body)


def post(path, body=""):
    status, out, _ = req("POST", path, body, {"Content-Type": "application/x-www-form-urlencoded"})
    return status, json.loads(out)


def race():
    s, d = get("/api/status")
    ok(s == 200 and len(d["seats_detail"]) == 8, "status lists 8 pilots")
    for path, name in (("/", "index.html"), ("/app.js", "app.js"), ("/style.css", "style.css")):
        want = (data / name).read_bytes()
        _, plain, _ = req("GET", path)
        _, packed, h = req("GET", path, headers={"Accept-Encoding": "gzip"})
        ok(plain == want, f"{path} served byte for byte")
        ok(h.get("content-encoding") == "gzip" and gzip.decompress(packed) == want,
           f"{path} gzipped: {len(want)} -> {len(packed)} bytes")
    _, laps = get("/api/laps")
    n = [lap["lap_number"] for lap in laps]
    ok(len(n) == 50 and n == list(range(n[0], n[0] + 50)) and n[0] > 1, f"newest 50 laps, {n[0]}-{n[-1]}")
    _, seats = get("/api/seat_laps")
    ok([len(s["laps"]) for s in seats["seats"]][:3] == [20, 20, 20], "20 laps per pilot")
    s, d = get("/api/get_channels")
    ok(s == 200 and set("ABEFRL") <= set(d["bands"]), "band table")
    ok(get("/api/get_channels?band=ZZ")[0] == 400, "unknown band refused")
    s, body, h = req("GET", "/api/race_export?format=json")
    d = json.loads(body)
    t = [x["timestamp"] for x in d["rssiHistory"]]
    ok(h.get("transfer-encoding") == "chunked" and t == sorted(t) and len(t) > 3000 and
       len(t) == d["metadata"]["rssiSampleCount"], f"export streams {len(t)} samples, {len(body)} bytes")
    s, body, h = req("GET", "/api/race_export?format=csv")
    ok(s == 200 and "attachment" in h.get("content-disposition", ""), "CSV export")
    ok(req("GET", "/api/race_export?format=xml")[0] == 400, "unknown export format refused")
    s, d = get("/api/rssi_history")
    ok(d["count"] == len(d["samples"]), "RSSI history count")
    ok(get("/api/spiffs_info")[0] == 200, "filesystem info")

    ok(post("/api/set_seat_frequency", "seat=1&frequency=5800")[0] == 200, "retune")
    ok(post("/api/set_threshold?threshold=140")[0] == 200, "threshold in the query string")
    ok(post("/api/set_threshold", "seat=2&threshold=160")[0] == 200, "one pilot's threshold")
    time.sleep(0.3)
    d = get("/api/status")[1]["seats_detail"]
    ok(d[1]["mhz"] == 5800, "status shows the new frequency")
    ok(post("/api/countdown", "seconds=7")[0] == 400, "bad countdown refused")
    ok(post("/api/view", "x=" + "a" * 900)[0] == 413, "oversized body refused")
    ok(post("/api/calibrate")[0] == 200, "calibrate")
    ok(req("GET", "/api/nothing")[0] == 404, "unknown path")

    c = socket.create_connection(("127.0.0.1", port), 10)
    c.sendall(b"POST /api/select_seat HTTP/1.1\r\nHost: x\r\nContent-Length: 6\r\n\r\nse")
    time.sleep(0.3)
    c.sendall(b"at=1")
    ok(b" 200 " in c.recv(500), "body split over two packets")
    c.sendall(b"GET /api/race_export HTTP/1.1\r\nHost: x\r\n\r\n")
    time.sleep(0.05)
    c.close()
    t0 = time.time()
    ok(get("/api/status")[0] == 200 and time.time() - t0 < 6, "alive after a client left mid-download")


def threads():
    end = time.time() + 7
    calls = [0]

    def client(steps):
        while time.time() < end:
            for method, path, body in steps:
                try:
                    s = req(method, path, body)[0]
                except (OSError, http.client.HTTPException) as e:
                    s = repr(e)
                # A restarted race clears the trace; a download of the old one
                # is cut off rather than passed off as complete.
                ok(s == 200 or path == "/api/rssi_history", f"{path} answered {s}")
                calls[0] += 1

    reads = [("GET", p, None) for p in ("/api/status", "/api/laps", "/api/seat_laps", "/api/rssi_history")]
    writes = [("POST", p, b) for p, b in (
        ("/api/start_race", ""), ("/api/select_seat", "seat=1"), ("/api/set_threshold", "threshold=145"),
        ("/api/set_threshold", "seat=0&threshold=150"), ("/api/set_seat_frequency", "seat=0&frequency=5740"),
        ("/api/pilots", "pilots=4&ask=0"), ("/api/countdown", "seconds=5"), ("/api/view", "view=timer"),
        ("/api/clear_laps", ""), ("/api/stop_race", ""))]
    ts = [threading.Thread(target=client, args=(s,)) for s in (reads, writes, reads[:1])]
    [t.start() for t in ts]
    [t.join() for t in ts]
    ok(calls[0] > 50, f"{calls[0]} requests answered")


{"race": race, "threads": threads}[mode]()
print(f"{mode}: " + (f"{failures} check(s) FAILED" if failures else "all checks passed"))
sys.exit(failures != 0)
