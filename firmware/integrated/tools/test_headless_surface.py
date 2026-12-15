"""Exercise the actual headless handlers and preference persistence without network or hardware."""
from pathlib import Path
import subprocess
import tempfile
from host_cjson import cjson_source_dir

root = Path(__file__).resolve().parents[1]
http = (root / "main/hub_http.c").read_text()
worker = (root / "integrated/main/main.c").read_text()


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2] + "\n"


fixture = r'''
#include "cJSON.h"
#include "gbs_ui_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef int nvs_handle_t;
typedef struct { int method; const char *body; } httpd_req_t;
enum { ESP_OK, NVS_READWRITE, HTTP_POST };
static bool authorized, busy, fail_commit, saved, live, queued;
static int writes;
static char reply[256];
static gbs_ui_machine_t latest;
static bool hub_grinder_begin_maintenance(void) { if (busy) return false; return busy=true; }
static void hub_grinder_end_maintenance(void) { assert(busy); busy=false; }
static void hub_grinder_follow_enable(bool value) { live=value; }
static int nvs_open(const char *ns,int mode,int *n) { assert(!strcmp(ns,"gbs_display")); *n=mode; return 0; }
static void nvs_close(int h) { assert(h); }
static int nvs_get_u8(int h,const char *key,uint8_t *v) {
    assert(h && !strcmp(key,"follow_grinder")); *v=saved; return 0;
}
static int nvs_set_u8(int h,const char *key,uint8_t v) {
    assert(h && !strcmp(key,"follow_grinder")); ++writes; if(!fail_commit) saved=v; return 0;
}
static int nvs_commit(int h) { assert(h); return fail_commit; }
static int require_authorized(httpd_req_t *r) { assert(r); return authorized?0:1; }
static int read_json_body(httpd_req_t *r,char *b,size_t n) {
    assert(authorized);return snprintf(b,n,"%s",r->body)>=(int)n;
}
static int hub_routes_send_json(httpd_req_t *r,const char *s) {
    assert(authorized && r && strlen(s)<sizeof(reply)); strcpy(reply,s); return 200;
}
static int hub_routes_send_bad_request(httpd_req_t *r,const char *s) { assert(r && s);return 400; }
static int hub_routes_send_service_unavailable(httpd_req_t *r,const char *s) { assert(r && s);return 503; }
static void httpd_resp_set_hdr(httpd_req_t *r,const char *k,const char *v) { assert(r && k && v); }
static bool gbs_hub_request_scale_refresh(void) { assert(authorized); if(queued) return false; return queued=true; }
static bool gbs_hub_read(gbs_ui_machine_t *m,uint32_t *id,gbs_ui_control_t *c) {
    assert(authorized && id && c); *m=latest; return true;
}
'''
checks = r'''
int main(void)
{
    httpd_req_t r={HTTP_POST,"{\"enabled\":true}"};
    grinder_follow_handler(&r); scale_status_handler(&r);
    assert(!writes && !queued && !live);
    authorized=true;
    r.body="{\"enabled\":1}"; assert(grinder_follow_handler(&r)==400 && !writes);
    r.body="{\"enabled\":true}"; busy=true;
    assert(grinder_follow_handler(&r)==503 && !writes); busy=false;
    fail_commit=true;
    assert(grinder_follow_handler(&r)==503 && !busy && !live);
    fail_commit=false;
    assert(grinder_follow_handler(&r)==200 && !busy && live && saved);
    assert(grinder_follow_handler(&r)==200 && writes==2);
    r.body="{\"enabled\":false}"; assert(grinder_follow_handler(&r)==200 && !live && !saved);
    assert(scale_status_handler(&r)==200 && queued && scale_status_handler(&r)==503);
    r.method=0;
    latest=(gbs_ui_machine_t){.available=true,.scale_connected_known=true,.scale_connected=true,
        .scale_battery_known=true,.scale_battery_percent=82,.scale_battery_last_known=true,
        .scale_battery_last_percent=54};
    assert(scale_status_handler(&r)==200 && strstr(reply,"\"batteryPercent\":82"));
    latest.scale_stale=true;
    assert(scale_status_handler(&r)==200 && strstr(reply,"\"batteryPercent\":null") &&
           strstr(reply,"\"connected\":null") && strstr(reply,"\"lastBatteryPercent\":54"));
    return 0;
}
'''
source = fixture + function(worker, "bool hub_grinder_set_follow(")
for signature in ["static bool json_bool_value(", "static esp_err_t grinder_follow_handler(",
                  "static esp_err_t scale_status_handler("]:
    source += function(http, signature)
with tempfile.TemporaryDirectory() as temp:
    test = Path(temp) / "headless.c"
    test.write_text(source + checks)
    exe = test.with_suffix("")
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-I", str(cjson_source_dir()), "-I", str(root / "integrated/display"),
                    str(test), str(root / "build-integrated-host/cJSON.o"), "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Headless: authorization, idle follow settings, save failure, scale freshness and refresh admission passed")
