#!/usr/bin/env python3
"""fm1anx: the install page from fm1-base's make_site.py, made to find the FM-1 as HAWK CHUA's installer does.

fm1-base's page asks only ports with an FM-1's usual names (fm-1, fm1, felucca, ...) and otherwise shows a list with
Try buttons. An FM-1 running another firmware (HAWK CHUA, ORCH, ...) or a port that the computer names otherwise is
then not found by Install. Here: those firmwares' names are usual names too, and when no port answers, every other
port (not Bluetooth) is asked the update handshake once, as HAWK CHUA's web/fm1ota.js does.

  tools/patch_installer.py SITE_DIR        (after make_site.py; patches every page that has the code inlined)
plieuwski"""
import sys
from pathlib import Path

EXTRA = ["fm1anx", "hawk", "plieuw", "orch", "voynich", "liminal", "m-vave", "mvave", "jieli", "usb midi",
         "usb audio", "midi device"]
OLD_FIND = ("    return (await this.find(filter)) || ((await this.answering()).length ? await this.find(filter) : null);\n")
NEW_FIND = ("    const got = (await this.find(filter)) || ((await this.answering()).length ? await this.find(filter) : null);\n"
            "    if (got) return got;\n"
            "    for (const n of this.ports()) if (!this.askable(n)) this.allow(n);   /* fm1anx: then every other port */\n"
            "    return await this.find(filter);\n")


def main(site):
    done = 0
    for page in Path(site).rglob("*.html"):
        s = page.read_text(encoding="utf-8")
        if "const PORT_NAMES = [" not in s:
            continue
        a = s.index("const PORT_NAMES = [")
        b = s.index("];", a)
        names = s[a:b]
        add = "".join(f', "{n}"' for n in EXTRA if f'"{n}"' not in names)
        s = s[:b] + add + s[b:]
        if OLD_FIND in s:
            s = s.replace(OLD_FIND, NEW_FIND)
        elif "async findAny" in s:
            raise SystemExit(f"{page}: findAny changed in fm1-base: check tools/patch_installer.py")
        page.write_text(s, encoding="utf-8")
        done += 1
        print(f"patched {page}")
    if not done:
        raise SystemExit(f"{site}: no page with PORT_NAMES")


if __name__ == "__main__":
    main(sys.argv[1])
