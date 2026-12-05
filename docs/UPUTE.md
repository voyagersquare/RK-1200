# RK-1200 – upute za rad

## Instalacija i mape

Pokreni **RK-1200-Setup-x.y.z.exe**. Instaler:
- stavlja program u *Program Files*;
- dodaje ga u izbornik Start i, po želji, na radnu površinu;
- po želji povezuje `.rk12` projekte s programom, tako da se otvaraju dvoklikom;
- instalira ove upute;
- dodaje deinstalaciju u *Postavke → Aplikacije*.

Sve tvoje datoteke spremaju se u **Dokumenti\RK-1200**:

| Mapa | Sadržaj |
|---|---|
| `Projects` | projekti (`.rk12`: zvukovi + sekvence) |
| `Sounds` | kitovi zvukova (Disk 2, `.rk12snd`) |
| `Sequences` | sekvence i pjesme (Disk 1, `.rk12seq`) |
| `Exports` | izvezene pjesme i zvukovi (WAV, FLAC, OGG, MP3) |
| `Samples` | tvoji samplovi; preglednik zvukova ovdje kreće prvi put |

Prozori za spremanje i otvaranje polaze od odgovarajuće mape i pamte gdje si zadnji put bio.
Deinstalacija ne briše tvoje datoteke.

Sve se radi s prednje ploče, kao na originalu. Tipka otvara izbornik, LCD postavlja pitanje,
a odgovaraš brojčanom tipkovnicom.

| Tipka | Značenje u izbornicima |
|---|---|
| **0–9** | upis broja ili izbor stavke po broju |
| **◀ / ▶** | listanje stavki ili mijenjanje vrijednosti za 1 |
| **Enter** | potvrda |
| **9 (Yes) / 7 (No)** | odgovor na pitanje „Da/Ne” |
| ista tipka izbornika još jednom | izlaz iz izbornika |

LED-ica iznad tipki **Set-up**, **Disk**, **Sync** i **Sample** svijetli dok je taj izbornik otvoren.
Tipka **Run/Stop** radi uvijek, a njezina LED-ica svijetli dok sekvencer svira.

## Zvučna kartica i ASIO

U **File → Audio / MIDI Settings…** biraš vrstu uređaja: **ASIO**, Windows Audio (WASAPI) ili
DirectSound. Za najmanje kašnjenje odaberi **ASIO** i upravljački program svoje zvučne kartice
(npr. za Behringer UMC404HD njegov ASIO driver), a zatim veličinu međuspremnika (buffer).

## Izvoz pjesme ili segmenta u audio datoteku

**File → Export Song / Segment as Audio…**:
- **Render**: trenutna pjesma, ili trenutni segment ponovljen 1, 2, 4 ili 8 puta.
- **Format**: WAV 16-bit, WAV 24-bit, FLAC, Ogg Vorbis, MP3 320 kbps ili MP3 192 kbps.
- **Sample rate**: 44100 ili 48000 Hz.

Renderira se točno ono što čuješ (12-bitni zvukovi, filteri, swing, mix), bez metronoma, uz kratak
„rep” da decayi odzvone. Renderiranje je brže od stvarnog vremena; prozor pokazuje napredak i
može se prekinuti. Pjesma s korakom *End: Loop* izvozi se jednom, do mjesta gdje bi se ponovila.

Izvoz radi i iz naredbenog retka, bez otvaranja prozora:

```
RK-1200.exe --render projekt.rk12 pjesma.mp3 --song 0
RK-1200.exe --render projekt.rk12 beat.wav --segment 3 --loops 4 --rate 48000
```

## Mikser (konzola)

Tipka **Mixer** na panelu (ispod gumba Gain), tipka `M` ili **View → Mixer (Console)** otvara
mikser u zasebnom prozoru. Sampler je spojen kao u studiju: svaki od 8 pojedinačnih izlaza
(*Individual Outputs*) ide na svoj kanal konzole, u stilu britanskih velikih konzola (serija 4000 E/G).
Postavke miksera spremaju se s projektom (**Save Project**) i ulaze u izvoz pjesme (WAV/MP3).

