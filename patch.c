#include <pspkernel.h>
#include <string.h>
#include "patch.h"

/* Validates that all patch numbers from index start_patch to end_patch inclusive
 * have the expected value when masked with the existing value at base_address + address_offset.
 */
static bool precheck_patches(const PatchDef *defs, int start_patch, int end_patch, u32 base_address)
{
    for (int i = start_patch; i <= end_patch; i++)
    {
        u32 absolute_address = base_address + defs[i].address_offset;
        u32 current_value = _lw(absolute_address);

        if ((current_value & defs[i].expected_value_mask) != (defs[i].expected_value & defs[i].expected_value_mask))
        {
            DEBUG_PRINT(LOG_PREFIX "Precheck failed at patch %d (addr=0x%08lX, got=0x%08lX, expected=0x%08lX, mask=0x%08lX)\n",
                        i, absolute_address, current_value, defs[i].expected_value, defs[i].expected_value_mask);
            return false;
        }
    }

    return true;
}

/* Applies all patches from start_patch to end_patch inclusive.
 * First saves absolute_address and previous_value, then writes
 * the patched value layered with patch_override / patch_override_mask.
 */
static void apply_patches(const PatchDef *defs, PatchState *states, int start_patch, int end_patch, u32 base_address, u32 patch_override, u32 patch_override_mask)
{
    for (int i = start_patch; i <= end_patch; i++)
    {
        u32 absolute_address = base_address + defs[i].address_offset;
        u32 current_value = _lw(absolute_address);

        if (states)
        {
            states[i].absolute_address = absolute_address;
            states[i].previous_value = current_value;
        }

        u32 patched_value = (current_value & ~defs[i].patch_value_mask) | (defs[i].patch_value & defs[i].patch_value_mask);
        patched_value = (patched_value & ~patch_override_mask) | (patch_override & patch_override_mask);

        _sw(patched_value, absolute_address);
    }
}

/* Reverts any applied patches from start_patch to end_patch inclusive. */
static bool revert_patches(PatchState *states, int start_patch, int end_patch)
{
    bool any_reverted = false;
    for (int i = start_patch; i <= end_patch; i++)
    {
        if (states[i].absolute_address != 0)
        {
            _sw(states[i].previous_value, states[i].absolute_address);
            states[i].absolute_address = 0;
            states[i].previous_value = 0;
            any_reverted = true;
        }
    }

    return any_reverted;
}

/* Initializes the patch state  */
static void initialize_patches(PatchState *states, int start_patch, int end_patch)
{
    for (int i = start_patch; i <= end_patch; i++)
    {
        states[i].absolute_address = 0;
        states[i].previous_value = 0;
    }
}

static void debug_print_patches(const PatchDef *defs, const PatchState *states, int start_patch, int end_patch)
{
#ifdef DEBUG
    for (int i = start_patch; i <= end_patch; i++)
    {
        u32 absolute_address = states[i].absolute_address;

        if (absolute_address != 0)
        {
            DEBUG_PRINT(LOG_PREFIX "Patch %02d [ ON]: offset=0x%06lX, addr=0x%08lX, old=0x%08lX, new=0x%08lX\n",
                        i,
                        defs[i].address_offset,
                        absolute_address,
                        states[i].previous_value,
                        _lw(absolute_address));
        }
        else
        {
            DEBUG_PRINT(LOG_PREFIX "Patch %02d [OFF]: offset=0x%06lX\n",
                        i,
                        defs[i].address_offset);
        }
    }
#else
    (void)defs;
    (void)states;
    (void)start_patch;
    (void)end_patch;
#endif
}

static bool precheck_string_patches(const StringPatchDef *defs, int start_patch, int end_patch, u32 base_address)
{
    for (int i = start_patch; i <= end_patch; i++)
    {
        const StringPatchDef *this_def = &defs[i];
        const char *target_string_ptr = (const char *)(base_address + this_def->address_offset);

        if (this_def->patch_length > this_def->expected_length || memcmp(target_string_ptr, this_def->expected_string, this_def->expected_length) != 0)
        {
            DEBUG_PRINT(LOG_PREFIX "String precheck failed at patch %d (addr=0x%08lX, expected=\"%s\")\n",
                        i, (u32)target_string_ptr, this_def->expected_string);
            return false;
        }
    }

    return true;
}

static void apply_string_patches(const StringPatchDef *defs, StringPatchState *states, int start_patch, int end_patch, u32 base_address)
{
    for (int i = start_patch; i <= end_patch; i++)
    {
        const StringPatchDef *this_def = &defs[i];
        char *target_string_ptr = (char *)(base_address + this_def->address_offset);

        if(states)
        {
            states[i].absolute_address = target_string_ptr;
        }

        memset(target_string_ptr, 0, this_def->expected_length);
        memcpy(target_string_ptr, this_def->patch_string, this_def->patch_length);
    }
}

static bool revert_string_patches(const StringPatchDef *defs, StringPatchState *states, int start_patch, int end_patch)
{
    bool any_reverted = false;
    for (int i = start_patch; i <= end_patch; i++)
    {
        if (states[i].absolute_address != NULL)
        {
            const StringPatchDef *this_def = &defs[i];
            memcpy(states[i].absolute_address, this_def->expected_string, this_def->expected_length);
            states[i].absolute_address = NULL;
            any_reverted = true;
        }
    }

    return any_reverted;
}

static void initialize_string_patches(StringPatchState *states, int start_patch, int end_patch)
{
    for (int i = start_patch; i <= end_patch; i++)
    {
        states[i].absolute_address = NULL;
    }
}

static void debug_print_string_patches(const StringPatchDef *defs, const StringPatchState *states, int start_patch, int end_patch)
{
#ifdef DEBUG
    for (int i = start_patch; i <= end_patch; i++)
    {
        char *absolute_address = states[i].absolute_address;

        if (absolute_address != NULL)
        {
            DEBUG_PRINT(LOG_PREFIX "StringPatch %02d [ ON]: offset=0x%06lX, addr=0x%08lX, old=\"%s\", new=\"%s\"\n",
                        i,
                        defs[i].address_offset,
                        (u32)absolute_address,
                        defs[i].expected_string,
                        absolute_address);
        }
        else
        {
            DEBUG_PRINT(LOG_PREFIX "StringPatch %02d [OFF]: offset=0x%06lX\n",
                        i,
                        defs[i].address_offset);
        }
    }
#else
    (void)defs;
    (void)states;
    (void)start_patch;
    (void)end_patch;
#endif
}

static inline void flush_caches(void)
{
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    DEBUG_PRINT(LOG_PREFIX "Flushed caches.\n");
}
