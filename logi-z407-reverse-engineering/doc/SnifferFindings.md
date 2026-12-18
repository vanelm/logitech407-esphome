# nRF Sniffer findings — dial ↔ real speaker

Captures (under `.debug/`, gitignored):

| File | What it shows |
|------|----------------|
| `control-pairing-001.pcapng` | Stock dial↔speaker after dial factory-reset — **open ATT**, full handshake |
| `control-pairing-002.pcapng` | Emulator bring-up (wrong path / partial) |
| `control-pairing-003.pcapng` | Emulator with FDC2 still as 128-bit / `e_hdl=0xFFFF` — dial discovers then stalls |

Hardware: XIAO nRF52840 + Nordic nRF Sniffer 5.0 / Wireshark (2026-12-12).

Dial (central): `EC:81:93:96:2F:93`  
Speaker (peripheral): `D3:81:93:94:8F:0E`  
Context for 001: dial factory-reset (button hold), then paired to stock Z407.

Related write-up that hit the same wall before sniffing:
[Christopher Crowley — Impersonating a speaker](https://christophercrowley.com/project-tv-remote.html).

## Security

| Observation | Detail |
|-------------|--------|
| SMP frames | **0** in the successful stock capture |
| `LL_ENC_*` | **none** on the successful link |
| Nordic flag | `Encrypted: No` on ATT PDUs |
| After CONNECT | `LL_FEATURE_REQ/RSP` only, then open ATT |

Stock dial↔speaker uses **plaintext ATT**. Forcing bonding / `esp_ble_set_encryption` on an emulator causes connect+encrypt with no useful ATT (“Crowley wall”). Keep ESPHome `pairing_enabled: false` and do **not** set `auth_req_mode: bond`.

## Advertising (speaker)

nRF RAW ADV (no Complete Local Name):

```
02 01 0A | 05 03 C0 FF C2 FD | 09 FF DA 01 16 03 00 00 00 00
```

| Field | Value |
|-------|--------|
| Flags | `0x0A` (LE general + BR/EDR controller capable) |
| Incomplete UUID list | `0xFFC0`, `0xFDC2` |
| Manufacturer | Company `0x01DA` (Logitech), payload `16 03 00 00 00 00` |
| Address type | **static random** (sniffer shows `random`, not `public`) |

`0xFFC0` is advertising-only; control I/O is on GATT `0xFDC2`.

## GATT layout

Primary services only (`Read By Group Type` → Attribute Not Found from `0x000C`):

| Handles | UUID | Role |
|---------|------|------|
| `0x0001`–`0x0005` | `0x1800` GAP | Device Name `@3` (`0x2A00`, props `0x0A`), PPCP `@5` (`0x2A04`) — **no** Appearance |
| `0x0006`–`0x000B` | `0xFDC2` (**16-bit** on the wire) | Control service |

No `0x1801` (GATT), no `0x180A` (DIS) in the table the dial sees.

FDC2 characteristics:

| Handle | Role | Properties (real) |
|--------|------|-------------------|
| `0x0007` | decl | |
| `0x0008` | response value | Read \| Notify \| Ext (`0x92`) |
| `0x0009` | CCCD | |
| `0x000A` | decl | |
| `0x000B` | command value | Write \| Write Cmd (`0x0C`) |

### FDC2 UUID length (bring-up trap)

ESPHome YAML integer `uuid: 0xFDC2` becomes `from_uint32` → Bluedroid expands to a **128-bit** base UUID with service end handle `0xFFFF`. Quoted `uuid: "FDC2"` is UUID16. Stock returns **16-bit** `0xFDC2` with end `0x000B` in one Read By Group PDU.

With 128-bit / `FFFF`, the dial may finish discovery then never write CCCD `@9` (LED stays dark). Fix: declare `"FDC2"` in YAML, keep Bluedroid wraps as backup, and clamp `e_hdl` / `end_handle` before discovery (`z407_fix_fdc2_gatt_db()`).

## Post-connect sequence (successful link ~866 s in 001)

1. GATT discovery (services → characteristics).
2. Write Request CCCD `@9` = `01 00` (Notify enable); dial may retry until Write Response.
3. Write Command `@B` = `84 05` → Notify `@8` = `D4 05 01`.
4. Write Command `@B` = `84 00` → Notify `@8` = `D4 00 02`.
5. Volume / other cmds: `@B` `80 02` / `80 03` ↔ Notify `@8` `C0 02` / `C0 03`.
6. Input select: dial writes `81 0x` → speaker notifies `CF04` / `CF05` / `CF06` (BT / AUX / USB LED).

Earlier CONNECT_IND attempts in the same pcap had no ATT (aborted pairing tries).

## Emulator implications

1. Advertise like the speaker (mfg `0x01DA`, UUIDs `FFC0`+`FDC2`, flags `0x0A`, no Complete Local Name).
2. Spoof BT MAC near the real speaker (`…:8F:0F` is fine if the real unit is off / not advertising).
3. Address type must be **static random**, not `public`.
4. Keep FDC2 **16-bit** with a tight end handle. Stock handles are GAP `1–5` + FDC2 `6–B`; the emulator may sit FDC2 above ESPHome DIS (`0x180A`) — the dial rediscovers by UUID.
5. **Do not** enable SMP / bonding / `esp_ble_set_encryption`.
6. Wipe leftover bonds **once at setup** only — calling `esp_ble_remove_bond_device` on CONNECT tears the ACL (HCI `0x13`) and the dial reconnect-storms.
7. Answer CCCD + `8405`/`8400` as above (`D40501`, then `D40002`).

Working ESPHome component: `components/z407_dial` + [`examples/z407_dial.yaml`](../../examples/z407_dial.yaml).

## Tooling notes

- Flash XIAO nRF52840 with Dongle sniffer UF2 (`base 0x1000`, family `0xADA52840`).
- Wireshark: `nrfutil ble-sniffer bootstrap --only ble`; toolbar under **View → Interface Toolbars → nRF Sniffer for Bluetooth LE**.
- Save full `.pcapng` (display filter does not limit Save As).
