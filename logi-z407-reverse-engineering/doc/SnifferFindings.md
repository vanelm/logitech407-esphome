# nRF Sniffer findings — dial ↔ real speaker

Capture: `.debug/control-pairing-001.pcapng` (2026-12-12), XIAO nRF52840 + Nordic nRF Sniffer 5.0 / Wireshark.

Dial (central): `EC:81:93:96:2F:93`  
Speaker (peripheral): `D3:81:93:94:8F:0E`  
Context: dial factory-reset (button hold), then paired to stock Z407.

## Security

| Observation | Detail |
|-------------|--------|
| SMP frames | **0** in the whole capture |
| `LL_ENC_*` | **none** on the successful link |
| Nordic flag | `Encrypted: No` on ATT PDUs |
| After CONNECT | `LL_FEATURE_REQ/RSP` only, then open ATT |

Stock dial↔speaker uses **plaintext ATT**. Forcing bonding / `esp_ble_set_encryption` on the emulator caused connect+encrypt with no ATT (“Crowley wall”).

## GATT layout

Primary services only (`Read By Group Type` → Attribute Not Found from `0x000C`):

| Handles | UUID | Role |
|---------|------|------|
| `0x0001`–`0x0005` | `0x1800` GAP | Device Name `@3` (UUID `0x2A00`), PPCP `@5` (UUID `0x2A04`) — **no** Appearance |
| `0x0006`–`0x000B` | `0xFDC2` | Control service |

No `0x1801` (GATT), no `0x180A` (DIS) in the table the dial sees.

FDC2 characteristics:

| Handle | Role | Properties (real) |
|--------|------|-------------------|
| `0x0007` | decl | |
| `0x0008` | response value | Read \| Notify \| Ext (`0x92`) |
| `0x0009` | CCCD | |
| `0x000A` | decl | |
| `0x000B` | command value | Write \| Write Cmd (`0x0C`) |

## Post-connect sequence (successful link ~866 s)

1. GATT discovery (services → characteristics).
2. Write Request CCCD `@9` = `01 00` (Notify enable); dial may retry until Write Response.
3. Write Command `@B` = `84 05` → Notify `@8` = `D4 05 01`.
4. Write Command `@B` = `84 00` → Notify `@8` = `D4 00 02`.
5. Volume / other cmds: `@B` `80 02` / `80 03` ↔ Notify `@8` `C0 02` / `C0 03`.

Earlier CONNECT_IND attempts in the same pcap had no ATT (aborted pairing tries).

## Emulator implications

1. Advertise like the speaker (Logitech mfg `0x01DA`, UUID list `FFC0`+`FDC2`, flags `0x0A`, no Complete Local Name).
2. Spoof BT MAC near the real speaker (`…:8F:0F` is fine if the real unit is off / not advertising).
3. Address type must be **static random** (sniffer shows `random`), not `public` — dial ignores public ADV with a random-looking MAC.
4. Expose GAP `1–5` + FDC2 `6–B` (resp `8`, CCCD `9`, cmd `B`).
5. **Do not** enable SMP / bonding / `esp_ble_set_encryption`.
6. Answer CCCD + `8405`/`8400` as above (`D40501`, then `D40002`).

## Tooling notes

- Flash XIAO nRF52840 with Dongle sniffer UF2 (`base 0x1000`, family `0xADA52840`).
- Wireshark: `nrfutil ble-sniffer bootstrap --only ble`; toolbar under **View → Interface Toolbars → nRF Sniffer for Bluetooth LE**.
- Save full `.pcapng` (display filter does not limit Save As).
