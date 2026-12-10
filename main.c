/* PSP-GoClock
 *
 * Enable the PSP Go (05g) clock and calendar feature on non-Go models,
 * that appears when the Go's slide is closed.
 *
 * This requires the PSP Go slide plugin to be copied from the Go's 6.61
 * specific firmware (661go) onto the Memory Stick:
 *   /F0/vsh/module/slide_plugin.prx -> ms0:/seplugins/slide_plugin.prx
 *   /F0/vsh/module/slide_plugin.rco -> ms0:/seplugins/slide_plugin.rco
 *
 * The configuration file should be placed at ms0:/seplugins/goclock.ini.
 *
 * Operation:
 *   This plugin is loaded by CFW before vsh_module starts, so it can catch vsh_module
 *   loading and patch its strings in-memory to make it load slide_plugin from the memory stick.
 *   Then, we catch slide_plugin loading, and patch it in-memory to apply various fixes
 *   and tweaks to make it work well on non-Go.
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

#ifndef MODULE_NAME
#define MODULE_NAME "GoClock"
#endif

// Set by Makefile
#ifndef VERSION
#define VERSION "dev"
#endif

#ifndef LOG_PREFIX
#define LOG_PREFIX "[" MODULE_NAME "] "
#endif

#ifdef DEBUG
#define DEBUG_PRINT(...) Kprintf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...) \
    do                   \
    {                    \
    } while (0)
#endif

#include "patch.h"
#include "patch.c"

PSP_MODULE_INFO(MODULE_NAME, PSP_MODULE_KERNEL, 1, 0);

#define SYSCALL_OPCODE 0x0000000CU
#define MAKE_SYSCALL_INSN(f) (SYSCALL_OPCODE | (((unsigned int)(f) & 0x03FFFFFFU) << 6))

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

enum
{
    /* vsh_module patches */
    PATCH_VSH_MODEL_JR = 0,
    PATCH_VSH_MODEL_LI,
    PATCH_VSH_FIRST = PATCH_VSH_MODEL_JR,
    PATCH_VSH_LAST = PATCH_VSH_MODEL_LI,

    /* slide_plugin import stub trampolines (base_address = import stub address) */
    PATCH_SLIDE_BSMAN_STUB_JR,
    PATCH_SLIDE_BSMAN_STUB_SYSCALL,
    PATCH_SLIDE_VSHBRIDGE_STUB_JR,
    PATCH_SLIDE_VSHBRIDGE_STUB_SYSCALL,

    /* slide_plugin core patches */
    PATCH_SLIDE_REG_JR,
    PATCH_SLIDE_REG_RET,
    PATCH_SLIDE_WELCOME_JR,
    PATCH_SLIDE_WELCOME_LI,
    PATCH_SLIDE_CLOSE_ACTION,
    PATCH_SLIDE_CORE_FIRST = PATCH_SLIDE_REG_JR,
    PATCH_SLIDE_CORE_LAST = PATCH_SLIDE_CLOSE_ACTION,

    /* slide_plugin optional birthday patches */
    PATCH_SLIDE_BDAY_MONTH_JR,
    PATCH_SLIDE_BDAY_MONTH_LI,
    PATCH_SLIDE_BDAY_DAY_JR,
    PATCH_SLIDE_BDAY_DAY_LI,

    /* slide_plugin optional digital widget patches */
    PATCH_SLIDE_DIGITAL_ID,
    PATCH_SLIDE_DIGITAL_EMITTER_JR,
    PATCH_SLIDE_DIGITAL_EMITTER_NOP,
    PATCH_SLIDE_DIGITAL_FIRST = PATCH_SLIDE_DIGITAL_ID,
    PATCH_SLIDE_DIGITAL_LAST = PATCH_SLIDE_DIGITAL_EMITTER_NOP,

    PATCH_SLIDE_FIRST = PATCH_SLIDE_BSMAN_STUB_JR,
    PATCH_SLIDE_LAST = PATCH_SLIDE_DIGITAL_EMITTER_NOP,

    PATCH_FIRST = PATCH_VSH_MODEL_JR,
    PATCH_LAST = PATCH_SLIDE_DIGITAL_EMITTER_NOP,

    PATCH_COUNT
};

/* Data patch definitions.
 *
 * The array index is the patch number.
 *
 * The fields are:
 * { address_offset, expected_value, expected_value_mask, patch_value, patch_value_mask }
 */
