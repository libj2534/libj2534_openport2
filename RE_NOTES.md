# How the Tactrix OpenPort 2.0 vendor driver talks to the device

Reverse-engineered from the shipped Windows stack in
`extracted/drivers/openport 2.0/` (installer `openport2_setup_1024820.exe`),
cross-checked against the two open-source projects in this repo (`j2534/`,
`op2j2534/`), and confirmed live against a real unit (firmware `1.17.4877`).

The vendor DLL is the source of truth; where the two open-source projects
disagreed, the disagreement was settled by disassembling the DLL.

## 1. The stack

The installer lays down two independent access paths:

| Piece | File | What it is |
|---|---|---|
| Kernel driver | `openport.sys` | Microsoft KMDF 1.9 bulk sample (strings show `queue.c`, `bulkrwr.c`, `usbsamp`-style contexts), dated 2014. Binds `USB\VID_0403&PID_CC4B/CC4C/CC4D`. |
| J2534 user DLL | `op20pt32.dll` | The SAE J2534 PassThru API. Themida-packed, C++/Boost inside. |

`op20pt32.dll` is registered under
`HKLM\SOFTWARE\PassThruSupport.04.04\Tactrix Inc. - OpenPort 2.0 J2534 ISO/CAN/VPW/PWM`
and advertises CAN, ISO9141, ISO14230, ISO15765 (J1850 PWM/VPW are listed 0 =
unsupported).

**The kernel driver is not actually required.** The OP2 also exposes a **USB
CDC-ACM** interface (confirmed by `lsusb`: interface 0 = CDC ACM control +
interrupt IN `0x81`; interface 1 = CDC-Data with bulk OUT `0x02` / bulk IN
`0x82`, 64-byte packets). On Linux the inbox `cdc_acm` driver binds it
automatically as `/dev/ttyACM*`. The DLL's own transport is just
`ReadFile`/`WriteFile` on that endpoint pair — nothing bulk-specific beyond a
byte stream.

## 2. The exports

`op20pt32.dll` exports the 14 standard J2534 v04.04 entry points (ordinals
1–14): `PassThruOpen/Close/Connect/Disconnect/ReadMsgs/WriteMsgs/`
`StartPeriodicMsg/StopPeriodicMsg/StartMsgFilter/StopMsgFilter/`
`SetProgrammingVoltage/ReadVersion/GetLastError/Ioctl`.

## 3. Unpacking

The DLL is Themida-packed (sections `rgyisizh`/`gcpngirk`, whole-file entropy
~7.9). It was unpacked by letting it decrypt itself: a small Win32 loader
`LoadLibrary`s it under Wine, then dumps `SizeOfImage` bytes of the mapped
image (relocated to base `0x7AD10000`). The dumped code section is plaintext
x86 and contains all the format strings and logic below.

## 4. The wire protocol (from the unpacked image)

Everything is line-oriented ASCII over the CDC byte stream. The DLL builds
commands with `sprintf`-family calls whose format templates survive in the
image:

```
at%c              at%c %u              at%c%d %u
at%c %d %u        at%c %d %d %u        at%c%d %d %u
at%c%d %lu %u     at%c%d %d %d %u      at%c%d %lu %lu %u
at%c%d %lu %lu %u %u    at%c%d %d %d %d %u
at%c%d %lu %lu %lu %u   at%c%d %d %d %lu %lu %u
```

`%c` is the command letter; the `%d` glued after it (`at%c%d`) is the **J2534
protocol id**, not a channel index.

### Sequence numbers — every command carries one

At the `ato` build site (`0x7AD25D1F`):

```
inc  dword [esi+0x7c]          ; ++seq
cmp  dword [esi+0x7c], 0xffff
jbe  +
mov  dword [esi+0x7c], 1       ; wrap 0xFFFF -> 1
+ mov edi, [esi+0x7c]
  push edi                     ; last %u = seq
  ... push chan, baud, flags, proto('o') ...
  push "at%c%d %lu %lu %lu %u"
```

So every command ends with a sequence number that wraps `1..0xFFFF`, and the
device **echoes it back** in the reply. That echo is how a reply is matched to
its request. (The `j2534/` libusb project omits the seq and relies on scanning
for `aro\r\n`; it works only because the parser tolerates the extra/absent
trailing token. The DLL genuinely uses it, so `libj2534_openport2` does too.)

