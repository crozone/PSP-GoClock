/* PSP-GoClock
 *
 * Enable the PSP Go (05g) clock and calendar feature that usually appears
 * when the Go's slide is closed.
 *
 * This requires the PSP Go slide plugin to be copied from the Go's 6.61
 * specific firmware (661go) onto the Memory Stick:
 *   /F0/vsh/module/slide_plugin.prx -> ms0:/seplugins/slide_plugin.prx
 *   /F0/vsh/module/slide_plugin.rco -> ms0:/seplugins/slide_plugin.rco
 *
 * The configuration file should be placed at ms0:/seplugins/goclock.ini.
 *
 * Operation:
 * This plugin is loaded by CFW before vsh_module starts, so it can catch vsh_module
 * loading and patch its strings in-memory to make it load slide_plugin from the memory stick.
 *
 * Then, we catch slide_plugin loading, and patch it in-memory to apply various fixes
 * and tweaks to make it work well on non-Go.
 *
 * Ryan Crosby 2026
 */

#include <pspsdk.h>
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspsysclib.h>
#include <systemctrl.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>

// Set by Makefile
#ifndef VERSION
#define VERSION "dev"
#endif

#ifdef DEBUG
#define DEBUG_PRINT(...) Kprintf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...) \
    do                   \
    {                    \
    } while (0)
#endif

PSP_MODULE_INFO("GoClock", PSP_MODULE_KERNEL, 1, 0);

#define SYSCALL_OPCODE 0x0000000C
#define MAKE_SYSCALL(a, f) _sw(SYSCALL_OPCODE | (((unsigned int)(f) & 0x03ffffff) << 6), a)

typedef struct
{
    const char *name;
    unsigned short version;
    unsigned short attribute;
    unsigned char entLen;
    unsigned char varCount;
    unsigned short funcCount;
    unsigned int *fnids;
    unsigned int *funcs;
    unsigned int *vnids;
    unsigned int *vars;
} PspModuleImport;

static bool g_vsh_patched = false;
static bool g_slide_patched = false;

/* Configurable settings (loaded from goclock.ini) */
static u32 g_activation_buttons = PSP_CTRL_HOME;
static bool g_use_digital_widget = false;
static int g_birthday_month = 0; /* 1..12, 0 = use system registry */
static int g_birthday_day = 0;   /* 1..31, 0 = use system registry */

/* Original sceVshBridgeGetParam function (before we hook it)*/
static int (*g_orig_vshbridge_639C3CB3)(u32 value) = NULL;
static STMOD_HANDLER g_prev_handler = NULL;

/* For module unload to undo patches and unhook stubs */
static u32 g_bsman_stub_addr = 0;
static u32 g_bsman_original_insr[2] = {0, 0};
static u32 g_vshbridge_stub_addr = 0;
static u32 g_vshbridge_original_insr[2] = {0, 0};

/* Predeclarations */
static u32 parse_button_token(const char *token_str, size_t length);
static u32 parse_button_mask(const char *value);
static void load_config(void);
static PspModuleImport *find_import_lib(SceModule *module, const char *library);
static unsigned int find_import_bynid(SceModule *module, const char *library, unsigned int nid);
static int hook_import_bynid_syscall(SceModule *module, const char *library, unsigned int nid, void *function, u32 *saved_stub_addr, u32 original_insr[2]);
static void unhook_import_stub(u32 stub, const u32 original_insr[2]);

int hook_bsman_slide(void);
int hook_vshbridge_getparam(u32 value);
static bool patch_vsh_module(SceModule *mod);
static bool patch_slide_plugin(SceModule *mod);
static int on_module_start(SceModule *mod);
int module_start(SceSize args, void *argp);
int module_stop(SceSize args, void *argp);

