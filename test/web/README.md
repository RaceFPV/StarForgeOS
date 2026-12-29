# The web server, for real

Runs the real `web_server.cpp`, `Session`, `settings` and `SfLink` on a PC, with
the `starforge-legacy` node code of `test/compat` on the other end of the link and
a small stand-in for ESP-IDF's HTTP server (`httpd.cpp`) on a local socket.

    test/web/run.sh [path/to/starforge-legacy]     # default: ../starforge-legacy

| Part | Checks |
|---|---|
| `race` | every endpoint after a 55-lap race: files and gzip, lap windows, streamed export, validation, split bodies, a client that vanishes mid-download |
| `threads` | main loop, link, HTTP and touchscreen tasks at once under the thread sanitizer; any unlocked shared state fails it (`VERBOSE=1` prints the reports) |
| `page` | the real `data/` page in jsdom: controls, countdown, announcements, outage and recovery. Skipped without Node 18 and `npm ci` in `test/web/page` |

Not covered: lwIP, Wi-Fi, and the LVGL touchscreen code (`tools/lcd_sim`).
