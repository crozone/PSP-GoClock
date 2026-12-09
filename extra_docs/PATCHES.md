# `slide_plugin.prx` Flow Diagram and Patches

```mermaid
flowchart TD
    %% Stage 1: Module Load and VSH Hijack
    A["vsh_module starts<br/>(patch_vsh_module runs)"] --> B["vsh_module path and model patches<br/> flash0:/vsh/{module,resource}/slide_plugin.* -> ms0:/seplugins/<br/> +0x6F84 vshIsGoModel() -> jr ra; li v0, 1"]
    B --> C["vshmain organically loads slide_plugin.prx + .rco<br/>(patch_slide_plugin runs on slide_plugin_module)"]

    %% Outer Border Grouping patches for slider_plugin
    subgraph SLIDEPLUGINPATCHES ["slide_plugin.prx Patch and Syscall Hook Flow"]
        direction TB

        %% Polling Loop Entry
        D["sub_00009304 (PAF periodic slider poll tick)"] --> N_9338

        N_9338{"+0x9338 (PRESERVED)<br/>scePaf_ED83BBCF() != NULL?<br/>(paf::Framework::Instance check)"}
        N_9338 -- "NULL -> wait" --> Z1["Exit timer tick"]
        N_9338 -- "Ready" --> H{"sceBSMan_23E3A9B6() syscall hook<br/>(hook_bsman_slide simple button state machine)"}

        H -- "Returns -1 (OPEN / CLOSING)" --> S_OPEN["State: Open (XMB active)"]
        H -- "Returns 0 (CLOSED / OPENING)" --> S_CLOSED["State: Closed (Overlay active)"]

        S_OPEN --> N1
        S_CLOSED --> N1

        %% Common Guard Chain
        N1{"+0x93F4 and +0x9404 (PRESERVED)<br/>scePaf_FF03BCD5(0/1) == 0?<br/>(Dialog / OSK active guard)"}
        N1 -- "Dialog active -> wait" --> Z1
        N1 -- "Clear" --> P_VSHBRIDGE

        P_VSHBRIDGE["HOOK sceVshBridge_639C3CB3 (hook_vshbridge_getparam)<br/>Returns 0 for 05g external TV-out / cradle query 0x8000000D<br/>forwards all other queries to firmware"]
        P_VSHBRIDGE --> N_9430

        N_9430{"+0x9430 (PRESERVED)<br/>80(\$s0) == -1?<br/>(Prevents opening over active XMB sub-plugins)"}
        N_9430 -- "Sub-plugin open -> wait" --> Z1
        N_9430 -- "Idle XMB (-1)" --> N4

        N4{"+0x9438..+0x952C (PRESERVED)<br/>scePaf_FCF265D8 IsAnimating checks<br/>(waits for XMB icons and PAF pages to settle)"}
        N4 -- "Animating -> wait" --> Z1
        N4 -- "Settled" --> P_CLOSEACTION{"+0x1B876A Close Action Byte<br/>PATCHED = 0 (Force Clock/Calendar)"}

        %% Open Clock Path
        P_CLOSEACTION -- "CLOSED / OPENING (0)" --> O["Open Overlay (sub_00016F18 / sub_00016B94)"]
        O --> P_REG["PATCH +0x9A48..+0x9A4C (jr \$ra; move v0, zr)<br/>Stubs central registry writer so no flash1 writes occur"]
        P_REG --> P_WELCOME["PATCH +0xC4C8..+0xC4CC (jr ra; li v0, 1)<br/>Skips Widget 4 first-boot welcome animation in RAM"]
        P_WELCOME --> P_BDAY["OPTIONAL PATCH +0xC44C / +0xC458<br/>Overrides owner_mob and owner_dob getters<br/>to trigger Widget 5 (Happy Birthday) on match"]
        P_BDAY --> W_ACTIVE["Active Widget:<br/> Widget 1: Analog Clock (default)<br/> Widget 0: Calendar (L + R toggle)<br/> Optional Widget 2: Digital Clock (+0x16398 = 2,<br/>  with +0x25A60 particle emitter stubbed)"]

        %% Close Clock Path
        P_CLOSEACTION -- "OPEN / CLOSING (-1)" --> T["Close Overlay -> Restore XMB"]
    end

    C --> D
```

## Patch Reference

> I slipped and flipped that lever, you see... It didn't cause you any trouble, by chance?
>
> &mdash; Trusty Patches

