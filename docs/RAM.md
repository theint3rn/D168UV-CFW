# D168UV cfw RAM use

The AT32F403A has 224 KB SRAM (0x20000000-0x20037FFF). Everything static (`.data` + `.bss` + `.noinit`) sits at the
bottom, the main stack grows down from the top; the linker refuses an image with less than 8 KB in between
(`ld/at32f403a_cfw.ld`). Goal (2026-12-04): at least 64 KB free for stack and margin in every build.

## Before / after (2026-12-04)

Static RAM = `RAM:` line of the link (`-Wl,--print-memory-usage`). Free = 229376 B minus that.

| Build | Before: static | Before: free | After: static | After: free |
|---|---:|---:|---:|---:|
| plain (`make`) | 211048 | 18328 | 151532 | 77844 |
| `EMU=1` | 214136 | 15240 | 156660 | 72716 |
| `HW=1` | 200384 | 28992 | 140864 | 88512 |
| `HW=1 HW_NOTX=1` | 200384 | 28992 | 140864 | 88512 |
| `HW=1 HW_DTX=1` | 200384 | 28992 | 140864 | 88512 |
| `HW=1 HW_SAVE=1` (and `+ HW_PASSWORD=1`) | 210904 | 18472 | 151384 | 77992 |
| `DEBUG=1` | 213504 | 15872 | 156028 | 73348 |
| `HW=1 DEBUG=1` (and `+ HW_NOTX=1`) | 202848 | 26528 | 145352 | 84024 |
| `EMU=1 DEBUG=1` | 216592 | 12784 | 159124 | 70252 |

Stack high-water mark (plain build, emulator, `g_stack_free_min` at the end of each run of the 24-case two-radio
matrix and the 10-case chip-voice matrix, 34 runs): at least 66988 B of the 77844 B were never touched, so the
deepest stack seen was about 10.9 KB (NXDN96 TX); P25 TX next (~10.1 KB). Idle main screen: ~0.6 KB.

Tests on the new build (2026-12-04, `EMU_NO_ANYTONE=1`, ELF snapshot): two-radio matrix
(`emu/txrx_loop.py --simplex --mode all --filters --rf-gate`) 24/24, chip voice
(`--mode dmr,nxdn,ysf,p25,p25p2 --mic --speaker --rf-gate`) 10/10, D168 tool suite 30/30 (features, sql, aprs, aprs_rx,
sms_alias x2, hwpaths, cal_crc, preflash, powercut, enc, nxdn_enc, sig 29/29, stock_sections, battery, stockopt,
stockfx x12, lock_cps x2). D890UV (shared files touched): `make test-libs` PASS, `rfswitch_test.py` 17/17, two-radio matrix 24/24, cfw boot
screen byte-identical to the old build.

## What changed

| Item | Before | After | How |
|---|---:|---:|---|
| LCD back buffer (shared `gfx/gfx.c` `back`) | 40960 | 20480 + 512 palette | `CFW_GFX_PAL8`: 8-bit indexes into a palette of the RGB565 colours in use. The UI draws solid colours only, so every colour stays exact (screens are byte-identical to the old build in the emulator). Full palette (256 colours on screen at once, never seen): unused entries are freed, else the nearest colour is used. `lcd_blit_pal8()` in `drivers/lcd.c`. Colour lookup once per rectangle / string: the new build runs fewer instructions than the old one. |
| Protocol states (shared `app/protos/proto_*.c` `static ... s` + D-STAR / YSF / P25 TX scratch) | 31820 (DMR 9608, P25 6976 + 1332, NXDN 4848, D-STAR 3952 + 1024, YSF 3600 + 480) | 9608 | Only one proto runs at a time (`hal/modem.c`), so the linker overlays them (`OVERLAY` in `ld/at32f403a_cfw.ld`, `_sproto_ov`..`_eproto_ov`). `CFW_PROTO_OVERLAY` in `hal/modem.c`: entering a proto other than the last one clears the area and re-runs its `init()`, i.e. it starts as after reset. Difference to the D890UV: a proto's state (last call, counters) does not survive a change to another digital mode and back. |
| ADC ring (`drivers/adc.c`) | 23040 | 7680 | Only ch10 (discriminator / RX audio) goes into the DMA ring. Battery (ch11) and ch12 are the preempted group with `PCAUTOEN` (F1 JAUTO): converted after every ordinary scan, read from `PDT1` / `PDT2`. Same 3 conversions per 48 kHz trigger, same 80 ms ring. Emulator: `Analog168.cs` fills PDT1..4 from PSQ. On hardware: unverified (standard F1 behaviour; the sequence registers are set so either F1 slot order gives PDT1 = battery). |
| `g_dbg_sym` (shared `hal/dsp_backend.c`) | 2048 | 16 (`EMU=1` / `DEBUG=1`: 2048) | `CFW_DBG_SYM_SIZE` in `include/board_cfg.h`: the symbol tap is read only with a debugger / emulator. |

Not changed (needed or not worth the risk): the 80 ms ADC / DAC rings (UI redraw, flash writes and vocoder bursts must
not underrun them; `g_dbg_max_pass_us` = longest main-loop pass), `g_emu_pcm` (16 KB, the speaker / tone-meter PCM
ring, also the emulator's audio tap), codeplug page buffer `s_page` (8 KB, CPS link), vocoder states and tables.
Further room if ever needed: IMBE / sine-vocoder FFT scratch (~10 KB, could share one buffer), `g_emu_pcm` to 8 KB
(emulator `PcmTap` assumes 8192 samples), `voice.c` meter buffer (6.4 KB, could reuse `g_emu_pcm`).

## Stack high-water mark

`startup/startup.c` paints the free RAM between `_enoinit` and the stack with `0xC5ACCE55` at reset;
`stack_free_bytes()` counts the words still painted. `app/main.c` keeps the minimum in `g_stack_free_min` (checked
once a second). Read it in the emulator with `sysbus ReadDoubleWord <addr of g_stack_free_min>` (`run.py --then`),
or with a debugger on a real radio.

## Per-mode arena + M17 (2026-12-04)

The old `CFW_PROTO_OVERLAY` became the shared per-mode arena (`-DCFW_MODE_ARENA`, `hal/mode_arena.c`, layout and
checks in `../../D890UV/D890UV_src/cfw/docs/MODE_ARENA.md`): P slot (protocol glue state, 9808 B) + V slot (sine /
IMBE / Codec 2 pool, `CFW_C2_POOL` 30736 B). That made room for M17 + Codec 2 (~38 KB as statics) for +2480 B:

| Build | before (no M17) | after (M17 + arena) | free |
|---|---:|---:|---:|
| plain | 151736 | 154216 | 75160 |
| `EMU=1` | 156864 | 159344 | 70032 |
| `HW=1` / `HW_NOTX` / `HW_DTX` | 141068 | 143540 | 85836 |
| `DEBUG=1` | 156224 | 158704 | 70672 |
| `EMU=1 DEBUG=1` | 159320 | 161800 | 67576 |
| `HW=1 DEBUG=1` | 145564 | 148028 | 81348 |
| `HW_SAVE=1` (+ `HW_PASSWORD`) | 151588 | 154060 | 75316 |

(static = `_enoinit` - 0x20000000.) Stack high-water with M17: the M17 TX loop is deepest, 58800 B never used.