// clang-format off
static const PatchDef g_patch_defs[PATCH_COUNT] = {
    /* [Patch number ]                      = { addr_offset, exp_value  ,  exp_mask  , patch_value, patch_mask  }*/

    /* vsh_module: force vsh_642A477E (vshIsGoModel) to return 1 */
    [PATCH_VSH_MODEL_JR]                    = { 0x00006F84U, 0x3C020000U, 0xFFFF0000U, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_VSH_MODEL_LI]                    = { 0x00006F88U, 0x8C440000U, 0xFFFF0000U, 0x24020001U, 0xFFFFFFFFU }, /* li $v0, 1 */

    /* slide_plugin: syscall import stub trampolines (expected_value/mask 0 = don't care) */
    [PATCH_SLIDE_BSMAN_STUB_JR]             = { 0x00000000U, 0x00000000U, 0x00000000U, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_BSMAN_STUB_SYSCALL]        = { 0x00000004U, 0x00000000U, 0x00000000U, 0x0000000CU, 0xFFFFFFFFU }, /* syscall (overridden) */
    [PATCH_SLIDE_VSHBRIDGE_STUB_JR]         = { 0x00000000U, 0x00000000U, 0x00000000U, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_VSHBRIDGE_STUB_SYSCALL]    = { 0x00000004U, 0x00000000U, 0x00000000U, 0x0000000CU, 0xFFFFFFFFU }, /* syscall (overridden) */

    /* slide_plugin: core fixes */
    [PATCH_SLIDE_REG_JR]                    = { 0x00009A48U, 0x27BDFED0U, 0xFFFFFFFFU, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_REG_RET]                   = { 0x00009A4CU, 0xAFB00120U, 0xFFFFFFFFU, 0x00001021U, 0xFFFFFFFFU }, /* move $v0, $zr */
    [PATCH_SLIDE_WELCOME_JR]                = { 0x0000C4C8U, 0x3C030000U, 0xFFFF0000U, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_WELCOME_LI]                = { 0x0000C4CCU, 0x3C040000U, 0xFFFF0000U, 0x24020001U, 0xFFFFFFFFU }, /* li $v0, 1 */
    [PATCH_SLIDE_CLOSE_ACTION]              = { 0x001B8768U, 0x00000000U, 0x00FE0000U, 0x00000000U, 0x00FF0000U }, /* byte +2 (0x1B876A) <= 1 -> 0 */

    /* slide_plugin: birthday getters */
    [PATCH_SLIDE_BDAY_MONTH_JR]             = { 0x0000C44CU, 0x3C030000U, 0xFFFF0000U, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_BDAY_MONTH_LI]             = { 0x0000C450U, 0x03E00008U, 0xFFFFFFFFU, 0x24020000U, 0xFFFFFFFFU }, /* li $v0, month (overridden) */
    [PATCH_SLIDE_BDAY_DAY_JR]               = { 0x0000C458U, 0x3C030000U, 0xFFFF0000U, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_BDAY_DAY_LI]               = { 0x0000C45CU, 0x03E00008U, 0xFFFFFFFFU, 0x24020000U, 0xFFFFFFFFU }, /* li $v0, day (overridden) */

    /* slide_plugin: experimental digital clock widget */
    [PATCH_SLIDE_DIGITAL_ID]                = { 0x00016398U, 0x00002821U, 0xFFFFFFFFU, 0x24050002U, 0xFFFFFFFFU }, /* li $a1, 2 */
    [PATCH_SLIDE_DIGITAL_EMITTER_JR]        = { 0x00025A60U, 0x27BDFF80U, 0xFFFFFFFFU, 0x03E00008U, 0xFFFFFFFFU }, /* jr $ra */
    [PATCH_SLIDE_DIGITAL_EMITTER_NOP]       = { 0x00025A64U, 0xAFBF006CU, 0xFFFFFFFFU, 0x00000000U, 0xFFFFFFFFU }, /* nop */
};
// clang-format on

/* Instruction patch state.
 *
 * The array index is the patch number.
 *
 * The fields are:
 * { absolute_address, previous_value }
 */
static PatchState g_patch_state[PATCH_COUNT];

enum
{
    STR_PATCH_VSH_PRX_PATH = 0,
    STR_PATCH_VSH_RCO_PATH,
    STR_PATCH_VSH_FIRST = STR_PATCH_VSH_PRX_PATH,
    STR_PATCH_VSH_LAST = STR_PATCH_VSH_RCO_PATH,

