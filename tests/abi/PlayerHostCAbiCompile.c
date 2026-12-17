#include "Host/BallancePlayerHostApi.h"

typedef char bml_bp_status_size[sizeof(BP_Status) == 4 ? 1 : -1];
typedef char bml_bp_setting_value_size[sizeof(BP_SettingValue) == 16 ? 1 : -1];
typedef char bml_bp_setting_value_offset[offsetof(BP_SettingValue, Data) == 8 ? 1 : -1];
typedef char bml_bp_host_info_size[sizeof(BP_HostInfo) >= BP_HOST_INFO_1_0_SIZE ? 1 : -1];
typedef char bml_bp_config_req_size[sizeof(BP_ConfigApplyRequest) >= BP_CONFIG_APPLY_REQUEST_1_0_SIZE ? 1 : -1];
typedef char bml_bp_display_req_size[sizeof(BP_DisplayApplyRequest) >= BP_DISPLAY_APPLY_REQUEST_1_0_SIZE ? 1 : -1];

int bml_player_host_abi_smoke(const BP_HostInterface *host,
                              const BP_ConfigInterface *config,
                              const BP_DisplayInterface *display) {
    return (BP_IFACE_HAS(host, BP_HostInterface, GetHostInfo) ? 1 : 0) +
           (BP_IFACE_HAS(config, BP_ConfigInterface, ApplyEdits) ? 1 : 0) +
           (BP_IFACE_HAS(display, BP_DisplayInterface, ApplyDisplay) ? 1 : 0);
}
