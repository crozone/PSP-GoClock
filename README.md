# PSP-GoClock
Plugin (.prx) for Playstation Portable running CFW on OFW 6.60/6.61.
Enables the PSP Go (`05g`) clock/calendar (`slide_plugin`) on 64MB PSP models (PSP-2000/PSP-3000/PSP-E1000).

Tested with ARK-5 CFW on PSP-3000 FW 6.61.

## Preface

The PSP Go (`05g`) includes a built-in clock and calendar overlay that appears when the screen is slid closed in the VSH (XMB menu).
This is enabled by an additional module that is specific to the PSP Go firmware called `slide_plugin.prx`.

`slide_plugin.prx` is loaded by `vshmain.prx`. Sony shipped an identical `vshmain.prx` with the loader logic for `slide_plugin` across all 6.60/6.61 firmware builds on every model. However, non-Go hardware lacks the hall-effect slider sensor (provided by the Bluetooth stack `bsman.prx`), `05g` display capability flags, and `05g` system registry entries that are required to load and trigger the plugin correctly.

This plugin bridges and patches those hardware and registry checks so that `slide_plugin` can be toggled with a button instead of the Go slider. Patches are done in-memory so that the clock/calendar displays correctly without crashing or side-effects.

The PSP-1000 (`01g`) only has 32MB RAM, compared to the 2000/3000/E1000/Go's 64MB. `slide_plugin` itself requires the additional memory, making this patch incompatible with the PSP-1000.

## Installation