    STR_PATCH_FIRST = STR_PATCH_VSH_PRX_PATH,
    STR_PATCH_LAST = STR_PATCH_VSH_RCO_PATH,

    STR_PATCH_COUNT
};
/* New strings must be less than or equal to old strings in length */
static const char k_old_prx_path[] = "flash0:/vsh/module/slide_plugin.prx";
static const char k_new_prx_path[] = "ms0:/seplugins/slide_plugin.prx";
static const char k_old_rco_path[] = "flash0:/vsh/resource/slide_plugin.rco";
static const char k_new_rco_path[] = "ms0:/seplugins/slide_plugin.rco";

// clang-format off
static const StringPatchDef g_str_patch_defs[STR_PATCH_COUNT] = {
    [STR_PATCH_VSH_PRX_PATH] = { 0x0004367CU, k_old_prx_path, sizeof(k_old_prx_path), k_new_prx_path, sizeof(k_new_prx_path) },
    [STR_PATCH_VSH_RCO_PATH] = { 0x00043008U, k_old_rco_path, sizeof(k_old_rco_path), k_new_rco_path, sizeof(k_new_rco_path) },
};
// clang-format on

static StringPatchState g_str_patch_state[STR_PATCH_COUNT];

static SceUID g_vsh_patched_modid = -1;
static SceUID g_slide_patched_modid = -1;

/* Configurable settings (loaded from goclock.ini) */
static u32 g_activation_buttons = PSP_CTRL_HOME;
static bool g_use_digital_widget = false;
static u32 g_birthday_month = 0; /* 1..12, 0 = use system registry */
static u32 g_birthday_day = 0;   /* 1..31, 0 = use system registry */

/* Original sceVshBridgeGetParam function (before we hook it) */
static int (*g_orig_vshbridge_639C3CB3)(u32 value) = NULL;
static STMOD_HANDLER g_prev_handler = NULL;

/* Predeclarations */
static u32 parse_button_token(const char *token_str, size_t length);
static u32 parse_button_mask(const char *value);
static void load_config(void);
static PspModuleImport *find_import_lib(SceModule *module, const char *library);
static unsigned int find_import_bynid(SceModule *module, const char *library, unsigned int nid);
static int hook_import_bynid_syscall(
    SceModule *module,
    const char *library,
    unsigned int nid,
    void *function,
    int stub_jr_patch,
    int stub_syscall_patch);

int hook_bsman_slide(void);
int hook_vshbridge_getparam(u32 value);
static bool patch_vsh_module(SceModule *mod);
static bool patch_slide_plugin(SceModule *mod);
static void patch_module(SceModule *mod);
static int on_module_start(SceModule *mod);
int module_start(SceSize args, void *argp);
int module_stop(SceSize args, void *argp);

