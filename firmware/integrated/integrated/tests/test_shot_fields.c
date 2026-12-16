#include "hub_shot_fields.h"
#include <assert.h>
#include <stdio.h>

static void check(const char *input, bool first, const char *expected)
{
    cJSON *out = cJSON_CreateObject();
    assert(!strcmp(shot_fields(out, input, first), expected));
    cJSON_Delete(out);
}

static void display_events(void)
{
    gbs_shot_t s = {0};
    gbs_shot_event_t e;
    assert(!shot_display_event(&e, "{\"doseValue\":7}", 800));
    assert(!shot_display_event(&e, "{\"BrewingStartedGroup1DoseIndex\":true}", 800));
    assert(shot_display_event(&e, "{\"BrewingStoppedGroup1Time\":34}", 900));
    gbs_shot_accept(&s, &e, 22, 30);
    assert(s.phase==SHOT_HIDDEN);
    assert(shot_display_event(&e, "{\"BrewingStartedGroup1DoseIndex\":\"DoseA\"}", 1000));
    assert(e.kind==SHOT_START && e.dose==1);
    e.job=1;
    gbs_shot_accept(&s, &e, 22, 30);
    assert(s.phase==SHOT_RUNNING && isnan(s.rate) && isnan(s.grams) && !s.count);
    assert(shot_display_event(&e, "{\"BrewingUpdateGroup1Time\":0.1,\"BrewingUpdateGroup1Volume\":12,"
        "\"BrewingUpdateGroup1MassTarget\":20,\"doseValue\":30}", 1100));
    gbs_shot_accept(&s, &e, 99, 99);
    assert(!s.count && isnan(s.grams) && s.goal_g==22 && s.goal_s==30);
    // The first valve-on packet can carry the weight of the cup before the scale tares.
    e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=1300,.seconds=0.3,.grams=238};
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.seconds==0.3 && !s.count && s.max_g==0 && isnan(s.grams) && isnan(s.peak));
    e.seconds=0.7; e.received_ms=1700; e.grams=237.9;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(!s.count && isnan(s.grams) && s.goal_g==22);
    assert(shot_display_event(&e, "{\"BrewingUpdateGroup1Time\":1,\"BrewingUpdateGroup1Mass\":0}", 2000));
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==1 && s.grams==0 && isnan(s.rate));
    e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.seconds=2,.grams=1,.received_ms=3000};
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.rate==1 && gbs_shot_clock(&s,3500)==2.5);
    e.seconds=3; e.grams=5; e.received_ms=4000;
    gbs_shot_accept(&s, &e, 0, 0);
    e.grams=50;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==3 && s.grams==5 && s.rate==2.5 && s.peak==2.5);
    assert(shot_display_event(&e, "{\"BrewingUpdateGroup1Time\":3.5,\"BrewingUpdateGroup1Mass\":5.5,"
        "\"BrewingUpdateGroup1Ev\":false}", 5000));
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.phase==SHOT_SETTLING && gbs_shot_clock(&s,9500)==3.5 && s.count==4);
    assert(shot_display_event(&e, "{\"BrewingStoppedGroup1Time\":3.5,\"BrewingStoppedGroup1Mass\":7.1,"
        "\"BrewingStoppedGroup1MassTarget\":7}", 9600));
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.phase==SHOT_COMPLETE && s.grams==7.1 && s.peak==3.0 && s.goal_g==7 && s.count==4);
    gbs_shot_clock(&s,14600);
    assert(s.phase==SHOT_HIDDEN);
    e=(gbs_shot_event_t){.kind=SHOT_START,.job=2,.received_ms=15000};
    gbs_shot_accept(&s, &e, NAN, NAN);
    assert(s.count==0 && isnan(s.peak) && !s.goal_s && !s.goal_g);
    e=(gbs_shot_event_t){.kind=SHOT_STOP,.received_ms=15001,.seconds=26,.grams=42};
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.phase==SHOT_RUNNING && isnan(s.grams));
    e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=15100,.seconds=0.1,.grams=185};
    gbs_shot_accept(&s, &e, 0, 0);
    assert(!s.count && isnan(s.grams));
    e=(gbs_shot_event_t){.kind=SHOT_START,.job=3,.received_ms=15150};
    gbs_shot_accept(&s, &e, 30, 29);
    e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=15200,.seconds=0.05,.grams=2};
    gbs_shot_accept(&s, &e, 0, 0);
    // Even a light container below the recipe weight cannot set the first point.
    assert(!s.count && isnan(s.grams) && s.max_g==0 && isnan(s.peak));
    e.seconds=1.1; e.received_ms=16250; e.grams=0;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==1 && s.max_g==0 && s.grams==0 && isnan(s.peak));
    e.seconds=1.2; e.received_ms=16350; e.grams=190;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==1 && s.max_g==0 && isnan(s.grams) && isnan(s.rate));
    e.seconds=1.5; e.received_ms=16650; e.grams=0.4;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==2 && s.peak>0);
    e.seconds=1.7; e.received_ms=16850; e.grams=0;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==1 && s.max_g==0 && s.grams==0 && isnan(s.peak));
    e.seconds=2.7; e.received_ms=17850; e.grams=3;
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.count==2 && fabs(s.rate-3)<0.001);
    e=(gbs_shot_event_t){.kind=SHOT_START,.job=4,.received_ms=15000};
    gbs_shot_accept(&s, &e, 0, 0);
    for(int i=0;i<=400;i++) {
        if(i==25 || i==26) continue;
        e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=15000+1000*i,.seconds=i,.grams=i};
        gbs_shot_accept(&s, &e, 0, 0);
        if(i==27) assert(isnan(s.rate));
    }
    unsigned gaps=0;
    for(unsigned i=0;i<s.count;i++) gaps+=s.points[i].gap_before;
    assert(gaps==1);
    assert(s.count<=128 && s.rate==1 && s.points[0].seconds==0 && s.points[s.count-1].seconds==400);
    assert(shot_display_event(&e, "{\"BrewingUpdateGroup1Backflush\":true}", 415010));
    gbs_shot_accept(&s, &e, 0, 0);
    assert(s.phase==SHOT_HIDDEN);
    e=(gbs_shot_event_t){.kind=SHOT_START,.job=5,.received_ms=500000};
    gbs_shot_accept(&s, &e, 30, 30);
    e=(gbs_shot_event_t){.kind=SHOT_VALVE_OFF,.received_ms=500500,.seconds=0.5,.grams=1};
    gbs_shot_accept(&s, &e, 0, 0);
    gbs_shot_clock(&s,510500);
    assert(s.phase==SHOT_HIDDEN);

    // A lost zero notification must not suppress the rest of a shot.
    e=(gbs_shot_event_t){.kind=SHOT_START,.job=6,.received_ms=600000};
    gbs_shot_accept(&s,&e,35,30);
    e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=602000,.seconds=2,.grams=230};
    gbs_shot_accept(&s,&e,0,0);
    e.received_ms+=2000; e.seconds=4;
    gbs_shot_accept(&s,&e,0,0);
    assert(!s.count && isnan(s.grams) && !s.max_g);
    e.received_ms+=1000; e.seconds=5; e.grams=1.5;
    gbs_shot_accept(&s,&e,0,0);
    assert(s.count==1 && s.grams==1.5 && s.max_g==1.5 && isnan(s.rate));
    e.received_ms+=1000; e.seconds=6; e.grams=3;
    gbs_shot_accept(&s,&e,0,0);
    assert(s.count==2 && s.rate==1.5 && s.peak==1.5);
}

