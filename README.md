# libj2534_openport2

A native **Linux** [SAE J2534-1](https://en.wikipedia.org/wiki/SAE_J2534) v04.04
PassThru driver for the **Tactrix OpenPort 2.0** (`USB\VID_0403&PID_CC4D`),
written in plain C.

The vendor ships a Windows-only stack (a 2014 kernel driver plus a packed
`op20pt32.dll`) and has no Linux support. This is a clean-room reimplementation
that makes the cable work with J2534 applications on Linux — verified logging a
live Saab Trionic 7 ECU through [txlogger](https://github.com/roffe/txlogger).

- **No libusb, no kernel-driver juggling, no udev rule.** The OpenPort 2.0
  exposes a USB CDC-ACM interface that the in-tree `cdc_acm` driver binds
  automatically as `/dev/ttyACM*`. This driver just talks to that serial node.
- **One C file, pthreads, nothing else.** Builds to a single `.so`.
- **Wire protocol recovered from the vendor DLL** — see [RE_NOTES.md](RE_NOTES.md).

> ⚠️ **This software talks to vehicle control modules.** Reading, writing, or
> reflashing an ECU can render it inoperable. Provided **as is, with no
> warranty** — you are solely responsible for how you use it.

## Requirements

- Linux with the `cdc_acm` module (standard on every desktop distro).
- A C compiler and pthreads.
- Permission to open the serial node — be in the `dialout` or `uucp` group:
  ```sh
  sudo usermod -aG uucp $USER   # or dialout, depending on your distro; log out/in
  ```
- **Remove the microSD card** from the OpenPort. With a card inserted the unit
  may boot into standalone logging mode instead of presenting its USB interface.

## Build & install

```sh
make            # -> libj2534_openport2.so
make install    # -> ~/.passthru/libj2534_openport2.so + ~/.passthru/openport2.json
```

`make install` follows the de-facto Linux J2534 convention: the `.so` and a
`openport2.json` descriptor land in `~/.passthru/`, where J2534 applications
look them up. No files are installed system-wide and no root is needed.

## Use

Point your J2534 application (txlogger, RomRaider, …) at the driver. Apps that
scan `~/.passthru/*.json` find it automatically via the descriptor's
`FUNCTION_LIB`. The `PassThru*` exports are plain cdecl with a 32-bit
`unsigned long` ABI, matching every other Linux J2534 driver and the Windows
originals.

### Smoke test

A standalone tester is included — no application needed:

```sh
make test_op2
./test_op2            # open device, print firmware version + battery voltage
./test_op2 500000     # + open raw CAN @ 500 kbit, pass-all filter, sniff 3 s
```

Expected on a healthy unit:

```
opened device 1
firmware=1.17.4877 dll=1.0.0 api=04.04
VBATT ioctl rc=0 -> 12300 mV
```

### Tracing

Set `OP2_J2534_LOG` to a file path to trace every command and reply with
millisecond timestamps — the first thing to reach for when debugging:

```sh
OP2_J2534_LOG=/tmp/op2.log ./your-app
```

## Status

Verified against real hardware (firmware `1.17.4877`), including live ECU
logging:

| J2534 call | State |
|---|---|
| `PassThruOpen` / `PassThruClose` | ✅ finds the unit by USB serial |
| `PassThruReadVersion` | ✅ reports real firmware version |
| `PassThruConnect` / `PassThruDisconnect` | ✅ CAN, ISO15765, ISO9141, ISO14230 |
| `PassThruStartMsgFilter` / `PassThruStopMsgFilter` | ✅ real `atf` filter (required before any RX) |
| `PassThruReadMsgs` | ✅ binary RX frames decoded (validated vs Kvaser) |
| `PassThruWriteMsgs` | ✅ transmits and is ACKed on the bus |
| `PassThruIoctl` — `READ_VBATT`, `READ_PROG_VOLTAGE`, `GET_CONFIG`, `SET_CONFIG`, `CLEAR_*` | ✅ |
| `PassThruSetProgrammingVoltage` | ⚠️ implemented, not bench-verified |
| Periodic messages, `FAST_INIT`, `FIVE_BAUD_INIT` | ⛔ honest `ERR_NOT_SUPPORTED` |

Unimplemented calls return `ERR_NOT_SUPPORTED` rather than pretending to work.

## Hardware limits (not bugs)

These are properties of the OpenPort 2.0 firmware, confirmed against the
vendor's own `j2534_tactrix.h`:

- **No SW-CAN** (GM single-wire) and **no SCI**.
- **No J1850** — this firmware rejects both PWM and VPW.
- **ISO14230 runs at 10400 baud only.**
- **Three concurrent channels maximum**, each a different protocol.

## How it works

The OpenPort speaks a line-oriented ASCII protocol over the CDC serial link
(`ato…` to open a channel, `att…` to transmit, binary records for received
frames, etc.), with a sequence number on every command that the device echoes
back. Two details, both confirmed by disassembling the vendor DLL, are what
make it actually drive a bus:

1. **Connect argument order is Flags-then-Baudrate.** Baud in the wrong slot
   leaves the CAN controller's data rate at 0 and it never syncs.
2. **Transmit timeout is `J2534_Timeout × 1000` µs and must be nonzero**, or the
   firmware reports `ERR_TIMEOUT` without ever putting the frame on the bus.
3. **A message filter is mandatory** before the device forwards any received
   frame (a pass-all filter is mask 0 / pattern 0).

The full teardown — how the packed DLL was unpacked, the command grammar, the
frame format, and the disassembly that settled the ambiguous points — is in
[RE_NOTES.md](RE_NOTES.md).

## Project layout

| File | Purpose |
|---|---|
| `op2.c` | Everything: CDC serial transport, AT protocol, the 14 J2534 exports |
| `j2534.h` | J2534 types, enums, and prototypes (32-bit ABI) |
| `openport2.json` | `~/.passthru` device descriptor |
| `test_op2.c` | Standalone hardware smoke test |
| `RE_NOTES.md` | Reverse-engineering notes on the vendor DLL |
| `Makefile` | Build / install / clean |
| `LICENSE` / `NOTICE` | Apache-2.0 license and attribution/legal notice |

## Contributing

Bug reports and hardware test results welcome — especially for calls marked ⚠️
or ⛔ above, and for protocols other than CAN/ISO15765. Include an
`OP2_J2534_LOG` trace and your firmware version.

## License

Apache-2.0 — see [LICENSE](LICENSE) and [NOTICE](NOTICE).

**Not affiliated with Tactrix.** This is an independent, clean-room
interoperability project. "Tactrix" and "OpenPort" are used only nominatively,
to state which hardware the driver is compatible with; no vendor code or
binaries are included.
