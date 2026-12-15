#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The Owner export is inspected in volatile memory only.
#define GBS_ADJUSTMENT_LIMIT (2u * 1024u * 1024u)
typedef struct {
    const char *grind_uuid, *brew_uuid;
    uint32_t duration_ms, mass_mg;
} gbs_adjustment_cup_t;

typedef struct {
    uint16_t grind_um10, recipe_um10; // Measured and saved spacing in tenths of a micrometre.
} gbs_spacing_t;

bool gbs_adjustment_match(const uint8_t *snapshot, size_t size,
                          const gbs_adjustment_cup_t *cup, gbs_spacing_t *out);