static u32 parse_button_token(const char *token_str, size_t length)
{
    static const struct
    {
        const char *name;
        u32 mask;
    } button_mappings[] = {
        {"UP", PSP_CTRL_UP},
        {"RIGHT", PSP_CTRL_RIGHT},
        {"DOWN", PSP_CTRL_DOWN},
        {"LEFT", PSP_CTRL_LEFT},
        {"L", PSP_CTRL_LTRIGGER},
        {"LTRIGGER", PSP_CTRL_LTRIGGER},
        {"R", PSP_CTRL_RTRIGGER},
        {"RTRIGGER", PSP_CTRL_RTRIGGER},
        {"TRIANGLE", PSP_CTRL_TRIANGLE},
        {"CIRCLE", PSP_CTRL_CIRCLE},
        {"CROSS", PSP_CTRL_CROSS},
        {"SQUARE", PSP_CTRL_SQUARE},
        {"START", PSP_CTRL_START},
        {"SELECT", PSP_CTRL_SELECT},
        {"HOME", PSP_CTRL_HOME},
        {"VOLUP", PSP_CTRL_VOLUP},
        {"VOLDOWN", PSP_CTRL_VOLDOWN},
        {"NOTE", PSP_CTRL_NOTE},
        {"SCREEN", PSP_CTRL_SCREEN},
    };

    for (size_t i = 0; i < sizeof(button_mappings) / sizeof(button_mappings[0]); i++)
    {
        if (strlen(button_mappings[i].name) == length && memcmp(token_str, button_mappings[i].name, length) == 0)
        {
            return button_mappings[i].mask;
        }
    }

    return 0;
}

static u32 parse_button_mask(const char *value)
{
    static const char delimiters[] = "+|, \t";
    u32 mask = 0;

    while (*value)
    {
        value += strspn(value, delimiters);

        size_t token_length = strcspn(value, delimiters);
        if (token_length > 0)
        {
            mask |= parse_button_token(value, token_length);
            value += token_length;
        }
    }

    return mask;
}

static void load_config(void)
{
    const char *config_path = "ms0:/seplugins/goclock.ini";
    SceUID fd = sceIoOpen(config_path, PSP_O_RDONLY, 0);
    if (fd < 0)
    {
        DEBUG_PRINT("[GoClock] No config found, using defaults (Button=0x%08lX)\n", g_activation_buttons);
        return;
    }

    char read_buffer[1024];
    int chars_read = sceIoRead(fd, read_buffer, sizeof(read_buffer) - 1);
    sceIoClose(fd);
    if (chars_read <= 0)
    {
        DEBUG_PRINT("[GoClock] Empty or unreadable config at %s\n", config_path);
        return;
    }

    read_buffer[chars_read] = '\0';

    char *current_line = read_buffer;
    while (*current_line)
    {
        char *next_line = current_line;
        while (*next_line && *next_line != '\n' && *next_line != '\r')
        {
            next_line++;
        }
        if (*next_line)
        {
            *next_line++ = '\0';
        }

        /* Ignore leading whitespace */
        while (*current_line == ' ' || *current_line == '\t')
        {
            current_line++;
        }

        if (*current_line != '\0' && *current_line != '#' && *current_line != ';')
        {
            char *eq_position = strchr(current_line, '=');
            if (eq_position)
            {
                *eq_position = '\0';
                char *key = current_line;
                char *value = eq_position + 1;

                char *key_end = eq_position - 1;
                while (key_end >= key && (*key_end == ' ' || *key_end == '\t'))
                {
                    *key_end-- = '\0';
                }

                char *comment = strpbrk(value, "#;");
                if (comment)
                {
                    *comment = '\0';
                }

                if (strcmp(key, "Button") == 0)
                {
                    u32 parsed = parse_button_mask(value);
                    if (parsed != 0)
                    {
                        g_activation_buttons = parsed;
                    }
                }
                else if (strcmp(key, "UseExperimentalDigitalWidget") == 0)
                {
                    g_use_digital_widget = (strtol(value, NULL, 10) != 0);
                }
                else if (strcmp(key, "BirthdayMonth") == 0)
                {
                    int v = (int)strtol(value, NULL, 10);
                    if (v >= 1 && v <= 12)
                    {
                        g_birthday_month = v;
                    }
                }
                else if (strcmp(key, "BirthdayDay") == 0)
                {
                    int v = (int)strtol(value, NULL, 10);
                    if (v >= 1 && v <= 31)
                    {
                        g_birthday_day = v;
                    }
                }
            }
        }

        current_line = next_line;
    }

    DEBUG_PRINT("[GoClock] Loaded %s: Button=0x%08lX, DigitalWidget=%d, Birthday=XXXX-%02d-%02d\n",
        config_path, g_activation_buttons, g_use_digital_widget, g_birthday_month, g_birthday_day);
}

/* Loops through the module import stub table to find the given import module */
static PspModuleImport *find_import_lib(SceModule *module, const char *library)
{
    PspModuleImport *result = NULL;
    if (module && library)
    {
        unsigned int offset = 0;
        while (offset < module->stub_size)
        {
            result = (PspModuleImport *)((u32)(module->stub_top) + offset);
            if (result->name && strcmp(result->name, library) == 0)
            {
                break;
            }
            offset += result->entLen * 4;
        }
        if (offset == module->stub_size)
        {
            result = NULL;
        }
    }
    return result;
}

