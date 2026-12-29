#!/usr/bin/env python3
"""Put the license texts of everything a release holds into it.

    python3 licenses.py <install-dir> <build-dir> <bundled.json>

Lovely's own LICENSE goes beside the program, and the rest into licenses/:
- source/: the code compiled in, from src/External and glm;
- CEF/: the browser's license and credits;
- ubuntu/: the copyright file of each package a library in lib/ came from, and the
  license texts those files point to;
- README.txt: which package and source version each library is.

<bundled.json> maps each library's name to the file bundle.py copied. It stops when it
can't find the license of something.
"""

import glob
import json
import os
import shutil
import subprocess
import sys

REPO = os.path.realpath(os.path.join(os.path.dirname(__file__), "../.."))
# only built for the tests
NOT_SHIPPED = {"Catch2"}
LICENSE_NAMES = ("license", "licence", "copying", "notice")

README = """\
Lovely is under the GNU General Public License, version 3, in LICENSE beside this folder.
Its source is at https://github.com/jagrat7/lovely, under the tag of this version.

source/  licenses of the code compiled into Lovely
CEF/     license and credits of the Chromium Embedded Framework, which draws web pages
ubuntu/  licenses of the libraries in lib/, which are Ubuntu 24.04's own, unmodified
         apart from being stripped and told to look for each other in lib/

The source of each library is at
https://launchpad.net/ubuntu/+source/<source package>/<source version>

Library, package, source package, source version:
"""


def package_of(path):
    """The package that owns `path`, which dpkg may know from before /lib moved to /usr/lib."""
    for name in (path, path.removeprefix("/usr")):
        found = subprocess.run(["dpkg", "-S", name], capture_output=True, text=True)
        if found.returncode == 0:
            return found.stdout.split(": ")[0].split(",")[0]
    sys.exit(f"no package owns {path}, so its license is unknown")


def copy_package(package, into):
    name = package.split(":")[0]
    source = f"/usr/share/doc/{name}/copyright"
    if not os.path.isfile(source):
        sys.exit(f"{name} has no copyright file")
    shutil.copyfile(source, os.path.join(into, name + ".txt"))


def main():
    root, build, bundled = sys.argv[1], sys.argv[2], json.load(open(sys.argv[3]))
    shutil.copyfile(os.path.join(REPO, "LICENSE"), os.path.join(root, "LICENSE"))
    licenses = os.path.join(root, "licenses")
    shutil.rmtree(licenses, ignore_errors=True)
    source, cef, ubuntu = (os.path.join(licenses, d) for d in ("source", "CEF", "ubuntu"))
    for folder in (source, cef, ubuntu):
        os.makedirs(folder)

    for part in sorted(set(os.listdir(os.path.join(REPO, "src/External"))) - NOT_SHIPPED):
        folder = os.path.join(REPO, "src/External", part)
        if not os.path.isdir(folder):
            continue
        texts = [f for f in os.listdir(folder) if f.lower().startswith(LICENSE_NAMES) and not f.endswith(".cfg")]
        if not texts:
            sys.exit(f"src/External/{part} has no license file")
        os.makedirs(os.path.join(source, part))
        for text in texts:
            copy = shutil.copytree if os.path.isdir(os.path.join(folder, text)) else shutil.copyfile
            copy(os.path.join(folder, text), os.path.join(source, part, text))

    glm = os.path.join(build, "_deps/glm-src/copying.txt")
    if os.path.isfile(glm):
        os.makedirs(os.path.join(source, "glm"))
        shutil.copyfile(glm, os.path.join(source, "glm/copying.txt"))
    else:
        copy_package("libglm-dev", source)

    for text in ("LICENSE.txt", "CREDITS.html"):
        found = glob.glob(os.path.join(build, "cef/cef_binary_*", text))
        if len(found) != 1:
            sys.exit(f"expected one CEF {text}, found {found}")
        shutil.copyfile(found[0], os.path.join(cef, text))

    lines = []
    for library, path in sorted(bundled.items()):
        package = package_of(path)
        copy_package(package, ubuntu)
        origin = subprocess.run(
            ["dpkg-query", "-W", "-f", "${source:Package} ${source:Version}", package],
            check=True, capture_output=True, text=True,
        ).stdout
        lines.append(f"{library}  {package.split(':')[0]}  {origin.replace(' ', '  ')}\n")
    shutil.copytree("/usr/share/common-licenses", os.path.join(ubuntu, "common-licenses"))
    with open(os.path.join(licenses, "README.txt"), "w") as f:
        f.write(README + "".join(lines))
    print(f"added the licenses of {len(lines)} libraries")


if __name__ == "__main__":
    main()
