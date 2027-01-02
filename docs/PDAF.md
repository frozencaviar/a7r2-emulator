# Phase autofocus on ILCE-7RM2 4.01

**Current result** — The firmware can accept local phase calibration and
enter its Scanless window selector. The selector returns 2 with an empty
window source. The [green focus confirmation](OPTICS.md) is still explained
by the contrast model. We have no evidence of a phase-driven motor move.

## How the other cameras helped

| Reference | Applied here | Limit |
| --- | --- | --- |
| [A5000](https://github.com/Oein/a5000-emulator/tree/05742f1b2e236e271f1829902358b9be7ec45182/docs/RE/focus) | GPIO timing, UART, E-mount handshake and contrast windows | These models provide no phase samples. |
| [A6000 E-mount observations](https://github.com/weiziqian/E-mount-protocol-RE/blob/1680204c8ad3cf26db8458785a6064284fdb7109/docs/msg_0x08.md) | SELP1650 field layout and message numbering | The meaning of payload byte 14 below comes from a 4.01 experiment. |
| [A6400 E2870](https://github.com/AlphaPrism-dev/prism-research/blob/main/docs/evidence/2870-avcam-scanless-zpd-af-gates-and-config-mutability.md) | Separate lens eligibility, ZPD pre-capture, window availability and quality tests. Exercise the original comparisons in Unicorn. | The 4.01 peak and sum minima differ from the A6400 values. |
| [A7C lens model](https://github.com/AlphaPrism-dev/emulators/blob/397cf29fbb9f26719e746aa5bb384d2c47fe715c/emulators/qemu-a7c/qemu-overlay/hw/misc/cxd90045_lens.c) | Compare target, position, direction and motor stop feedback with our encoder trace. | Motion feedback alone cannot establish the source of a focus decision. |
| [A7R IIIA CamCore](https://github.com/AlphaPrism-dev/emulators/blob/397cf29fbb9f26719e746aa5bb384d2c47fe715c/emulators/qemu-a7rm3a/qemu-overlay/hw/misc/cxd90045_camcore.c) | Check the closest 399-point reference for a reusable phase layout. | The inspected revision handles register ranges. We found no verified 399-point map to transplant. |

All program counters below are Thumb addresses in the local 4.01
`av-cam.bin` at `0x43541000`. Its SHA-256 is
`a7ba80fca928a77c47d6b99c8f64660992d9f59f4a0852ead1d715aaa1e8b417`.
The tests use a UC2 camera with no card. They leave guest code, status
bytes and AF results under firmware control.

## Two independent inputs

A frame trace showed that the original early exit at `0x4354a420` happened
before any quality comparisons. We varied one optional lens capability and
one local file, then repeated the test on a second lens fixture.

| Lens fixture | Message 08 payload byte 14 bit 0 | Local PSD | Initial dispatch | Observed result |
| --- | --- | --- | --- | --- |
| 16 mm, ID `0x8019` | 0 | Absent | 0 | Firmware explicitly published zero. |
| 16 mm, ID `0x8019` | 1 | Absent | 1 | Loaded VX9109 lens data. PF header read as zero. |
| 16 mm, ID `0x8019` | 1 | Present | 1 | PF accepted, state 4, ready 1, window selector 2. Repeated with a fresh image. |
| 28 mm, ID `0x8030` | 0 | Absent | 6 | No matching lens table entry. PF header read as zero. |
| 28 mm, ID `0x8030` | 0 | Present | 6 | Firmware accepted PF and published one even without the kit lens request bit. |

The two paths explain why changing the lens ID alone was insufficient.
The new `a5k-lens.profile-request` property is an experimental lens response
and defaults to off. Its value on a physical SELP1650 has not been verified.

### Full-frame control

On the 28 mm fixture, `-global a5k-lens.full-frame=on` changes only bit 5
of message 08 payload byte 13. The camera automatically changed from 18M
to 42M. The adjacent byte 14 remains unchanged. This tests the image-format
observation in the [protocol comparison](https://github.com/weiziqian/E-mount-protocol-RE/blob/1680204c8ad3cf26db8458785a6064284fdb7109/docs/msg_0x08.md#it-also-tracks-the-image-format)
on this specific body. Leave the full-frame option off for the crop lens.

| Crop with PSD | Full frame, updater only | Full frame with PSD |
| --- | --- | --- |
| ![28 mm crop](images/a7r2-28mm-crop.png) | ![28 mm without local calibration](images/a7r2-28mm-full.png) | ![28 mm with local calibration](images/a7r2-28mm-full-psd.png) |
| 18M, ready 1 | 42M, ready 0 | 42M, ready 1 |

All three half-presses settled at 17402 for target 17408. The 42M run
without PSD exited at `0x4354b032`. With PSD, the selector ran and returned
2. The additional centre brackets are visible on the calibrated runs, but
the firmware registered no valid phase frame. Compare the control flow
instead of inferring the focusing method from the green boxes.

### Lens ID and the area display

Changing only the **reported lens ID** changed the outline drawn by 4.01.
The two successful boots used the same temporary UC2 image, the same
local calibration, 28 mm F3.5, 42M, full frame and profile request enabled.
Both used Automatic AF and Wide. We pressed DISP to hide the level and
switched **Custom Settings → page 3 → Phase Detect. Area** with the
shutter released. These are simulated lens replies. Pairing a 35 mm
identifier with 28 mm parameters deliberately isolates the ID.

![Two simulated IDs at 28 mm F3.5, with the display off above and on below](images/a7r2-phase-id-matrix.png)

| ID | Lookup result at `0x43be266e` | State | Display off | Display on |
| --- | --- | --- | --- | --- |
| `0x8030` | Null | 6 | Small centre brackets | Same brackets |
| `0x801a` | `0x43d08b90` | 1 | No rounded outline | Large outline |

Changing the request bit alone on `0x8030` left the small brackets in
place. The large outline also appeared at **35 mm F2.8** with `0x801a`.
The small brackets measure 84 × 106 pixels and the large outline measures
426 × 316 pixels. Their bounding rectangles occupy 2.9% and 43.8% of the
640 × 480 panel. These fractions describe the UI. The experiment does
not measure physical sensor coverage or identify the purpose of the small
brackets. The square outer corners indicate Wide.

![Area display off and on with the 35 mm fixture](images/a7r2-phase-35-control.png)

With ID `0x801a`, both focal lengths still gave ready 1, source 0, selector
2 and frame index −1. The [green boxes at 35 mm](images/a7r2-phase-35-lock.png)
appeared at encoder 17402 for subject 17408. The firmware can draw the
large outline without receiving a phase measurement.

### Firmware checks

1. At `0x4374e6a4` the guest extracts bit 0 from lens info +0x53. The
   intermediate byte at +0x0d becomes descriptor byte +0x0f at
   `0x4398c372`. For ID `0x8019`, `0x4398bd40` resolves the file
   `/lens/VX9109_lensfile.bin`. The decision at `0x43be2674` uses that
   descriptor byte. The type-1 descriptor has protocol `0x0120`.
2. `0x43988dd6` stores the classifier result. State 0 reaches the callback
   at `0x43988d66` with zero. With the request bit set, the kit takes
   state 1. We observed the updater's LF header and parsed lens data in
   memory. LF and PF are distinct inputs.
3. The separate request at `0x4398b570` names `/setting/psd.bin`.
   This file is absent from the unpacked updater and ordinary synthetic
   profile. A locally supplied ILCE-7RM2 settings partition contained a
   0x287000-byte file with a PF header. The read reply at `0x4398b650`
   and comparison at `0x4398896c` now showed `r2 == r3 == 0x4650`.
4. The accepted path at `0x439889b4` invokes `0x437e4758` with 1. The
   store at `0x437e476a` updates `0x4415cc2c`. At `0x437e4a34` the guest
   checks object byte +0x30e and this published byte, then writes the
   result to `0x4415cc31`. The read at `0x4354a420` returned 1. Earlier
   runs took `0x4354b032` and cleared the output instead.

## Where the phase frame stops

The following is a compact trace of a calibrated kit boot. Register values
are recorded before execution at each site.

| PC | Observation |
| --- | --- |
| `0x4354a288` | Scanless decision entered |
| `0x4354a420` | Ready check, r0 = 1 |
| `0x437da4a0` | Window request, r0 = `0x440215ec`, r1 = 1, r3 = 0 |
| `0x437da5b2` | Source read from `0x44023d94`, r3 = 0 |
| `0x437da5f0` | Unavailable path, nine fallback windows |
| `0x4354a4c6` | Selector returned 2 |
| `0x4354a5a0` | Frame index `0xffffffff`, then exit at `0x4354b088` |

The result stayed unavailable through a half-press that settled at 17402
for target 17408. At `0x440215ac`, defocus (+0x1c) and ympc (+0x24) were
both `0x8000`, with zero csum and cpeak. No usable phase measurement was
observed. Selector return 2 here is a window status. It is distinct from
the rejection reasons in E2870.

In 4.01 the source owner at `0x437da430` clears the pointer before polling.
A nonzero word at frame +0x3380 permits a publication at `0x437da45c` or
`0x437da46a`. The consumer checks the index at +0x3388 against −1.
`0x43989874` copies 0x33d4 bytes when a source is available and iterates
0x19c (412) records of 32 bytes. These records occupy 0x3380 bytes.
Their count does not establish a mapping to the advertised 399 AF points.

The capture side did program ZPD. `StartZpdPre` at `0x43713fdc` and
`SetZpdPreOutParams` at `0x43714174` were observed with pattern 0 and bus
value `0xfff82700`. Status at `0x437141c8` was zero. The store at
`0x43b88cce` programmed the following AIF descriptor at `0xfc0982a0`.

```text
fff82700 00000020 000089a0 00000001 ffff7640 00000039 ffff7640 00000012
```

This is an AXI bus value. A direct CPU physical read did not resolve it.
The descriptor alone cannot identify the window producer or justify a DDR
write. The next trace should follow the callback at `0x437e4f10`, which
sets `0x4415cc30`. The firmware registers it via GOT offset `0x6584`
at `0x437d9ea0`. In the calibrated 42M run, `0x437e4a2a` cleared
`0x4415cc30` while `0x4415cc31` became one. The reads at `0x437e4ca8`
returned zero, so `0x437e4caa` skipped the poll. The trace did not reach
the enabling store at `0x437e4f1c`, the schedule check at `0x437e4cfc`
or the poll at `0x437da430`. Follow the event that invokes the callback
before attempting to supply phase measurements.

## Reproduce the comparison

Follow [the optics setup](OPTICS.md#run-the-fixture). Start with the
card-free kit configuration and a normal synthetic NAND. Compile the
[read-only plugin](../tools/a7r2_focus_trace.c) on macOS with this command.
On Linux replace `-undefined dynamic_lookup` with `-fPIC`.

```sh
umask 077
work=$(mktemp -d /tmp/a7r2.XXXXXXXX)
cc -O2 -shared -undefined dynamic_lookup -I qemu/include/qemu \
  tools/a7r2_focus_trace.c $(pkg-config --cflags --libs glib-2.0) \
  -o "$work/focus.so"
```

Add `-plugin "$work/focus.so"` and redirect stderr to a local log.
Trace once with the default lens, then with
`-global a5k-lens.profile-request=on`. The plugin samples frequent sites
and reports transitions at the main decision points. The first 32 samples
and every 128th sample are retained per CPU and site.

For the **optional private control**, use an existing local calibration
file or your own logical 4.01 NAND.BIN. The [fixture builder](../tools/a7r2_phase_fixture.py)
creates a separate emulator image from the updater, adding only the local
PSD to the settings partition. The NAND reader accepts the measured FAT12
geometry and the PSD.BIN short entry. The known header and length checks
are format checks only. Use a new output path in a private directory.
Keep the file, NAND, logs and camera-specific data out of Git.

```sh
unset A7R2_SYNTHETIC
s="$PWD/artifacts/state/synthetic/CX79500_UC2"
python3 tools/a7r2_phase_fixture.py /path/to/local/psd.bin "$work/test.nand"
export A7R2_NAND="$work/test.nand" A7R2_FRAMES="$s/submicro_frames.bin"
export A7R2_LOADER="$s/loader.cpio"
./tools/run_a7r2.sh -icount shift=2,sleep=off \
  -M still-capture=on,lens=ekit,sd-uhs-u3=on,console=ttyAM1 \
  -global a5k-lens.aperture=350 -global a5k-lens.focal-length=16 \
  -global a5k-lens.autofocus=on -global a5k-lens.lens-id=32793 \
  -global a5k-lens.power-zoom=on -global a5k-lens.optics=on \
  -global a5k-lens.profile-request=on -global cxd90014-opd.live-metering=40 \
  -global cxd90014-aif.lv-source=bars -global cxd90014-aif.develop=on \
  -qmp "unix:$work/qmp,server=on,wait=off" \
  -plugin "$work/focus.so" 2>"$work/focus.log"
```

For the area comparison replace the three lens lines from `aperture`
through `optics` above with these options. Keep `profile-request=on`.

```sh
  -global a5k-lens.aperture=350 -global a5k-lens.focal-length=28 \
  -global a5k-lens.autofocus=on -global a5k-lens.lens-id=32816 \
  -global a5k-lens.full-frame=on \
```

Stop QEMU before each restart. Change only `lens-id` to `32794` on the
second run. For the 35 mm control keep `32794` and use `aperture=280`
and `focal-length=35`. Use separate logs. An independent temporary image
stalled twice in stage one before lens initialization and was excluded
from the comparison. No cause was established.

## Offline checks

The [Unicorn replay](../tools/a7r2_scanless_replay.py) checks the exact
image digest before executing either isolated Thumb path. Install Unicorn
2.x in a local environment. No NAND or calibration is needed for these
tests.

```sh
python3 tools/a7r2_scanless_replay.py \
  artifacts/fw/firmware.tar_unpacked/0700_part_image/dev/nflasha3_unpacked_unpacked/av-cam.bin
```

Five window tests cover null input, index −1, valid indices 0 and 27,
and a cleared mode-3 flag. The unavailable cases return 2 and initialize
all nine fallback slots. A valid index reaches the nine-window function
call. The replay stops before that function executes.

A further 29 comparisons start after eligibility and stop before the final
geometric test. With the scale normalized to one, the measured limits are
as follows. Equality is accepted at each quality limit.

| Absolute defocus | Maximum ympc | Minimum cpeak (+0x2c) | Minimum csum (+0x28) |
| --- | --- | --- | --- |
| Below 10 | 153 | 2000 | 6000 |
| 10 to below 12 | 77 | 3000 | 9000 |
| 12 to below 15 | 26 | 4000 | 12000 |

The checks include both signs, per-field overrides and rejection codes
5, 7, 8, 9 and 10. Reaching `0x4354ae0a` means only that the next test
can run. The A6400 note associates the larger minima with cpeak and the
smaller ones with csum. Copying those limits directly would change the
4.01 result.
