// Read the three small subsets of the E65W SQLite snapshot needed for one receipt.
// No SQL execution, filesystem, overflow pages, or guessed offsets on schema changes.
// Reference: https://www.sqlite.org/fileformat.html
#include "grind_adjustment.h"
#include "logic.h"
#include <string.h>
#include <strings.h>

enum { PAGE = 4096, MAX_FIELDS = 16, MAX_PAGES = GBS_ADJUSTMENT_LIMIT / PAGE };
typedef struct { const uint8_t *data; unsigned type, size; } value_t;
typedef struct {
    const uint8_t *data;
    unsigned pages;
    uint8_t seen[(MAX_PAGES + 7) / 8];
} snapshot_t;
typedef bool (*visit_t)(void *, unsigned, const value_t *, unsigned);

static unsigned big(const uint8_t *p, unsigned bytes)
{
    unsigned n = 0;
    while (bytes--) n = n * 256 + *p++;
    return n;
}

// Only lengths, serial types and positive row numbers within 31 bits are used.
static bool varint(const uint8_t **p, const uint8_t *end, unsigned *out)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 5 && *p < end; ++i) {
        unsigned v = *(*p)++;
        if (n > 0xffffff) return false;
        n = n * 128 + (v & 127);
        if (!(v & 128)) { *out = n; return true; }
    }
    return false;
}

static bool record(const uint8_t *p, unsigned size, unsigned row,
                   visit_t visit, void *arg)
{
    const uint8_t *start = p, *end = p + size;
    unsigned header, count = 0;
    if (!varint(&p, end, &header) || header > size || header < (unsigned)(p - start)) return false;
    const uint8_t *stop = start + header, *data = stop;
    value_t values[MAX_FIELDS];
    static const uint8_t fixed[] = {0,1,2,3,4,6,8,8,0,0};
    while (p < stop) {
        unsigned type;
        if (count >= MAX_FIELDS || !varint(&p, stop, &type) || type == 10 || type == 11) return false;
        unsigned bytes = type < 10 ? fixed[type] : (type - 12) / 2;
        if (bytes > (unsigned)(end - data)) return false;
        values[count++] = (value_t){data, type, bytes};
        data += bytes;
    }
    return data == end && visit(arg, row, values, count);
}

// Rowid tables have table b-trees. The six recipe entries use one WITHOUT ROWID
// index leaf. Refuse unsupported shapes instead of omitting a possible match.
static bool walk(snapshot_t *db, unsigned page, unsigned depth, bool index,
                 visit_t visit, void *arg)
{
    if (!page || page > db->pages || depth > 4) return false;
    unsigned slot = (page - 1) / 8, bit = 1u << ((page - 1) % 8);
    if (db->seen[slot] & bit) return false;
    db->seen[slot] |= bit;
    const uint8_t *base = db->data + (page - 1) * PAGE, *end = base + PAGE;
    const uint8_t *h = base + (page == 1 ? 100 : 0);
    bool branch = *h == 5;
    if (index ? *h != 10 : (!branch && *h != 13)) return false;
    unsigned count = big(h + 3, 2);
    const uint8_t *cells = h + (branch ? 12 : 8);
    if (count > (unsigned)(end - cells) / 2) return false;
    unsigned floor = big(h + 5, 2);
    if (floor > PAGE || floor < (unsigned)(cells - base) + 2 * count) return false;
    for (unsigned i = 0; i < count; ++i) {
        unsigned offset = big(cells + 2 * i, 2);
        if (offset < floor || offset >= PAGE) return false;
        const uint8_t *p = base + offset;
        if (branch) {
            if (PAGE - offset < 5 || !walk(db, big(p, 4), depth + 1, false, visit, arg)) return false;
        } else {
            unsigned bytes, row = 0;
            if (!varint(&p, end, &bytes) || (!index && !varint(&p, end, &row)) ||
                bytes > (unsigned)(end - p) || bytes > (index ? 1002u : PAGE - 35u) ||
                !record(p, bytes, row, visit, arg)) return false;
        }
    }
    return !branch || walk(db, big(h + 8, 4), depth + 1, false, visit, arg);
}

static int integer(value_t v)
{
    if (v.type == 8 || v.type == 9) return (int)v.type - 8;
    if (v.type < 1 || v.type > 4 || (v.data[0] & 128)) return -1;
    return (int)big(v.data, v.size);
}

static bool equal(value_t v, const char *s)
{
    return v.type >= 12 && v.size == strlen(s) && !memchr(v.data, 0, v.size) &&
        !strncasecmp((const char *)v.data, s, v.size);
}

typedef struct {
    const gbs_adjustment_cup_t *cup;
    unsigned grind_root, brew_root, recipe_root;
    unsigned grind, latest, brew_count, recipe_count;
    int recipe, data_id, cpr;
    gbs_spacing_t spacing;
} lookup_t;

// Match the declared columns in order. Each listed field has a simple type
// declaration in the supported export, followed by inline or table constraints.
static bool columns(value_t sql, const char *names)
{
    if (sql.type < 12) return false;
    const uint8_t *p = memchr(sql.data, '(', sql.size), *end = sql.data + sql.size;
    while (*names) {
        if (!p || p == end) return false;
        ++p;
        while (p < end && (*p == ' ' || *p == '\n' || *p == '\t' || *p == '"')) ++p;
        size_t n = strcspn(names, " ");
        if ((size_t)(end - p) <= n || memcmp(p, names, n) || (p[n] != ' ' && p[n] != '"')) return false;
        p += n;
        p = memchr(p, ',', (size_t)(end - p));
        names += n;
        if (*names) ++names;
    }
    return true;
}

