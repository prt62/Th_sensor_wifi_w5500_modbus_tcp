# TH Sensor - Modbus TCP firmware (ESP32 + W5500 + AM2301B)

Purane TCP-packet protocol ki jagah **Modbus TCP server**. Hardware wahi: ESP32, W5500 (LAN), AM2301B, TPL5010 watchdog, 2 LEDs.

## Arduino IDE me kaise chalayein
1. Folder `TH_Sensor_ModbusTCP/` ko Arduino sketchbook me rakho (folder ka naam aur `.ino` ka naam same hai).
2. Board: ESP32 (classic - `BluetoothSerial` S3/C3 par nahi hota). Libraries: `Ethernet` (Arduino, v2.x). Baaki sab ESP32 core ke saath aata hai.
3. Brand / model naam badalna ho to sirf `config.h` (`DEVICE_BRAND`, `DEVICE_MODEL`).

## Modbus TCP
| Item | Value |
|---|---|
| Port | 502 (changeable) |
| Slave ID | 1 (1-247, changeable) |
| Function codes | 03 aur 04 (dono same table padhte hain). Baaki sab -> exception 01 |
| 30001 (addr 0) | Temperature, int16 signed, degC x 100 (2534 = 25.34 C) |
| 30002 (addr 1) | Humidity, uint16, %RH x 10 (553 = 55.3 %RH) |
| Sensor fault | 30001 = 32767 (0x7FFF), 30002 = 65535 (0xFFFF). 15 s se purani reading bhi fault maani jaati hai |
| Clients | max 4, idle 60 s par disconnect, optional "allowed client IP" |

Datasheet me ye line add kar do: *"Sensor fault is reported as 32767 / 65535 in registers 30001 / 30002."*

## Camera jaisa access (IP browser me daalo, settings khul jaye)
* Device par jo IP set hai (static ya DHCP se mila), wahi IP browser me daalo: `http://<device-ip>` -> login -> settings page.
* **Pehli baar:** device ke label par **setup code** hota hai (har device ka alag, `docs/PROVISIONING.md`). Koi universal default password nahi hai. Login: user `admin`, password = setup code; page sirf **naya password set karne** deta hai (set hone tak koi aur setting save nahi hoti). Web page sirf device ke apne subnet se khulta hai (neeche Security).
* LAN cable lagao. Default me DHCP try hota hai; DHCP server na mile (PC se seedha cable) to device **saved IP 192.168.1.100** par aa jaata hai. PC ka IP `192.168.1.x` (jaise 192.168.1.10, mask 255.255.255.0) rakho aur `http://192.168.1.100` kholo.
* Wi-Fi ka SSID set nahi hai aur LAN cable lagi hai to device seedha LAN use karta hai (pehle Wi-Fi ka 60 sec intezaar hota tha).
* Serial monitor / BT log me IP milte hi line aati hai: `[SYS] Config page: http://x.x.x.x`. `GET#` bhi IP dikhata hai.
* **IP khud badalna:** web page ke "IP Address" section me IP Mode = Static + Device IP/Subnet/Gateway/DNS, Save. Device restart hoke naye IP par aata hai aur save wala page browser ko 20 sec baad khud naye IP par le jaata hai. BT se: `IP,192.168.1.50#` (sirf IP badalta hai, subnet/gateway wahi) ya `NET,ip,subnet,gw,dns#` + `STATIC#`.
* **Modbus listener device ke IP par:** listener tabhi start hota hai jab interface ke paas sach me wahi IP ho (static mode me configured static IP; DHCP me mila hua IP). Log me dikhta hai: `Modbus TCP listening on 192.168.1.50:502`. Wi-Fi par kisi aur local IP (jaise rescue AP 192.168.4.1) se aaya Modbus connection reject hota hai. Clients ko isi `IP:port` par connect karna hai (web page ke Modbus section me bhi dikhta hai).
* **Wi-Fi aur LAN ka same IP:** ek hi IP setting dono interfaces par lagti hai. Ek time par ek hi interface active rehta hai, isliye IP conflict nahi hota aur failover ke baad bhi device ka address wahi rehta hai. (Failover ke turant baad kuch network switches/PC purani MAC yaad rakhte hain, to Modbus client ko jud-ne me kuch second se kuch minute lag sakte hain.)
* Limit: ek time par ek hi interface active rehta hai (preferred, failover ke saath). Wi-Fi primary hai aur LAN cable bhi lagi hai to page Wi-Fi ke IP par khulta hai, LAN ke IP par nahi.