**Usmjeravanje (kao na pravom uređaju)**
- Faderi na sampleru i dalje postavljaju razinu svakog izlaza **prije** miksera. Kad ih jako
  pogurneš, izlazni stupanj se blago zasiti i zvuk dobije toplinu i „punch”.
- **IND OUT** (gore desno na kanalu): upaljeno znači da je kabel u pojedinačnom izlazu i kanal ide
  na svoj kanal miksera. Kad ga ugasiš, kanal se vraća u mono **Mix Out** i čuje se na
  devetom kanalu **MIX** (kao kad izvučeš kabel iz pojedinačnog izlaza).
- Ispod broja kanala piše koji filter taj izlaz ima na sampleru: **1–2** dinamički filter
  (SSM2044, prati visinu tona), **3–6** fiksni filter, **7–8** bez filtera.

**Kanal (odozgo prema dolje)**
- **INPUT**: **LINE** pojačanje ulaza (±20 dB), **Ø** okreće fazu, **XFMR** dodaje zasićenje
  ulaznog transformatora.
- **FILTERS**: **HPF** 16–350 Hz (18 dB/okt), **LPF** 22–3 kHz (12 dB/okt). Krajnji položaj gumba
  isključuje filter. **FLT IN** uključuje filtre, a **SPLIT** ih premješta na sam početak lanca,
  ispred dinamike, pa niske frekvencije ne okidaju kompresor.
- **COMPRESSOR**:
  - **RATIO** 1:1 … ∞:1 (limiter), **THRESH** +10 … −20 dB, **RELEASE** 0,1–4 s.
  - **F.ATK** daje brzi napad, a **CMP IN** uključuje kompresor.
  - Pojačanje se automatski nadoknađuje (auto make-up).
- **EXPANDER / GATE**:
  - **THRESH** −30 … +10 dB, **RANGE** 0–40 dB (koliko se stišava), **RELEASE** 0,1–4 s.
  - **GATE** prebacuje iz expandera (1:2) u gate, **F.ATK** daje brzi napad, a **EXP IN** uključuje sekciju.
- **EQUALISER** (4 pojasa, svaki ±15 dB):
  - **HF** 1,5–16 kHz i **LF** 30–450 Hz su police; **BELL** ih pretvara u zvono.
  - **HMF** 0,6–7 kHz i **LMF** 0,2–2,5 kHz imaju podesivi **Q**.
  - **EQ IN** uključuje ekvilajzer.
  - **BLK** bira karakter: ugašeno je E-serija („smeđi”, konstantan Q, oštriji, idealan za bubnjeve),
    upaljeno je G-serija („crni”, Q se sužava s jačim pojačanjem, glađi i muzikalniji).
  - **PRE DYN** stavlja EQ ispred kompresora.
  - **DYN SC** šalje EQ samo u side-chain, pa kompresor/gate reagira samo na odabrani pojas
    (npr. de-esser ili gate na dobošu), a zvuk ostaje neekvaliziran.
- **AUX / PAN**: **REVERB** (aux 1) i **DELAY** (aux 2) slanja nakon fadera, te **PAN**.
- Fader (+10 dB … ∞), **SOLO** (ostali kanali se utišaju) i **CUT** (isključi kanal).
- LED metri: razina kanala, a **C** i **G** pokazuju koliko kompresor i gate stišavaju (3–20 dB).

**MASTER**
- **AUX 1 REVERB**: **SIZE**, **DAMP**, **PRE-DLY** i **RETURN** (povrat u miks).
- **AUX 2 DELAY**:
  - **TIME** je sinkroniziran s tempom: 1/16, 1/8T, 1/8, 1/8D, 1/4T, 1/4, 1/4D ili 1/2.
  - Ostale kontrole su **FEEDBACK**, **TONE** (ponavljanja postaju tamnija) i **RETURN**.
  - Odjeci skaču lijevo–desno (ping-pong).
- **BUS COMPRESSOR** na cijelom miksu, za „ljepilo”:
  - **THRESH**, **RATIO** 2/4/10:1, **ATTACK** 0,1–30 ms, **RELEASE** 0,1–1,2 s ili **AUTO**.
  - **MAKE-UP** podiže razinu nakon kompresije, a **COMP IN** uključuje kompresor.
  - Igla pokazuje stišavanje.