static unsigned int find_import_bynid(SceModule *module, const char *library, unsigned int nid)
{
    unsigned int result = 0;
    PspModuleImport *import = find_import_lib(module, library);
    if (import)
    {
        for (unsigned int i = 0; i < import->funcCount; i++)
        {
            if (import->fnids[i] == nid)
            {
                result = (unsigned int)&import->funcs[i * 2];
                break;
            }
        }
    }
    return result;
}

static int hook_import_bynid_syscall(
    SceModule *module,
    const char *library,
    unsigned int nid,
    void *function, u32 *saved_stub_addr,
    u32 original_insr[2])
{
    unsigned int stub = find_import_bynid(module, library, nid);
    if (!stub)
    {
        return -1;
    }

    int sysnum = sceKernelQuerySystemCall(function);
    if (sysnum < 0)
    {
        return -2;
    }

    /* Save the stub address and instructions so that we can undo the patch later during module stop */
    if (saved_stub_addr && original_insr)
    {
        *saved_stub_addr = stub;
        original_insr[0] = *(unsigned int *)(stub);
        original_insr[1] = *(unsigned int *)(stub + 4);
    }

    /* Patch the import stub trampoline. */
    /* Our syscall patch in the delay slot runs first, then the jump return executes. */
    *(unsigned int *)(stub) = 0x03E00008; /* jr $ra */
    MAKE_SYSCALL(stub + 4, sysnum);

    sceKernelDcacheWritebackInvalidateRange((const void *)stub, 8);
    sceKernelIcacheInvalidateRange((const void *)stub, 8);

    return 0;
}

static void unhook_import_stub(u32 stub, const u32 original_insr[2])
{
    if (!stub)
    {
        return;
    }

    *(unsigned int *)(stub) = original_insr[0];
    *(unsigned int *)(stub + 4) = original_insr[1];

    sceKernelDcacheWritebackInvalidateRange((const void *)stub, 8);
    sceKernelIcacheInvalidateRange((const void *)stub, 8);
}

/* Handles the slide query and answers it by checking the button state for the slide trigger.
 * Returns 0 for slide closed (show the clock) and -1 for slide open (normal mode, show the XMB)
 */
int hook_bsman_slide(void)
{
    /* SLIDE_OPEN -> SLIDE_CLOSING -> SLIDE_CLOSED -> SLIDE_OPENING -> SLIDE_OPEN ... */
    typedef enum
    {
        SLIDE_OPEN = 0,
        SLIDE_CLOSING = 1,
        SLIDE_CLOSED = 2,
        SLIDE_OPENING = 3
    } SlideState;

    static SlideState slide_state = SLIDE_OPEN;

    /* hook_bsman_slide is being called from slide_plugin in user mode.
     * sceCtrlPeekBufferPositive is being handed a kernel stack pointer (&pad)
     * so we need to set k1 to kernel mode before calling it.
     */
    int k1 = pspSdkSetK1(0);

    SceCtrlData pad;
    if (sceCtrlPeekBufferPositive(&pad, 1) > 0)
    {
        bool triggered = ((pad.Buttons & g_activation_buttons) == g_activation_buttons);

        switch (slide_state)
        {
        case SLIDE_OPEN:
            if (triggered)
            {
                slide_state = SLIDE_CLOSING;
                DEBUG_PRINT("[GoClock] Slide state: OPEN -> CLOSING\n");
            }
            break;
        case SLIDE_CLOSING:
            if (!triggered)
            {
                slide_state = SLIDE_CLOSED;
                DEBUG_PRINT("[GoClock] Slide state: CLOSING -> CLOSED\n");
            }
            break;
        case SLIDE_CLOSED:
            if (triggered)
            {
                slide_state = SLIDE_OPENING;
                DEBUG_PRINT("[GoClock] Slide state: CLOSED -> OPENING\n");
            }
            break;
        case SLIDE_OPENING:
            if (!triggered)
            {
                slide_state = SLIDE_OPEN;
                DEBUG_PRINT("[GoClock] Slide state: OPENING -> OPEN\n");
            }
            break;
        }
    }

    pspSdkSetK1(k1);

    /* Both the closed and opening state report as "slide closed" and vice versa,
     * so the slide only changes state as the activation button is released.
     */
    return (slide_state == SLIDE_CLOSED || slide_state == SLIDE_OPENING) ? 0 : -1;
}