static void flush_or_manual(void)
{
    gbs_shot_t s = {0};
    for (unsigned round=0; round<2; ++round) {
        // Flush just after a finished shot, before and after the grinder acknowledges it.
        int64_t now = 20000 * (round+1);
        gbs_shot_event_t e = {.kind=SHOT_START,.job=round+1,.received_ms=now};
        gbs_shot_accept(&s,&e,35,30);
        assert(s.phase==SHOT_RUNNING);
        e.kind=SHOT_STOP; e.seconds=2; e.grams=2; e.received_ms+=2000;
        gbs_shot_accept(&s,&e,0,0);
        assert(s.phase==SHOT_COMPLETE);
        e.kind=SHOT_START; e.job=round?0:e.job; e.received_ms=now+5000;
        gbs_shot_accept(&s,&e,35,0);
        assert(s.phase==SHOT_PENDING);
        for (unsigned i=0; i<=3; i++) {
            e.kind=SHOT_UPDATE; e.received_ms+=1000; e.seconds=i+0.1; e.grams=i*6;
            gbs_shot_accept(&s,&e,0,0);
            assert(s.phase==SHOT_PENDING);
        }
        e.kind=SHOT_VALVE_OFF; e.seconds=3.8; e.received_ms+=900;
        gbs_shot_accept(&s,&e,0,0);
        assert(s.phase==SHOT_HIDDEN);
        assert(shot_display_event(&e,"{\"FlushStoppedGroup1Time\":3.8}",now+10500));
        gbs_shot_accept(&s,&e,0,0);
        assert(s.phase==SHOT_HIDDEN);
    }
    gbs_shot_event_t e = {.kind=SHOT_START,.received_ms=60000};
    gbs_shot_accept(&s,&e,20,0);
    for (int i=0; i<=5; ++i) {
        e.kind=SHOT_UPDATE; e.seconds=i; e.grams=i; e.received_ms=60000+1000*i;
        gbs_shot_accept(&s,&e,0,0);
        assert(s.phase==(i<5?SHOT_PENDING:SHOT_RUNNING));
    }
    assert(s.count==6 && s.points[0].grams==0 && s.rate==1 && s.seconds==5);
}