static u32 parse_button_token(const char *token_str, size_t length)
{
    // clang-format off
    static const struct
    {
        const char *name;
        u32 mask;
    } button_mappings[] = {
        {"UP",          PSP_CTRL_UP},
        {"RIGHT",       PSP_CTRL_RIGHT},
        {"DOWN",        PSP_CTRL_DOWN},
        {"LEFT",        PSP_CTRL_LEFT},
        {"L",           PSP_CTRL_LTRIGGER},
        {"LTRIGGER",    PSP_CTRL_LTRIGGER},
        {"R",           PSP_CTRL_RTRIGGER},
        {"RTRIGGER",    PSP_CTRL_RTRIGGER},
        {"TRIANGLE",    PSP_CTRL_TRIANGLE},
        {"CIRCLE",      PSP_CTRL_CIRCLE},
        {"CROSS",       PSP_CTRL_CROSS},
        {"SQUARE",      PSP_CTRL_SQUARE},
        {"START",       PSP_CTRL_START},
        {"SELECT",      PSP_CTRL_SELECT},
        {"HOME",        PSP_CTRL_HOME},
        {"VOLUP",       PSP_CTRL_VOLUP},
        {"VOLDOWN",     PSP_CTRL_VOLDOWN},
        {"NOTE",        PSP_CTRL_NOTE},
        {"SCREEN",      PSP_CTRL_SCREEN},
    };
    // clang-format on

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
        DEBUG_PRINT(LOG_PREFIX "No config found, using defaults (Button=0x%08lX)\n", g_activation_buttons);
        return;
    }

    char read_buffer[1024];
    int chars_read = sceIoRead(fd, read_buffer, sizeof(read_buffer) - 1);
    sceIoClose(fd);
    if (chars_read <= 0)
    {
        DEBUG_PRINT(LOG_PREFIX "Empty or unreadable config at %s\n", config_path);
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
                    u32 v = (u32)strtol(value, NULL, 10);
                    if (v >= 1 && v <= 12)
                    {
                        g_birthday_month = v;
                    }
                }
                else if (strcmp(key, "BirthdayDay") == 0)
                {
                    u32 v = (u32)strtol(value, NULL, 10);
                    if (v >= 1 && v <= 31)
                    {
                        g_birthday_day = v;
                    }
                }
            }
        }

        current_line = next_line;
    }

    DEBUG_PRINT(LOG_PREFIX "Loaded %s: Button=0x%08lX, DigitalWidget=%d, Birthday=XXXX-%02lu-%02lu\n",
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
    void *function,
    int stub_jr_patch,
    int stub_syscall_patch)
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

    apply_patches(g_patch_defs, g_patch_state, stub_jr_patch, stub_jr_patch, stub, 0, 0);
    apply_patches(g_patch_defs, g_patch_state, stub_syscall_patch, stub_syscall_patch, stub, MAKE_SYSCALL_INSN(sysnum), 0xFFFFFFFFU);

    return 0;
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
                DEBUG_PRINT(LOG_PREFIX "Slide state: OPEN -> CLOSING\n");
            }
            break;
        case SLIDE_CLOSING:
            if (!triggered)
            {
                slide_state = SLIDE_CLOSED;
                DEBUG_PRINT(LOG_PREFIX "Slide state: CLOSING -> CLOSED\n");
            }
            break;
        case SLIDE_CLOSED:
            if (triggered)
            {
                slide_state = SLIDE_OPENING;
                DEBUG_PRINT(LOG_PREFIX "Slide state: CLOSED -> OPENING\n");
            }
            break;
        case SLIDE_OPENING:
            if (!triggered)
            {
                slide_state = SLIDE_OPEN;
                DEBUG_PRINT(LOG_PREFIX "Slide state: OPENING -> OPEN\n");
            }
            break;
        }
    }

    pspSdkSetK1(k1);

    /* Both the closed and closing state report as "slide closed" and vice versa,
     * so the slide changes state as soon as the activation button is pressed.
     */
    return (slide_state == SLIDE_CLOSED || slide_state == SLIDE_CLOSING) ? 0 : -1;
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

    u32 vsh_text_addr = mod->text_addr;
    DEBUG_PRINT(LOG_PREFIX "Patching vsh_module (text_addr=0x%08lX, text_size=0x%lX, data_size=0x%lX, ver=%u.%u)\n",
                vsh_text_addr, mod->text_size, mod->data_size, mod->version[1], mod->version[0]);

    if (mod->text_size != 0x556C0U
        || mod->data_size != 0x14E4U
        || !precheck_string_patches(g_str_patch_defs, STR_PATCH_VSH_FIRST, STR_PATCH_VSH_LAST, vsh_text_addr)
        || !precheck_patches(g_patch_defs, PATCH_VSH_FIRST, PATCH_VSH_LAST, vsh_text_addr))
    {
        DEBUG_PRINT(LOG_PREFIX "vsh_module failed sanity check, it's either a different version or already patched.\n");
        DEBUG_PRINT(LOG_PREFIX "Aborting vsh_module patch.\n");
        return false;
    }

    initialize_string_patches(g_str_patch_state, STR_PATCH_VSH_FIRST, STR_PATCH_VSH_LAST);
    initialize_patches(g_patch_state, PATCH_VSH_FIRST, PATCH_VSH_LAST);

    apply_string_patches(g_str_patch_defs, g_str_patch_state, STR_PATCH_VSH_FIRST, STR_PATCH_VSH_LAST, vsh_text_addr);
    apply_patches(g_patch_defs, g_patch_state, PATCH_VSH_FIRST, PATCH_VSH_LAST, vsh_text_addr, 0, 0);

    DEBUG_PRINT(LOG_PREFIX "vsh_module patched successfully.\n");
    return true;
}