/* Hook for sceVshBridgeGetParam to override parameter 0x8000000D -> 0 */
int hook_vshbridge_getparam(u32 value)
{
    /* Current best guess at what 0x8000000D does is to check if the Go is docked (active TV output?)
     * It's a PSP Go only parameter and returns SCE_KERNEL_ERROR_ILLEGAL_ATTR (0x800200D3) on non-Go.
     *
     * The PSP Go does not show the clock when the slide is closed while it is docked in order to allow
     * the menu to be used on a TV. Returning non-zero here prevents the widget from activating.
     *
     * We just return 0 always which allows the clock to open.
     */
    if (value == 0x8000000D)
    {
        return 0;
    }

    if (g_orig_vshbridge_639C3CB3)
    {
        return g_orig_vshbridge_639C3CB3(value);
    }

    return 0;
}

static bool patch_vsh_module(SceModule *mod)
{
    if (!mod)
    {
        return false;
    }

    /* New paths must be less than or equal to the length of old paths */
    static const char old_prx_path[] = "flash0:/vsh/module/slide_plugin.prx";
    static const char new_prx_path[] = "ms0:/seplugins/slide_plugin.prx";
    static const char old_rco_path[] = "flash0:/vsh/resource/slide_plugin.rco";
    static const char new_rco_path[] = "ms0:/seplugins/slide_plugin.rco";

    u32 vsh_text_addr = mod->text_addr;
    char *prx_path_dst = (char *)(vsh_text_addr + 0x4367CU);
    char *rco_path_dst = (char *)(vsh_text_addr + 0x43008U);

    DEBUG_PRINT("[GoClock] Patching vsh_module (text_addr=0x%08lX, text_size=0x%lX, data_size=0x%lX, ver=%u.%u)\n",
        vsh_text_addr, mod->text_size, mod->data_size, mod->version[1], mod->version[0]);

    /* Sanity check target instructions and strings in vsh_module to make sure it's a compatible version.
       Instructions holding memory addressses in immediates dynamically change with PRX relocation, so need to be masked.
       */
    if (mod->text_size != 0x556C0U || mod->data_size != 0x14E4U
        || (_lw(vsh_text_addr + 0x6F84) & 0xFFFF0000U) != 0x3C020000U       /* lui $v0, ... */
        || (_lw(vsh_text_addr + 0x6F88) & 0xFFFF0000U) != 0x8C440000U       /* lw $a0, ...($v0) */
        || memcmp(prx_path_dst, old_prx_path, sizeof(old_prx_path)) != 0
        || memcmp(rco_path_dst, old_rco_path, sizeof(old_rco_path)) != 0)
    {
        DEBUG_PRINT("[GoClock] vsh_module failed sanity check, it's either a different version or already patched.\n");
        DEBUG_PRINT("[GoClock] Aborting vsh_module patch.\n");
        return false;
    }

    /* +0x4367C: Redirect .prx to Memory Stick */
    memset(prx_path_dst, 0, sizeof(old_prx_path));
    memcpy(prx_path_dst, new_prx_path, sizeof(new_prx_path));

    /* +0x43008: Redirect .rco to Memory Stick */
    memset(rco_path_dst, 0, sizeof(old_rco_path));
    memcpy(rco_path_dst, new_rco_path, sizeof(new_rco_path));

    /* +0x6F84 & 0x6F88: Patch vsh_642A477E (vshIsGoModel) to return 1 so vshmain loads slide_plugin */
    _sw(0x03E00008U, vsh_text_addr + 0x6F84); /* jr $ra */
    _sw(0x24020001U, vsh_text_addr + 0x6F88); /* li $v0, 1 */

    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    DEBUG_PRINT("[GoClock] vsh_module patched successfully.\n");
    return true;
}