| **Module + Offset / Import** | **Original Value / Instruction** | **Mask** | **Patched Value / Instruction** | **Fix description** |
|---|---|---|---|---|
| **`vsh_module` `+0x4367C`** | `"flash0:/vsh/module/slide_plugin.prx"` | Exact match | `"ms0:/seplugins/slide_plugin.prx"` | `slide_plugin.prx` does not exist on non-Go `flash0:`. Redirects module load path to Memory Stick. |
| **`vsh_module` `+0x43008`** | `"flash0:/vsh/resource/slide_plugin.rco"` | Exact match | `"ms0:/seplugins/slide_plugin.rco"` | `slide_plugin.rco` does not exist on non-Go `flash0:`. Redirects resource load path to Memory Stick. |
| **`vsh_module` `+0x6F84`** | `0x3C020000` (`lui $v0, ...`) | `0xFFFF0000` | `0x03E00008` (`jr $ra`) | `vsh_642A477E` (`vshIsGoModel`) returns `0` on non-Go, skipping `slide_plugin` startup. Relocated `lui` immediate masked, forces return of `1`. |
| **`vsh_module` `+0x6F88`** | `0x8C440000` (`lw $a0, ...($v0)`) | `0xFFFF0000` | `0x24020001` (`li $v0, 1`) | Relocated `lw` immediate masked, delay slot setting `vshIsGoModel` return value to `1`. |
| **`slide_plugin` `sceBSMan` stub** | Unresolved weak import (`0x23E3A9B6`) | N/A | `0x03E00008` (`jr $ra`) + `syscall` | `bsman.prx` is absent on non-Go (returns `0x8002013A`). Hooks stub via `hook_bsman_slide` button state machine (`0` = closed/opening, `-1` = open/closing). |
| **`slide_plugin` `sceVshBridge` stub** | `0x639C3CB3` (`vshImposeGetParam`) | N/A | `0x03E00008` (`jr $ra`) + `syscall` | Parameter `0x8000000D` (05g TV-out/cradle dock status) is unsupported on non-Go, returning an error that aborts transitions. `hook_vshbridge_getparam` returns `0` for `0x8000000D` and forwards other IDs. |
| **`slide_plugin` `+0x9A48`** | `0x27BDFED0` (`addiu $sp, $sp, -304`) | `0xFFFFFFFF` | `0x03E00008` (`jr $ra`) | `sub_00009A48` writes `slide_welcome`, `slide_count`, and `first_boot_tick` to `flash1`. Stubs writer to prevent `flash1` registry writes. |
| **`slide_plugin` `+0x9A4C`** | `0xAFB00120` (`sw $s0, 288($sp)`) | `0xFFFFFFFF` | `0x00001021` (`move $v0, $zr`) | Delay slot returning `0` (success) for stubbed registry writes. |
| **`slide_plugin` `+0xC44C`** | `0x3C03001C` (`lui $v1, 0x1C`) | `0xFFFF0000` | `0x03E00008` (`jr $ra`) | [`BirthdayMonth = 1..12`]: `/CONFIG/SYSTEM/owner_mob` is absent on non-Go. Relocated `lui` masked, overrides `sub_0000C44C`. |
| **`slide_plugin` `+0xC450`** | `0x03E00008` (`jr $ra`) | `0xFFFFFFFF` | `0x24020000 \| month` (`li $v0, month`) | Delay slot returning configured birthday month (`1..12`) to trigger Widget `5` (Happy Birthday). |
| **`slide_plugin` `+0xC458`** | `0x3C03001C` (`lui $v1, 0x1C`) | `0xFFFF0000` | `0x03E00008` (`jr $ra`) | [`BirthdayDay = 1..31`]: `/CONFIG/SYSTEM/owner_dob` is absent on non-Go. Relocated `lui` masked, overrides `sub_0000C458`. |
| **`slide_plugin` `+0xC45C`** | `0x03E00008` (`jr $ra`) | `0xFFFFFFFF` | `0x24020000 \| day` (`li $v0, day`) | Delay slot returning configured birthday day (`1..31`) to trigger Widget `5` (Happy Birthday). |
| **`slide_plugin` `+0xC4C8`** | `0x3C03001C` (`lui $v1, 0x1C`) | `0xFFFF0000` | `0x03E00008` (`jr $ra`) | `sub_0000C4C8` reads `/CONFIG/SYSTEM/slide_welcome`, returning `0` when missing and replaying first-boot welcome logos on every open. Relocated `lui` masked, skips Widget `4`. |
| **`slide_plugin` `+0xC4CC`** | `0x3C04001C` (`lui $a0, 0x1C`) | `0xFFFF0000` | `0x24020001` (`li $v0, 1`) | Relocated `lui` masked, delay slot returning `1` (welcome animation already shown). |
| **`slide_plugin` `+0x16398`** | `0x00002821` (`move $a1, $zr`) | `0xFFFFFFFF` | `0x24050002` (`li $a1, 2`) | [`UseExperimentalDigitalWidget = 1`]: switches `L + R` toggle from Calendar (`0`) to Sony's unfinished Digital Clock / Countdown (`2`). |
| **`slide_plugin` `+0x25A60`** | `0x27BDFF80` (`addiu $sp, $sp, -128`) | `0xFFFFFFFF` | `0x03E00008` (`jr $ra`) | stubs out Widget `2` timer particle emitter (`sub_00025A60`) to prevent heap buffer overrun after ~3 seconds. |
| **`slide_plugin` `+0x25A64`** | `0xAFBF006C` (`sw $ra, 108($sp)`) | `0xFFFFFFFF` | `0x00000000` (`nop`) | Delay slot for Digital Clock particle emitter stub. |
| **`slide_plugin` `+0x1B876A`** | `0x00` or `0x01` (`u8`) | `<= 1` | `0x00` | Initialized to `1` (`Turn Off Display`) because non-Go never sends the 05g System Settings callback. Forces `0` (`Standard` Clock/Calendar overlay) so closing opens the clock instead of sleep mode. |
