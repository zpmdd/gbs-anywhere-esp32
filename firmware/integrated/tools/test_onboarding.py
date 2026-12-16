#!/usr/bin/env python3
"""Exercise setup boundaries, credential escaping and crash-safe application reset."""
import re
import subprocess
import tempfile
from pathlib import Path
from validate_stability_foundation import function_body
from host_cjson import cjson_source_dir
ROOT = Path(__file__).resolve().parents[1]
def extract(source, name):
    match = re.search(r'(?:static )?(?:void|bool|esp_err_t|cJSON \*|const char \*)\s*'+name+r'\([^;{]*\)\s*\{', source)
    assert match, name
    return match.group()+function_body(source,name)+'}\n'
setup=(ROOT/'main/hub_onboarding.c').read_text()
config=(ROOT/'main/hub_config.c').read_text()
cloud=(ROOT/'main/hub_cloud.c').read_text()
PREFIX=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdatomic.h>
#include "cJSON.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_ALLOWED 5
#define GPIO_NUM_0 0
static int key_level=1;
static int gpio_get_level(int pin){assert(pin==0);return key_level;}
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_NO_MEM 2
#define ESP_ERR_INVALID_RESPONSE 3
#define ESP_ERR_NVS_NOT_FOUND 4
typedef int nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
static const char *names[]={"gbs_cfg","gbs_run","gbs_display","gbs_steam","lamabuddy","gbs_reset","unrelated"};
static bool values[]={1,1,1,1,1,1,1};
static int fail_at=-1, erase_count;
static esp_err_t nvs_flash_init(void){return ESP_OK;}
static esp_err_t nvs_open(const char *name,int mode,nvs_handle_t *h){(void)mode;for(int i=0;i<7;++i)if(!strcmp(names[i],name)){*h=i;return ESP_OK;}abort();}
static void nvs_close(nvs_handle_t h){(void)h;}
static esp_err_t nvs_get_u8(nvs_handle_t h,const char *key,uint8_t *out){assert(h==5&&!strcmp(key,"pending"));if(!values[5])return ESP_ERR_NVS_NOT_FOUND;*out=1;return ESP_OK;}
static esp_err_t nvs_erase_all(nvs_handle_t h){if(h==fail_at)return ESP_FAIL;values[h]=false;++erase_count;return ESP_OK;}
static esp_err_t nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
typedef struct {char username[97],password[129];} hub_cloud_settings_t;
typedef struct {int unused;} installation_key_t;
typedef struct {int unused;} cloud_tokens_t;
typedef struct {char *data;} http_response_t;
#define CUSTOMER_APP_URL "https://synthetic.example.test"
#define HTTP_METHOD_POST 1
static const char *expected_user,*expected_pass;
static esp_err_t cloud_http_request(const char *url,int method,const installation_key_t *key,const char *token,const char *body,http_response_t *response,int *status){
 (void)key;(void)token;assert(strstr(url,"/auth/signin")&&method==1);cJSON *j=cJSON_Parse(body);assert(j);
 assert(!strcmp(cJSON_GetObjectItem(j,"username")->valuestring,expected_user));assert(!strcmp(cJSON_GetObjectItem(j,"password")->valuestring,expected_pass));
 cJSON_Delete(j);*status=200;response->data=NULL;return ESP_OK;
}
static esp_err_t parse_tokens(const char *json,cloud_tokens_t *out){(void)json;(void)out;return ESP_OK;}
static void record_auth_error(const char *stage,esp_err_t err,int status){(void)stage;(void)err;(void)status;}
static void hub_http_response_reset(http_response_t *r){(void)r;}
static atomic_uint window_until_ms;
static bool restart_requested,overflow;
static char input_line[4096];
static char *line=input_line;
static size_t used;
static int64_t clock_us;
static const char *input;
static esp_err_t dispatch_result;
static int64_t esp_timer_get_time(void){return clock_us;}
static int test_getchar(void){return *input ? *input++ : EOF;}
static int test_printf(const char *format,...){(void)format;return 0;}
static const char *esp_err_to_name(esp_err_t err){(void)err;return "test";}
static void vTaskDelay(int ticks){(void)ticks;}
static void esp_restart(void){abort();}
static esp_err_t dispatch(const char *cmd,const cJSON *j,cJSON **out){(void)cmd;(void)j;(void)out;return dispatch_result;}
#define pdMS_TO_TICKS(x) (x)
#define getchar test_getchar
#define printf test_printf
'''
SUFFIX=r'''
int main(void){
 clock_us=1000000;
 assert(open_with_boot()==ESP_ERR_NOT_ALLOWED&&!hub_onboarding_active());
 key_level=0;assert(open_with_boot()==ESP_OK&&hub_onboarding_active());key_level=1;
 uint32_t deadline=atomic_load(&window_until_ms);
 clock_us=599000000;dispatch_result=ESP_OK;
 input="@GBS {\"id\":1,\"cmd\":\"status\"}\n";hub_onboarding_tick();
 assert(atomic_load(&window_until_ms)==deadline);
 input="@GBS {\"id\":2,\"cmd\":\"pair\"}\n";hub_onboarding_tick();
 assert(atomic_load(&window_until_ms)==1199000);
 deadline=atomic_load(&window_until_ms);clock_us=600000000;
 dispatch_result=ESP_FAIL;input="@GBS {\"id\":3,\"cmd\":\"owner\"}\n";hub_onboarding_tick();
 assert(atomic_load(&window_until_ms)==deadline);
 dispatch_result=ESP_OK;input="@GBS {\"id\":4,\"cmd\":\"finish\"}\n";hub_onboarding_tick();
 assert(atomic_load(&window_until_ms)==deadline);
 input="@GBS {\"id\":5,\"cmd\":\"reset\"}\n";hub_onboarding_tick();
 assert(atomic_load(&window_until_ms)==deadline);
 clock_us=(int64_t)deadline*1000;assert(!hub_onboarding_active());
 assert(!parse_request("@GBS {\"id\":0,\"cmd\":\"reset\"}",false));
 assert(!parse_request("@GBS {\"id\":1,\"cmd\":\"status\"}",true));
 assert(!parse_request("@GBS {\"id\":1,\"cmd\":\"status\\u0000reset\"}",false));
 assert(!parse_request("@GBS {\"id\":1,\"cmd\":\"status\"} trailing",false));
 assert(!parse_request("@GBS {\"id\":1.5,\"cmd\":\"status\"}",false));
 cJSON *j=parse_request("@GBS {\"id\":4294967295,\"cmd\":\"status\"}",false);assert(j);cJSON_Delete(j);
 fail_at=2;assert(hub_config_init()==ESP_FAIL&&values[5]&&values[6]);
 fail_at=-1;assert(hub_config_init()==ESP_OK&&values[6]);
 for(int i=0;i<6;++i)assert(!values[i]);
 int previous=erase_count;assert(hub_config_init()==ESP_OK&&erase_count==previous);
 hub_cloud_settings_t settings={0};installation_key_t key={0};cloud_tokens_t tokens;
 strcpy(settings.username,"synthetic\"\\account@example.test");strcpy(settings.password,"a\\b\"c\nd");
 expected_user=settings.username;expected_pass=settings.password;assert(cloud_sign_in(&settings,&key,&tokens)==ESP_OK);
 memset(settings.password,'x',128);settings.password[128]=0;assert(cloud_sign_in(&settings,&key,&tokens)==ESP_OK);
 puts("Setup: interactive-only renewal, expiry, framing bounds, interrupted reset retry, unowned namespaces and escaped credentials passed");
}
'''
with tempfile.TemporaryDirectory(prefix='onboarding-test-') as name:
    d=Path(name);j=cjson_source_dir()
    (d/'test.c').write_text(PREFIX+extract(setup,'string')+extract(setup,'parse_request')+
        extract(setup,'hub_onboarding_open')+extract(setup,'hub_onboarding_active')+extract(setup,'open_with_boot')+extract(setup,'hub_onboarding_tick')+
        extract(config,'hub_config_init')+extract(cloud,'cloud_sign_in')+SUFFIX)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations','-fsanitize=address,undefined','-g',
        '-I',str(j),str(d/'test.c'),str(j/'cJSON.c'),'-lm','-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True)