- **OUTPUT** VU metri (L/R), LED metri i **MASTER** fader.

**Rukovanje**
- Gumb okrećeš povlačenjem miša gore/dolje (ili lijevo/desno), a kotačićem miša u koracima.
  Sa **Shift** je finije, a **dvoklik** (ili Alt-klik) vraća tvorničku vrijednost.
- Dok je miš iznad kontrole, u oblačiću piše njezina točna vrijednost.
- **Desni klik** na kanal: *Reset*, *Copy* i *Paste* postavki kanala, te *Reset whole console*.
- Prozor se može povećati i smanjiti, a omjer stranica ostaje isti.
- Dok je mikser otvoren i aktivan, tipkovnica i dalje svira sampler (`A S D F G H J K`, Space,
  Z, B…), pa možeš okidati padove i istovremeno namještati mikser.
- Mikser stoji **iznad** glavnog prozora, pa mišem možeš klikati padove na panelu, a da
  mikser ne nestane iza njega. To se isključuje desnim klikom na mikser (*Keep mixer window
  on top*) ili u **View → Keep Mixer on Top**.

## Prečaci na tipkovnici računala

| Tipka | Funkcija |
|---|---|
| `A S D F G H J K` | padovi 1–8 |
| `0–9` (gornji red ili numerički dio), `Enter`, `←` `→` | brojčana tipkovnica panela |
| `+` / `−` na numeričkom dijelu | ▶ / ◀ |
| `Space` | Run/Stop |
| `Z` | Record |
| `X` | Tap/Repeat |
| `B` | Bank |
| `T` | Tempo |
| `V` | način fadera |
| `M` | mikser (konzola) |

## Performance (faderi i padovi)

- **Bank** prebacuje banke A → B → C → D. Pad *n* svake banke svira na izlaznom kanalu *n*
  (dok mu Set-up 17 ne dodijeli drugi kanal).
- Tipka lijevo od fadera bira što faderi rade. Svaki pritisak ide na sljedeći način, u krug kao
  na pravom uređaju:
  - **Tune/Decay**: ugađanje ili decay padova trenutne banke (što od toga, bira Set-up 18)
  - **Mix**: glasnoća kanala 1–8 (u tom načinu program počinje)
  - **Multi Mode**: visina ili glasnoća 8 multi padova (samo ako je uključen Set-up 11 ili 12)
  - **sve ugašeno**: sve tri lampice se gase i faderi ne mijenjaju ništa dok ne odabereš način
- Kad uđeš u način ili pomakneš fader, LCD pokazuje sve kanale: `1▮2▮3▮4▮5▮6▮7▮8▮`. Uz svaki broj
  je stupić visok kao položaj fadera, a `_` je fader na dnu. Gornji redak pokazuje način i
  vrijednost fadera koji pomičeš (npr. `Tune A2  +1.5`).
- **Tap/Repeat**:
  - kad je zaustavljen, tapkanjem određuješ tempo
  - kad držiš pad i Tap/Repeat zajedno, udarac se ponavlja u ritmu Auto Correct postavke (i snima se)
  - kad pjesma čeka na korak *Trigger*, nastavlja je
- **Record/Edit** priprema snimanje (LED-ica treperi), a **Run/Stop** ga pokreće. Udarci se
  snimaju kvantizirani na Auto Correct.
- **Lampica iznad Run/Stop** svijetli dok segment svira. Na početku svakog novog kruga (prvi takt,
  pa i kad pjesma prijeđe na sljedeći segment) kratko trepne i zatim jako bljesne crveno, kao znak da
  je loop krenuo ispočetka.
- **Pre-count (Count-In)**: kad snimanje kreneš iz zaustavljenog stanja, metronom prvo odbroji
  jedan takt (1-2-3-4 u 4/4). Na LCD-u piše `Count-In 1/4` i brojevi `1 2 3 4`, a onda kreće
  snimanje od početka segmenta. Udarac odsviran malo prije prve dobe (zadnja šesnaestinka odbrojavanja)
  snima se na prvu dobu. Broj taktova (Off, 1, 2 ili 4) biraš u **Set-up 23 → 9 Count-In**. Kad
  snimanje uključiš dok segment već svira, nema odbrojavanja (punch-in).