* You will need custom firmware installed on your PSP. See the [ARK-5 project](https://github.com/PSP-Arkfive/ARK-5) for details on how to install it.
* Any time `ms0:/` is referenced in these instructions, it means the root of your PSP's Memory Stick.
* Get a copy of `slide_plugin.prx` and `slide_plugin.rco`
  * OPTION A: Download the official PSP Go 6.60 or 6.61 Firmware Update package. Choose the version that aligns with your PSP's currently installed firmware.
    * 6.61 Go is available on Sony's servers [here](http://du01.psp.update.playstation.org/update/psp/image/us/2014_1212_6be8878f475ac5b1a499b95ab2f7d301/EBOOT.PBP).
    * 6.61 Go is available on Archive.org [here](https://archive.org/download/psp_ofw_firmwares/PSP%20Go/661go.PBP).
    * 6.60 Go is available on Archive.org [here](https://archive.org/download/psp_ofw_firmwares/PSP%20Go/660go.PBP).
  * Decrypt and extract the PBP using [pspdecrypt](https://github.com/John-K/pspdecrypt):
  ```bash
  pspdecrypt EBOOT.PBP
  ```
  * The files are located at `./EBOOT/F0/vsh/module/slide_plugin.prx` and `./EBOOT/F0/vsh/module/slide_plugin.rco`
  * OPTION B: Take a real PSP Go running 6.60 or 6.61, mount flash0 over USB, and find the files at `flash0:/vsh/module/slide_plugin.prx` and `flash0:/vsh/module/slide_plugin.rco`. Again, the Go's firmware version must match the PSP's firmare version.

* Copy `goclock.prx`, `slide_plugin.prx`, and `slide_plugin.rco` into `ms0:/seplugins/`
* *(Optional)* Create `ms0:/seplugins/goclock.ini` to customize the plugin behaviour (activation button, birthday, etc). See [Configuration](#Configuration) for reference.
* Edit `ms0:/seplugins/plugins.txt` and add the line:
```
vsh, ms0:/seplugins/goclock.prx, on
```
* See [ARK-5 Plugins](https://github.com/PSP-Arkfive/ARK-5/wiki/Plugin-Management) for more details.
* Restart the PSP (or restart VSH).
* Press the Home key (or whichever activation key is configured) to see the clock appear.

## Configuration

`GoClock` optionally reads `ms0:/seplugins/goclock.ini` at startup.
All keys and button names are case-sensitive.

```ini
# GoClock Configuration

# Activation button or combo (default: HOME)
# UP, RIGHT, DOWN, LEFT, L, LTRIGGER, R, RTRIGGER, TRIANGLE, CIRCLE, CROSS, SQUARE, START, SELECT, HOME, VOLUP, VOLDOWN, NOTE, SCREEN
# Delimit with '+', '|', ',', or spaces (e.g. Button = HOME + L)
Button = HOME

# Replace the L + R Calendar toggle with Sony's unfinished Digital Clock (3-minute countdown timer) widget (default: 0, enabled: 1).
# Note: Pressing R in this mode adds +1 minute to the countdown.
UseExperimentalDigitalWidget = 0

# Set your birthday (1-12 / 1-31, 0 = read system registry)
# Triggers the Happy Birthday greeting overlay on the matching date.
BirthdayMonth = 0
BirthdayDay = 0
```

## Technical details

`GoClock` works by loading before `vshmain.prx` and hooking module start with `sctrlHENSetStartModuleHandler()`.

It uses the module start handler to detect when `vshmain.prx` is about to start, and patches it in-memory first.
`vshmain.prx` is patched so that `vshIsGoModel()` reports `05g` (PSP Go) hardware, and then patches the plugin file path strings so that it loads the `slide_plugin` from `ms0:/seplugins/`.
This causes `vshmain.prx` to organically load `slide_plugin` at boot as if it were on a real PSP Go.

When `slide_plugin` is being started by `vshmain.prx`, we also catch that in the module start hook.
This allows us to patch `slide_plugin`'s imports and replace the implementations to behave like a Go and backfill the missing functionality. Most importantly, we hook `sceBSMan_23E3A9B6`, which is the function that returns the PSP Go's slide state (open/closed).
We can then emulate the slider and trigger it with a button instead.
We also hook `vshImposeGetParam(0x8000000D)` to always return 0, so the plugin thinks that it's always running on an undocked PSP-Go (since the clock doesn't appear when the Go is docked).

Many other instruction level patches are done to fix crashes and remove the need for the PSP Go's specific registry keys.

The stock plugin also writes the following registry keys:
* `/CONFIG/SYSTEM/slide_welcome`
* `/CONFIG/SYSTEM/slide_count`
* `/CONFIG/SYSTEM/first_boot_tick`

The plugin is patched so that no registry keys are written. This prevents Go specific keys from ending up on your PSP, and also stops unnecessary flash writes (since `slide_count` is incremented every time the clock opens).

### Widgets

Sony built `slide_plugin` using widgets as the building blocks. The analogue clock is a widget, the calendar is another.

Looking at the plugin's disassembly, there appears to be 7 different widgets within `slide_plugin`:

| **Widget ID** | **Constructor** | **Description / Behavior** |
| :--- | :--- | :--- |
| **`0`** | `sub_00019C04` | **Calendar** (default `L + R` secondary widget) |
| **`1`** | `sub_0001E048` | **Analog Clock** (default primary widget) |
| **`2`** | `sub_0001A43C` | **Digital Clock and 3-Minute Countdown Timer** (unreleased prototype, pressing `R` adds +1 minute) |
| **`3`** | `sub_0001AF64` | **Wave** (renders only the background wave, always active in background) |
| **`4`** | `sub_0001C190` | **First Boot Welcome Logos** (triggered once when `/CONFIG/SYSTEM/slide_welcome == 0`, we patch it out) |
| **`5`** | `sub_0001B2B0` | **Happy Birthday Message** (triggered when current date matches `/CONFIG/SYSTEM/owner_mob` and `owner_dob`, we patch the birthday from the configuration) |
| **`6`** | `sub_0001703C` | **New Year's Day Message** (triggered on 1st of January) |

#### Prototype digital clock

Widget 2 is an unreleased (prototype) digital clock and countdown egg timer.
It can only be triggered with an assembly level patch and also requires additional patching to prevent it from immediately crashing.

The patches can be enabled by adding `UseExperimentalDigitalWidget = 1` to `goclock.ini`.
It will then replace the calendar widget when you press L + R.

The countdown timer sits in the top right of the screen and automatically starts counting down from 3 minutes.
Pressing R adds an additional minute to the timer. There does not appear to be a way to manually remove minutes.

When the timer reaches zero, an alarm consisting of two short beeps is played and the timer resets to 3 minutes and immediately continues the countdown.

The second feature of this widget is the floating numbers mechanic.
Six numbers drop down and float in the background wave effect.
They gradually drift over to the right until they stop against the far right edge of the screen.
Pressing R launches a single number from the right back to the left, accompanied by a particle effect.

I speculate that this was supposed to be a digital clock, where the current time was displayed by new numbers falling into the wave, with the old stale numbers drifting away.
What remains is likely just debug code to test the effect, and the full feature was never completed.

In the future we may be able to patch widget 2 to be fully functional, based on our best-guess of Sony's original design. This would probably require fully reverse engineering it into C code and then completely replacing it with the fixed version.

## Building

Follow the PSPDEV toolchain [installation steps](https://pspdev.github.io/installation.html).

### For release

```bash
make
```

### For debug

```bash
make debug
```

* Debug builds enable `Kprintf` based log output.

* Use [libkprintf](https://github.com/Linblow/libkprintf) to enable `Kprintf` logging output in PSPLink.

## Disclaimer

As always, the software is provided as-is without warranties of any kind, or claims of fitness for a particular purpose.
I take no responsibility for any damage caused to your hardware. Be safe and always check your work.