static bool patch_slide_plugin(SceModule *mod)
{
    if (!mod)
    {
        return false;
    }

    u32 slide_text_addr = mod->text_addr;
    DEBUG_PRINT(LOG_PREFIX "Patching slide_plugin_module (text_addr=0x%08lX, text_size=0x%lX, data_size=0x%lX, ver=%u.%u)\n",
                slide_text_addr, mod->text_size, mod->data_size, mod->version[1], mod->version[0]);

    /* Sanity check all target instructions in slide_plugin to make sure it's a compatible version
     * Instructions holding memory addressses in immediates dynamically change with PRX relocation, so need to be masked.
     */
    if (mod->text_size != 0x1B8730U
        || mod->data_size != 0x50U
        || !precheck_patches(g_patch_defs, PATCH_SLIDE_FIRST, PATCH_SLIDE_LAST, slide_text_addr))
    {
        DEBUG_PRINT(LOG_PREFIX "slide_plugin_module failed sanity check, it's either a different version or already patched.\n");
        DEBUG_PRINT(LOG_PREFIX "Aborting slide_plugin_module patch.\n");
        return false;
    }

    initialize_patches(g_patch_state, PATCH_SLIDE_FIRST, PATCH_SLIDE_LAST);

    /* Hook PSP Go (05g) VSH imports via kernel syscalls:
     *
     *   sceBSMan_23E3A9B6:
     *     Unresolved weak Bluetooth slider import on non-Go (returns 0x8002013A).
     *     Our hook returns 0 while emulating slider closed and -1 when slider open.
     *
     *   sceVshBridge_639C3CB3 (vshImposeGetParam):
     *     Queries 05g-only slider/impose status ID 0x8000000D during transitions.
     *     Hook returns 0 for ID 0x8000000D.
     */
    g_orig_vshbridge_639C3CB3 = (void *)sctrlHENFindFunction("sceVshBridge_Driver", "sceVshBridge", 0x639C3CB3);
    int r1 = hook_import_bynid_syscall(mod, "sceBSMan", 0x23E3A9B6, hook_bsman_slide, PATCH_SLIDE_BSMAN_STUB_JR, PATCH_SLIDE_BSMAN_STUB_SYSCALL);
    int r2 = hook_import_bynid_syscall(mod, "sceVshBridge", 0x639C3CB3, hook_vshbridge_getparam, PATCH_SLIDE_VSHBRIDGE_STUB_JR, PATCH_SLIDE_VSHBRIDGE_STUB_SYSCALL);

    DEBUG_PRINT(LOG_PREFIX "Syscall hooks: sceBSMan=%d, sceVshBridge=%d (orig=0x%08lX)\n",
                r1, r2, (u32)g_orig_vshbridge_639C3CB3);
    (void)r1;
    (void)r2;

    /* +0x1B876A (word +0x1B8768, byte +2): Force the "slide closed" action to 0 to prevent it from taking the sleep path
     *   0 = Show Clock/Calendar
     *   1 = Sleep Mode (only works on Go 05g, non-operable on non-Go)
     *
     * +0x9A48..+0x9A4C: Registry write disable
     *   Replace sub_00009A48 entry with jr $ra; move $v0, $zr
     *   Prevents all flash1 registry writes including:
     *     /CONFIG/SYSTEM/slide_welcome
     *     /CONFIG/SYSTEM/slide_count
     *     /CONFIG/SYSTEM/first_boot_tick
     *
     * +0xC4C8..+0xC4CC: Welcome animation override
     *   Replace sub_0000C4C8 entry with jr $ra; li $v0, 1
     *   Skips the first-boot welcome animation when /CONFIG/SYSTEM/slide_welcome == 0
     */
    apply_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_CORE_FIRST, PATCH_SLIDE_CORE_LAST, slide_text_addr, 0, 0);

    /* +0xC44C..+0xC450 & +0xC458..+0xC45C: Birthday override
     *   Replaces reads to the registry since non-Go don't have these:
     *     /CONFIG/SYSTEM/owner_dob
     *     /CONFIG/SYSTEM/owner_mob
     * This is done by replacing sub_0000C44C() (owner_mob getter) and sub_0000C458() (owner_dob getter)
     * with jr $ra; li $v0 <month/day> so Widget 5 (Happy Birthday celebration) triggers
     * without needing to touch the registry.
     */
    if (g_birthday_month >= 1 && g_birthday_month <= 12)
    {
        apply_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_BDAY_MONTH_JR, PATCH_SLIDE_BDAY_MONTH_JR, slide_text_addr, 0, 0);
        apply_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_BDAY_MONTH_LI, PATCH_SLIDE_BDAY_MONTH_LI, slide_text_addr, g_birthday_month, 0x0000FFFFU);
        DEBUG_PRINT(LOG_PREFIX "Applied birthday month override: %lu\n", g_birthday_month);
    }
    if (g_birthday_day >= 1 && g_birthday_day <= 31)
    {
        apply_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_BDAY_DAY_JR, PATCH_SLIDE_BDAY_DAY_JR, slide_text_addr, 0, 0);
        apply_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_BDAY_DAY_LI, PATCH_SLIDE_BDAY_DAY_LI, slide_text_addr, g_birthday_day, 0x0000FFFFU);
        DEBUG_PRINT(LOG_PREFIX "Applied birthday day override: %lu\n", g_birthday_day);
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
     *
     * It also stubs out widget 2's timer particle emitter at +0x25A60 (jr $ra; nop)
     * to prevent it from overrunning the particle emitter buffer and corrupting the heap.
     * (Maybe the way we patch this is causing it to break, or maybe it's a legit bug in Sony's unfinished code)
     */
    if (g_use_digital_widget)
    {
        apply_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_DIGITAL_FIRST, PATCH_SLIDE_DIGITAL_LAST, slide_text_addr, 0, 0);
        DEBUG_PRINT(LOG_PREFIX "Enabled experimental widget 2\n");
    }

    DEBUG_PRINT(LOG_PREFIX "slide_plugin_module patched successfully.\n");
    return true;
}