## Default interface + Failover
* **Preferred interface** (web page / `WIFI#` / `LAN#`): jis par device normal chalega.
* **Automatic Failover** (web page ya `FAILOVER,1#` / `FAILOVER,0#`): ON ho to preferred interface girne par doosre par switch, aur preferred wapas aane par revert. OFF ho to device hamesha preferred interface par rehta hai.
* LAN primary: cable nikli (link down, ~0.5 s me pakad) -> Wi-Fi scan + connect -> connect hote hi Modbus wahi IP par. LAN cable wapas lagi aur 3 sec stable rahi -> wapas LAN, Wi-Fi radio band.
* Wi-Fi primary: Wi-Fi 10 sec down + LAN link stable -> LAN. Wi-Fi wapas connect hote hi wapas Wi-Fi.
* Wi-Fi/LAN me se ek hi interface up rehta hai (same IP dono par hone ki wajah se). Isliye failover time = doosre interface ke connect hone ka time (Wi-Fi ~2-5 sec, LAN static me ~1 sec).
* Link-based detection hai: cable/Wi-Fi association girne par switch hota hai. LAN link up ho par aage switch/router dead ho to ye alag se detect nahi hota.

## Config web page
Device ka current IP browser me daalo: `http://<device-ip>` (Wi-Fi ya LAN dono par chalta hai).
Login: user `admin`, password = aapka device password (naya device: label wala setup code, jisse pehle naya password set karna hota hai).
Page se badalne wali cheezein: Slave ID, Modbus port, allowed client IP, preferred interface, DHCP/static (device IP, subnet, gateway, DNS), Wi-Fi SSID/password, naya password, web page on/off.
"Save & Restart" par device restart hota hai. `GET /status.json` live status deta hai (auth ke saath).
IP pata na ho: Bluetooth se `AUTH,...#` phir `GET#` (IP dikhata hai) ya `CONFIG#` (rescue AP).

## Bluetooth commands (purane jaise, `#` se khatam)
`AUTH,pass#` `GET#` `WIFI#` `LAN#` `DHCP#` `STATIC#` `NET,ip,subnet,gw,dns#` `WIFI,ssid,pass#` `LOG#` `PASS,new#` `REST#` `FACTORY#` `CONFIG#`

**Naya (round 2):** (1) Setup mode me `AUTH,<setup code>#` ke baad sirf `PASS,new#`/`HELP#`/`GET#` chalte hain. (2) Galat `AUTH` par pehle wala session bhi invalid. (3) Jab settings flash me save nahi hoti to reply `[WARN] NOT SAVED ...` aata hai (kabhi "saved" nahi). (4) `MBPORT#` sirf tab restart karta hai jab port flash me pakka save ho gaya. (5) `FACTORY#` sirf tab "done" bolta hai jab NVS clear verify ho gaya. (6) `CONFIG#` AP ke asli natije ka intezaar karta hai (max 6 s): AP na chale to error, password tabhi dikhta hai jab AP chal pada, aur wo USB serial log me kabhi nahi jaata. (7) Bluetooth: sirf **paired (bonded)** phone connect ho sakta hai; pairing PIN = setup code. Migration/limits: `docs/SECURITY.md`.
Naye: `FAILOVER,0|1#` `IP,192.168.1.50#` (static IP, Wi-Fi + LAN dono ke liye) `ID,n#` (slave ID) `MBPORT,n#` (restart hota hai) `ALLOW,ip#` / `ALLOW,ANY#` `WEB,0#` / `WEB,1#` `HELP#`
Ab kaam nahi karte (accept hote hain, "ignored" batate hain): `SERVER` `DATA` `TEMP` `HUM`.
`CONFIG#` ab device ko band nahi karta: 10 minute ka rescue AP (`<Brand>_Setup_XXXX`) chalu karta hai, **har baar naya random password** BT par batata hai, page `http://192.168.4.1` par.