static bool patch_slide_plugin(SceModule *mod)
{
    if (!mod)
    {
        return false;
    }

    u32 slide_text_addr = mod->text_addr;
    DEBUG_PRINT("[GoClock] Patching slide_plugin_module (text_addr=0x%08lX, text_size=0x%lX, data_size=0x%lX, ver=%u.%u)\n",
        slide_text_addr, mod->text_size, mod->data_size, mod->version[1], mod->version[0]);

    /* Sanity check all target instructions in slide_plugin to make sure it's a compatible version
     * Instructions holding memory addressses in immediates dynamically change with PRX relocation, so need to be masked.
    */
    if (mod->text_size != 0x1B8730U || mod->data_size != 0x50U
        || _lw(slide_text_addr + 0x9A48) != 0x27BDFED0U                     /* addiu $sp, $sp, -304 */
        || _lw(slide_text_addr + 0x9A4C) != 0xAFB00120U                     /* sw $s0, 288($sp) */
        || (_lw(slide_text_addr + 0xC44C) & 0xFFFF0000U) != 0x3C030000U     /* lui $v1, ... */
        || _lw(slide_text_addr + 0xC450) != 0x03E00008U                     /* jr $ra */
        || (_lw(slide_text_addr + 0xC458) & 0xFFFF0000U) != 0x3C030000U     /* lui $v1, ... */
        || _lw(slide_text_addr + 0xC45C) != 0x03E00008U                     /* jr $ra */
        || (_lw(slide_text_addr + 0xC4C8) & 0xFFFF0000U) != 0x3C030000U     /* lui $v1, ... */
        || (_lw(slide_text_addr + 0xC4CC) & 0xFFFF0000U) != 0x3C040000U     /* lui $a0, ... */
        || _lw(slide_text_addr + 0x16398) != 0x00002821U                    /* move $a1, $zr */
        || _lw(slide_text_addr + 0x25A60) != 0x27BDFF80U                    /* addiu $sp, $sp, -128 */
        || _lw(slide_text_addr + 0x25A64) != 0xAFBF006CU                    /* sw $ra, 108($sp) */
        || *(volatile u8 *)(slide_text_addr + 0x1B876A) > 1U)               /* u8 slide closed action (0 or 1) */
    {
        DEBUG_PRINT("[GoClock] slide_plugin_module failed sanity check, it's either a different version or already patched.\n");
        DEBUG_PRINT("[GoClock] Aborting slide_plugin_module patch.\n");
        return false;
    }

    /* Hook PSP Go (05g) VSH imports via kernel syscalls:
     *   sceBSMan_23E3A9B6: Unresolved weak Bluetooth slider import on 02g - 09g (returns 0x8002013A).
     *     Our hook returns 0 while emulating slider closed and -1 when slider open.
     *   sceVshBridge_639C3CB3 (vshImposeGetParam): Queries 05g-only slider/impose
     *     status ID 0x8000000D during transitions. Hook returns 0 for ID 0x8000000D.
     */
    g_orig_vshbridge_639C3CB3 = (void *)sctrlHENFindFunction("sceVshBridge_Driver", "sceVshBridge", 0x639C3CB3);
    int r1 = hook_import_bynid_syscall(mod, "sceBSMan", 0x23E3A9B6, hook_bsman_slide, &g_bsman_stub_addr, g_bsman_original_insr);
    int r2 = hook_import_bynid_syscall(mod, "sceVshBridge", 0x639C3CB3, hook_vshbridge_getparam, &g_vshbridge_stub_addr, g_vshbridge_original_insr);

    DEBUG_PRINT("[GoClock] Syscall hooks: sceBSMan=%d, sceVshBridge=%d (orig=0x%08lX)\n",
        r1, r2, (u32)g_orig_vshbridge_639C3CB3);
    (void)r1;
    (void)r2;

    /* +0x1B876A: Force the "slide closed" action to 0 to prevent it from taking the sleep path
     *   0 = Show Clock/Calendar
     *   1 = Sleep Mode (only works on Go 05g, non-operable on 02g-09g)
     */
    *(volatile u8 *)(slide_text_addr + 0x1B876A) = 0;

    /* +0x9A48..+0x9A4C: Registry write disable
     *   Replace sub_00009A48 entry with jr $ra; move $v0, $zr
     *   Prevents all flash1 registry writes including:
     *     /CONFIG/SYSTEM/slide_welcome
     *     /CONFIG/SYSTEM/slide_count
     *     /CONFIG/SYSTEM/first_boot_tick
     */
    _sw(0x03E00008U, slide_text_addr + 0x9A48); /* jr $ra */
    _sw(0x00001021U, slide_text_addr + 0x9A4C); /* move $v0, $zr */

    /* +0xC4C8..+0xC4CC: Welcome animation override
     *   Replace sub_0000C4C8 entry with jr $ra; li $v0, 1
     *   Skips the first-boot welcome animation when /CONFIG/SYSTEM/slide_welcome == 0
     */
    _sw(0x03E00008U, slide_text_addr + 0xC4C8); /* jr $ra */
    _sw(0x24020001U, slide_text_addr + 0xC4CC); /* li $v0, 1 */

    /* +0xC44C..+0xC450 & +0xC458..+0xC45C: Birthday override
     *   Replaces reads to the registry since 02-09g don't have these:
     *     /CONFIG/SYSTEM/owner_dob
     *     /CONFIG/SYSTEM/owner_mob
     * This is done by replacing sub_0000C44C() (owner_mob getter) and sub_0000C458() (owner_dob getter)
     * with jr $ra; li $v0 <month/day> so Widget 5 (Happy Birthday celebration) triggers
     * without needing to touch the registry.
     */
    if (g_birthday_month >= 1 && g_birthday_month <= 12)
    {
        _sw(0x03E00008U, slide_text_addr + 0xC44C);                         /* jr $ra */
        _sw(0x24020000U | (u32)g_birthday_month, slide_text_addr + 0xC450); /* li $v0, month */
        DEBUG_PRINT("[GoClock] Applied birthday month override: %d\n", g_birthday_month);
    }
    if (g_birthday_day >= 1 && g_birthday_day <= 31)
    {
        _sw(0x03E00008U, slide_text_addr + 0xC458);                       /* jr $ra */
        _sw(0x24020000U | (u32)g_birthday_day, slide_text_addr + 0xC45C); /* li $v0, day */
        DEBUG_PRINT("[GoClock] Applied birthday day override: %d\n", g_birthday_day);
    }

    /* +0x16398 & +0x25A60..+0x25A64: Calendar widget override.
     * Enables the experimental Digital Clock widget on L+R toggle
     * Widget IDs:
     *   0: Calendar
     *   1: Analog Clock
     *   2: Digital Clock / Countdown timer (never officially released, doesn't seem to work properly)
     *   3: Wave background
     *   4: First boot welcome logos
     *   5: Happy Birthday message
     *   6: New Year's Day message
     *
     * This replaces the L+R widget ID (which was Calendar widget ID 0) that is
     * passed to sub_0001619C(), with Widget 2 (Sony's unfinished Digital Clock prototype).
     * It also stubs out widget 2's timer particle emitter at +0x25A60 (jr $ra; nop)
     * to prevent it from overrunning the particle emitter buffer and corrupting the heap.
     * (Maybe the way we patch this is causing it to break, or maybe it's a legit bug in Sony's unfinished code)
     */
    if (g_use_digital_widget)
    {
        _sw(0x24050002U, slide_text_addr + 0x16398); /* li $a1, 2 (experimental widget 2) */
        _sw(0x03E00008U, slide_text_addr + 0x25A60); /* jr $ra */
        _sw(0x00000000U, slide_text_addr + 0x25A64); /* nop */
        DEBUG_PRINT("[GoClock] Enabled experimental widget 2\n");
    }

    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    DEBUG_PRINT("[GoClock] slide_plugin_module patched successfully.\n");
    return true;
}

