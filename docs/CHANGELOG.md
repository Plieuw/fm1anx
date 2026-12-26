# Wijzigingen per DSP-versie

De notities van 2.0 tot 2.5.10, eerder in losse bestanden. Nieuwste onderaan. Meetbestanden: [FX257.csv](FX257.csv).
















## 2.5.26 — Free EG gelijk met de SEQ, FM-diepte zonder trapjes

- **Free EG liep achter op de SEQ.** De 192 stappen werden over 191 intervallen uitgesmeerd. Stap s kwam daardoor steeds later en bij elke loop begon dat opnieuw. Gemeten bij 120 BPM: een sprong op 3/4 van de lengte kwam 8 ms te laat bij 1 maat, 31 ms bij 4 maten en 63 ms bij 8 maten. Nu begint stap s op s/192: 12 stappen per 1/16, en de halve loop keert op stap 96. De fout is nu 0,2 ms, ongeacht de lengte. FE DRAW en de grafiek gebruiken hetzelfde raster.
- **CC-lane zette het Free EG-spoor stil.** Een waarde uit de CC-lane, een ontvangen CC of een Dirct-knop verving de parameter inclusief de offset van Free EG en matrix. Een spoor op dezelfde parameter deed dan niets meer (Hydraulik, MechFunk, Zugfunk: sync-pitch). Nu vervangt zo'n waarde alleen de scenewaarde en tellen de offsets erbij op.
- **FM-diepte liep in trapjes.** De index werd op hele standen afgerond, ook tijdens slew, morph, matrix en Free EG. Bovenin was elke trap 0,12 index, met VCO2 een octaaf hoger ~47 cent in de draaggolf. Nu loopt de curve vloeiend. Op hele standen is hij ongewijzigd (getekend kwadraat × 8, zoals de H8). De eindwaarde (index ~3,9) blijft een schatting.

## 2.5.25 — oude verdeling over de kernen terug

- De taakverdeling uit 2.5.24 is teruggedraaid naar die van 2.5.23. In die versie rendert de eerste kern stemmen terwijl de effecten lopen, en daarna wordt de rest gehalveerd. Op de host was dat lichter, maar op de FM-1 kregen patches met SEQ/ARP (Plastik, ChinaTech) tempoproblemen. Dat wijst erop dat een kern zijn blok niet op tijd af had. De verhouding tussen stemmen en effecten ligt op de FM-1 kennelijk anders dan op de host. Op de host is het tempo van beide versies gelijk.
- Wat uit 2.5.24 blijft: geen subnormale getallen meer (PEG, scene-slew, DAC), de grootste winst voor Hypno; en de DX E.Piano-fix.

## 2.5.24 — Hypno kraakt niet meer, DX E.Piano heel

**CPU (Hypno, preset 100):**
- Subnormale getallen. De pitch-EG daalt per blok exponentieel naar nul en kwam zo in het subnormale bereik. Elke stem die lang klinkt (Hypno: tien stemmen met lange release) deed dan per blok ~30 floatbewerkingen op het trage pad van de FPU. Op de host was dat bijna de helft van de rekentijd van Hypno. Nu wordt de PEG onder 1e-6 nul. Hetzelfde geldt voor de slew van de sceneparameters (gaat nu exact naar het doel) en voor alle DAC-filters bij stilte (die worden nu onder 1e-15 op nul gezet). Een denormal-trap over alle 256 presets (fabriek en Voltwerk) laat nu alleen nog een paar honderd gevallen in reverb-staarten zien, waar het er eerst tot 73.000 per preset waren.
- Taakverdeling over de twee kernen. Bij een vol blok draait de tweede kern eerst de effecten, terwijl de eerste kern de besturing doet. Daarna verdelen ze de stemmen. Tot nu toe kreeg de tweede kern in die tweede fase stemmen minder voor de effecten, die op dat moment al klaar waren. Nu rendert de eerste kern al stemmen zolang de effecten langer duren dan de besturing, en daarna worden de overige stemmen gehalveerd. Bij korte stukken (gate-splits) gaan de effecten met de stemmen van de tweede kern mee, zoals eerst. Eén kern telt nog steeds bit voor bit gelijk op.
- Hypno op twee kernen op de host: 1,71 % → 1,08 % van realtime. Ter vergelijking: Plastik 0,94 → 0,82, Poptart en TekkLine gelijk.
- tests/song.c: met CPU=1 TWO=1 geeft hij de bloktijd zoals twee kernen die nemen (per overdracht de langste van de twee).

**DX E.Piano:** de matrix stuurt Key → PEG Decay. Onder F#2 werd de decay daardoor negatief, dus de PEG ging in omgekeerde modus. De FM die door de PEG gestuurd wordt bleef dan vol staan: een harde toon met een zwakke grondtoon, tot 20 dB zachter. Een matrix- of knopverschuiving verandert nu alleen de decaytijd (houdt de kant van de eigen waarde aan en stopt bij de kortste tijd). Het niveau loopt nu gelijkmatig over het klavier.

## 2.5.23 — opgeschoond