static void patch_module(SceModule *mod) {
    bool vsh_patched = false;
    bool slide_patched = false;

    if(!mod)
    {
        return;
    }

    if (mod->modid != g_vsh_patched_modid && strcmp(mod->modname, "vsh_module") == 0)
    {
        vsh_patched = patch_vsh_module(mod);
        if(vsh_patched)
        {
            g_vsh_patched_modid = mod->modid;
        }
    }
    else if (mod->modid != g_slide_patched_modid && strcmp(mod->modname, "slide_plugin_module") == 0)
    {
        slide_patched = patch_slide_plugin(mod);
        if(slide_patched){
            g_slide_patched_modid = mod->modid;
        }
    }

    if (vsh_patched || slide_patched)
    {
        flush_caches();
    }

    if(vsh_patched)
    {
        debug_print_patches(g_patch_defs, g_patch_state, PATCH_VSH_FIRST, PATCH_VSH_LAST);
        debug_print_string_patches(g_str_patch_defs, g_str_patch_state, STR_PATCH_VSH_FIRST, STR_PATCH_VSH_LAST);
    }

    if(slide_patched)
    {
        debug_print_patches(g_patch_defs, g_patch_state, PATCH_SLIDE_FIRST, PATCH_SLIDE_LAST);
    }
}

/* This StartModuleHandler is used to catch the vsh_module loading
 * after our own module_start has already run.
 *
 * We must get loaded before vsh_module loads, so we can patch its strings
 * before it launches to make it load slide_plugin from the memstick instead.
 */
static int on_module_start(SceModule *mod)
{
    patch_module(mod);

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

    DEBUG_PRINT(LOG_PREFIX "Starting " MODULE_NAME " " VERSION "\n");

    load_config();

    /* For testing, when vsh_module is already loaded */
    patch_module(sceKernelFindModuleByName("vsh_module"));
    /* For testing or for a real PSP Go (05g), when slide_plugin_module is already loaded */
    patch_module(sceKernelFindModuleByName("slide_plugin_module"));

    g_prev_handler = sctrlHENSetStartModuleHandler(on_module_start);

    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    sctrlHENSetStartModuleHandler(g_prev_handler);

    if (revert_patches(g_patch_state, PATCH_FIRST, PATCH_LAST)
        | revert_string_patches(g_str_patch_defs, g_str_patch_state, STR_PATCH_FIRST, STR_PATCH_LAST))
    {
        flush_caches();
        debug_print_patches(g_patch_defs, g_patch_state, PATCH_FIRST, PATCH_LAST);
        debug_print_string_patches(g_str_patch_defs, g_str_patch_state, STR_PATCH_FIRST, STR_PATCH_LAST);
    }

    g_vsh_patched_modid = -1;
    g_slide_patched_modid = -1;

    DEBUG_PRINT(LOG_PREFIX "Stopped.\n");

    return 0;
}
