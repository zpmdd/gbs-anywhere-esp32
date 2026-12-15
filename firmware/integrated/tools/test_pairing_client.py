#!/usr/bin/env python3
"""Run the actual pairing adapter and feature persistence with synthetic NVS/TLS."""
from pathlib import Path
import tempfile
import subprocess
from test_command_coordinator import ESP_ERR_STUB, FREERTOS_STUB, SEMPHR_STUB, TIMER_STUB
from host_cjson import cjson_source_dir
ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='pairing-adapter-') as directory:
    d = Path(directory)
    for name in ['freertos','lwip']: (d/name).mkdir()
    files = {'esp_err.h':ESP_ERR_STUB+'\n#define ESP_ERR_NVS_NOT_FOUND 0x1102\n#define ESP_ERR_NOT_FINISHED 0x109\n',
             'esp_timer.h':TIMER_STUB, 'freertos/FreeRTOS.h':FREERTOS_STUB, 'freertos/semphr.h':SEMPHR_STUB,
             'lwip/inet.h':'#include <arpa/inet.h>\n', 'lwip/sockets.h':'#include <sys/socket.h>\n',
             'nvs.h':(ROOT/'integrated/tests/stubs/nvs.h').read_text()}
    for name, value in files.items(): (d/name).write_text(value)
    j = cjson_source_dir()
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations',
        '-fsanitize=address,undefined','-g','-I',str(d),'-I',str(ROOT/'main'),'-I',str(ROOT/'integrated/main'),'-I',str(j),
        str(ROOT/'integrated/tests/test_pairing_client.c'),str(ROOT/'integrated/main/pairing.c'),str(ROOT/'main/hub_features.c'),
        str(j/'cJSON.c'),'-lm','-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True)