static bool schema(void *arg, unsigned row, const value_t *v, unsigned count)
{
    (void)row;
    lookup_t *l = arg;
    if (count != 5) return false;
    if (!equal(v[0], "table")) return true;
    const char *fields;
    unsigned *root;
    if (equal(v[1], "grind_log")) {
        root = &l->grind_root;
        fields = "grind_id grind_uuid grind_date_time recipe_index recipe_data_id grind_ddd grind_duration "
                 "grind_duration_noload grind_weight grind_successfull grind_trigger_id recipe_gbs_enabled recipe_cpr_id";
    } else if (equal(v[1], "brew_events")) {
        root = &l->brew_root;
        fields = "brew_id brew_uuid brew_device_id brew_group brew_dose_index brew_dose_type_id brew_stop_target "
                 "brew_validity brew_duration brew_volume brew_mass grind_id";
    } else if (equal(v[1], "recipe_entries")) {
        root = &l->recipe_root;
        fields = "recipe_index recipe_data_id recipe_active recipe_gbs_data recipe_cpr_id";
    } else return true;
    int page = integer(v[3]);
    if (*root || page <= 1 || !columns(v[4], fields)) return false;
    *root = (unsigned)page;
    return true;
}

static bool grinding(void *arg, unsigned row, const value_t *v, unsigned count)
{
    lookup_t *l = arg;
    if (count < 13 || v[0].type != 0 || !row || row <= l->latest) return false;
    l->latest = row;
    if (!equal(v[1], l->cup->grind_uuid)) return true;
    int gap = integer(v[5]);
    if (l->grind || integer(v[9]) != 1 || integer(v[11]) != 1 || gap <= 0 || gap > 65535) return false;
    l->grind = row;
    l->recipe = integer(v[3]);
    l->data_id = integer(v[4]);
    l->cpr = integer(v[12]);
    l->spacing.grind_um10 = (uint16_t)gap;
    return l->recipe >= 0 && l->data_id > 0 && l->cpr >= 0;
}

static bool brewing(void *arg, unsigned row, const value_t *v, unsigned count)
{
    (void)row;
    lookup_t *l = arg;
    if (count < 12) return false;
    bool id = equal(v[1], l->cup->brew_uuid);
    bool grind = integer(v[11]) == (int)l->grind;
    if (!id && !grind) return true;
    return id && grind && ++l->brew_count == 1 && integer(v[7]) == 1 &&
        integer(v[8]) == (int)l->cup->duration_ms && integer(v[10]) == (int)l->cup->mass_mg;
}

static bool recipe(void *arg, unsigned row, const value_t *v, unsigned count)
{
    (void)row;
    lookup_t *l = arg;
    if (count != 5) return false;
    if (integer(v[0]) != l->recipe) return true;
    if (++l->recipe_count != 1 || integer(v[1]) != l->data_id || integer(v[2]) != 1 ||
        integer(v[4]) != l->cpr || v[3].type < 12 || v[3].size < 3 || v[3].size > 512) return false;
    const uint8_t *json = v[3].data;
    // The recipe metadata is a flat object. Bound nesting before calling cJSON.
    if (json[0] != '{' || memchr(json + 1, '{', v[3].size - 1) || memchr(json, '[', v[3].size) ||
        memchr(json, 0, v[3].size)) return false;
    const char *end = NULL;
    cJSON *j = cJSON_ParseWithLengthOpts((const char *)json, v[3].size, &end, false);
    const cJSON *gap = cJSON_GetObjectItemCaseSensitive(j, "coursenessDeciMym");
    bool valid = end == (const char *)json + v[3].size && cJSON_IsNumber(gap) &&
        gap->valueint > 0 && gap->valueint <= 65535 && gap->valuedouble == gap->valueint;
    for (const cJSON *item = gap ? gap->next : NULL; item; item = item->next)
        if (item->string && !strcmp(item->string, "coursenessDeciMym")) valid = false;
    if (valid) l->spacing.recipe_um10 = (uint16_t)gap->valueint;
    cJSON_Delete(j);
    return valid;
}

bool gbs_adjustment_match(const uint8_t *data, size_t size,
                          const gbs_adjustment_cup_t *cup, gbs_spacing_t *out)
{
    if (!out) return false;
    *out = (gbs_spacing_t){0};
    if (!cup || !cup->grind_uuid || !cup->brew_uuid || !gbs_uuid_valid(cup->grind_uuid) ||
        !gbs_uuid_valid(cup->brew_uuid) || !cup->duration_ms || !cup->mass_mg ||
        cup->duration_ms > 65535 || cup->mass_mg > INT32_MAX ||
        !data || size < PAGE || size > GBS_ADJUSTMENT_LIMIT || size % PAGE ||
        memcmp(data, "SQLite format 3", 16) || big(data+16,2) != PAGE || data[20] ||
        big(data+28,4) != size / PAGE || big(data+56,4) != 1) return false;
    snapshot_t db = {.data=data, .pages=(unsigned)(size / PAGE)};
    lookup_t l = {.cup=cup};
    if (!walk(&db, 1, 0, false, schema, &l) ||
        !walk(&db, l.grind_root, 0, false, grinding, &l) || !l.grind || l.latest != l.grind ||
        !walk(&db, l.brew_root, 0, false, brewing, &l) || !l.brew_count ||
        !walk(&db, l.recipe_root, 0, true, recipe, &l) || !l.recipe_count) return false;
    *out = l.spacing;
    return true;
}
