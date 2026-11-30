// Checks that the mirrored vendor structures in src/gpuvendor.h have the layout of the vendors' own headers.
// Build: g++ -std=c++17 -Isrc -I<igcl include> -I<adl include> tests/vendor_layout.cpp  (see tests/run_tests.sh)
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "../src/gpuvendor.h"
#define main igcl_unused_main
#include "igcl_api.h"
#undef main
#define _WIN32 1          // AdapterInfo has its Windows-only tail fields only under _WIN32
#define __stdcall
#include "adl_sdk.h"
#undef _WIN32
static int fails = 0;
#define EQ(a, b) do { if ((size_t)(a) != (size_t)(b)) { printf("FAIL %s (%zu) != %s (%zu)\n", #a, (size_t)(a), #b, (size_t)(b)); fails++; } } while (0)
int main() {
    EQ(sizeof(IgclInitArgs), sizeof(ctl_init_args_t));
    EQ(offsetof(IgclInitArgs, AppVersion), offsetof(ctl_init_args_t, AppVersion));
    EQ(offsetof(IgclInitArgs, uid1), offsetof(ctl_init_args_t, ApplicationUID));
    EQ(sizeof(IgclOcControl), sizeof(ctl_oc_control_info_t));
    EQ(offsetof(IgclOcControl, units), offsetof(ctl_oc_control_info_t, units));
    EQ(offsetof(IgclOcControl, min), offsetof(ctl_oc_control_info_t, min));
    EQ(offsetof(IgclOcControl, def), offsetof(ctl_oc_control_info_t, Default));
    EQ(sizeof(IgclOcProps), sizeof(ctl_oc_properties_t));
    EQ(offsetof(IgclOcProps, gpuFreq), offsetof(ctl_oc_properties_t, gpuFrequencyOffset));
    EQ(offsetof(IgclOcProps, vramFreq), offsetof(ctl_oc_properties_t, vramFrequencyOffset));
    EQ(offsetof(IgclOcProps, power), offsetof(ctl_oc_properties_t, powerLimit));
    EQ(sizeof(IgclFanSpeed), sizeof(ctl_fan_speed_t));
    EQ(offsetof(IgclFanSpeed, speed), offsetof(ctl_fan_speed_t, speed));
    EQ(offsetof(IgclFanSpeed, units), offsetof(ctl_fan_speed_t, units));
    EQ(sizeof(IgclFanPoint), sizeof(ctl_fan_temp_speed_t));
    EQ(offsetof(IgclFanPoint, speed), offsetof(ctl_fan_temp_speed_t, speed));
    EQ(sizeof(IgclFanTable), sizeof(ctl_fan_speed_table_t));
    EQ(offsetof(IgclFanTable, table), offsetof(ctl_fan_speed_table_t, table));
    EQ(IGCL_FAN_PAIRS, CTL_FAN_TEMP_SPEED_PAIR_COUNT);
    EQ(sizeof(IgclFanProps), sizeof(ctl_fan_properties_t));
    EQ(offsetof(IgclFanProps, canControl), offsetof(ctl_fan_properties_t, canControl));
    EQ(offsetof(IgclFanProps, maxPoints), offsetof(ctl_fan_properties_t, maxPoints));
    EQ(sizeof(IgclAdapterProps), sizeof(ctl_device_adapter_properties_t));
    EQ(offsetof(IgclAdapterProps, pDeviceID), offsetof(ctl_device_adapter_properties_t, pDeviceID));
    EQ(offsetof(IgclAdapterProps, device_id_size), offsetof(ctl_device_adapter_properties_t, device_id_size));
    EQ(offsetof(IgclAdapterProps, pci_vendor_id), offsetof(ctl_device_adapter_properties_t, pci_vendor_id));
    EQ(offsetof(IgclAdapterProps, pci_device_id), offsetof(ctl_device_adapter_properties_t, pci_device_id));
    EQ(IGCL_UNITS_MHZ, CTL_UNITS_FREQUENCY_MHZ); EQ(IGCL_UNITS_WATTS, CTL_UNITS_POWER_WATTS);
    EQ(IGCL_UNITS_MILLIWATTS, CTL_UNITS_POWER_MILLIWATTS); EQ(IGCL_UNITS_PERCENT, CTL_UNITS_PERCENT);
    EQ(IGCL_FAN_MODE_FIXED, CTL_FAN_SPEED_MODE_FIXED); EQ(IGCL_FAN_MODE_TABLE, CTL_FAN_SPEED_MODE_TABLE);

    EQ(sizeof(AdlAdapterInfo), sizeof(AdapterInfo));
    EQ(offsetof(AdlAdapterInfo, iAdapterIndex), offsetof(AdapterInfo, iAdapterIndex));
    EQ(offsetof(AdlAdapterInfo, iBusNumber), offsetof(AdapterInfo, iBusNumber));
    EQ(offsetof(AdlAdapterInfo, iVendorID), offsetof(AdapterInfo, iVendorID));
    EQ(offsetof(AdlAdapterInfo, strPNPString), offsetof(AdapterInfo, strPNPString));
    EQ(sizeof(AdlOd8Range), sizeof(ADLOD8SingleInitSetting));
    EQ(sizeof(AdlOd8SetOne), sizeof(ADLOD8SingleSetSetting));
    EQ(offsetof(AdlOd8Init, tbl), offsetof(ADLOD8InitSetting, od8SettingTable));
    EQ(offsetof(AdlOd8Set, tbl), offsetof(ADLOD8SetSetting, od8SettingTable));
    EQ(offsetof(AdlOd8Current, tbl), offsetof(ADLOD8CurrentSetting, Od8SettingTable));
    EQ(VT_OD8_GFXCLK_FMAX, OD8_GFXCLK_FMAX); EQ(VT_OD8_UCLK_FMAX, OD8_UCLK_FMAX);
    EQ(VT_OD8_POWER_PERCENTAGE, OD8_POWER_PERCENTAGE);
    EQ(VT_OD8_FAN_CURVE_T1, OD8_FAN_CURVE_TEMPERATURE_1); EQ(VT_OD8_FAN_CURVE_S1, OD8_FAN_CURVE_SPEED_1);
    EQ(VT_OD8_FAN_CURVE_T1 + 2 * 4, OD8_FAN_CURVE_TEMPERATURE_5); EQ(VT_OD8_FAN_CURVE_S1 + 2 * 4, OD8_FAN_CURVE_SPEED_5);
    EQ(VT_OD8_FAN_ZERORPM, OD8_FAN_ZERORPM_CONTROL);
    EQ(VT_OD8_ID_MAX >= (int)OD8_COUNT, 1);
    printf(fails ? "%d layout mismatches\n" : "vendor layouts match (%d mismatches)\n", fails);
    return fails != 0;
}
