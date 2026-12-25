#!/usr/bin/env python3
"""Put the installer page and the firmware together in ../docs.

  python3 build.py            use the firmware already built
  python3 build.py --compile  run PlatformIO first
"""
import gzip, hashlib, json, pathlib, shutil, subprocess, sys
HERE = pathlib.Path(__file__).resolve().parent; ROOT = HERE.parent; DOCS = ROOT / "docs"
# Builds that were released before this one: [size, md5]. The page offers to update boards that have them.
OLDER = []

if "--compile" in sys.argv: subprocess.run(["pio", "run"], cwd=ROOT, check=True)
b = ROOT / ".pio/build/d1_mini_lite/firmware.bin"; app = b.read_bytes()
newer = [f.name for f in [*(ROOT / "src").rglob("*"), ROOT / "platformio.ini"] if f.is_file() and f.stat().st_mtime > b.stat().st_mtime]
if newer and "--compile" not in sys.argv: sys.exit(f"{', '.join(newer)} changed after the firmware was built. Run with --compile.")
assert app[0] == 0xE9 and app[3] >> 4 == 2, "not an ESP8266 program for 1 MB of storage"
app += b"\xff" * (-len(app) % 4)
assert len(app) < 0xF0000   # the chip keeps its own settings at the end of the first megabyte

shutil.rmtree(DOCS, ignore_errors=True); DOCS.mkdir()
(DOCS / "firmware.bin.gz").write_bytes(gzip.compress(app, 9, mtime=0))
data = {"parts": [[0, len(app)]], "blob": hashlib.sha256(app).hexdigest(), "size": len(app), "md5": hashlib.md5(app).hexdigest(), "older": OLDER}
shutil.copytree(HERE / "clips", DOCS / "clips", ignore=shutil.ignore_patterns(".*"))
src = lambda n: (HERE / "src" / n).read_text()
html = src("page.html")
for tag, text in {"/*CSS*/": src("page.css"), "/*ESPTOOL*/": (HERE / "vendor/esptool-esp8266.js").read_text(), "/*DATA*/": "const DATA=" + json.dumps(data) + ";", "/*APP*/": src("page.js") + src("install.js")}.items():
    assert html.count(tag) == 1, tag; html = html.replace(tag, text)
(DOCS / "index.html").write_text(html); shutil.copy(HERE / "vendor/licenses.txt", DOCS / "licenses.txt"); (DOCS / ".nojekyll").touch()
print(f"app {len(app)} bytes  md5 {data['md5']}  download {(DOCS / 'firmware.bin.gz').stat().st_size / 1e6:.2f} MB  page {len(html) / 1e6:.2f} MB")