## Modules
| File | Kaam |
|---|---|
| `config.h` | pins, ports, timeouts, register constants |
| `Settings` | NVS settings + validation + thread-safe transaction (purane NVS keys compatible) |
| `SharedState` | tasks ke beech data: sensor regs, net status, requests, heartbeats |
| `Sensor` | AM2301B non-blocking state machine, 10 s average |
| `ModbusPdu` | Modbus frame logic (pure, PC par tested) |
| `ModbusServer` | client slots, framing, idle timeout, allow-list |
| `WebConfig` | mini HTTP server (auth, CSRF, lockout) |
| `Transport` | Wi-Fi aur W5500 ko ek jaisa Client/Listener banata hai |
| `NetManager` | Wi-Fi/LAN bring-up, failover, rescue AP, servers |
| `NetPolicy.h` | failover decision (pure, tested) |
| `BtCli` | Bluetooth command line |
| `Led`, `Watchdog`, `Log`, `Validate` | LED, TPL5010 feed, thread-safe log, input validators |

## Race conditions - kaise roke
* **Tasks**: `loop` (sensor, LED, WDT), `netTask` (sab network), `btTask` (Bluetooth).
* **Network objects ka sirf ek owner**: WiFi, W5500 SPI, har TCP client, har listener sirf `netTask` chhoota hai. Purane code me LED aur BT bhi `Ethernet.linkStatus()` bulate the (SPI par do cores) - ab LED/BT sirf `NetStatus` snapshot padhte hain.
* **BT/Web -> net task**: settings badalte hain (mutex transaction) aur `REQ_*` atomic flag bhejte hain; net task khud apply karta hai.
* **Settings**: `settingsUpdate()` read-modify-write ek hi mutex transaction me. Validation fail -> kuch commit nahi. Mutex ke andar logging/network kabhi nahi.
* **Sensor -> Modbus**: (temp, hum, valid) ek spinlock ke andar ek saath likhe/padhe jaate hain, isliye half-updated pair nahi milta.
* **Log + Bluetooth serial**: ek leaf mutex; `SerialBT` ko sirf `Log.cpp` chhoota hai.
* **Lock order**: `settingsMutex` aur `logMutex` kabhi ek doosre ke andar nahi lete. Koi recursive mutex nahi.
* **Watchdog**: sirf `loop` feed karta hai, aur sirf tab jab `netTask` aur `btTask` ke heartbeat 60 s ke andar hon.

## Security
* Config page: Basic auth, constant-time compare, 5 galat login par lockout (30 s se 5 min tak badhta), CSRF token (ek baar valid), security headers (CSP, X-Frame-Options DENY, no-store), request size/timeout limits, ek time par ek hi connection.
* Password page/log/status me kabhi nahi dikhta (purane `GET#` me Wi-Fi password dikhta tha - ab `****`). Wi-Fi password field blank = purana rakho.
* Password rule: 6-31 printable, no space, no `#`, aur common/default (`123456`, `password`, ...) ya setup code khud nahi. Setup mode me page warning dikhata hai aur password set kiye bina save nahi hota.
* **Koi universal default password nahi**: har device ka alag setup code (factory NVS image). Code NVS ke alag namespace `provision` me hai, factory reset use nahi mitata. Firmware use kabhi print/log/reply nahi karta. Unprovisioned device (na code na password) **remote admin band** rakhta hai (fail closed).
* Rescue AP ka password har baar random, max 1 client, 10 min baad band.
* Modbus: read-only, allowed-client-IP filter, max 4 clients, idle timeout, protocol violation par connection band.
* IP validation (DHCP ON ho tab bhi, kyunki DHCP fail par yahi fallback lagta hai): valid /8-/30 mask, IP/gateway network ya broadcast address nahi, gateway != device IP aur same subnet, link-local/loopback/multicast nahi, DNS usable unicast. Kharab saved config boot par default fallback/DHCP par gir jaata hai; apply karne se pehle NetManager dobara check karta hai.