int main(void)
{
    flush_or_manual();
    display_events();
    check("{\"BrewingStoppedGroup1Time\":20}", true, "first");
    check("{\"BrewingStartedGroup1DoseIndex\":0}", false, "start");
    check("{\"BrewingUpdateGroup1Time\":1.25,\"BrewingUpdateGroup1Ev\":true}", false, "update");
    check("{\"BrewingUpdateGroup1Backflush\":true}", false, "backflush");
    check("{\"BrewingUpdateGroup1Ev\":\"false\"}", false, "evOff");
    check("{\"BrewingStoppedGroup1Time\":26.22}", false, "stop");
    check("{\"FlushStoppedGroup1Time\":5.2}", false, "flush");
    check("{}", false, "other");
    check("{", false, "unparsed");

    // Hypothetical fields only. Avoid assuming a unit or a live mass.
    cJSON *out = cJSON_CreateObject();
    assert(!strcmp(shot_fields(out,
        "{\"BrewingUpdateGroup1Time\":7,\"BrewingUpdateGroup1Weight\":\"2.75\","
        "\"BrewingUpdateGroup1Volume\":3,\"doseValue\":0,\"weightToken\":123,"
        "\"scaleBattery\":56,\"authMass\":45,\"mass\":\"invalid\",\"recipeGrams\":20}",
        false), "update"));
    assert(cJSON_GetArraySize(out) == 5);
    assert(shot_number(out, "BrewingUpdateGroup1Weight") == 2.75);
    assert(shot_number(out, "BrewingUpdateGroup1Volume") == 3);
    assert(shot_number(out, "recipeGrams") == 20 && shot_number(out, "doseValue") == 0);
    assert(isnan(shot_number(out, "weightToken")) && isnan(shot_number(out, "mass")));
    cJSON_Delete(out);

    cJSON *history = cJSON_Parse("{\"output\":{\"lastCoffees\":["
        "{\"time\":100,\"valid\":true,\"extractionSeconds\":29,\"doseValue\":34.8},"
        "{\"time\":120,\"valid\":false,\"doseValue\":6.5,\"doseValueNumerator\":65}]}}");
    shot_recent_t r = shot_recent_fields(history, 120);
    assert(r.valid == 0 && r.time_ms == 120 && r.dose == 6.5 && r.numerator == 65 && isnan(r.seconds));
    r = shot_recent_fields(history, 100);
    assert(r.valid == 1 && r.dose == 34.8 && r.seconds == 29 && isnan(r.numerator));
    assert(isnan(shot_recent_fields(history, 101).dose));
    assert(!shot_recent_fields(NULL, 0).time_ms);
    cJSON_Delete(history);
    puts("Shot event and Cloud sample filters passed");
    return 0;
}