### Replies

```
aro <seq>                     success
are <j2534_err> <seq>         error (standard J2534 error code)
ari main code version : X     identify (no seq)
arr <pin> <millivolts> <seq>  analog read
arg<proto> <param> <val> <seq> get-config
arf<proto> <filter_id> <seq>  filter installed
```

### Received CAN/ISO frames — binary, interleaved

Frames are **not** CRLF-terminated; they are length-prefixed binary records
mixed into the same stream as ASCII replies:

```
'a' 'r' <proto-digit> <len> <RxStatus:1> <Timestamp:4 BE µs> <CAN-ID:4 BE> <data...>
                              └── len counts every byte after it: len = 9 + datalen
```

Disambiguation: after `ar`, a **digit** `'1'..'6'` is a binary frame for that
protocol id; a **letter** is an ASCII reply. Because binary records are read by
their length byte, payload bytes that happen to be `0x61 0x72` ("ar") never
mis-frame once aligned. (Verified field-by-field against a Kvaser in the
`op2j2534` project; the `j2534` project decodes a richer `RxStatus` byte —
`0x00` normal, `0x10` TX-done, `0x20` TX-loopback, `0x40/0x44` RX-end,
`0x60` LB-end, `0x80` RX-start, `0xA0` TX-LB-start.)

### Command set (confirmed on hardware)

| Command | Meaning |
|---|---|
| `ati` | identify → `ari main code version : 1.17.4877` |
| `ata <seq>` | close all channels |
| `atz <seq>` | reset |
| `ato<proto> <flags> <baud> <chan> <seq>` | open channel (Flags **before** Baudrate) |
| `atc<proto> <seq>` | close channel |
| `att<proto> <DataSize> <TxFlags> <tx_timeout_us> <seq>` + payload | transmit |
| `atf<proto> <type> <mask_len> <pattern_len> <seq>` + `<mask><pattern>` | message filter |
| `atg<proto> <param> <seq>` | get config → `arg...` |
| `ats<proto> <param> <value> <seq>` | set config |
| `atr <pin> <seq>` | read analog pin (16 = VBAT, 17 = VADJ), mV |
| `atp <pin> <mV> <seq>` | programming voltage |

### The two details that make or break transmit/receive

Both were settled by disassembly, not guesswork:

1. **`ato` argument order is Flags, then Baudrate** (matches the J2534
   `PassThruConnect` prototype). Baud in the wrong slot leaves the CAN
   controller's `DATA_RATE` at 0 and it never syncs — a `GET_CONFIG` of
   `DATA_RATE` reads back the value only when baud is in the right slot.

2. **Transmit timeout is `J2534_Timeout × 1000` microseconds and must be
   nonzero.** At the `att` build site (`0x7AD2AB8D`):

   ```
   mov  edi, [timeout_arg]      ; J2534 Timeout (ms)
   imul eax, edi, 0x3E8         ; × 1000  → microseconds
   test edi, edi
   je   .no_timeout             ; timeout==0 → 3-arg form "at%c%d %lu %lu %u"
   ; else 4-arg form: att<proto> <DataSize> <TxFlags> <timeout_us> <seq>
   ```

   A zero timeout makes the firmware return `ERR_TIMEOUT` immediately without
   ever putting the frame on the bus.

3. **A message filter is mandatory before any frame is delivered.** A
   pass-all filter is mask `0` / pattern `0`.

### Hardware limits (firmware 1.17.4877)

- 3 concurrent channels max, each a distinct protocol.
- CAN, ISO9141, ISO14230 (10400 baud only), ISO15765 open; J1850 PWM/VPW are
  rejected; SW-CAN / SCI are unsupported (per shipped `j2534_tactrix.h`).
- `atx` enters the bootloader and the following commands erase/rewrite flash.
  Never send it.

## 5. What `libj2534_openport2` does with this

It speaks exactly this protocol over `/dev/ttyACM*` (found via
`/dev/serial/by-id/usb-Tactrix_OpenPort_2.0_*-if00`), using sequence numbers
for reply matching, the `Timeout×1000 µs` transmit rule, and mandatory
filters — i.e. the faithful DLL behaviour, on Linux, with no libusb and no
kernel-driver juggling.