Wat weg is, omdat niets het nog gebruikt:
- **Niveauprobes:** de probes per stem en per effectblok voor de oude meters onderaan het scherm. Weg zijn de drie vergelijkingen per sample per stem in de voice-loop en de piekmeting voor en na de effecten. fm1anx_read_meters geeft alleen nog het aantal stemmen, het stemmenmaximum en de fallback van de tweede kern. De app rekent die meters niet meer uit.
- **Kalibratieknoppen:** fc_max, feg_oct, vol_db, ladder- en mixerheadroom, dist_trim, ctrl/rev_load, cut_range/pivot en fb_hold waren globale variabelen, zodat tests ze konden afstellen via omgevingsvariabelen. Het zijn nu vaste constanten, en die omgevingsvariabelen zijn uit tests/song.c gehaald. De scene-cache vergelijkt alleen nog de samplerate.
- **Overbodige berekeningen:** VCO-niveau tot de macht 1 (via de snelle powf, die een fractie afweek; de enige hoorbare verandering, verwaarloosbaar: maximaal 13 LSB op 16 bit), keytrack × 1.
- **Ongebruikte functies:** fm1anx_fx_process, fm1anx_ui_owner, fm1anx_ui_row_owned, arc_point en het veld seq_dir.
- **Oude gereedschappen:** make_presets.py, level_presets.sh en preset_levels.txt (vervangen door Voltwerk), trace_rom_fx.py (eenmalig), reso_demo.c en bench_fx.c.

Alle tests slagen. De demo's en de Voltwerk-bank klinken bit-voor-bit gelijk, behalve het VCO-niveau hierboven.

## 2.5.22 — Voltwerk 128 standaard in de firmware

- Bank A (de ingebouwde stemmen) is nu Voltwerk 128, ook de Free EG-sporen. build/gen_presets leest de bank via de eigen SysEx-parser van de firmware en schrijft firmware/an1x/an1x_presets.c. Zo is een ingebouwde stem byte voor byte gelijk aan dezelfde stem via SysEx. CI controleert dat het bestand bij de bank hoort. De voices-pagina (.syx en .mid) is ook Voltwerk. Image ~+88 kB, past ruim.
- Fout opgelost (sinds 2.5.16): bij twee kernen kon de eerste stem twee keer gerenderd worden. Dat gebeurde als de tweede kern alleen de effecten deed en het aantal stemmen oneven was (veel effecten, weinig stemmen), en gaf een dubbele, versnelde stem. Gevonden doordat test_cores met de nieuwe bank afweek.

## 2.5.21 — Voltwerk 128 uitgewerkt

De presetbank is opnieuw uitgewerkt met tools/make_voltwerk.py. De basis is de eerste set (tools/voltwerk_base.syx: namen, oscillatoren, filters, envelopes). Het script werkt elke stem uit naar thema (acht blokken van 16) en rol.

- SEQ: 45 stemmen spelen nu de stepsequencer (eerst geen). Een ingedrukte toets transponeert het patroon.
  - Patronen per thema: 303-lijnen met accenten en slides, offbeat-techno, gabber-stabs, tritonus-industrial, rollende psy-bassen, trance-plucks, chip-arpeggio's op 1/32 en een Autobahn-ostinato.
  - Elk patroon heeft een CC-lane (cutoff, FM-diepte, sync-pitch, edge of resonantie), een eigen tempo per thema en soms swing. Zes stemmen houden de arpeggiator.
- FM: in ~70 stemmen (was 33).
  - Algoritme, diepte (beide richtingen), modulatie van de diepte (PEG/FEG/LFO), modulator (VCO2, VCO1 of sub) en soms een ratio via VCO2.
  - Scene 2 heeft een andere diepte, zodat de SCENE-knop door de FM veegt.
- Sync: in ~60 stemmen (was 16), met een bron voor de sync-diepte. In scene 2 ligt de sync hoger.
- Effecten: alle 14 variatietypes uit de menu's (was 5), de delaytypes (tempo, echo, cross, gate, reverse, ER) en de 12 reverbtypes, verdeeld per rol.
- Categorie per stem. Niveau: elke stem gelijkgetrokken op de gemeten VCA-curve (~0,375 dB per stap), met build/bank_levels. Alle stemmen liggen nu binnen 5 dB van elkaar (was 24 dB).

## 2.5.20 — release

- Schermvoet opgeschoond: de meters per DSP-blok, de stemmenteller en de CPU/dropout-weergave zijn eruit. Wat overblijft: octaaf, tempo of de gevolgde klok, ARP/SEQ en één brede uitgangsmeter.
- Twee kernen geven weer bit-voor-bit hetzelfde als één kern. Sinds 2.5.16 verdeelde de engine de stemmen alleen anders zodra de tweede kern meedeed, waardoor de optelvolgorde verschoof. tests/test_cores draait nu mee in `make test` en in CI.
- Releasecheck: alle tests en de ROM-tabelcheck slagen. De 128 fabriekspresets renderen zonder NaN, stilte of DC. Er staat geen Yamaha-ROM of fabrieksdata in de repo of de historie; Voltwerk 128 is eigen werk. De beta staat alleen versleuteld op beta-enc.

## 2.5.19 — niveaus tussen de effectblokken