## Programming – Segment način (donji natpisi)

S tipkovnice upisuješ dvije znamenke i tako biraš segment 00–99. **◀ ▶** prelaze na prethodni
ili sljedeći segment.

| Tipka | Funkcija |
|---|---|
| **Metronome** | Off, 1/4, 1/8, 1/8T, 1/16, 1/16T (birate s ◀ ▶ ili brojem), Enter potvrđuje. U novom projektu je uključen na 1/4 |
| **Swing** | 50, 54, 58, 63, 67 ili 71 % |
| **Copy** | kopira trenutni segment u drugi, uz izbor *Replace* (zamijeni) ili *Append* (nadoveži) |
| **Time Signature** | broj doba u taktu (x/4) |
| **Segment Length** | duljina u taktovima (1–99) |
| **Erase** | dok svira: drži pad da se brišu njegovi udarci; zaustavljeno: udari pad (pa 9) ili Enter za cijeli segment |
| **Auto Correct** | kvantizacija: Off, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T |
| **Step Program** | korak po korak: ◀ ▶ pomiču poziciju, pad dodaje ili briše udarac, Enter je kraj. Otvara se i mreža koraka. |

## Programming – Song način (gornji natpisi)

Tipka lijevo od reda (LED **Song** / **Segment**) mijenja način rada.

- LCD prikazuje „Song 00  St 01/05” i sadržaj trenutnog koraka. **◀ ▶** pomiču se po koracima.
- Upis broja segmenta pa **Enter** upisuje taj segment u korak i prelazi na sljedeći.
- **Enter** bez upisa bira pjesmu 00–99.

| Tipka | Umeće korak |
|---|---|
| **Trigger** | pjesma ovdje čeka da pritisneš Tap/Repeat (dok svira, nastavlja pjesmu) |
| **Repeat** | 1 = početak ponavljanja (broj puta), 2 = kraj ponavljanja |
| **Subsong** | svira drugu pjesmu pa se vraća |
| **End** | 1 = kraj, 2 = kraj s ponavljanjem od početka |
| **Insert** | umeće segment na trenutno mjesto |
| **Delete** | briše trenutni korak (potvrda 9) |
| **Tempo Change** | promjena tempa na tom mjestu |
| **Mix Change** | prebacuje na spremljeni mix 1–8 (vidi Set-up 15) |

## Set-up (upiši dvije znamenke)

Set-up, Sample, Disk i Sync ostaju otvoreni dok ih sam ne zatvoriš, kao na pravom uređaju:
- Kad funkcija završi (ili je završiš s **Enter**), LCD se vraća na upit tog izbornika (npr.
  `Set-up Function?`), a lampica ostaje upaljena. Odmah možeš utipkati sljedeći broj, npr. 11,
  pa 19, pa 17, bez ponovnog pritiska na Set-up.
- Izbornik se zatvara ponovnim pritiskom na njegov gumb, prelaskom u drugi izbornik, tipkom
  **Record/Edit** ili tipkom **Song/Segment**. Run/Stop ga ne zatvara, pa možeš slušati sekvencu
  dok uređuješ zvukove.

| Broj | Funkcija |
|---|---|
| 11 | **Multi Pitch**: udari pad, a padovi 1–8 sviraju taj zvuk na 8 visina (faderi ih ugađaju) |
| 12 | **Multi Level**: isto, ali s 8 razina glasnoće |
| 13 | **Exit Multi Mode** |
| 14 | **Dynamic Buttons**: 9 = padovi osjetljivi na mjesto udarca (vrh je najglasniji), 7 = isključeno |
| 15 | **Define Mix**: sprema trenutne položaje fadera kao mix 1–8 |
| 16 | **Select Mix**: vraća spremljeni mix 1–8 |
| 17 | **Channel Assign**: udari pad, pa upiši izlazni kanal 1–8 |
| 18 | **Decay/Tune Select**: faderi u Tune/Decay načinu mijenjaju ugađanje ili decay |
| 19 | **Loop/Truncate**: udari pad, pa 1 = Truncate ili 2 = Loop (vidi dolje) |
| 20 | **Delete Sound**: udari pad, potvrdi s 9 |
| 21 | **1st Song Step**: od kojeg koraka pjesma kreće |
| 22 | **MIDI Parameters**: MIDI kanal (Omni ili 1–16), pa Enter za osnovnu notu (pad A1) |
| 23 | **Special**: vidi dolje |

