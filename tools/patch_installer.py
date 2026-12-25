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
        if page == Path(site) / "install/index.html":
            marker = 'id="go"'
            if marker not in s or 'const APP =' not in s:
                raise SystemExit("Check installer template")
            pos = s.rindex("<p", 0, s.index(marker))
            s = s[:pos] + """<section style="border:1px solid currentColor;border-radius:12px;padding:1em;margin:1em 0">
<h2 style="margin-top:0">Voltwerk 128</h2>
<p>Rave · Techno · Hardcore · Psy · Goa · Trance · Electro · Kraftwerk</p>
<p>45 step-sequencer patterns (hold a key: it transposes), 6 arpeggios, FM, sync and all 14 variation effects. Built into the firmware as bank A; install it here to restore A001–A128 over your own voices.</p>
<p>Choose Install, then Add Voltwerk 128. Already running FM1ANX? Load the bank directly over USB.</p>
<p><strong>Back up first.</strong> Select a bank A voice. Replaces A001–A128. Keep bank A selected.</p>
<button type="button" class="plain" id="voltbank">Install presets only</button>
<a href="Voltwerk128.syx" download>Download .syx</a>
</section>
""" + s[pos:]
            s = s.replace("const APP =", """document.getElementById("voltbank").addEventListener("click", async function () {
  if (writing) return;
  writing = true;
  this.disabled = true;
  try {
    const midi = await navigator.requestMIDIAccess({sysex:true});
    const state = await APP.voltwerk();
    state.only = true;
    appUi.progress(0);
    await APP.after(midi, appUi, state);
  } catch (e) { appUi.say(String(e.message || e)); }
  finally { writing = false; this.disabled = false; }
});
const APP =""", 1)
        page.write_text(s, encoding="utf-8")
        done += 1
        print(f"patched {page}")
    if not done:
        raise SystemExit(f"{site}: no page with PORT_NAMES")


if __name__ == "__main__":
    main(sys.argv[1])
