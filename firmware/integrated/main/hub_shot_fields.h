#pragma once
#include "cJSON.h"
#include "gbs_shot.h"
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// Include selected numeric candidates for later comparison, never promote
// a volume, target, scale battery or final result to a live weight.
static bool shot_candidate(const char *key)
{
    if (!key || !*key || strlen(key)>56) return false;
    char lower[57];
    for (size_t i=0; ;i++) {
        unsigned char c=key[i];
        if (c && !isalnum(c) && c!='_') return false;
        lower[i]=(char)tolower(c);
        if (!c) break;
    }
    static const char *const denied[]={"token","auth","serial","secret","password","address","key","device","uuid","user","ident","_id","email"};
    for (unsigned i=0;i<sizeof(denied)/sizeof(*denied);i++) if (strstr(lower,denied[i])) return false;
    return !strncmp(lower,"brewing",7) || strstr(lower,"weight") || strstr(lower,"mass") || strstr(lower,"volume")
        || strstr(lower,"gram") || strstr(lower,"dosevalue") || strstr(lower,"flowrate")
        || strstr(lower,"scalereading") || strstr(lower,"yield");
}

// Observe only the row chosen by the existing LAST_COFFEE reader. Even a
// provisional row with no duration or valid=false can carry a measurement.
typedef struct {
    int64_t time_ms;
    double dose, numerator, seconds;
    int valid;
} shot_recent_t;

static double shot_number(const cJSON *item, const char *key)
{
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(item, key);
    return cJSON_IsNumber(n) && isfinite(n->valuedouble) ? n->valuedouble : NAN;
}

static shot_recent_t shot_recent_fields(const cJSON *reply, int64_t time_ms)
{
    const cJSON *output = cJSON_GetObjectItemCaseSensitive(reply, "output");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(output, "lastCoffees");
    shot_recent_t row = {.dose=NAN, .numerator=NAN, .seconds=NAN, .valid=-1};
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        if (time_ms <= 0 || shot_number(item, "time") != time_ms) continue;
        row.time_ms = time_ms;
        row.dose = shot_number(item, "doseValue");
        row.numerator = shot_number(item, "doseValueNumerator");
        row.seconds = shot_number(item, "extractionSeconds");
        const cJSON *valid = cJSON_GetObjectItemCaseSensitive(item, "valid");
        if (cJSON_IsBool(valid)) row.valid = cJSON_IsTrue(valid);
        break;
    }
    return row;
}

static const char *shot_fields(cJSON *out,const char *payload,bool first)
{
    static const char *const fields[]={
        "BrewingStartedGroup1DoseIndex","BrewingUpdateGroup1Ev","BrewingUpdateGroup1Time",
        "BrewingUpdateGroup1Backflush","FlushStoppedGroup1Time","FlushStoppedGroup1DoseIndex",
        "BrewingStoppedGroup1Time","BrewingStoppedGroup1DoseIndex","BrewingStoppedGroup1StopType",
        "BrewingStoppedGroup1StopReason"
    };
    cJSON *root=cJSON_ParseWithOpts(payload,NULL,true);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return first ? "first" : "unparsed";
    }
    bool present[10]={0};
    for (unsigned i=0;i<10;i++) {
        cJSON *v=cJSON_GetObjectItemCaseSensitive(root,fields[i]);
        if (!v || cJSON_IsNull(v)) continue;
        present[i]=true;
        if (cJSON_IsNumber(v) || cJSON_IsBool(v) ||
            (cJSON_IsString(v) && strlen(v->valuestring)<=32 &&
             strspn(v->valuestring,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_ .-")==strlen(v->valuestring)))
            cJSON_AddItemToObject(out,fields[i],cJSON_Duplicate(v,false));
    }
    cJSON *v;
    cJSON_ArrayForEach(v,root) {
        if (!shot_candidate(v->string) || cJSON_GetObjectItemCaseSensitive(out,v->string)) continue;
        if (cJSON_IsNumber(v) && isfinite(v->valuedouble))
            cJSON_AddNumberToObject(out,v->string,v->valuedouble);
        if (cJSON_IsString(v) && *v->valuestring && strlen(v->valuestring)<=20) {
            char *end;
            double n=strtod(v->valuestring,&end);
            if (!*end && isfinite(n)) cJSON_AddNumberToObject(out,v->string,n);
        }
    }
    cJSON *ev=cJSON_GetObjectItemCaseSensitive(root,fields[1]);
    cJSON *flush=cJSON_GetObjectItemCaseSensitive(root,fields[3]);
    bool ev_off=cJSON_IsFalse(ev) || (cJSON_IsString(ev) && !strcmp(ev->valuestring,"false"));
    bool backflush=cJSON_IsTrue(flush) || (cJSON_IsString(flush) && !strcmp(flush->valuestring,"true"));
    cJSON_Delete(root);
    if (first) return "first";
    if (present[4] || present[5]) return "flush";
    if (present[6] || present[7] || present[8] || present[9]) return "stop";
    if (backflush) return "backflush";
    if (ev_off) return "evOff";
    if (present[0]) return "start";
    if (present[1] || present[2] || present[3]) return "update";
    return "other";
}

// Only the two observed mass fields are readings. Parse on the display task, never in NimBLE.
static bool shot_display_event(gbs_shot_event_t *e, const char *payload, int64_t received_ms)
{
    cJSON *fields = cJSON_CreateObject();
    if (!fields) return false;
    const char *kind = shot_fields(fields, payload, false);
    *e = (gbs_shot_event_t){.received_ms=received_ms, .seconds=NAN, .grams=NAN, .target_grams=NAN};
    bool valid = true;
    if (!strcmp(kind, "start")) {
        const cJSON *dose = cJSON_GetObjectItemCaseSensitive(fields, "BrewingStartedGroup1DoseIndex");
        valid = cJSON_IsNumber(dose) || (cJSON_IsString(dose) && *dose->valuestring);
        e->kind = SHOT_START;
        if (cJSON_IsString(dose)) {
            if (!strcmp(dose->valuestring, "DoseA")) e->dose = 1;
            if (!strcmp(dose->valuestring, "DoseB")) e->dose = 2;
        }
    } else if (!strcmp(kind, "update") || !strcmp(kind, "evOff")) {
        e->kind = !strcmp(kind, "update") ? SHOT_UPDATE : SHOT_VALVE_OFF;
        e->seconds = shot_number(fields, "BrewingUpdateGroup1Time");
        e->grams = shot_number(fields, "BrewingUpdateGroup1Mass");
    } else if (!strcmp(kind, "stop")) {
        e->kind = SHOT_STOP;
        e->seconds = shot_number(fields, "BrewingStoppedGroup1Time");
        e->grams = shot_number(fields, "BrewingStoppedGroup1Mass");
        e->target_grams = shot_number(fields, "BrewingStoppedGroup1MassTarget");
    } else if (!strcmp(kind, "backflush") || !strcmp(kind, "flush")) {
        e->kind = SHOT_RESET;
    } else valid = false;
    cJSON_Delete(fields);
    return valid;
}
