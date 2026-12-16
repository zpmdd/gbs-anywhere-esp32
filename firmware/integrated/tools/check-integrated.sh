#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${IDF_PATH:?Source ESP-IDF export.sh first}"
json_dir=$(python "$root/tools/host_cjson.py")
mkdir -p "$root/build-integrated-host"
cd "$root"
cc -std=c11 -Wno-deprecated-declarations -fsanitize=address,undefined -g -I "$json_dir" -c "$json_dir/cJSON.c" -o build-integrated-host/cJSON.o
for name in logic worker pairing display_model device_policy mosaico_battery shot_fields scale_battery_cache steam_policy hub hub_data; do
 case "$name" in
 logic|worker) sources="integrated/main/logic.c" ;;
 pairing) sources="integrated/main/pairing.c" ;;
 display_model) sources="integrated/display/gbs_ui_model.c" ;;
 device_policy) sources="integrated/display/gbs_device_policy.c" ;;
 mosaico_battery) sources="" ;;
 shot_fields) sources="integrated/display/gbs_shot.c" ;;
 scale_battery_cache) sources="integrated/display/gbs_scale_battery_cache.c" ;;
 steam_policy) sources="integrated/display/gbs_steam_policy.c" ;;
 *) sources="integrated/display/gbs_hub.c integrated/display/gbs_ui_model.c" ;;
 esac
 cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
   -I integrated/tests/stubs -I main -I integrated/main -I integrated/display -I "$json_dir" \
   $sources "integrated/tests/test_$name.c" build-integrated-host/cJSON.o -lm -o "build-integrated-host/test_$name"
 "build-integrated-host/test_$name" integrated/tests/fixtures
done
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DHUB_AMOLED_175=1 \
    -I integrated/display integrated/display/gbs_device_policy.c integrated/tests/test_round.c \
    -lm -o build-integrated-host/test_round
build-integrated-host/test_round
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DHUB_GRINDER=1 \
    -I integrated/tests/stubs -I main -I integrated/main -I "$json_dir" \
    integrated/main/logic.c main/hub_grinder_standby.c integrated/tests/test_worker.c \
    build-integrated-host/cJSON.o -lm -o build-integrated-host/test_integrated_worker
build-integrated-host/test_integrated_worker
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -DHUB_GRINDER=1 \
    -I integrated/main -I integrated/display -I "$json_dir" \
    integrated/main/logic.c integrated/main/grind_adjustment.c integrated/display/gbs_ui_model.c \
    integrated/tests/test_grind_adjustment.c build-integrated-host/cJSON.o -lm -o build-integrated-host/test_grind_adjustment
python tools/test_grind_adjustment.py
python tools/test_headless_surface.py
python integrated/tests/test_amoled_audio.py
python integrated/tests/test_mosaico_orientation.py
python integrated/tests/test_mosaico_power.py
python integrated/tests/test_display_preferences.py
python tools/test_integrated_surface.py
python tools/test_smart_steam.py
python tools/test_schedule_control.py
python tools/test_command_coordinator.py
python tools/test_ble_worker_recovery.py
python tools/test_cloud_command_timing.py
python tools/test_cloud_connection_reuse.py
python tools/test_cloud_history.py
python tools/test_cloud_time_sync.py
python tools/test_cloud_app_check.py
python tools/test_quick_weight_control.py
python tools/test_cloud_quick_weight.py
python tools/test_integrated_support.py
python tools/test_board_identity.py
python tools/test_host_cjson.py
python tools/test_state_selection.py
python tools/test_scale_state.py
python tools/test_display_preview.py
python tools/test_recipe_log.py
python tools/test_recipe_follow.py
python tools/test_pairing_client.py
python tools/test_onboarding.py
python tools/test_record_grinder_recipe.py
python tools/test_brew_timer_state_machine.py
python tools/test_command_deadline.py
python tools/test_statistics_cache.py
python tools/test_stomp_codec.py
python tools/test_websocket_reassembly.py
python tools/test_http_response_accumulator.py
python tools/test_cloud_websocket_policy.py