/* This StartModuleHandler is used to catch the vsh_module loading
 * after our own module_start has already run.
 *
 * We must get loaded before vsh_module loads, so we can patch its strings
 * before it launches to make it load slide_plugin from the memstick instead.
 */
static int on_module_start(SceModule *mod)
{
    if (!g_vsh_patched && strcmp(mod->modname, "vsh_module") == 0)
    {
        g_vsh_patched = patch_vsh_module(mod);
    }
    else if (!g_slide_patched && strcmp(mod->modname, "slide_plugin_module") == 0)
    {
        g_slide_patched = patch_slide_plugin(mod);
    }

    if (g_prev_handler)
    {
        return g_prev_handler(mod);
    }
    return 0;
}

int module_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    DEBUG_PRINT("[GoClock] Starting GoClock " VERSION "\n");

    load_config();

    g_prev_handler = sctrlHENSetStartModuleHandler(on_module_start);

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    STMOD_HANDLER current_handler = sctrlHENSetStartModuleHandler(g_prev_handler);
    if (current_handler != on_module_start)
    {
        /* Another plugin swapped the handler out after we registered,
         * all we can really do here is leave their handler in place.
         * In practice, this should never really happen since VSH plugins usually remain loaded.
         */
        sctrlHENSetStartModuleHandler(current_handler);
    }

    if (sceKernelFindModuleByName("slide_plugin_module") != NULL)
    {
        unhook_import_stub(g_bsman_stub_addr, g_bsman_original_insr);
        unhook_import_stub(g_vshbridge_stub_addr, g_vshbridge_original_insr);
    }

    DEBUG_PRINT("[GoClock] Stopped.\n");

    return 0;
}
