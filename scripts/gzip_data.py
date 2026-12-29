"""PlatformIO pre-script: put a .gz next to every web file in the SPIFFS image.

data/ stays the only copy anyone edits. The filesystem image is built from
.pio/build/<env>/data instead, which holds the same files plus their gzipped
twins; the web server sends the .gz to any client that accepts it.
"""
import gzip
import os
import shutil

Import("env")  # noqa: F821 - provided by PlatformIO

source = env.subst("$PROJECT_DATA_DIR")  # noqa: F821
staged = os.path.join(env.subst("$BUILD_DIR"), "data")  # noqa: F821

shutil.rmtree(staged, ignore_errors=True)
os.makedirs(staged)
for name in sorted(os.listdir(source)):
    path = os.path.join(source, name)
    if name.startswith(".") or not os.path.isfile(path):
        continue
    shutil.copy(path, staged)
    with open(path, "rb") as f:
        # mtime=0 keeps the image identical from one build to the next.
        packed = gzip.compress(f.read(), 9, mtime=0)
    with open(os.path.join(staged, name + ".gz"), "wb") as f:
        f.write(packed)

env.Replace(PROJECT_DATA_DIR=staged)  # noqa: F821
