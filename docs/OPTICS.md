# Lens, exposure and colour on the ILCE-7RM2

Firmware 4.01 drives the lens motor, changes exposure and draws the focus UI.
The emulator supplies a lens, a contrast surface, metering statistics and
colour pixels. The green AF-S boxes below came from **contrast autofocus**.
[The separate PDAF investigation](PDAF.md) tracks the camera's phase path.

| AF-S after half-press | DMF at 3.3× | DMF at 8.1× |
| --- | --- | --- |
| ![Green AF-S boxes](images/a7r2-af-s-lock.png) | ![DMF first step](images/a7r2-dmf-33.png) | ![DMF second step](images/a7r2-dmf-81.png) |

## Run the fixture

Follow [Build](BUILD.md) and [Prepare](RUN.md#unpack-and-prepare) first.
Use a clean QEMU 10.1.0 build with both patches from this revision. The
UART receive timeout is part of the A7R II patch. Start from the project
root with a disposable UC2 profile. Close other instances using that card.
Use a private QMP socket and keep the first terminal open.

```sh
umask 077
work=$(mktemp -d /tmp/a7r2.XXXXXXXX)
echo "$work/qmp"
A7R2_SYNTHETIC=CX79500_UC2 ./tools/run_a7r2.sh -icount shift=2,sleep=off \
  -M still-capture=on,lens=ekit,sd-uhs-u3=on,console=ttyAM1 \
  -global a5k-lens.aperture=280 -global a5k-lens.focal-length=35 \
  -global a5k-lens.autofocus=on -global a5k-lens.lens-id=32794 \
  -global a5k-lens.full-frame=on -global a5k-lens.profile-request=on \
  -global cxd90014-aif.lv-source=bars \
  -global cxd90014-opd.live-metering=40 -global cxd90014-aif.develop=on \
  -qmp "unix:$work/qmp,server=on,wait=off"
```

This selects a synthetic 35 mm F2.8 lens and mounts the profile's SD card.
If prompted, press Enter to create the media database.
Contrast AF, metering and colour run from updater inputs. The separate
[area display comparison](PDAF.md#lens-id-and-the-area-display) uses a
private calibration file. For the 16 mm kit, set aperture to `350`, focal
length to `16` and lens ID to `32793`. Remove the full-frame and profile
request flags and add `-global a5k-lens.power-zoom=on -global a5k-lens.optics=on`.
The screenshots used a card-free boot. To reproduce that setup run the
following in a subshell, then use the same launcher command **without**
the inline `A7R2_SYNTHETIC=CX79500_UC2` assignment.

```sh
unset A7R2_SYNTHETIC
s="$PWD/artifacts/state/synthetic/CX79500_UC2"
work=$(mktemp -d /tmp/a7r2.XXXXXXXX)
cp "$s/a7r2.nand" "$work/test.nand"
export A7R2_NAND="$work/test.nand" A7R2_FRAMES="$s/submicro_frames.bin"
export A7R2_LOADER="$s/loader.cpio"
```

Wait for the complete shooting screen. In a second terminal set
`A7R2_QMP` to the socket path printed above with
`export A7R2_QMP=/tmp/a7r2.XXXXXXXX/qmp`, replacing the example directory.
Use the [QMP helper](../tools/a7r2_optics.py) to read state or change one input.
Each invocation prints a snapshot. Poll again after the camera settles.
Release the half shutter before going back into the menu.

```sh
python3 tools/a7r2_optics.py --subject 17408 --half down
python3 tools/a7r2_optics.py
python3 tools/a7r2_optics.py --half up
```

On the UC2 setup, select **Focus Mode** on camera menu page 3, item 4.
In Continuous AF, hold the same half-press while switching the subject
to `19000` and back. In DMF, wait for AF-S lock, then turn the ring.
In MF the ring also works without half-press. Turn on MF Assist for the
magnifier. Use the centre button for the second magnification.

```sh
python3 tools/a7r2_optics.py --half down
python3 tools/a7r2_optics.py --subject 19000
python3 tools/a7r2_optics.py --subject 17408
python3 tools/a7r2_optics.py --half up

# In DMF, wait for lock between these commands.
python3 tools/a7r2_optics.py --half down
python3 tools/a7r2_optics.py --ring 2 --seconds 0.6
python3 tools/a7r2_optics.py --half up
```

## What the focus tests establish

| Mode | Input and observed response |
| --- | --- |
| AF-S | With the 16 mm kit fixture, the camera stopped at encoder 17402 for a subject at 17408. It displayed green boxes, 1/60, F3.5 and ISO 250. |
| AF-C | With one half-press, a [step to 19000](images/a7r2-af-c-far.png) gave a sample at 18938. A [return to 17408](images/a7r2-af-c-return.png) gave 17346. These are snapshots. Another sample missed by 338 units. The camera kept adjusting. |
| DMF | After a lock at 17402 a ring turn moved the encoder to 17722. The camera requested both magnifications. |
| MF | Opposite ring turns moved the encoder from 17015 to 17375 and back to 17095. |

The AFE model evaluates 27 contrast windows at `0xf3021000` with status
at `0xf3020850`. Use `--subject 17408 --subject-right 19000 --split 50`
for two depths or `--split 0` for one. Depth is in encoder units. The
fixture does not render optical blur. During MF assist the camera switches
from channel 3 to channel 1. The display crops the last complete colour
frame around the centre. Moving the focus box does not yet pan that crop.

The E-mount model runs UART1 at 48 MHz input clock. It defers delivery of
the periodic type-1 DMA prefix until the tail is ready and leaves the
remaining bytes for the PL011 FIFO. This fixed a split block 06 and a
disconnect around exchange 239. A subsequent run exceeded 4,500 exchanges.
The 4.01 Info1 and Info2 masks were `0x7fff` and `0x3f`. Unknown extra
fields only reserve space. No phase values are synthesized in those fields.

## Metering and exposure

In P mode release the shutter, then issue the following one at a time.
Keep the camera running between readings.

```sh
python3 tools/a7r2_optics.py --live-metering 150
python3 tools/a7r2_optics.py --live-metering 15
python3 tools/a7r2_optics.py --live-metering 40
```

| Sample | Bright | Just after dimming | Same light after AE |
| --- | --- | --- | --- |
| Panel | ![Bright](images/a7r2-ae-bright.png) | ![Dimming](images/a7r2-ae-dim.png) | ![Recovered](images/a7r2-ae-recovery.png) |
| Light input | 150 | 15 | 15 |
| Relative sensor exposure × 1000 | 306 | 432 | 2568 |
| First OPD cell | `0xdee3` | `0x1cd8` | `0xbb0c` |
| RGB at (320, 405) | 190, 209, 169 | 50, 64, 38 | 179, 198, 160 |

The display changed from 1/80 F4.5 to 1/60 F3.5. Returning the input to 40
gave 1269 and `0xf67c`. The changing pixel at a constant dim input is the
visible result of the feedback loop.

OPD takes 8 × 8 samples per zone across 99 zones and up to eight separate
windows. It uses the source before development, lens transmission and the
delayed sensor exposure. At completion, the resulting light scale divided
by 40 sets the next linear exposure multiplier. A zero input disables this
dynamic model. The existing fixed `live-grid` option remains available.

The P2S model recognizes DFE0 packets starting with `81 70 81 00 00`,
byte 5 equal to `6c` or `8c`, byte 6 equal to 0 or 1 and byte 7 equal to
`10`. It uses shutter at +12 and analog gain at +36. The 1500/1300-line
periods, reference gain `0x916` and two-update delay are approximations.
The exposure numbers do not measure physical ISO or dynamic range.

## Colour and picture profiles

With `develop=on`, AIF and JPEG share `still-source` (bars or a local
P6/P5 file). RAW and metering retain the input samples. The model converts
sRGB to linear 12-bit values, applies relative exposure, white balance and
a signed Q10 colour matrix, then interpolates the active 96-point tone curve.
The six groups of 16 intervals have widths 8, 8, 16, 32, 64 and 128.
Invalid curves fall back to sRGB. Registers are sampled once per frame.

| 4.01 bank | Address | Observation |
| --- | --- | --- |
| White balance | `0xf3011900` | RGB triplets 774/256/417 and 755/256/454 in the two profile runs |
| Matrix | `0xf301550c` | One sample had rows (1243, −205, −15), (−31, 1209, −154), (47, −47, 1024) |
| Gamma | `0xf3015300` | Active in both experiments. The corresponding F321 bank did not track the profile change. |

AIF writes the firmware's luminance buffer and retains up to four RGB
frames. VPH checks the address, size, pitch and luma before displaying a
matching frame. The 1024 × 382 half-press surface has pitch 1152.

The two screenshots below came from separate QEMU runs with an experimental
PP7 menu overlay. This release includes the colour model and measured
results. The stock menu does not offer that S-Log3 preset. To exercise
the colour pipeline without the overlay, run the ISP test below. It changes
the white balance, matrix and tone curve and checks the resulting luma.

| Profile | First four Gamma samples | Last | RGB at (20,405) | RGB at (625,405) |
| --- | --- | --- | --- | --- |
| Standard | 15, 30, 47, 67 | 1023 | — | — |
| [S-Log2](images/a7r2-develop-slog2.png) | 38, 68, 94, 116 | 918 | 11, 9, 5 | 229, 229, 208 |
| [S-Log3 Cine](images/a7r2-develop-slog3-cine.png) | 132, 193, 233, 262 | 803 | 39, 29, 21 | 200, 199, 181 |

Both experiments ran without a lens. Exposure and white balance could also
change between boots. The comparison demonstrates that the synthetic
preview responds to the selected profile. Colour accuracy, S-Log3 movie
pixels and support on a physical camera remain unverified.

## Prior work and regression checks

The [A5000 focus notes](https://github.com/Oein/a5000-emulator/tree/05742f1b2e236e271f1829902358b9be7ec45182/docs/RE/focus)
and the same revision's lens, GPIO, AFE and CamCore models supplied the
starting point. The [E-mount message 08 notes](https://github.com/weiziqian/E-mount-protocol-RE/blob/1680204c8ad3cf26db8458785a6064284fdb7109/docs/msg_0x08.md)
help distinguish measured fields from lens-specific assumptions. See the
[PDAF comparison](PDAF.md) for the A6400, A7R IIIA and A7C checks.

```sh
python3 -B tests/test_a7r2_frontend.py Board.test_isp_development Board.test_live_metering Board.test_afe_contrast_windows
python3 -B tests/test_a7r2_optics.py
```
