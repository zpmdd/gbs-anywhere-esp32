#include "grind_adjustment.h"
#include "gbs_ui_model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const gbs_adjustment_cup_t cup={
    "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa",
    "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb",32157,19400
};

static void bridge(void)
{
    gbs_ui_bridge_t s;
    const char *fmt="{\"phase\":\"ready\",\"last_outcome\":\"%s\",\"flow_job_uuid\":\"current\","
        "\"have_job\":%s,\"adjustment\":{\"grind_uuid\":\"%s\",\"state\":\"%s\","
        "\"grind_um10\":1320,\"recipe_um10\":%s}}";
    for(unsigned i=0;i<8;++i) {
        char json[400];
        snprintf(json,sizeof(json),fmt,i==1?"delivery_unknown":"success",i==2?"true":"false",
                 i==3?"previous":"current",i==4?"checking":i==5?"unknown":"confirmed",
                 i==6?"0":i==7?"239.7":"1336");
        assert(gbs_ui_parse_bridge(json,&s));
        assert(s.adjustment_checking==(i==4));
        assert(s.grind_um10==(i?0:1320) && s.recipe_um10==(i?0:1336));
    }
}

int main(int argc,char **argv)
{
    assert(argc>1);
    bridge();
    uint8_t *bytes=malloc(GBS_ADJUSTMENT_LIMIT);
    assert(bytes);
    for(int i=1;i<argc;++i) {
        FILE *f=fopen(argv[i],"rb");
        assert(f);
        size_t size=fread(bytes,1,GBS_ADJUSTMENT_LIMIT,f); fclose(f);
        gbs_spacing_t out;
        bool ok=gbs_adjustment_match(bytes,size,&cup,&out);
        if (i<=3) {
            assert(ok && out.grind_um10==1320);
            assert(out.recipe_um10==(i==1?1336:i==2?1281:1320));
            assert(!gbs_adjustment_match(bytes,size-1,&cup,&out));
            gbs_adjustment_cup_t wrong=cup; wrong.mass_mg++;
            assert(!gbs_adjustment_match(bytes,size,&wrong,&out));
            wrong=cup; wrong.duration_ms++;
            assert(!gbs_adjustment_match(bytes,size,&wrong,&out));
            wrong=cup; wrong.grind_uuid=cup.brew_uuid;
            assert(!gbs_adjustment_match(bytes,size,&wrong,&out));
            wrong=cup; wrong.brew_uuid=cup.grind_uuid;
            assert(!gbs_adjustment_match(bytes,size,&wrong,&out));
            for (size_t at=0;at<size;at+=4096) {
                size_t page=at?at:100;
                uint8_t saved=bytes[page];
                bytes[page]=0;
                assert(!gbs_adjustment_match(bytes,size,&cup,&out));
                bytes[page]=saved;
            }
        } else {
            if(ok) fprintf(stderr,"Unexpected match: %s\n",argv[i]);
            assert(!ok && !out.grind_um10 && !out.recipe_um10);
        }
    }
    free(bytes);
    puts("S31 spacing: coarser, finer, unchanged, stale, invalid, malformed snapshots and UI isolation passed");
}