Per meetpunt van de effectketen (ingang, variation, EQ, delay, reverb, som, uitgang) gemeten over alle 128 fabriekspresets.

- Distortion, OverDrive en AmpSim hadden een vaste uitgangsdeling (×0,18), afgesteld op een verzadigd signaal. Bij weinig drive zakte het effect daardoor 16 tot 17 dB weg (Acid 1, Acid 3). Nu wordt de uitgang per drive-stand gecorrigeerd met de RMS van de clipper. Daardoor klinkt elke drive even luid als drive 50, en Hardcore (drive 50) blijft gelijk. Acid 1 −16,2 → −7,5 dB, Acid 3 −17,4 → −8,5 dB. Bij hete ingangen blijft er verschil over, omdat een verzadigde distortion een vast plafond heeft.
- Compressor: de vaste make-up vanaf de drempel gaf tot +14 dB (Industrial) en pieken tot 2,85 (Sub Sub; in de som 8,2). Nu brengt een trage niveaumatch (~0,3 s) het gemiddelde terug naar dat van de ingang, maal Output Level. Industrial +14,3 → 0,0 dB; piek in de som bij Sub Sub 8,2 → 2,4 (de rest is zijn eigen EQ, +10 dB laag).
- Ongewijzigd en in orde: chorus, symphonic en rotary verliezen ~3 dB door de lineaire dry/wet (past bij de demo's). Delay-return gemiddeld −10 dB onder dry, reverb −16 dB. Alleen TekkLine raakt de 16-bit reverblijnen af en toe (273 keer); dat clippen hoort bij vaste-kommageheugen zoals in 1997.

## 2.5.18 — nagekeken tegen de ROM (1.04)

- tools/check_rom104.py slaagt ongewijzigd: coarse, fine, sync, EG, cutoff, VCA en HPF exact; sinus, octaaf en LFO binnen 1–2 LSB.
- Edge (handler 0x048E62) leest per waarde twee woorden. Het eerste komt uit 0x0CA640 en was al exact (123 van 128 woorden; de rest 1 LSB afronding). Het tweede komt uit 0x0CA840 en staat op 13762 tot Edge 100; daarna zakt het. Onze benadering van dat tweede woord lag tot 0,8 dB te laag bij Edge 127. Nu volgt een formule het binnen 0,001 dB. Edge 127 komt daarmee dichter bij de opname: −10,4 dB tegen −7,9 in de opname (was −11,2).
- Feedback (×171), mixerniveau (×103) en portamento (8…126, gehalveerd): eerder al uit de handlers gelezen, ongewijzigd.
- Volume CC7/CC11 getoetst tegen de VCA-tabel uit de ROM (0,376 dB per stap). Die past slechter bij de Splinklr-fade (gemiddeld 6,6 dB fout tegen 3,0 dB), dus de kwadratische curve blijft.

## 2.5.17 — VCA-feedback maakt niet meer harder

- Je opnames filter_max_decay_res102 (feedback 0) en filter_decay_max_res_102_fb105 tonen dat feedback op de AN1x het totale niveau niet verandert. De ruisvloer vóór de noot verschilt 18,1 dB, precies zoveel als de noot, dus dat verschil is opnameniveau. Feedback verandert wel de klank: oneven harmonischen omhoog, even omlaag.
- Bij de FM1 maakte feedback juist harder: Acid 2 bij feedback 91 +9,7 dB, bij 127 +12,4 dB.
- Nieuw: per stem de mixerenergie met en zonder het teruggekoppelde deel (~20 ms). De stemuitgang wordt naar die verhouding verzwakt, nooit versterkt, en buiten de lus, zodat de klank in de lus gelijk blijft. Feedback 40/91/127 bij Acid 2: binnen ±1 dB; het opgenomen paar: −0,6 dB (AN1x 0,0).
- Acid 2 ging van +14,1 naar +6,6 dB boven de mediaan van alle presets. 28 presets met veel feedback worden 1,5 tot 8,6 dB zachter (Harmosync, Dust, Deep Blue, VirtlScene, Dog Bass, Acid 3, Hardcore …). Demo's: Slapper +4,2 → −2,4 dB, Hardcore −1,6 → −4,9 dB.

## 2.5.16 — minder CPU bij zware presets (Poptart, TekkLine)

- Reverb op een kwart van de samplefrequentie wanneer de reverb-LPF op 5 kHz of lager staat. Dat geldt voor 80 van de 92 fabriekspresets met reverb, waaronder TekkLine (4,5 kHz) en Poptart (1 kHz). De staart bevat boven de LPF toch niets. De ingang krijgt een tweede-orde anti-aliasfilter (4,7 kHz). Demping, bandbreedte en de marge van de gemoduleerde allpass zijn omgerekend, zodat de klank gelijk blijft: TekkLine binnen 0,1 dB per band. Halve snelheid blijft bit-gelijk. De reverb kost zo de helft.
- Stemverdeling over de twee kernen naar wat de effecten kosten (gemeten in stemmen: keten 0,3, variation 0,5, delay 0,3, reverb 1,6 of 0,8). Kern 1 kan nu ook minder dan de helft van de stemmen krijgen voor zijn besturingswerk.
- Zwaarst belaste kern, host-meting met een akkoord van vier noten: TekkLine 796M → 726M (−9%), Poptart 929M → 820M (−12%), Plastik 603M → 485M (−20%).

## 2.5.15 — uitgangstrap als de AN1x-hardware

De uitgangstrap volgt nu de hardware van de AN1x, in signaalvolgorde:

1. **DAC, 18 bit:** elke sample wordt afgerond op 2^17 stappen per kant en begrensd op digitaal vol. Dat zit ~108 dB onder vol, dus je hoort het alleen in de laatste bits van fades en staarten. Dit is nieuw.
2. **Twee uPC4570's, twee trappen per kanaal:** de reconstructiepool en het tweede-orde laagdoorlaatfilter (21,2 kHz, Q 0,3). Ongewijzigd; gefit op de opname van de AN1x zelf (ruis 127): −1,2 dB bij 12 kHz, −10 dB bij 21 kHz.
3. **NJM4556-driver:** een buffer met de koppelcondensator (6 Hz) en de analoge ruisvloer. Omdat de DAC op vol begrenst, komt de driver niet aan zijn rails en vormt hij het signaal niet.

## 2.5.14 — portamento en mixer volgens de ROM

- Portamento (ROM 0x04D2DC): de AN1x begrenst de tijd op 8…126 en halveert hem voor de chip. Daardoor glijdt hij in 60 stappen en klinkt alles onder 8 als 8. Tijd 0 met de Porta-schakelaar aan geeft nu de kortste glijding (3 ms) in plaats van geen. Curve: exponentieel in toonhoogte, met een vaste tijd per glijding ongeacht het interval; dat blijft zo.
- VCO-niveaus (0x04ABA0): niveau × 103, lineair, net als in de FM1.
- VCA-feedback (0x04B4BA): feedback × 171 in dezelfde mixer. De verhouding tot de VCO's staat nu vast; de deling door 19000 blijft, want het teruggekoppelde signaal ligt ~3,2 dB onder een VCO-uitgang. De zuivere ROM-verhouding maakte Hardcore 5 dB te luid.

## 2.5.13 — Edge, DX E.Piano en effecten die niets deden

- VCO Edge onder ~34: de 2-pole kon het gevraagde verlies niet halen en bleef op zijn zoekgrens staan (kc 0,05), wat de grondtoon en elke inzet ×401 versterkte: laag gerommel, DC en clippen (DX E.Piano, Loud, Condenser, 16+2.2/3, Garage, House, Pipes). Nu stopt het filter bij kc 0,8 en loopt het donkerder worden door als overvloeier naar de sinus. Edge ≥ 34 ongewijzigd; Edge 32 ligt dichter bij de opname (square, 0/32/64/127). DX E.Piano: laag <40 Hz −3 → −25 dB, piek 1,0 → 0,6.
- AmpSim: het menu toonde zes Dist-parameters, de engine leest (Data List) Drive, Amp Type, LPF, Out Level. Labels en standaardwaarden rechtgezet; Out Level werkt.
- Pitch Change: Init Delay, Fine 1 (L), Fine 2 (R) en FB Level deden niets en werken nu.
- Delay EarlyRef1/2, Gate Rev, Rev Gate: alle zeven parameters (type, room size, diffusion, init delay, FB, density, high damp) werden genegeerd en werken nu.

## 2.5.12 — besturing per parametergroep (zoals de H8)

- De afgeleide coëfficiënten (oscillatoren, filter, envelopes, LFO's, VCA) zijn in tien groepen verdeeld. Een bewogen byte rekent alleen de groep opnieuw die hem leest, net zoals de H8 per parameter omrekent.
- De eigen set van een voice voor key, velocity en random in de matrix wordt alleen opnieuw berekend als de set of de routes veranderen. Dan alleen de groepen die de routes raken. Eerder gebeurde dat elke 128 samples volledig.
- Uitvoer bit-gelijk aan 2.5.11: de vier demo's, Plastik en 43 fabriekspresets. Plastik: 708M → 669M instructies (−5,4%).

## 2.5.11 — volume en effecten

- CC7 (volume) en CC11 (expression) volgen nu (v/127)²: 40·log10, zoals de AN1x. Gemeten op de fade-out van de Splinklr-demo: lineair zakte na 12 s maar 19 dB, kwadratisch 35 dB, de opname 45 dB.
- De Dual-trim (0,5 op de droge bus bij twee los aangestuurde parts) geldt nu ook zonder effecten. Dry en NOFX hebben zo hetzelfde niveau.
- Getest en niet overgenomen: een XG-achtige dry/wet-wet voor de variation (dry vol tot het midden). Daarmee werden Wonder, Splinklr en Slapper 4 tot 6 dB te luid. De lineaire crossfade past beter bij de opnames.

## FM1ANX DSP 2.0 experiment

Reference firmware is build 72 (236b17b). This branch produces an Actions artifact only. The normal Pages installer is unchanged.

## Signal path

* Each scene samples its LFO on a 32-frame grid. Phase advances through gate splits. LFO reset and Free EG restart take effect immediately. The sequencer and arpeggiator retain fractional event timing. Free EG playback uses the same frame grid, with refresh at loop turns.
* Model assumptions include a 1/4096 sample sync reset grid and 16384 intervals for the normalized FM tap. Master phase continues across resets. The original filter resonance curve is retained. A 257-point interpolated table replaces the ladder coefficient calculation.
* The VCA feeds back before output trim and pan. Mono Dual Unison uses a capped square-root power correction on new stack allocations under CPU pressure. The gain is shared equally by both scenes and limited to about +4 dB. A full allocation has unity trim.
* The two banks accumulate up to five voices each at full load. An unavailable worker uses the same reduction order on the main core. The post job runs once per slice. The bank transfers and the FX input use a signed 24-bit grid with three guard bits. Delay and reverb keep their existing storage gains. Master and DAC remain downstream of effects.
* The grids and gain laws are engineering estimates. No cycle-accurate reproduction of Yamaha silicon is claimed.

## Host checks

Run make test for the portable suites. The Actions build adds the FM-1 host simulator and device packaging. The worker tests cover accepted, refused and dropped jobs. Physical CPU load and analog output still need checking on an FM-1.

Using a private ROM bank at 44.1 kHz, MIDI 60, velocity 100 and twice nominal master, all 128 patches produced finite output and peaks above 0.001 over 1380 blocks. Highest peak was 0.993667. Hi Q Reso peaked at 0.033502.

For 007 Uni-Bass, an eight-second mono fold-down at nominal master measured RMS 0.4012 normally. With a voice budget reduction every four blocks down to five slots, RMS rose from 0.1994 to 0.3023 after compensation. Remaining loss is 2.46 dB. Check stereo and mono playback on device.

Mean absolute normalized band power error against four recordings was unchanged at two decimals versus build 72. Slapper 2.77 dB, Hardcore 3.08 dB, Splinklr 4.11 dB and Wonder 1.70 dB. Bands start at 0, 150, 500, 2000, 6000, 12000 and 17000 Hz. These values exclude overall loudness and cannot establish a perceptual match. No private voice or recording data is included.

## DSP 2.1 diagnostic build

The experimental branch produces a firmware artifact only. The public installer keeps DSP 2.0.

Read the top row of the footer from left to right. Peak windows last about 100 ms. M is the mixer after high-pass filtering at the VCF input. F is the VCF output. A is the VCA signal fed back before volume trim and pan. Each is the largest absolute sample across voices. I and O are the FX processor input and output, measured on the louder channel before MASTER. The FX pipeline adds 32 frames. Compare sustained windows. The voice and stereo meters have different gain references.

One step represents about 6 dB. The first step appears at 1/8192, amber at unity. Internal levels above unity can be normal. The lower output meter follows MASTER and DAC processing. The numbers show sounding voices including tails at the end of the window and current voice budget. A short gate can finish before the count is sampled. An exclamation mark records a refused or dropped worker job in this window. CPU and cumulative xruns remain below.

For Uni-Bass hold MIDI 60 at velocity 100 for eight seconds. Watch for cap changes from 10 towards 5 and note whether M, F, A, I or O first disappears while the sequence runs. Compare with 095 Hi Q Reso, 071 Ice Pad and 119 We All Die. For these four patches and an extra Uni-Bass run with repeated overload requests every 128 frames, the host stereo float renders matched 2.0 byte for byte. The physical CPU cost of metering is unverified.

## DSP 2.5 listening build

Based on 2.1 diagnostics. Retains the five meters, worker indicator, Master and final DAC. The 2.0 installer stays separate. No Yamaha binary, patches or audio are needed to build.

* 2.2 rounds VCO pitch and Fine separately at 4096 units per octave. Sync pitch uses a 4096/24 word per semitone and keeps the existing audible ratio. The two Edge control curves are approximated in the existing oscillator.
* 2.3 uses linear oscillator gains normalized to the old full-scale reference. Noise retains its measured gain curve. Feedback uses the H8 171 multiplier with a provisional scale of 19000. Feedback is still tapped before trim and pan.
* 2.4 uses rounded cutoff words, an HPF coefficient model and a 35 percent blend of exponential interpolation between the existing resonance anchors. At the top two settings the oscillator floor now reaches 0.05, fading with other sources. No autonomous excitation.
* 2.5 models FM depth as signed square times eight with the existing peak index. EG codes follow round(13 + 241 * (x/127)^0.7). The conversion to seconds is interpolated between calibrated anchors. LFO rate uses a piecewise fit with an estimated clock divisor.

Based on observations on a private v1.04 image and the step mapping at https://github.com/musicastudio/VOP3/blob/main/docs/an1x_param_map.md . These transfer functions feed the FM1 engine. Physical CPU performance and authenticity remain unverified.

Host tests: all 128 ROM voices finite with signal present at MIDI 60, velocity 100, maximum master over 1380 blocks. Peak 0.993782. For listening, compare 007, 071, 119, 013, 039, 057 and 095 at low monitoring level first. Factory 039 is considerably louder. Monitor the voice budget and xruns.

Mean absolute normalized seven-band errors in dB (2.0 to 2.5, lower is closer) were 2.77 to 3.73 for Slapper, 3.08 to 2.30 for Hardcore, 4.11 to 5.33 for Sprinkler and 1.70 to 1.34 for Wonder. Two regressions remain for the next listening pass.

## DSP 2.5.2 oscillator experiment

The AN1x 1.04 H8 scene dispatch at 0xCFCEC has 34-byte entries. Algorithm (46C9C), sync pitch (45910), FM depth (4793A), source 2 (48646), VCO1 shape (486D6) and pitch (48922) are control handlers. The VOP3 voice program at D0638 has per-voice sync steps 00E/016/01E/026/03B. The external memory reads point to tables including exponential and sinusoidal data. See the [step map](https://github.com/musicastudio/VOP3/blob/main/docs/an1x_param_map.md) and [table analysis](https://github.com/musicastudio/VOP3/blob/main/docs/vop3_an_ram.md). A control table alone cannot establish the phase arithmetic of the Yamaha audio path.

## Model to audition

- Preserve the existing pulse, saw, saw2, mix and provisional inner waves with their jump corrections. Read the Edge sine directly on a 4096-address grid from the delayed phase. Use interpolated quadrature lookups to normalize waveform fundamentals.
- Retain the existing signed FM index and source routes. Carry the full signed VCO1 FM or synced slave increment through a reset before wrapping. Above Nyquist sample the waveform directly. The master and ordinary unmodulated pitch guards remain. Near the transition the raw and corrected waveforms can sound different. This boundary, the reset precision and the direct sine readout are hypotheses.
- Factor pitch targets into two 64-entry exponential tables. Keep fractional envelope controls on their continuous mapping and cache all integer time codes. Reuse the FX LFO table for reverb modulation. Output, DAC and levels unchanged.

## Host checks

At 44100 Hz a direct Edge sine with 0.125 cycles/sample plus constant FM of 0.5 previously stuck at 19845 Hz. The new 0.625 folds to 16537.5 Hz. Test positive and negative 1.25-cycle increments at a half-sample reset and FM returning below Nyquist in tests/test_osc.c. Run make test. The existing oscillator-only 20 Hz to 16 kHz peak spur test measures saw -65.1 dB, narrow PWM -43.1 dB and sync -40.7 dB. It bypasses the FM pair.

128 factory sounds rendered at note 60, velocity 100, peak 0.9941. Seven-band normalized mean absolute errors in dB against the four demo recordings for 2.5.1 and 2.5.2 respectively were Slapper 4.62/4.62, Hardcore 2.48/2.48, Splinklr 5.46/5.47 and Wonder 1.29/1.29. The demos give no evidence of improved overall matching. A dry hardware sweep with fixed master and varying slave pitch and FM depth would distinguish clipping and folding. FM1 device load is unmeasured.

## DSP 2.5.3 control levels and FX

See [Yamaha service manual](https://analogpolyphonic.com/public/files/yamaha-an1x-service-manual.pdf#page=5) pp. 5, 7, 11 and [AN1x Data List p.6](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=6). The HD6413002 controls coefficients for two VOP3s. The separate DSP3 (IC11) has its own effect memory and feeds the DAC. The H8 gain word is a control value. Its width says nothing about audio serial word length.

## Voice control

AN1x v1.04 handler 4B69A, scene bytes 3F and 40. Volume zero mutes. The base attenuation is 64 times (127 minus volume). For positive sensitivity add sensitivity times (127 minus velocity). For negative sensitivity add its magnitude times velocity. Limit to 0..16384. Zero maps to 32767. For positive code c use index (c-1) mod 1024, then right-shift by floor((c-1)/1024). The 1024 words at CF1C0 equal floor(32768 * 2^(-(index+1)/1024)). Checked every generated entry against ROM. Internal velocity is assumed to equal incoming note velocity for this stage. The combined word follows the existing feedback tap. Tap placement remains a model choice.

## Variation

Distortion and Overdrive decode mid/high gain bytes 52..76 as -12..12 dB. P6 is output, including zero. Amp Sim uses P2 type, P3 LPF, P4 output. Drive effects switch dry/both/wet at 63/64/65. Equal shares at 64 are a model choice. Amp voicing, drive curve, delay RAM arithmetic, reverb, bus headroom and return gains remain approximations. No DSP3 microcode equivalence or measured device timing is claimed.

## Host regression

One second per factory program at note 60, velocity 100 and max MASTER. 128 audible, peak 0.9941. Absolute peaks across both channels before/after the whole FX unit (linear, before master) follow.

| Program | 2.5.2 in/out | 2.5.3 in/out |
|---|---|---|
| Hardcore | .587/.860 | .533/.836 |
| Uni-Bass | .860/.866 | .860/.866 |
| Chemical | .820/.395 | .779/.303 |
| Acid 3 | .636/.119 | .541/.102 |
| Ice Pad | .066/.041 | .066/.041 |
| Hi Q Reso | .049/.089 | .049/.089 |

Separate peak times include EQ, modulation and tails. A low wet peak alone does not establish a hardware gain error. Seven-band normalized spectral MAE (dB) for the four demo recordings went from 4.62 to 4.06 for Slapper, 2.48 to 1.89 for Hardcore, 5.47 to 5.45 for Splinklr, 1.29 to 1.29 for Wonder. Absolute demo RMS differences remain +6.7, -0.3, +7.1 and +3.5 dB respectively. Keep the output calibration for now. Compare hardware dry and wet with fixed velocity and unchanged gain before changing it.

## HOME and pattern input in 2.5.4

The eight encoders and MIDI CC41–48 share the performance path. Assigned routes do not rewrite stored scenes. Local edits in empty positions retain SAVE support and follow the edit target. External CCs are temporary. The active scene's first valid matrix destination supplies the label. The common matrix comes next, then the other sounding scene in dual, split or an intermediate morph. Additional routes still respond. Direct controls pick up the stored value, including two-byte parameters. Relative controls start at their untouched source value. Loading a new patch clears knob movement.

Only empty positions use the FM1 defaults.

| CC | Empty slot | Uni-Bass scene 1 | Ice Pad scene 1 |
|---|---|---|---|
|41|Cutoff|FEG attack|VCO1 pitch|
|42|Resonance|FEG decay|VCO2 fine|
|43|FEG depth|FEG sustain|VCO2 level|
|44|FEG decay|FEG release|Noise|
|45|Algorithm|Cutoff|Cutoff|
|46|Sync pitch|Resonance|Resonance|
|47|Sync depth|FEG depth|Variation parameter|
|48|FM depth|Variation dry/wet|Delay return|

A host check against 128 v1.04 ROM voices at both endpoints exercised 2048 slots. 1361 selected scene assignments, 308 common, 151 other sounding scene, 228 defaults. No mismatches in destination, starting range or CC pickup. The ROM and recordings are excluded.

## MIDI

See Yamaha AN1x Data List [controllers](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=12), [system](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=14) and [effects](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=6). Yamaha assignments are configurable. FM1 uses the default assign bank and keeps wheel/morph on CC1. CC7 and CC11 scale output across blocks. CC71–74 offset resonance, release, attack and cutoff around 64. CC75 keeps the existing decay mapping. CC90 switches pattern playback. CC91, 93 and 94 drive reverb, variation balance and delay. Mode 2 CC3 and CC8 are approximated as a normalized scene position and six layer ranges. CC28 has no dedicated PEG sustain in this engine. Other unused numbers remain available as matrix sources. The common variation parameter controls modulation rate or drive for the corresponding factory knob routes, using the existing FM1 rate table. Full hardware MIDI mode switching and every variation algorithm are outside this build.

## Pattern override

Local and omni keyboard events control the running pattern without adding a direct voice, including the second layer. Arp uses the held chord. SEQ transposes around note 60, or 48 in Shift & Norm. In selector modes the lower zone still selects a pattern. A second key or a latched chord change preserves the current step clock. A separately addressed MIDI layer outside the pattern keeps its independent part. Turning the pattern off restores direct playing.

Run make test for synthetic pickup, CC routing, transposition, gate release, dual layers and transport regressions.

## Dual MIDI and FX input in DSP 2.5.5

The Slapper event list writes CC74 on the second receive channel only. In 2.5.4 that offset also opened the first filter. Numeric matrix routes such as CC40 used the last value from either channel. Each part now stores its own numeric controller values. This covers CC2–95 in the scene matrix, CC71–74 offsets, volume and expression. CC1 still controls the shared morph. A common receive channel updates both parts.

Two recordings use separate receive channels in Dual. Both were roughly 6 dB high. Apply one bit of headroom to the dry stereo sum feeding the effects only for Dual or Dual Unison with two distinct configured MIDI receive channels. This is a fit to these recordings. The exact Yamaha transfer remains unknown. Feedback stays upstream. Ordinary local/omni operation, Split, MASTER and the final DAC are unchanged. Lowering the entire synth by 6 dB pushed Hardcore to -27.5 dBFS against -21.5 dBFS in the recording.

## Measurements

Standalone 44.1 kHz host render at unity master with the original demo events. Mono average of both channels. Align by first signal, exclude the last two seconds of the reference duration. Spectral error is the average absolute deviation in dB across seven normalized power bands beginning at 0, 150, 500, 2000, 6000, 12000 and 17000 Hz.

| Demo | Reference RMS dBFS | 2.5.4 | 2.5.5 | Spectral error 2.5.4 / 2.5.5 |
|---|---:|---:|---:|---:|
| Slapper | -18.4 | -11.6 | -17.5 | 5.54 / 3.07 |
| Hardcore | -21.5 | -23.2 | -23.2 | 1.74 / 1.74 |
| Splinklr | -28.9 | -22.4 | -28.4 | 5.35 / 5.35 |
| Wonder | -21.4 | -17.9 | -17.9 | 1.29 / 1.29 |

Isolating the control channels alone brought Slapper to -12.1 dBFS and 3.31 dB spectral error. Splinklr remains too bright. This calibration needs a dry hardware comparison with matching one-channel and two-channel MIDI settings. No reference recordings, ROM data or Yamaha voices are distributed here.

Run make test for the independent part routing, expression, reset and FX input checks. The demo renderer in tests/song.c now clears the incoming packet's layer selection before audio processing, as the device does.

## FX-ingang en effectgeheugen van 2.5.7

Vergelijking met 2.5.6-b1 (c7e2041). In deze proef gaan delay en reverb 6,02 dB zachter hun geheugen in. Hun retourversterking verdubbelt. De ingang van de distortion, de dry-mix, de 0,5-factor voor onafhankelijke Dual-partijen, MASTER en de DAC blijven gelijk. De extra ruimte kost effectief één bit resolutie bij zachte staarten. De keuze volgt uit de FM1-metingen. De interne Yamaha-schaal blijft open.

## ROM 1.04

De H8 roept op 0x0256AE routine 0x024E26 aan. Een pad daarbinnen roept op 0x024E76 routine 0x024334 aan. Op 0x02433E en 0x02434A staan bytewrites naar 0x400001 en 0x400013. Deze mogelijke DSP3-besturing zegt op zichzelf niets over de seriële audiobus of de analoge uitgang. De test controleert de adressen statisch.

De 61 floats op 0x0BD24A komen na atan(x) × 44100 / π en afronding overeen met alle frequentiekeuzes in fm1anx_fx_xg_freq. De 25 waarden op 0x0BD34A en 25 op 0x0BD3AE leveren met respectievelijk 20 en 40 maal log10 de gehele stappen van −12 tot +12 dB uit de patchdecoder. Dit toetst de schaal op paneelresolutie. De exacte biquadcoëfficiënten en hun afronding zijn nog te verifiëren. Voor de cosinusachtige tabel bij 0x0BDBA4 ontbreekt de relatie met dry/wet.

## Metingen

[Resultaten per ROM-slot](FX257.csv). De eerste tien meetkolommen na het slot tonen de referentie, inclusief aantallen kanaalsamples boven de zachte knie van 0,75. De drie clampkolommen tellen werkelijke begrenzingen bij 16-bits opslag in 2.5.6. De laatste twee kolommen tonen de som van die tellers in 2.5.7 en de verandering in RMS direct aan de FX-uitgang. Pieken zijn maxima over beide kanalen en kunnen op verschillende tijdstippen vallen. De meting omvat alleen verwerkte FX-blokken.

De test leest de 128 originele stemmen uit een privé-dump op 0x06CDA0, 1174 bytes per stem. MIDI 48, velocity 100, 4134 blokken vast en 1378 blokken los, 32 frames per blok bij 44100 Hz. Er waren 339 begrenzingen in de reverb van Uni-Bass, 615 in de delay van Seismic, 17 in de reverb van House en 19 in de reverb van TekkLine. In de proef waren het er nul. Maximale absolute RMS-verandering 0,009 dB. Bij 26 stemmen kwam de som boven de zachte knie. Die compressie is afzonderlijk van de opslag.

- Uni-Bass piekt vóór FX op 0,848 en na de lage EQ op 1,383. Het eerder gemelde wegvallen is in deze toetsproef niet gereproduceerd.
- We All Die gaat van 0,169 via Variation naar 0,113 en na EQ naar 0,102. Geen geheugenbegrenzing. Dit toetst geen spraakverstaanbaarheid.
- Chemical gaat van 0,940 na Variation naar 0,721 na de middenband en 0,372 na de hoge band. Geen geheugenbegrenzing.

## Vier demo's

Monorenders via tests/song.c met de eigen demostemmen, patronen en eventlijsten. Vergelijk per bestand de eerste 20 seconden vanaf de eerste absolute sample boven 0,002. Geen normalisatie. De onderstaande RMS-waarden in dB ten opzichte van digitale volle schaal zijn voor beide firmwareversies gelijk op twee decimalen. De opnames van Hardcore, Slapper en Wonder pieken rond 0,5. De opnameketen kan de pieken beïnvloeden.

| Demo | Opname | FM1-host |
|---|---:|---:|
| Hardcore | −20,03 | −19,62 |
| Slapper | −17,91 | −20,82 |
| Wonder | −21,59 | −17,90 |
| Splinklr | −28,46 | −28,53 |

Over de hele Slapper-render piekt de ingang op 0,437, Variation op 0,536, de lage EQ op 1,802 en de som op 2,201 vóór de knie. Geen begrensde lijnschrijfacties. Controleer hier vooral de lage shelvingfilter en de optelling met de delay. De tegengestelde afwijkingen bij Wonder en Slapper onderbouwen geen gemeenschappelijke gaincorrectie.

## Herhalen

Python 3.10+, C99 en de vastgelegde base-submodule. De extra tellers bestaan alleen in de hosttools. Op de FM1 blijven I en O de ingang en uitgang van de hele FX-keten.

```sh
make test test-cores build/trace_fx build/trace_guard build/trace_song build/song
python3 tools/trace_rom_fx.py "$ROM" > reference.csv
python3 tools/trace_rom_fx.py "$ROM" --guard > trial.csv
build/trace_song voices.syx patterns.syx Slapper.txt reference.wav
build/song voices.syx patterns.syx Slapper.txt trial.wav
```

Zonder ROM gebruikt build/trace_fx de ingebouwde FM1-bank. Die heeft andere stemmen. De tellerkolommen in de lange uitvoer worden per meetpunt herhaald en mogen per preset maar één keer worden geteld.
