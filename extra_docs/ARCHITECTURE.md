# PSP-GoClock Architecture

This is the high level overview of how `slide_plugin` gets loaded on the PSP with the help of the GoClock plugin.

## Module Diagram

```mermaid
flowchart TB
    %% Styling
    classDef user fill:#EFF6FF,stroke:#2563EB,stroke-width:1.5px,color:#1E3A8A
    classDef kernel fill:#ECFDF5,stroke:#059669,stroke-width:1.5px,color:#064E3B
    classDef target fill:#FEF3C7,stroke:#D97706,stroke-width:1.5px,color:#78350F
    classDef hw fill:#F3F4F6,stroke:#374151,stroke-width:1.5px,color:#111827

    %% =========================================================================
    %% LAYER 1: USER MODE (VSH SHELL, FRAMEWORK and CLOCK OVERLAY)
    %% =========================================================================
    subgraph L1["1. USER MODE: VSH Shell, PAF Framework and PSP Go Clock Overlay"]
        direction TB

        subgraph L1_TOP["XMB Shell and UI Framework"]
            direction LR
            VSH["<b>vsh/module/vshmain.prx (vsh_module)</b><br/><i>Primary XMB Shell</i><br/> Patched vsh_642A477E (+0x6F84) -> returns 1 (05g)<br/> Patched string paths -> ms0:/seplugins/slide_plugin.*<br/> Loads PRX + RCO into PAF at VSH boot"]:::user

            PAF["<b>vsh/module/paf.prx (scePaf_Module)</b><br/><i>PlayStation Application Framework</i><br/> Initializes slide_plugin_module and slide_plugin.rco<br/> Dispatches periodic slider poll tick (sub_00009304)"]:::user
        end

        subgraph L1_BOT["PSP Go Slide-Closed Clock Overlay and Patched Import Stubs"]
            direction LR
            SLIDE["<b>ms0:/seplugins/slide_plugin.prx (slide_plugin_module)</b><br/><i>PSP Go (05g) Clock and Calendar Overlay</i><br/> Import stubs patched in-place to jump to GoClock syscalls<br/> +0x1B876A = 0 (Clock/Calendar policy, not Sleep)<br/> +0x9A48 stubbed (blocks flash1 registry writes)<br/> +0xC4C8 = 1 (skips first-boot welcome animation)<br/> Optional +0xC44C/+0xC458 birthday and +0x16398/+0x25A60 Digital Clock"]:::target

            BSMAN["<b>kd/bsman.prx (sceBSMan absent on 02g-09g)</b><br/><i>PSP Go Bluetooth Stack (Weak Import 0x23E3A9B6)</i><br/> Not present on non-Go firmware, import stub<br/> inside slide_plugin is redirected to hook_bsman_slide()"]:::hw
        end
    end

    %% =========================================================================
    %% LAYER 2: KERNEL MODE GOCLOCK PLUGIN, VSH BRIDGE and CONTROLLER DRIVER
    %% =========================================================================
    subgraph L2["2. KERNEL MODE: GoClock Plugin, VSH Bridge and Controller Driver"]
        direction LR
        GOCLOCK["<b>ms0:/seplugins/goclock.prx (GoClock)</b><br/><i>Kernel VSH Plugin (sctrlHENSetStartModuleHandler)</i><br/> Parses ms0:/seplugins/goclock.ini at module_start<br/> Patches vsh_module and slide_plugin_module in RAM<br/> Hosts hook_bsman_slide() and hook_vshbridge_getparam()"]:::target

        VSHBRIDGE["<b>vsh/module/vshbridge.prx (sceVshBridge_Driver)</b><br/><i>VSH Kernel Bridge</i><br/> sceVshBridge_639C3CB3 (vshImposeGetParam)<br/> Handles standard impose parameter queries<br/> Lacks 05g docked/TV-out param 0x8000000D on 02g-09g"]:::kernel

        CTRL["<b>kd/ctrl.prx (sceController_Service)</b><br/><i>Button Input Driver</i><br/> sceCtrlPeekBufferPositive<br/> Polled inside hook_bsman_slide on each 40 ms tick"]:::kernel
    end

    %% =========================================================================
    %% CLEAN CONNECTIONS
    %% =========================================================================
    VSH -- "1. Loads PRX + RCO" --> PAF
    PAF -- "2. Ticks Slider Poll\n(sub_00009304)" --> SLIDE

    GOCLOCK -- "Patches Model\nand Paths" --> VSH
    GOCLOCK -- "Patches RAM\nand Import Stubs" --> SLIDE

    SLIDE -. "Original weak call sceBSMan_23E3A9B6\n(bypassed via jr \$ra + syscall stub)" .-> BSMAN
    SLIDE -- "Patched sceBSMan_23E3A9B6 Stub\n-> hook_bsman_slide()" --> GOCLOCK
    SLIDE -- "Patched sceVshBridge_639C3CB3 Stub\n-> hook_vshbridge_getparam()" --> GOCLOCK

    GOCLOCK -- "Polls Activation\nButton / Combo" --> CTRL
    GOCLOCK -. "Forwards all calls\nexcept 0x8000000D" .-> VSHBRIDGE
```

