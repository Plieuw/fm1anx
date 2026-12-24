/* fm1anx: the installer's own steps (fm1.toml install_app; fm1-base web/installer.html APP).
   Before the install: optionally pick an AN1x voice file from this computer (.vanixpreset, .syx, or a Standard MIDI File .mid with
   the SysEx inside, as AN1x voice disks have them). After the install: FM1ANX starts and the file's AN1x SysEx goes
   to it a message at a time, user voices into the active bank. Nothing of the file leaves the computer otherwise.
   plieuwski */
({
  async voltwerk() {
    const response = await fetch(new URL("Voltwerk128.syx", document.baseURI));
    if (!response.ok) throw Error("Voltwerk 128 download failed. Please retry.");
    const data = new Uint8Array(await response.arrayBuffer());
    const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", data));
    if (Array.from(hash, b => b.toString(16).padStart(2, "0")).join("") !==
        "d56a90016b01dbe95d6c2a36c26dfee24678fe4087f8180294d2ba5093867038")
      throw Error("Voltwerk 128 integrity check failed. No voices sent.");
    const msgs = Array.from({length: 128}, (_, i) => data.slice(i*1953, (i+1)*1953));
    return {msgs, name: "Voltwerk 128", bank: true};
  },
  before: async (midi, ui) => {
    let pending = null;
    const body = "HOME follows voice assignments. ARP and SEQ keys control the pattern. Dual MIDI parts have independent levels.<br><br>"
      + "Optional voice import (.syx, .mid or one .vanixpreset with AN1x SysEx). "
      + "User voices replace the numbered slots in the active bank. Back up your voices first.<br><br>"
      + '<input type="file" id="anxfile" accept=".syx,.mid,.midi,.vanixpreset"> <span id="anxinfo"></span>';
    const asking = ui.ask("FM1ANX DSP @DSPVERSION@ · AN1x voices", body, [["go", "Continue"], ["volt", "Add Voltwerk 128"], ["cancel", "Cancel"]]);
    const inp = document.getElementById("anxfile");
    const info = document.getElementById("anxinfo");
    inp.addEventListener("change", () => {
      const file = inp.files && inp.files[0];
      info.textContent = file ? "Reading…" : "";
      const task = pending = file ? read(file).catch(() => ({msgs: [], error: "Unreadable or unsupported voice file."})) : null;
      if (task) task.then(st => {
        if (pending === task) info.textContent = st.error || (st.slot || st.msgs.length + " AN1x SysEx messages");
      });
    });
    const choice = await asking;
    if (choice === "cancel") return false;
    if (choice === "volt") return APP.voltwerk();
    const st = pending ? await pending : { msgs: [] };
    if (st.error) ui.say(st.error + " Installing without voices.");
    if (st.slot) {
      const answer = await ui.ask("Replace voice?", st.slot + " in the active bank will be overwritten after installation.",
                                  [["load", "Replace voice"], ["skip", "Install without voice"]]);
      if (answer !== "load") return { msgs: [] };
    }
    return st;

    async function read(file) {
      const name = file.name;
      if (!/\.vanixpreset$/i.test(name)) {
        const msgs = anxMessages(new Uint8Array(await file.arrayBuffer()));
        return msgs.length ? { msgs, name } : { msgs, error: "No AN1x SysEx found." };
      }
      /* VANIX Importer v1 stores the complete Yamaha message in sound.data.
       * Accept one checksummed user voice only. Never replay extra MIDI. */
      if (file.size > 1048576) throw Error();
      const doc = JSON.parse(await file.text());
      if (doc.format !== "isla.vanix.preset" || doc.version !== 1 || doc.kind !== "voice" ||
          doc.sound?.encoding !== "an1x-sysex" || typeof doc.sound.data !== "string") throw Error();
      const m = Uint8Array.from(atob(doc.sound.data), c => c.charCodeAt(0));
      if (m.length !== 1953 || m[0] !== 240 || m[1] !== 67 || m[2] > 15 || m[3] !== 92 ||
          m[4] !== 15 || m[5] !== 22 || m[6] !== 17 || m[8] !== 0 || m[1952] !== 247 ||
          m.subarray(4,1952).some(x => x > 127) ||
          (m.subarray(4,1952).reduce((a,b) => a+b, 0) & 127)) throw Error();
      if (doc.sound.sha256 != null) {
        const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", m));
        const hex = Array.from(hash, x => x.toString(16).padStart(2, "0")).join("");
        if (hex !== doc.sound.sha256) throw Error();
      }
      return { msgs: [m], name, slot: "Voice " + (m[7] + 1) };
    }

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
    if (st.bank) {
      if (!st.only) await sleep(3500);
      for (let t = 0; t < 40; ++t) {
        const ports = [...midi.outputs.values()].filter(o => o.state !== "disconnected" &&
          !/bluetooth/i.test(o.name) && /fm1anx|fm-?1\b|felucca|m-vave/i.test(o.name));
        if (ports.length) {
          const answers = ports.map((o,i) => [String(i), "Replace via " + o.name + " (" + (i+1) + ")"]);
          const pick = await ui.ask("Voltwerk 128 · Replace voices 1–128?",
            "Back up first. Select an A voice on FM1ANX now. This replaces A001–A128. Do not change banks during transfer. Select only your FM1ANX USB port.",
            [...answers, ["skip", "Cancel"]]);
          out = ports.find((o,i) => String(i) === pick);
          if (!out) { ui.say("Voltwerk cancelled. No voices sent."); return; }
          break;
        }
        await sleep(500);
      }
    } else for (let t = 0; t < 40 && !out; t++) {   /* FM1ANX's port: by its name, else an FM-1's usual one, else the only one */
      await sleep(500);
      const outs = [...midi.outputs.values()].filter((o) => o.state !== "disconnected" && !/bluetooth/i.test(o.name || ""));
      out = outs.find((o) => /fm1anx/i.test(o.name || "")) || (t > 10 && (outs.find((o) => /fm-?1|felucca/i.test(o.name || ""))
            || (outs.length === 1 ? outs[0] : null))) || null;
    }
    if (!out) { ui.say("FM1ANX's MIDI port did not show up: send the file yourself (50-100 ms between messages)."); return; }
    await sleep(2500);                   /* its first start sets up its store */
    if (st.bank) {
      const inputs = [...midi.inputs.values()].filter(p => p.state !== "disconnected" && p.name === out.name);
      if (inputs.length !== 1) throw Error("Connect one FM1ANX with matching USB MIDI input and output. No voices sent.");
      const input = inputs[0];
      await input.open();
      // A128 first: bank B rejects this address before any flash write.
      for (let slot = 127; slot >= 0; --slot) {
        ui.say("Voltwerk 128 · writing A" + String(slot+1).padStart(3,"0"));
        await new Promise((resolve, reject) => {
          function finish(error) {
            clearTimeout(timer);
            input.removeEventListener("midimessage", ack);
            if (error) reject(error); else resolve();
          }
          function ack({data: m}) {
            if (m.length !== 9 || m[0] !== 240 || m[1] !== 125 || m[2] !== 65 ||
                m[3] !== 78 || m[4] !== 88 || m[8] !== 247) return;
            if (m[5] === 127 && m[7] === 6) return finish(Error("Bank B has 64 slots. Select an A voice and retry."));
            if (m[5] >= 126) return finish(Error("FM1ANX rejected voice " + (slot+1) + ". Transfer stopped."));
            if (m[5] === 1 && m[6] === slot) finish(m[7] ? Error("Bank changed. Transfer stopped.") : null);
          }
          const timer = setTimeout(() => finish(Error("No confirmation for A" + (slot+1) + ". Check USB and retry.")), 4000);
          input.addEventListener("midimessage", ack);
          try { out.send(st.msgs[slot]); } catch (e) { finish(e); }
        });
        ui.progress((128-slot)*100/128);
        await sleep(100);
      }
      ui.say("Voltwerk 128 · FM1ANX confirmed all 128 voices in bank A.");
      return;
    }
    for (let i = 0; i < st.msgs.length; i++) {
      if (out.state === "disconnected") throw Error("MIDI disconnected. Bank incomplete. Reconnect and retry.");
      out.send(st.msgs[i]);
      ui.progress((i + 1) * 100 / st.msgs.length);
      ui.say(`${st.name}: ${i + 1} of ${st.msgs.length}`);
      await sleep(160);                  /* each voice is written to flash as it comes */
    }
    ui.say(`Done: ${st.name} sent to FM1ANX.`);
  },
})