**Truncate** (kao na pravom uređaju, dva fadera za svaku točku):
- **Fader 1** grubo i **fader 2** fino određuju početak.
- **Fader 3** grubo i **fader 4** fino određuju kraj.
- Grubi fader pokriva cijeli zvuk, a fini 1/16 zvuka oko te točke (5–100 ms). Na ulasku u
  Truncate fini faderi stoje na sredini, pa ne mijenjaju ništa dok ih ne pomakneš.
- LCD pokazuje točke na desetinku milisekunde (`A1 Start 0.5313s`).
- ◀ ▶ fino pomiču kraj za 1 ms.
- Pad služi za preslušavanje.
- Enter, pa 9 trajno reže zvuk i oslobađa memoriju; 7 zadržava cijeli zvuk, a rez vrijedi samo za reprodukciju.

**Loop:**
- **Fader 1** grubo i **fader 2** fino postavljaju početak petlje, a ◀ ▶ ga pomiču za 1 ms.
- 9 pali, 7 gasi petlju, Enter je kraj.
- Zvuk s petljom traje dok ga decay ne utiša ili dok ga ne prekine novi udarac.

**Special 23:**
1. Clear All Memory
2. Clear Sequences
3. Clear Sounds
4. Copy Sound (pad → pad)
5. Swap Sounds
6. Reverse Sound
7. Input Filter (anti-aliasing pri uzorkovanju: 1 uključen, 2 isključen)
8. Memory Status
9. Count-In: odbrojavanje prije snimanja (0 Off, 1, 2 ili 4 takta)

## Disk (jedna znamenka)

Disketu zamjenjuju datoteke na računalu, a nakon izbora funkcije otvara se prozor za datoteku.

| Broj | Funkcija |
|---|---|
| 0 | Load Sequences and Sounds (cijeli projekt `.rk12`) |
| 1 | Save Sequences (`.rk12seq`) |
| 2 | Save Sounds (`.rk12snd`) |
| 3 | Load Sequences |
| 4 | Load Segment #: biraš segment iz datoteke, pa odredišni segment |
| 5 | Load Sounds (svih 32) |
| 6 | Load Sound #: biraš zvuk iz datoteke, pa udariš ciljni pad |
| 7 / 8 | Catalog Sequences / Sounds: popis sadržaja datoteke (◀ ▶) |
| 9 | Format: na računalu nije potreban |

Izbornik **File** također sprema i otvara cijeli projekt.

## Sync

| Broj | Funkcija |
|---|---|
| 1 | Internal |
| 2 | MIDI Clock (Start, Stop, Continue i takt s vanjskog uređaja) |
| 3 | SMPTE (vidi dolje) |
| 4 | Click (vidi dolje) |

**SMPTE:**
- Biraš 24, 25 ili 30 fps, zatim upisuješ početno vrijeme kao 8 znamenki `hhmmssff` (npr. `01000000` za 01:00:00:00) i potvrđuješ s **Enter**.
- LCD tada prikazuje vremenski kod koji dolazi na ulaz zvučne kartice. **Enter** zatvara prikaz.
- Sekvencer kreće kad vremenski kod prijeđe početno vrijeme i prati ga.
- Kad vremenski kod stane ili se vrati unatrag, sekvencer staje i čeka ponovni prolaz kroz početno vrijeme.

**Click:**
- Biraš koliko traje jedan click: 1/4, 1/8 ili 1/16.
- Pritisni **Run/Stop**: prvi click na ulazu pokreće sekvencer, a tempo i faza prate clickove.
- Osjetljivost određuje prag iz Sample 4.
- Kad clickovi prestanu, sekvencer staje.

## Sample

Uzorkuje se kroz 12-bitni pretvarač na 26,04 kHz, kao na originalu. Zvuk ide u pad naveden na
LCD-u („Sample -> A1”). Postoje dva izvora:

