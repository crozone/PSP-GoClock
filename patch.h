#ifndef PATCH_H
#define PATCH_H

#include <psptypes.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef DEBUG_PRINT
#ifdef DEBUG
#include <pspsysclib.h>
#define DEBUG_PRINT(...) Kprintf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...) \
    do                   \
    {                    \
    } while (0)
#endif
#endif

#ifndef LOG_PREFIX
#define LOG_PREFIX "[Patch] "
#endif

typedef struct
{
    u32 address_offset;
    u32 expected_value;
    u32 expected_value_mask;
    u32 patch_value;
    u32 patch_value_mask;
} PatchDef;

typedef struct
{
    u32 absolute_address;
    u32 previous_value;
} PatchState;

typedef struct
{
    u32 address_offset;
    const char *expected_string;
    size_t expected_length; /* Includes null terminator */
    const char *patch_string;
    size_t patch_length; /* Includes null terminator */
} StringPatchDef;

typedef struct
{
    char *absolute_address;
} StringPatchState;

static bool precheck_patches(const PatchDef *defs, int start_patch, int end_patch, u32 base_address);
static void apply_patches(const PatchDef *defs, PatchState *states, int start_patch, int end_patch, u32 base_address, u32 patch_override, u32 patch_override_mask);
static bool revert_patches(PatchState *states, int start_patch, int end_patch);
static void initialize_patches(PatchState *states, int start_patch, int end_patch);
static void debug_print_patches(const PatchDef *defs, const PatchState *states, int start_patch, int end_patch);

static bool precheck_string_patches(const StringPatchDef *defs, int start_patch, int end_patch, u32 base_address);
static void apply_string_patches(const StringPatchDef *defs, StringPatchState *states, int start_patch, int end_patch, u32 base_address);
static bool revert_string_patches(const StringPatchDef *defs, StringPatchState *states, int start_patch, int end_patch);
static void initialize_string_patches(StringPatchState *states, int start_patch, int end_patch);
static void debug_print_string_patches(const StringPatchDef *defs, const StringPatchState *states, int start_patch, int end_patch);

static inline void flush_caches(void);

#endif /* PATCH_H */
