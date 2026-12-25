# AN1x ROM 1.04 vergeleken met FM1ANX

Nulmeting op [68b8410](https://github.com/Plieuw/fm1anx/tree/68b84100ea8d4d2c24f938726a46017e0ce16a64). De eerste prioriteit is de overdracht van H8 naar VOP3. De FM1 reconstrueert de geteste gehele pitch-, EG- en cutoffwoorden en de VCA-mantisse exact. De tijdstap, busniveaus en signaalbewerking achter die woorden zijn nog open. Daarom blijft de luisterversie bij deze vergelijking ongewijzigd.

[Meetresultaten](ROM104_CHECKS.csv) · [68 scènevelden en ROM-adressen](ROM104_SCENE.csv) · [Engine](../firmware/engine/fm1anx_engine.c) · [Meetprogramma](../tools/check_rom104.py)

## Bewijs en grenzen

Alle adressen tellen vanaf nul in de big-endian afbeelding. Het programma herkent de aangeleverde dump van 1 MiB aan SHA-256, ook na omwisseling van de twee bytes per woord. Resetvector 0x0009D8 en versietekst op 0x0E2D0E. De ROM blijft lokaal.

- **Woord** vergelijkt de uitvoer van een firmwarefunctie direct met een tabelwoord.
- **Conversie** rekent de uitvoer terug naar een woord. Overeenkomst geldt voor de aangegeven invoer, resolutie en afronding.
- **Model** gebruikt een aanname over de overdracht of tijdschaal.
- **Kandidaat** vergelijkt een numeriek overeenkomstige tabel. De route naar de oscillator vereist afzonderlijk bewijs.

### Van scène naar chip

1. De [scène-indeling](../firmware/an1x/an1x_voice.h) geeft de veldnamen. Voor offsets 0x00 t/m 0x43 leest de CSV op 0x0CFCEC + 34 × offset de twee 32-bits pointers op +0 en +12. De laatste record eindigt vlak vóór 0x0D05F4. De kolommen geven werkelijke adressen. De koppeling aan een FM1-functiegroep is een interpretatie. Een gedeelde pointer, tweede byte of gereserveerd veld bewijst geen eigen handler. Matrix vanaf 0x44, Common, Free EG en sequencer vallen buiten deze kaart.
2. Voor VCO1 Pitch en Fine verwijzen beide records naar 0x048922 en 0x0487E8. De tabelverwijzingen op 0x048800 en 0x04881A maken een controle van de twee afzonderlijke berekeningen mogelijk. VCO2 deelt de eerste pointer en heeft 0x048892 als tweede. De numerieke test gebruikt de gedeelde FM1-functie.
3. De H8 laadt op 0x056BDE het adres 0x0D0638 en roept 0x056028 aan. De teller is 512. Bij 12 bytes per stap loopt de payload van 0x0D063A tot exclusief 0x0D1E3A. Dit is de kandidaat voor het geladen VOP3-programma. De controle leest pointer, aanroepdoel en teller en controleert de berekende grens. De stapbetekenis, slotindeling, interne afronding en klok zijn nog te verifiëren. Uit 512 stappen volgt geen samplefrequentie.
4. Houd per parameter apart bij welk woord de H8 berekent, waar dat woord terechtkomt, welke stap het leest en hoe het audiosignaal verandert. Houd daarna de som van de stemmen, DSP3-ingang, effectretour en uiteindelijke DAC afzonderlijk meetbaar.

## Nulmeting met de C-code

| Controle | H8-tabel | FM1 en testbereik | Gelijk | Grootste afwijking in testeenheden |
|---|---|---|---:|---:|
| Coarse, conversie | 0x0CA366 | osc_ratio, 0…127 met Fine 64 | 128/128 | 0 |
| Fine, conversie | 0x0CA46E | osc_ratio, 14…114 met Coarse 64 | 101/101 | 0 |
| Sync, conversie | 0x0CA538 | sync_pitch, 0…127 | 128/128 | 0 |
| EG, woord | 0x0CF03E | env_code, 0…127 | 128/128 | 0 |
| Cutoff, woord | 0x0CADB0 | cutoff_word, 0…127 | 128/128 | 0 |
| VCA, conversie | 0x0CF1C0 | h8_vca, codes 1…1024 | 1024/1024 | 0 |
| HPF, model | 0x0CAEB0 | hpf_hz, 1…127, even tabelindex | 127/127 | 0 |
| Sinus, kandidaat | 0x0EA98C | voice_sine, 4096 fasen | 4088/4096 | 1 |
| Octaaf, kandidaat | 0x0E496C | pitch_ratio, 4096 stappen | 4090/4096 | 1 |
| LFO, model | 0x0C8208 | lfo_step, 1…256 | 209/256 | 2 |

De [C-probe](../tests/rom104_probe.c) gebruikt de productiefuncties met fastmath. Coarse en Fine zijn afgerond op 4096 eenheden per octaaf, sync op 4096 per 24 halve tonen. Voor VCA forceren volume 127, velocity 95 en een kunstmatige gevoeligheid van code/32 de mantisse. De velocitycurve, tekenrichting en volume nul vallen buiten die proef. Voor HPF rekenen we bij 44,1 kHz terug met 32768 × (1 − exp(−2πf/fs)). Stand 0 is bypass op FM1.

Voor de LFO vergelijken we tabelindex 4 × (stand − 1) na delen door drie, afronden en begrenzen op minimaal één. De eerste afwijking ligt op index 144, dus stand 37. De fout is in geschaalde stappen, niet in hertz. Controleer eerst de updateklok en de deler. De kleine sinus- en octaafverschillen zijn op zichzelf geen verklaring voor hoorbare aliasing.

## Volgorde voor implementatie

| Prioriteit | ROM-spoor en huidige keuze | Beslissende volgende controle |
|---|---|---|
| P0 – overdracht | 0x056028, 0x0D0638. De FM1 berekent rechtstreeks in C. | Volg één vaste scène met één gewijzigde parameter per proef. Leg doeladres, slot, teken, shift en schrijfvolgorde vast voor Pitch, Cutoff en Volume. Verifieer ook de tweede scène. |
| P0 – niveau en feedback | Mixer 0x04ABA0, feedback 0x04B4BA, VCA 0x04B69A. De FM1 deelt feedback ×171 door een geschatte 19000. | Volg de retour vóór en na VCA. Test 0, 1, 63, 64, 126 en 127 met één bron, daarna met stille bronnen. Meet vóór FX. Gebruik Uni Bass als regressie voor een hoorbare gate zonder bas. |
| P0 – filter | Cutoff 0x04EDA6, resonantie 0x04F8A8 en 0x04F8F6, tabellen 0x0CAA42 en 0x0CE244. De FM1 gebruikt cut_hz en mengt 35% van de H8-curve bij. | Volg beide resonantietabellen per filtertype. Test Hi Q Reso met stilte, kleine impuls en zacht continu ingangssignaal. Meet uitsterftijd en frequentie apart. |
| P1 – tijd | EG 0x0522E8 en 0x05385A, LFO 0x043B70. vop_seconds en segment_seconds bevatten tijdsaannames. | Bepaal de tijd tussen updates, test EG op 0, 32, 64, 96, 127 en LFO rond 36…38. Meet Free EG tegen SEQ over meerdere omlopen. |
| P1 – FM en sync | 0x0477F4, 0x046D9A, Edge 0x048EC2 en 0x048EE8. fm_index schaalt het getekende kwadraat naar een piek van 4. osc_pair en overrate_tick modelleren fase en reset. | Traceer bron, draaggolf, resetmoment en afronding. Vergelijk Ice Pad en Stabba op vaste C-toetsen vóór FX. Meet zweving en teruggevouwen zijbanden zonder extra ruis toe te voegen. |
| P2 – effecten en uitgang | [Performance](../firmware/engine/fm1anx_perf.c) past bij onafhankelijke Dual-ontvangst factor 0,5 toe. De [FX-code](../firmware/engine/fm1anx_fx.c) is een eigen model; de effecten zitten niet op de VOP3 (zie de correctie onderaan). | Zoek de effectchip en zijn schrijfroute apart. Vergelijk bypass, dry en wet bij gelijke ingang voor We All Die en Chemtrails Acid. Bewaar fm1anx_perf_dac als laatste stap. |

Dit zijn geplande luister- en hardwarecontroles. De tabel hierboven bevat uitsluitend hostmetingen. HOME, MIDI-toewijzingen en de keuze om ARP/SEQ zonder extra toetsnoot te spelen blijven afzonderlijke bedieningskeuzes.

## Zelf herhalen

Gebruik Python 3, een C99-compiler met libm en de vastgelegde base-submodule. Voer in de hoofdmap uit met een eigen dump buiten de repository.

```sh
git submodule update --init base
python3 tools/check_rom104.py "$ROM" > /tmp/rom104.csv
diff -u docs/ROM104_CHECKS.csv /tmp/rom104.csv
python3 tools/check_rom104.py "$ROM" --map > /tmp/scene104.csv
diff -u docs/ROM104_SCENE.csv /tmp/scene104.csv
python3 tools/check_rom104.py "$ROM" --strict
```

Standaard falen afwijkingen in woord- en conversietests. Vergelijk daarnaast de CSV om veranderingen in de overige tests te zien. De strikte opdracht geeft bij deze nulmeting bewust exitcode 1 voor de resterende verschillen. Een afwijkende dump wordt geweigerd. Wijzig bij een nieuwe meting alleen de referentie als de oorzaak per veranderd resultaat is vastgelegd.

## Drie DSP-programma's (aanvulling 24-12)

Loader 0x056028 wordt drie keer aangeroepen. Telkens laadt `mov.l #ptr, er0` het programma-adres; het eerste woord is het aantal stappen van 12 bytes. Alleen adressen en tellingen staan hier, geen inhoud.

| Aanroep | Programma | Stappen | Waarschijnlijke rol |
|---|---|---:|---|
| 0x056BAE | 0x0D2058 | 133 | Initialisatie: oplopend adresveld met een vast patroon, past bij het wissen of klaarzetten van werkgeheugen |
| 0x056BE6 | 0x0D0638 | 512 | Hoofdprogramma (de eerder genoemde kandidaat) |
| 0x06CB5A | 0x0E38FC | 321 | Tweede programma in een andere modus (vermoedelijk test- of demomodus) |

Bevindingen in het hoofdprogramma (bytes 0-1 als 16-bits constante, Q15):

- 0.4400 en 0.4200 komen elk precies tien keer voor. Ze staan in twee groepen van vijf (stappen 154–222 en 261–310), met een periode van 13 stappen. Dat past bij vijf diffusie-allpasses per kanaal in de reverb, niet bij tien stemmen.
- Een tweede blok (stappen 357–438) gebruikt vijf keer 0.9688, −0.5, −0.7659 en −1.0, met periodes van 7 tot 17 stappen. Een vijftrapsstructuur; de rol is nog open.
- Bytes 5 en 11 lopen per herhaling op. Dat zijn adres- of registervelden. Byte 2 is altijd 0.

**Correctie (25-12, na musicastudio/VOP3).** De conclusie hieronder was fout. De toonchip van de AN1x is een YSS236 "VOP3", en het programma van 512 stappen is het **klankprogramma**, niet het effectprogramma. Eén VOP3 rekent vijf stemmen; de tien vondsten van 0.44 en 0.42 in twee groepen van vijf zijn per-stemconstanten, geen diffusers. De chip hangt in de AN1x aan een mask-ROM met tabellen (sinus, pow2, decay, soft-clippers) in plaats van delaygeheugen, dus de effecten draaien op een andere chip. Gebruikte bronnen, alleen als referentie (niets daarvan staat in deze repo):

- [musicastudio/VOP3](https://github.com/musicastudio/VOP3): instructieset (`docs/vop3_isa.md`), het AN1x-klankprogramma gedisassembleerd met parameternamen (`docs/vop3_disasm/an1x_voice.txt`), de koppeling scèneparameter → H8-handler → VOP3-stappen (`docs/an1x_param_map.md`, tabel 0x0CFCEC, 0x22 bytes per veld) en de mask-ROM (`docs/vop3_an_ram.md`).
- De stemmenmixer staat per stem in stap 0x146–0x15E: feedback `k·r[5c]` (handler 0x04B4BA), dan ring, VCO1, VCO2 en ruis, elk met een eigen constante (0x04ABA0). Feedback en de VCO-niveaus delen dus één schaal; de FM1-deling door 19000 is daarmee te vervangen zodra de woorden van beide handlers uit de ROM zijn gerekend.
- Edge schrijft per stem naar de stappen 0x09A/0x0AC/0x0B9/0x0C6/0x0D3 (VCO1) en 0x105/0x111/0x113/0x123/0x124 (VCO2), cutoff naar 0x165/0x16D/0x174/0x17C/0x185.

De effecten (Hall1 … Basement, Chorus … AmpSim) horen bij dezelfde XG-familie als de FS1R-effecten (VOP3-2), waarvan de repo de parameterkoppeling documenteert. De FM1-mapping van nagalmtijd, filterfrequentie-index, high damp en feedbackniveau komt daarmee overeen.