- **Audio Input**: ulaz zvučne kartice (1 ili 2 kanala zbrojena u mono). Ulaz odabireš u
  **File → Audio / MIDI Settings…**. Na Windowsu mora biti dopušten pristup mikrofonu:
  *Postavke → Privatnost → Mikrofon → Dopusti aplikacijama za stolna računala*.
- **Computer Audio**: sve što računalo trenutno svira (YouTube, DAW, Spotify…), preko Windows
  WASAPI loopbacka sa zadanog izlaznog uređaja. Snima se i zvuk samog RK-1200 ako svira u tom
  trenutku, pa tako možeš uzorkovati i vlastite patterne.

Izvor mijenjaš u **File → Sampling Source**, ili na LCD-u u Sample 1 (VU) tipkama ◀ ▶. LCD tada
prikazuje „VU In” ili „VU PC”.

| Broj | Funkcija |
|---|---|
| 1 | VU Mode: razina ulaza na LCD-u (traka od −48 do 0 dB) |
| 2 | Assign Voice: udari pad u koji ide sljedeći uzorak |
| 3 | Level: isti mjerač; razinu namještaš potenciometrom **Gain** (±12 dB) |
| 4 | Threshold Set: ◀ ▶ pomiču prag (oznaka `|` na traci) |
| 5 | Sample Length: najveća duljina u desetinkama sekunde (1–25) |
| 6 | Re-Sample: trajno „upisuje” trenutno ugađanje pada u zvuk |
| 7 | Arm Sampling: čeka da signal prijeđe prag, zatim snima; LCD pokazuje napredak; **Enter** prekida |
| 8 | Load File: učitava WAV, AIFF, FLAC ili Ogg datoteku kroz isti pretvarač |
| 9 | Force Sampling: snima odmah, bez čekanja na prag |

Kad snimanje završi, zvuk je odmah na padu. Ulazni filter (Special 23 → 7) određuje snima li
se čisto ili s aliasingom.

**Učitavanje zvuka** (desni klik na pad → *Load sound…*, *File → Load Sound…* ili Sample 8)
otvara preglednik:
- klik na datoteku prikaže valni oblik i odmah ga pusti (**Autoplay**), točno onako kako će
  zvučati na padu (12-bit, 26,04 kHz);
- **razmaknica** ga pušta ponovno;
- **Load into A1**, dvoklik ili **Enter** stavljaju ga na pad;
- preglednik pamti zadnju mapu;
- **FAVORITES** otvara popis omiljenih mapa, a klik na mapu odmah te vodi u nju. Mapa se dodaje
  **desnim klikom** u popisu: na mapi to dodaje tu mapu, a na praznom mjestu trenutnu mapu.
  Uklanja se istim desnim klikom ili preko FAVORITES → *Remove from favorites*. Favoriti se pamte
  i nakon zatvaranja programa.
- datoteke se učitavaju **cijele, bez ograničenja duljine**. Sample Length (Sample 5) vrijedi
  samo za uzorkovanje s ulaza. Dugačke datoteke preslušavaju se samo prvih 30 s, a pri učitavanju
  se pretvara cijela datoteka;
- **− / +** mijenjaju **brzinu uzorkovanja** po polutonovima (od −12 do +12), kao kad ploču
  pustiš brže ili sporije. Na primjer, +5 je ×1,33, otprilike 33 → 45 okretaja. Ubrzani zvuk je
  kraći i zauzima manje memorije;
- **Tune pad back** (uključeno): nakon učitavanja pad se uštima za isti broj polutonova natrag
  (npr. +5 → Tune −5), pa svira originalnom brzinom, ali s onim poznatim prljavim SP zvukom.
  Tako se i preslušava. Raspon ugađanja padova je −8 do +7, pa je za povratak najviše +8
  polutonova ubrzanja.

Tijekom **snimanja** LCD u gornjem retku pokazuje „Rec” i položaj (takt.doba), a u donjem liniju
napretka kroz segment. Linija je duga 4 znaka po taktu (segment od 4 takta zauzima cijeli redak),
a početak svakog takta označen je okomitom crticom.

WAV datoteku možeš i povući mišem na pad. Desni klik na pad nudi učitavanje, izvoz i brisanje.
