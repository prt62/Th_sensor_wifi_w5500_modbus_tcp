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
* **Pehli baar (factory default):** LAN cable lagao. Default me DHCP try hota hai; DHCP server na mile (PC se seedha cable) to device **saved IP 192.168.1.100** par aa jaata hai. PC ka IP `192.168.1.x` (jaise 192.168.1.10, mask 255.255.255.0) rakho aur `http://192.168.1.100` kholo.
* Wi-Fi ka SSID set nahi hai aur LAN cable lagi hai to device seedha LAN use karta hai (pehle Wi-Fi ka 60 sec intezaar hota tha).
* Serial monitor / BT log me IP milte hi line aati hai: `[SYS] Config page: http://x.x.x.x`. `GET#` bhi IP dikhata hai.
* **IP khud badalna:** web page ke "IP Address" section me IP Mode = Static + Device IP/Subnet/Gateway/DNS, Save. Device restart hoke naye IP par aata hai aur save wala page browser ko 20 sec baad khud naye IP par le jaata hai. BT se: `IP,192.168.1.50#` (sirf IP badalta hai, subnet/gateway wahi) ya `NET,ip,subnet,gw,dns#` + `STATIC#`.
* **Wi-Fi aur LAN ka same IP:** ek hi IP setting dono interfaces par lagti hai. Ek time par ek hi interface active rehta hai, isliye IP conflict nahi hota aur failover ke baad bhi device ka address wahi rehta hai. (Failover ke turant baad kuch network switches/PC purani MAC yaad rakhte hain, to Modbus client ko jud-ne me kuch second se kuch minute lag sakte hain.)
* Limit: ek time par ek hi interface active rehta hai (preferred, failover ke saath). Wi-Fi primary hai aur LAN cable bhi lagi hai to page Wi-Fi ke IP par khulta hai, LAN ke IP par nahi.

## Config web page
Device ka current IP browser me daalo: `http://<device-ip>` (Wi-Fi ya LAN dono par chalta hai).
Login: user `admin`, password = device password (default `123456`, pehli baar badal do).
Page se badalne wali cheezein: Slave ID, Modbus port, allowed client IP, preferred interface, DHCP/static (device IP, subnet, gateway, DNS), Wi-Fi SSID/password, naya password, web page on/off.
"Save & Restart" par device restart hota hai. `GET /status.json` live status deta hai (auth ke saath).
IP pata na ho: Bluetooth se `AUTH,...#` phir `GET#` (IP dikhata hai) ya `CONFIG#` (rescue AP).

## Bluetooth commands (purane jaise, `#` se khatam)
`AUTH,pass#` `GET#` `WIFI#` `LAN#` `DHCP#` `STATIC#` `NET,ip,subnet,gw,dns#` `WIFI,ssid,pass#` `LOG#` `PASS,new#` `REST#` `FACTORY#` `CONFIG#`
Naye: `IP,192.168.1.50#` (static IP, Wi-Fi + LAN dono ke liye) `ID,n#` (slave ID) `MBPORT,n#` (restart hota hai) `ALLOW,ip#` / `ALLOW,ANY#` `WEB,0#` / `WEB,1#` `HELP#`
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
* Password rule: 6-31 printable, no space, no `#`. Default password par page warning dikhata hai.
* Rescue AP ka password har baar random, max 1 client, 10 min baad band.
* Modbus: read-only, allowed-client-IP filter, max 4 clients, idle timeout, protocol violation par connection band.
* Static IP validation: valid mask, gateway same subnet - galat config se device unreachable nahi hota. Kharab saved static config boot par DHCP par gir jaata hai.

### Limits jo aapko pata hone chahiye
* Web page **HTTP** hai (HTTPS ESP32 par heavy). Password LAN par plain jaata hai - config page ko trusted/VLAN network par hi rakho, ya `WEB,0#` se band rakho aur kaam ke time `WEB,1#`.
* Modbus TCP me protocol-level authentication hoti hi nahi. Isliye allowed-IP filter use karo, aur switch/firewall par bhi 502 band rakho.
* W5500 me sirf 8 sockets hain; koi idle connections se sockets bhar sakta hai. LAN par iska ilaaj network-level filtering hai.
* Passwords NVS me plain text hain. Zyada security chahiye to ESP32 flash encryption + NVS encryption enable karo.
* Bluetooth Classic SPP me pairing PIN/SSP nahi lagaya (purane app ke saath compatible rakhne ke liye).
* **Hardware par test nahi hua**: PC par logic tests chale hain (neeche), asli ESP32/W5500 par bring-up aapko karna hoga.

## PC par tests (`host_test/`)
`make` (pure logic: Modbus frames, validators, failover) aur `make nettest` (fake clients ke saath Modbus server, web login/CSRF/save/lockout, settings). ESP32 ki zaroorat nahi.
