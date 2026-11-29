# Teljes útmutató: az elero-cc1101-stick megépítése, telepítése és használata

Ez az útmutató annak szól, aki még soha nem épített elektronikát és nem
töltött programot mikrokontrollerre. Haladj sorban, elejétől a végéig. Minden
lépésnél leírjuk, mit kell látnod, így rögtön kiderül, ha valami nem stimmel.

English version: [GUIDE.md](GUIDE.md)

**Tartalom**

1. [Mi ez?](#1-mi-ez)
2. [Bevásárlólista](#2-bevásárlólista)
3. [Bekötés](#3-bekötés)
4. [A firmware feltöltése az ESP32-re](#4-a-firmware-feltöltése-az-esp32-re)
5. [Első próba](#5-első-próba)
6. [A redőnyök betanítása](#6-a-redőnyök-betanítása) (4 módszer)
7. [Home Assistant és más rendszerek](#7-home-assistant-és-más-rendszerek)
8. [Az összes funkció részletesen](#8-az-összes-funkció-részletesen)
9. [Hibaelhárítás](#9-hibaelhárítás)
10. [Frissítés, mentés, visszaállítás](#10-frissítés-mentés-visszaállítás)

---

## 1. Mi ez?

Az Elero árult egy USB sticket, a **Centero Transmitter Sticket** (Elero
cikkszám: 221250001), amivel számítógépről lehetett vezérelni az Elero és Weinor
rádiós redőnyöket, rolókat és napellenzőket. Ezt már nem gyártják.

Ez a projekt két olcsó alkatrészből építi újra ezt a sticket:

- egy **ESP32** panel: kis számítógép USB csatlakozóval, kb. 8–15 EUR,
- egy **CC1101** rádiómodul a 868 MHz-es sávra, kb. 3–10 EUR.

A kész eszköz USB-re dugva **pontosan úgy viselkedik, mint a régi stick**.
A Home Assistant (az Elero integrációval), az openHAB, a FHEM, az ioBroker vagy
a Homebridge ugyanúgy beszél vele, és nem veszi észre a különbséget.

Kétirányú: parancsot küld (fel, le, stop, köztes és billentett/szellőztető
állás), és megkapja minden redőny válaszát (fent, lent, mozog, akadály,
túlmelegedett ...).

```
 Home Assistant ──USB── ESP32 ──vezetékek── CC1101 ))) 868 MHz ((( Elero motorok
   (változatlan)        (ez a firmware)
```

> **Állapot:** a szoftver unit tesztekkel ellenőrzött, a rádiós titkosítása
> bájtra egyezik két másik, valódi motorokkal használt projektével. A valódi
> motoros tesztek eredményeit még gyűjtjük. A betanítás (`$PAIR`) kísérleti.

---

## 2. Bevásárlólista

| # | Alkatrész | Mire figyelj | Kb. ár |
|---|---|---|---|
| 1 | **ESP32-S3 DevKitC-1** (ajánlott) | Bármilyen „ESP32-S3 DevKitC-1” vagy klón **két USB-C csatlakozóval** (`USB` és `COM`/`UART` felirattal). Az N8, N8R2, N16R8 változat is jó | 8–15 EUR |
| 1b | vagy egy klasszikus **ESP32 DevKit V1** (ESP32-WROOM-32) | Ez is működik, de a port megnyitásakor újraindulhat (lásd [9](#9-hibaelhárítás)) | 5–8 EUR |
| 2 | **CC1101 modul, 868 MHz** | A hirdetésben szerepeljen a **868 MHz** (vagy 868/915). Jó választás: Ebyte **E07-900M10S** (hordozópanelen), vagy egy „CC1101 868MHz” modul antennával | 3–10 EUR |
| 3 | **Antenna 868 MHz-re** | Általában jár hozzá: rugó, drót vagy SMA antenna. Egy **8,2 cm** hosszú drót is megfelel | – |
| 4 | **7 db jumper kábel**, anya-anya | „Dupont” kábel, 10–20 cm. Ha a modulon nincs tüske, forrasztani kell | 2 EUR |
| 5 | **USB kábel** | **Adatátvitelre** is alkalmas legyen, ne csak töltőkábel (az S3-hoz USB-C) | – |
| 6 | Opcionális: kis műanyag doboz | Ne fém legyen: a fém leárnyékolja a rádiót | – |

### 868 MHz vagy 433 MHz: fontos!

A CC1101 chip mindkét sávon működik, de **a chip körüli apró alkatrészek egy
sávra vannak hangolva**. Sok olcsó modult (például a kék „RF1100SE”/„HZ1101”
paneleket) 433 MHz-esként árulnak. Ezek 868 MHz-en is működnek, de csak 1–2
méter a hatótávjuk. Az Elero 868 MHz-et használ.

Hogyan derül ki:

- A hirdetésen vagy a panelen 868 vagy 915 szerepel: jó. 433 vagy 315: rövid
  hatótáv.
- Beállítás után a `$SNIFF ON` megmutatja a jelerősséget (`rssi=`). Ha a
  redőny 2–5 m-re van, kb. −50 és −75 között rendben van. −90 körül, vagy ha
  csak a motor mellett hall valamit, akkor 433 MHz-es a modul vagy hiányzik
  az antenna.

### Készre szerelt panelek

A beépített CC1101-es panelek (például a LilyGo T-Embed CC1101) más lábakat
használnak. Ezeket egyelőre nem támogatjuk gyárilag: a `platformio.ini`-ben
át kell írni a lábkiosztást, és magadnak kell lefordítani a firmware-t.

---

## 3. Bekötés

> **Bekötés közben húzd ki az USB kábelt.** A CC1101 **csak 3,3 V-ot**
> bír. Ha 5 V-ra kötöd, tönkremegy.

A CC1101-nek 7 lábát használjuk (a GDO2 bekötetlen marad). A lábak neve rá van
nyomtatva a modulra. A gyártók ugyanarra a lábra más-más nevet írnak, ezért ezt
a táblázatot használd:

| Jel | Más felirat | ESP32-S3 DevKitC-1 | Klasszikus ESP32 DevKit |
|---|---|---|---|
| VCC | 3V3, 3.3V | **3V3** | **3V3** |
| GND | G | **GND** | **GND** |
| SCK | SCLK, CLK | **GPIO 12** | **GPIO 18** |
| MOSI | SI, SDI | **GPIO 11** | **GPIO 23** |
| MISO | SO, SDO, GDO1 | **GPIO 13** | **GPIO 19** |
| CSN | CS, SS | **GPIO 10** | **GPIO 5** |
| GDO0 | GD0 | **GPIO 9** | **GPIO 26** |
| GDO2 | GD2 | nincs bekötve | nincs bekötve |

A panelen a `GPIO 12` általában `12` vagy `IO12` felirattal szerepel.

### Két gyakori modul-kiosztás

**2×5-ös tüskesor** (a kék RFinChina „TI-CC1101” modul), felülről nézve:

```
      +-----+-----+
 VCC  |  1  |  2  |  VCC
 SI   |  3  |  4  |  SCK         SI   = MOSI
 SO   |  5  |  6  |  GDO2        SO   = MISO
 CSN  |  7  |  8  |  GDO0
 GND  |  9  | 10  |  GND
      +-----+-----+
```

Egy VCC-t és egy GND-t kell bekötni, a második pár ugyanaz a jel.

**1×8-as sor** (sok zöld modul és az Ebyte E07 hordozópanelek):

```
 GND  VCC  GDO0  CSN  SCK  MOSI  MISO  GDO2
  |    |    |     |    |    |     |     (nincs bekötve)
```

A sorrend gyártónként eltér: **mindig a felirat alapján köss**.

### A bekötés rajza (ESP32-S3)

```
   CC1101 modul                          ESP32-S3 DevKitC-1
  +-------------+                       +------------------+
  | VCC  ●──────┼───────── piros ───────┤● 3V3             |
  | GND  ●──────┼───────── fekete ──────┤● GND             |
  | SCK  ●──────┼───────── sárga ───────┤● 12              |
  | MOSI ●──────┼───────── zöld ────────┤● 11              |
  | MISO ●──────┼───────── kék ─────────┤● 13              |
  | CSN  ●──────┼───────── fehér ───────┤● 10              |
  | GDO0 ●──────┼───────── narancs ─────┤● 9               |
  | GDO2 ●      |                       |                  |
  |   ANT ●~~~~ antenna                 |  [USB]   [COM]   |
  +-------------+                       +------------------+
                                           ^ a Home Assistanthoz ezt használd
```

Tippek:

- A vezetékek legyenek rövidek (10–15 cm), az antennát tartsd távol az
  ESP32-től és a fémtárgyaktól.
- Csavard fel / forraszd rá az antennát. Antenna nélkül nagyon kicsi a
  hatótáv.
- Más lábakat használnál? Írd át a `-DPIN_SCK=...` stb. értékeket a
  `platformio.ini`-ben, és fordítsd le magad a firmware-t
  ([4B](#4b-saját-fordítás-platformio-val)).

---

## 4. A firmware feltöltése az ESP32-re

Ezt egyszer kell megcsinálni (és frissítéskor újra). Válaszd az **A**
(semmilyen programozó eszköz nem kell, csak böngésző) vagy a **B** (saját
fordítás) utat.

### 4A. Kész fájl feltöltése böngészőből

1. Nyisd meg a projekt GitHub oldalát, **Actions** fül, kattints a `main`
   ágon futott legfrissebb zöld **CI** futásra. Lent, az **Artifacts**
   résznél töltsd le a `firmware-esp32s3` (klasszikus panelhez a
   `firmware-esp32`) csomagot. Ehhez be kell jelentkezned a GitHubra.
   Csomagold ki. A szükséges fájl: `elero-cc1101-stick-esp32s3-FULL.bin`.
2. Nyisd meg Chrome-ban vagy Edge-ben: **https://espressif.github.io/esptool-js/**
   (Firefox és Safari ezt nem tudja).
3. Csatlakoztasd az ESP32-t USB kábellel. Az ESP32-S3-nál feltöltéshez
   bármelyik csatlakozó jó.
4. Kattints a **Connect** gombra, válaszd ki a portot (pl. „USB JTAG/serial
   debug unit” vagy „CP2102”/„CH340”), majd **Connect**.
   Ha nem kapcsolódik: tartsd nyomva a **BOOT** gombot, nyomd meg és engedd el
   az **RST** (vagy **EN**) gombot, engedd el a **BOOT**-ot, és próbáld újra.
5. Kattints az **Erase Flash** gombra, és várd meg, amíg végez.
6. A táblázatban a **Flash Address** legyen `0x0`, és válaszd ki a
   `-FULL.bin` fájlt. Kattints a **Program** gombra. Kb. 30 másodperc.
7. Nyomd meg az **RST** gombot (vagy húzd ki és dugd vissza). A firmware fut.

### 4B. Saját fordítás PlatformIO-val

1. Telepítsd a [Visual Studio Code](https://code.visualstudio.com/)-ot, benne a
   **PlatformIO IDE** bővítményt. Vagy parancssorból: `pip install platformio`.
2. Töltsd le ezt a repót (zöld **Code** gomb, **Download ZIP**, kicsomagolás),
   vagy `git clone`.
3. Abban a mappában egy terminálban:

   ```
   pio run -e esp32s3 -t upload      # ESP32-S3
   pio run -e esp32   -t upload      # klasszikus ESP32
   ```

   Az első futás letölti az eszközöket, ez pár percig tart.
4. Opcionális, hardver nélkül: `pio test -e native` lefuttatja a unit
   teszteket.

### Melyik port melyik (Linux, Windows, macOS)

| Rendszer | ESP32-S3 (`USB` csatlakozó) | Klasszikus ESP32 |
|---|---|---|
| Linux / Home Assistant OS | `/dev/ttyACM0`, legjobb: `/dev/serial/by-id/usb-Espressif_...` | `/dev/ttyUSB0` |
| Windows | `COM3`, `COM4` ... (Eszközkezelő, „Portok”) | ugyanígy |
| macOS | `/dev/cu.usbmodem...` | `/dev/cu.usbserial...` |

---

## 5. Első próba

A stickkel `$` jellel kezdődő rövid szöveges parancsokkal beszélgetsz. Ehhez
használd valamelyiket:

- **Böngészőben:** https://googlechromelabs.github.io/serial-terminal/
  (Chrome/Edge). **Baud rate: 38400**, sorvége: **LF** (`\n`). Connect.
- **A repóban lévő Python eszközzel** (mindent élőben mutat):

  ```
  pip install pyserial
  python3 tools/stick_cli.py /dev/ttyACM0 console
  ```

Előtte zárd el a portot a Home Assistant elől (vagy tesztelj egy PC-n): a
portot egyszerre csak egy program használhatja.

Írd be:

```
$RADIO
```

Ezt kell látnod: `# CC1101 OK partnum=00 version=14 ...` (a `version=04` is jó).

- `NOT FOUND`, `version=00` vagy `version=FF`: az ESP32 nem tud beszélni a
  modullal. Ellenőrizd a bekötést ([9](#9-hibaelhárítás)).

Utána:

```
$INFO
```

Ezt kell látnod: `# elero-cc1101-stick 0.2.0 addr=000000 cnt=1 freq=21717A ...`.

A stick magától nem ír ki semmit (így a Home Assistant sosem kap váratlan
szöveget), ezért teljesen normális, ha csatlakozás után üres az ablak.

---

## 6. A redőnyök betanítása

A redőnyök csak azoknak az adóknak engedelmeskednek, amelyeket megtanultak.
Négy módszer van, válaszd az elsőt, ami rád illik.

| Helyzet | Módszer |
|---|---|
| Megvan még a **régi Elero stick**, és működik | [6A: a régi stick klónozása](#6a-a-régi-stick-klónozása-ajánlott) |
| Csak **kézi távirányítód** van (TempoTel, VarioTel, MonoTel ...) | [6B: kézi távirányító klónozása](#6b-kézi-távirányító-klónozása) |
| Nincs működő adó, vagy plusz adóként akarod használni a sticket | [6C: betanítás új adóként](#6c-betanítás-új-adóként-kísérleti) |
| Már ismered a címeket (pl. esphome-elero-ból) | [6D: kézi megadás](#6d-csatornák-kézi-megadása) |

### 6A. A régi stick klónozása (ajánlott)

Az új stick átveszi a régi stick **azonosítóját**. A redőnyök azt hiszik, hogy a
régi sticket hallják, így semmit nem kell újratanítani. A Home Assistant
megtartja a csatornaszámokat.

1. A régi stick maradjon a helyén bedugva, az újat dugd egy PC-be (vagy egy
   másik USB portba) 1–5 m-re. Nyisd meg a konzolt.
2. `$SNIFF ON`, majd mozgass meg egy redőnyt a régi stickkel (a Home
   Assistantból). Ilyen sorokat kell látnod:

   ```
   # RX cnt=41 typ=6A ... src=908BEF ... dst=E039C9 ... rssi=-58 crc=1
   # RX cnt=12 typ=CA ... src=E039C9 ... rssi=-71 crc=1
   ```

   A `typ=6A` a régi stick parancsa, a `typ=CA` a redőny válasza. Ha semmit
   nem látsz, nézd meg a [9](#9-hibaelhárítás). pontot (frekvencia, antenna).
   `$SNIFF OFF`.
3. `$LEARN ANY`, majd használd a régi stick **minden csatornáját** egyszer
   (mozgass meg minden redőnyt a Home Assistantból). Minden új csatornánál:

   ```
   # LEARNED channel 2
   CH 2 E039C9 rf=2 src=908BEF pi1=6A pi2=00 hop=0A p1=00 p2=04 status=00
   ```

4. `$LEARN OFF`, majd `$LIST`: megmutatja az összes csatornát.
5. Húzd ki a régi sticket, dugd az újat a Home Assistant gépbe, és állítsd át
   az integrációt az új portra ([7](#7-home-assistant-és-más-rendszerek)).

A régi sticket tedd el: ha valaha elölről kell kezdeni, megismételheted.

### 6B. Kézi távirányító klónozása

Mint a 6A, csak a kézi távirányító gombjait nyomod. A stick ezután a
távirányító csomagjait küldi, a redőny úgy reagál, mintha a távirányítót
nyomnád.

1. `$SNIFF ON`, nyomd meg a FEL gombot a távirányítón: `typ=44` sorokat kell
   látnod (a kézi távirányítók „gomb” csomagot küldenek). Jegyezd fel az
   `src=` értéket: ez a távirányító címe. `$SNIFF OFF`.
2. `$LEARN 1A010D` (a távirányító címe) vagy `$LEARN ANY`.
3. Válaszd ki a távirányítón egymás után a csatornákat, és mindegyiken nyomd
   meg egyszer a FEL vagy LE gombot. Mindegyiknél: `# LEARNED channel n`.
4. `$LEARN OFF`, `$LIST`.

Megjegyzés: a távirányító csomagjai egy csatornaszámnak szólnak, nem egy
redőnycímnek. Hogy a redőny küld-e erre állapot-visszajelzést, az a motortól
függ. Ha kell a visszajelzés, használd a 6A vagy 6C módszert.

### 6C. Betanítás új adóként (kísérleti)

Ezzel a motor a stick **saját címét** tanulja meg, pont úgy, mint egy új kézi
távirányítóét. Nem kell hozzá a régi stick. A csomagformátum a
[manuschillerdev/esphome-elero](https://github.com/manuschillerdev/esphome-elero)
projektből származik, valódi távirányítók felvételei alapján, de sok motoron még
nincs kipróbálva.

A motor csak a **bekapcsolása** utáni néhány percben fogad el új adót.

> **Figyelem:** a tápellátás ki-be kapcsolása az **adott áramkör összes
> motorját** tanuló módba teszi. Egyszerre egy motort taníts; ha lehet, csak
> annak a motornak a tápját kapcsold. A betanítás az `n` (1–15) rádiós
> csatornán történik: azt a számot add meg, amelyik csatornán a redőnyt a
> Home Assistantban látni szeretnéd.

1. A stick legyen néhány méterre a motortól, a konzol legyen nyitva.
   Ha saját címet szeretnél, előbb állítsd be: `$ADDR 4a5b6c`. Különben a stick
   a chip azonosítójából képez egy címet.
2. Kapcsold **ki a motor tápját 10 másodpercre, majd vissza**.
3. 5 percen belül írd be: `$PAIR 4` (a 4-es csatornához), és Enter.
4. A motor elindul. Az indulástól számított **egy másodpercen belül** küldd el:
   `$PAIR UP`. Tipp: írd be előre a `$PAIR UP`-ot, és csak akkor nyomj
   Entert, amikor a motor megmozdul.
5. A motor újra elindul. Egy másodpercen belül küldd el: `$PAIR DOWN` (ezt is
   írd be előre).
6. A **motor megáll**: megtanulta a sticket. A stick kiírja:
   `# PAIR done: channel 4` és a csatorna beállításait. Ha a motor a betanítás
   alatt válaszolt, a stick ezentúl a motor címét használja, mint az eredeti
   stick (`pi1=6A`), így lesz állapot-visszajelzés is.
7. Próba: `$SEND 4 UP`, `$SEND 4 STOP`.

Ha a motor az 5. lépés után tovább megy, nem tanulta meg: kapcsold ki-be a
tápot és kezdd újra, gyorsabban (a motor minden lépésnél kb. egy másodpercet
vár). A `$PAIR OFF` megszakítja a betanítást.

### 6D. Csatornák kézi megadása

Ha ismered a címeket (például egy esphome-elero YAML-ből vagy a `$SNIFF`
kimenetéből):

```
$ADDR f0d008                  a stick saját küldő címe (a „remote_address”)
$CH 4 a831e5                  4-es stick-csatorna -> a831e5 című redőny
$CH 5 a1b2c3,d4e5f6           5-ös csatorna -> két redőny egyszerre (csoport, max. 4)
$CH 6 a831e5 RF=3 HOP=0B P2=03   extra beállításokkal (lásd a 8. pontot)
$SEND 4 UP                    kipróbálás
```

---

## 7. Home Assistant és más rendszerek

### Home Assistant az Elero integrációval

1. Telepítsd a
   [W00D00/home-assistant-elero](https://github.com/W00D00/home-assistant-elero)
   integrációt [HACS](https://hacs.xyz)-szal: HACS, három pont, **Custom
   repositories**, add hozzá az URL-t **Integration** típussal, telepítsd az
   **Elero Centero**-t, majd indítsd újra a Home Assistantot.
2. Dugd a sticket a Home Assistant gépbe, az ESP32-S3 **`USB`** feliratú
   csatlakozójába.
3. **Beállítások, Eszközök és szolgáltatások, Integráció hozzáadása, Elero**.
4. Válaszd az **USB / serial port** lehetőséget, és válaszd ki a portot.
   A `/dev/serial/by-id/usb-Espressif_...` bejegyzést válaszd: ez újraindítás
   után sem változik. (Home Assistant OS-ben itt találod: **Beállítások,
   Rendszer, Hardver, Összes hardver**.)
5. A sorozatszámot az USB portból tölti ki. Ha üres marad, írj be bármilyen
   egyedi szöveget, például `esp32-elero`.
6. Pipáld be, hogy minden betanított csatornához hozzon létre egy redőnyt,
   vagy add hozzá őket egyenként: **Konfigurálás, Add cover**.

Az eredeti sticket a Home Assistant automatikusan felismeri az USB
azonosítójáról. Az ESP32-nek más az azonosítója, ezért a portot egyszer kézzel
kell kiválasztani.

Átállás a régi stickről: ha a csatornák ugyanazok (6A), a meglévő Elero
bejegyzésnél az **Újrakonfigurálás** menüben elég átírni a portot. Ha a
sorozatszám más, hozz létre új bejegyzést és töröld a régit.

### Más rendszerek

Ami az eredeti stickkel működött, ugyanúgy működik: állítsd át az új soros
portra (38400 baud, 8N1).

- openHAB: `elerotransmitterstick` binding, a bridge `portName` beállítása.
- FHEM: `EleroStick` modul, eszköz elérési út.
- ioBroker: `elero-usb-transmitter` adapter, soros port beállítás.
- Homebridge: `homebridge-elero-stick`, port beállítás.

### Hálózaton át USB helyett (opcionális)

A Home Assistant integráció ser2net-tel hálózaton át is elér egy sticket. Dugd
a sticket bármilyen Linuxos gépbe (például egy Raspberry Pi-be a redőnyök
közelében), futtass rajta ser2net-et, és az integrációban válaszd a **Network
(ser2net)** lehetőséget.

---

## 8. Az összes funkció részletesen

### Mi történik, amikor a Home Assistant mozgat egy redőnyt?

1. A Home Assistant **Easy Send** parancsot küld a sticknek (csatorna,
   parancs).
2. A stick összerak egy Elero rádiócsomagot a saját címével, a redőny címével
   és egy folyamatosan növekvő számlálóval, Elero módra „titkosítja”, és
   **kétszer elküldi, 50 ms különbséggel**.
3. Küldés előtt **belehallgat** a sávba: ha épp más adó beszél, vár 10, 20,
   majd 40 ms-ot, és újrapróbálja. Az utolsó próbát mindenképp elküldi.
4. A redőny válaszol az állapotával (például „lefelé mozog”). A stick ezt
   **Easy Ack** üzenetként továbbítja a Home Assistantnak.
5. Ha 0,5 s után nincs válasz, újra elküldi a parancsot. Ha 1 s után sincs,
   megkérdezi a redőny állapotát. 1,5 s után a legutolsó ismert állapottal
   válaszol a Home Assistantnak (a Home Assistant 2 s-ig vár).
6. Amíg a redőny „mozgok”-at jelez, a stick **2 másodpercenként** megkérdezi,
   hol tart (legfeljebb 2 percig), így amikor megáll, friss lesz a tárolt
   állapot. Ezeket a lekérdezéseket nem küldi a Home Assistantnak, csak
   naprakészen tartják az állapotot. **STOP** után a következő 3 másodpercben
   érkező „mozgok” jelentéseket figyelmen kívül hagyja, mert ezek késve érkező
   visszhangok.

Az **Easy Info** (a Home Assistant kérdése: „hol a redőny?”) ugyanígy működik,
csak „check” paranccsal. Az **Easy Check**-re („milyen csatornák vannak?”) a
stick azonnal válaszol a csatornatáblából.

### Rádió watchdog (őrkutya)

A firmware 5 másodpercenként ellenőrzi, hogy a CC1101 még figyel-e. Ha leállt
(üresjárat) vagy megtelt a vételi puffere, újraindítja. Három egymást követő
sikertelen ellenőrzés után újraindítja és újrakonfigurálja a chipet. A `$RADIO`
megmutatja, hányszor történt ilyen (`recoveries=`, `resets=`), és hányszor volt
foglalt a sáv (`busy=`).

### Konzolparancsok

A konzolba kell beírni őket ([5](#5-első-próba)). Kis- és nagybetű mindegy.
A címek 6 hexadecimális jegyből állnak (`a831e5`), a csatornák 1–15. Minden
beállítás az ESP32 flash memóriájába kerül, áramszünet után is megmarad.

| Parancs | Mit csinál | Példa |
|---|---|---|
| `$HELP` | Rövid parancslista | |
| `$INFO` | Verzió, saját cím, számláló, frekvencia, kapcsolók (sniff, learn, poll, pair) | |
| `$RADIO` | Megvan-e a CC1101? Plusz a watchdog és a foglaltság számlálói | |
| `$LIST` | Mind a 15 csatorna a beállításaival és az utolsó állapottal | |
| `$ADDR <hex6>` | A stick saját rádiós címének beállítása | `$ADDR f0d008` |
| `$CH <n> <cél>[,<cél>...] [opciók]` | Az *n*. csatorna kézi beállítása | `$CH 4 a831e5` |
| `$DEL <n>` | Az *n*. csatorna törlése | `$DEL 4` |
| `$LEARN ANY` | Csatornák tanulása bármelyik hallott stickről/távirányítóról | |
| `$LEARN <hex6>` | Tanulás csak erről az adóról | `$LEARN 908bef` |
| `$LEARN OFF` | Tanulás vége | |
| `$PAIR <n>` | Az *n*. csatorna betanításának indítása tanuló módban lévő motorhoz (6C) | `$PAIR 4` |
| `$PAIR UP` / `$PAIR DOWN` | A betanítás megerősítő lépései | |
| `$PAIR OFF` | Betanítás megszakítása (5 perc után magától is leáll) | |
| `$SEND <n> <parancs>` | UP, DOWN, STOP, TILT, INT vagy CHECK küldése, kiírja a választ | `$SEND 4 DOWN` |
| `$SNIFF ON` / `OFF` | Minden hallott és küldött rádiócsomag kiírása | |
| `$POLL ON` / `OFF` | Állapot-lekérdezés mozgás közben (újraindítás után mindig ON) | |
| `$FREQ <f2> <f1> <f0>` | A CC1101 frekvencia-regiszterei, alapból `21 71 7A` | `$FREQ 21 71 C0` |
| `$FACTORY` | Minden beállítás törlése (csatornák, cím) | |

A `$CH` opciói (általában automatikusan tanulja őket; csak akkor írd át, ha
tudod, miért):

| Opció | Jelentés | Alapérték |
|---|---|---|
| `RF=n` | A rádión küldött csatorna bájt | a csatorna száma |
| `SRC=hex6` | Ez a csatorna más címről küldjön | saját cím |
| `PI1=hh` | Csomagtípus: `6A` címzett parancs, `44` távirányító gomb | `6A` |
| `PI2=hh` | Második típusbájt | `00` |
| `HOP=hh` | Hop bájt | `0A` |
| `P1=hh`, `P2=hh` | Két titkosítatlan adatbájt. Egyes motorokhoz `P2=03` kell | `00`, `04` |

### Parancs- és állapotkódok

| Parancs | Kód | | Állapot | Kód |
|---|---|---|---|---|
| CHECK (hol vagy?) | 00 | | nincs információ | 00 |
| STOP | 10 | | fent (nyitva) | 01 |
| UP (fel) | 20 | | lent (zárva) | 02 |
| TILT / szellőztetés | 24 | | köztes állás | 03 |
| DOWN (le) | 40 | | billentett / szellőztető állás | 04 |
| INT (köztes állás) | 44 | | akadály (blokkolva) | 05 |
| | | | túlmelegedett | 06 |
| | | | időtúllépés | 07 |
| | | | indul felfelé / lefelé | 08 / 09 |
| | | | felfelé / lefelé mozog | 0A / 0B |
| | | | megállítva | 0D |
| | | | fent + billentve | 0E |
| | | | lent + köztes / kikapcsolva | 0F |
| | | | kikapcsolva / bekapcsolva (vevők) | 10 / 11 |

### Soros protokoll (fejlesztőknek)

```
Easy Check   AA 02 4A cs             -> AA 04 4B hi lo cs        betanított csatornák maszkja
Easy Send    AA 05 4C hi lo cmd cs   -> AA 05 4D hi lo st cs     állapot a parancs után
Easy Info    AA 04 4E hi lo cs       -> AA 05 4D hi lo st cs     aktuális állapot
cs = (0x100 - az összes előző bájt összege) & 0xFF
maszk: (n-1). bit = n. csatorna
```

A `tools/stick_cli.py` elküldi ezeket, és időzítéssel együtt kiírja a
válaszokat, a régi és az új sticknél egyaránt:

```
python3 tools/stick_cli.py /dev/ttyACM0 check
python3 tools/stick_cli.py /dev/ttyACM0 send 4 up
python3 tools/stick_cli.py /dev/ttyACM0 info 4
```

---

## 9. Hibaelhárítás

| Probléma | Valószínű ok és megoldás |
|---|---|
| A `$RADIO` szerint `NOT FOUND`, `version=00` | MISO vezeték, vagy a modul nem kap tápot. Ellenőrizd: VCC=3V3, GND, MISO |
| `version=FF` | Az SCK, MOSI vagy CSN vezeték rossz helyen van vagy laza |
| A konzol semmit nem mutat | Rossz port (S3: próbáld a másik USB csatlakozót), rossz baud rate (38400), nincs sorvége (állítsd LF-re) |
| `$SNIFF ON` mellett nincs `# RX` sor | Nincs antenna; 433 MHz-es modul (tesztnek vidd közelebb); frekvencia: próbáld `$FREQ 21 71 C0`, majd `$FREQ 21 62 76` (868,0 MHz) |
| A sorok többségén `crc=0` | Gyenge jel vagy kicsit elhangolt frekvencia (mint fent) |
| A redőny nem reagál, pedig vannak `# TX` sorok | Rossz cím vagy csatorna: hasonlítsd össze a régi stick `$SNIFF` kimenetét a `$LIST`-tel; egyes motoroknak `P2=03` kell |
| A redőny mozog, de a Home Assistant rossz állapotot mutat | Nem hallja a redőny válaszát (hatótáv), nézd a `$SNIFF`-et; a válaszok `typ=CA`/`C9` sorok |
| A Home Assistant nem tudja megnyitni a portot | Rossz port (S3-nál az `USB` csatlakozó, és a by-id útvonal); egy másik program (terminál) még nyitva tartja |
| Klasszikus ESP32: újraindítás után elveszik az első parancs | A port megnyitása újraindítja a panelt (DTR). Használj ESP32-S3-at, vagy tegyél egy 10 µF-os kondenzátort az EN és a GND közé |
| Kicsi a hatótáv | 433 MHz-es modul, hiányzó antenna vagy fém/ESP32 közelében van; használj 868 MHz-es modult |
| A `$RADIO`-ban a `busy=` folyamatosan nő | Más adó (vagy zaj) van a 868 MHz-es sávon; a stick az utolsó próbánál így is küld |
| Betanítás: a motor `$PAIR DOWN` után tovább megy | Nem tanulta meg. Táp ki-be, ismételd gyorsabban; vagy használd a 6A/6B módszert |

Ha segítséget kérsz, küldd el a `$INFO`, `$RADIO`, `$LIST` kimenetét és néhány
`$SNIFF ON` sort.

---

## 10. Frissítés, mentés, visszaállítás

- **Mentés:** másold ki a `$LIST` és a `$INFO` kimenetét egy szövegfájlba. Az
  `$ADDR` és `$CH` sorokat bármikor visszagépelheted.
- **Frissítés:** töltsd fel az új firmware-t a [4](#4-a-firmware-feltöltése-az-esp32-re).
  pont szerint. A **4B** úton (`pio run -t upload`) a beállítások megmaradnak.
  A **4A** úton ne nyomd meg az **Erase Flash** gombot, és csak az
  `elero-cc1101-stick-esp32s3.bin` fájlt töltsd fel a `0x10000` címre, így
  megmaradnak a beállítások; a teljes feltöltés törli őket.
- **Gyári visszaállítás:** a `$FACTORY` minden beállítást töröl.

---

## Köszönet

- Titkosítás: visszafejtette a
  [QuadCorei8085/elero_protocol](https://github.com/QuadCorei8085/elero_protocol) (MIT).
- Rádióbeállítások és csomagfelépítés:
  [andyboeh/esphome-elero](https://github.com/andyboeh/esphome-elero),
  [stanleypa/eleropy](https://github.com/stanleypa/eleropy).
- Watchdog, újrapróbálás, mozgás közbeni lekérdezés, betanító csomagok és
  tesztvektorok: ötletek és adatok a
  [manuschillerdev/esphome-elero](https://github.com/manuschillerdev/esphome-elero)
  projektből (MIT, Copyright (c) 2024 pfriedrich84). Az itteni kód önálló
  megvalósítás.