### Limits jo aapko pata hone chahiye
* Web page **HTTP** hai: Basic Auth sirf base64 hai, **encrypted nahi** - sniff karne wale ko password mil jaata hai. CSRF/lockout isko secure nahi banate. Isliye firmware ab page ko **sirf device ke apne subnet** (aur rescue-AP subnet) se serve karta hai; routed/doosre VLAN ke clients ko jawab hi nahi milta (auth se pehle). Phir bhi: trusted management VLAN rakho, ya `WEB,0#`. HTTPS ka analysis `docs/SECURITY.md` me.
* Modbus TCP me protocol-level authentication hoti hi nahi. Isliye allowed-IP filter use karo, aur switch/firewall par bhi 502 band rakho.
* W5500 me sirf 8 sockets hain; koi idle connections se sockets bhar sakta hai. LAN par iska ilaaj network-level filtering hai.
* Passwords NVS me plain text hain. Zyada security chahiye to ESP32 flash encryption + NVS encryption enable karo.
* Bluetooth: library SPP server ko `ESP_SPP_SEC_NONE` se chalati hai. Firmware ab fixed pairing PIN (setup code) + bonded-peer check lagata hai, lekin **link encryption force nahi hoti** aur ye behaviour **hardware par verify nahi hua** (`docs/SECURITY.md`). Pehle se use hone wale phones ko ek baar phone ko pehle pair karna padega (migration).
* **Hardware par test nahi hua**: PC par logic tests chale hain (neeche), asli ESP32/W5500 par bring-up aapko karna hoga.

## PC par tests (`host_test/`)
`cd host_test && make check` sab suites chalata hai (ESP32 ki zaroorat nahi). Ye **stub/model** par chalte hain - asli ESP32/W5500 par nahi:

| Target | Kya check karta hai |
|---|---|
| `make` | pure logic: Modbus frames, validators, failover policy |
| `make nettest` | Modbus server + web login/CSRF/save/lockout (fake clients) |
| `make fixtest` | round-1 regression: unit 0xFF, slow-drip, eviction, TX-full drop, NVS failure reporting |
| `make bttest` | BT framing: fragment, char-by-char, multi-command, timeout, overflow, lockout |
| `make provtest` | credentials (setup/locked/normal), NVS write/clear/verify failure, factory reset, IP validation, mutex failure |
| `make btsectest` | BT bonding/PIN, setup-mode gate, session invalidation, persistence-aware replies, MBPORT/FACTORY, rescue replies |
| `make webtest` | management-network restriction, web setup mode, DHCP-mode fallback validation, Modbus after config restart |
| `make netmgrtest` | **real** `NetManager.cpp`/`Transport.cpp` on a W5500 socket model: init order, 25 failover cycles, silent connections, DHCP fallback, link restore, rescue AP failure/cleanup |
| `make conctest` | concurrent settings updates under ThreadSanitizer |

W5500 model (`stubs_w5500/Ethernet.h`) = Ethernet 2.0.2 source ka meri reading; chip/library nahi. Compile: round 2 me firmware `arduino-cli` + arduino-esp32 **2.0.17** + Ethernet 2.0.2 + Xtensa GCC 8.4.0 (`huge_app` partition, `-std=gnu++17 -Wall`) se compile+link hua (0 warnings, ~1.58 MB flash, ~64 KB static RAM). Project ka asli **PlatformIO env (`pio run`) abhi tak run nahi hua** (registry sandbox se reachable nahi thi) aur **hardware par kuch test nahi hua**.
