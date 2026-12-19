/* fm1anx: the installer's own steps (fm1.toml install_app; fm1-base web/installer.html APP).
   Before the install: optionally pick an AN1x voice file from this computer (.syx, or a Standard MIDI File .mid with
   the SysEx inside, as AN1x voice disks have them). After the install: FM1ANX starts and the file's AN1x SysEx goes
   to it a message at a time, user voices into bank A (A001-A128). Nothing of the file leaves the computer otherwise.
   plieuwski */
({
  before: async (midi, ui) => {
    let bytes = null, name = "", pending = null;
    const body = "Load AN1x voices after the install? Pick an AN1x voice file (.syx or .mid with AN1x SysEx, e.g. a "
      + "voice disk). User voices go into bank A and replace what is there. Leave it empty to install only.<br><br>"
      + '<input type="file" id="anxfile" accept=".syx,.mid,.midi"> <span id="anxinfo"></span>';
    const asking = ui.ask("AN1x voices", body, [["go", "Continue"]]);
    const inp = document.getElementById("anxfile");
    inp.addEventListener("change", () => { pending = read(); });
    const read = async () => {
      const f = inp.files && inp.files[0];
      bytes = f ? new Uint8Array(await f.arrayBuffer()) : null;
      name = f ? f.name : "";
      const n = bytes ? anxMessages(bytes).length : 0;
      document.getElementById("anxinfo").textContent = bytes ? `${n} AN1x SysEx messages` : "";
    };
    await asking;
    if (pending) await pending;
    if (!bytes) return { msgs: [] };
    const msgs = anxMessages(bytes);
    if (!msgs.length) { ui.say(`${name}: no AN1x SysEx in it. Installing without voices.`); return { msgs: [] }; }
    return { msgs, name };

    /* every F0 43 .. 5C .. F7 message: straight from a .syx, or from the SysEx events of a .mid */
    function anxMessages(b) {
      const out = [];
      const isMid = b[0] === 0x4D && b[1] === 0x54 && b[2] === 0x68 && b[3] === 0x64;   /* "MThd" */
      for (let i = 0; i < b.length; i++) {
        if (b[i] !== 0xF0) continue;
        let s = i + 1, n = -1;
        if (isMid) {                     /* F0 <variable length> data .. F7 */
          n = 0;
          while (s < b.length) { const c = b[s++]; n = (n << 7) | (c & 0x7F); if (c < 0x80) break; }
          if (s + n > b.length || b[s + n - 1] !== 0xF7) continue;
          const m = new Uint8Array(n + 1); m[0] = 0xF0; m.set(b.subarray(s, s + n), 1);
          if (m[1] === 0x43 && m[3] === 0x5C) { out.push(m); i = s + n - 1; }
        } else {
          const e = b.indexOf(0xF7, s);
          if (e < 0) break;
          const m = b.slice(i, e + 1);
          if (m[1] === 0x43 && m[3] === 0x5C) out.push(m);
          i = e;
        }
      }
      return out;
    }
  },
  after: async (midi, ui, st) => {
    if (!st || !st.msgs || !st.msgs.length) return;
    const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
    ui.say("Waiting for FM1ANX to start…");
    let out = null;
    for (let t = 0; t < 40 && !out; t++) {   /* FM1ANX's port: by its name, else an FM-1's usual one, else the only one */
      await sleep(500);
      const outs = [...midi.outputs.values()].filter((o) => o.state !== "disconnected" && !/bluetooth/i.test(o.name || ""));
      out = outs.find((o) => /fm1anx/i.test(o.name || "")) || (t > 10 && (outs.find((o) => /fm-?1|felucca/i.test(o.name || ""))
            || (outs.length === 1 ? outs[0] : null))) || null;
    }
    if (!out) { ui.say("FM1ANX's MIDI port did not show up: send the file yourself (50-100 ms between messages)."); return; }
    await sleep(2500);                   /* its first start sets up its store */
    for (let i = 0; i < st.msgs.length; i++) {
      out.send(st.msgs[i]);
      ui.progress((i + 1) * 100 / st.msgs.length);
      ui.say(`${st.name}: ${i + 1} of ${st.msgs.length}`);
      await sleep(160);                  /* each voice is written to flash as it comes */
    }
    ui.say(`Done: ${st.name} loaded (user voices in bank A).`);
  },
})
