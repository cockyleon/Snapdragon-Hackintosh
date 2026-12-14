// SPDX-License-Identifier: MIT
// Host ASan/UBSan unit test for X1EBattery status parsing and OCV desync fallback.
#define X1E_BATT_HOST_TEST 1
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "X1EBattery.h"

namespace {

x1e_batt::BattInfoPayload makeYogaInfo() {
    x1e_batt::BattInfoPayload info = {};
    info.power_unit = 0u; // mWh
    info.design_capacity = 70000u;
    info.last_full_capacity = 65880u;
    info.battery_tech = 1u;
    info.design_voltage = 7740u;
    info.capacity_low = 3500u;
    info.capacity_warning = 7000u;
    info.cycle_count = 60u;
    return info;
}

void testCellCountAndOcv() {
    assert(x1e_batt::estimateCellCount(7740u, 7700u) == 2u);
    assert(x1e_batt::estimateCellCount(11550u, 11400u) == 3u);
    assert(x1e_batt::estimateCellCount(15440u, 15200u) == 4u);

    assert(x1e_batt::ocvCellToPercent(3250) == 0);
    assert(x1e_batt::ocvCellToPercent(3300) == 0);
    assert(x1e_batt::ocvCellToPercent(3800) == 45);
    assert(x1e_batt::ocvCellToPercent(4330) == 100);
    assert(x1e_batt::ocvCellToPercent(4400) == 100);
}

void testHealthyDischargeSignedRate() {
    x1e_batt::BattSnapshot s = {};
    x1e_batt::applyBattInfo(s, makeYogaInfo());

    x1e_batt::BattStatusPayload st = {};
    st.battery_state = 1u; // discharging
    st.capacity = 39528u;  // 60% of 65880
    st.rate = static_cast<uint32_t>(-15600); // signed negative -15.6 W
    st.battery_voltage = 7800u;
    st.power_state = 2u;   // discharging, offline
    st.charging_source = 0u;
    st.temperature = 3036u;

    x1e_batt::applyBattStatus(s, st);
    assert(!s.external);
    assert(!s.charging);
    assert(!s.full);
    assert(!s.voltageFallback);
    assert(s.rawPercent == 60);
    assert(s.percent == 60);
    assert(s.amperageMa == -2000);
    assert(s.timeRemainingMin > 100 && s.timeRemainingMin < 200);
}

void testHealthyConservationMode() {
    x1e_batt::BattSnapshot s = {};
    x1e_batt::applyBattInfo(s, makeYogaInfo());

    x1e_batt::BattStatusPayload st = {};
    st.battery_state = 0u; // idle at conservation limit
    st.capacity = 52704u;  // 80% of 65880
    st.rate = 0u;
    st.battery_voltage = 8120u; // 4.06 V/cell
    st.power_state = 1u;   // online
    st.charging_source = 2u;
    st.temperature = 3020u;

    x1e_batt::applyBattStatus(s, st);
    assert(s.external);
    assert(!s.charging);
    assert(!s.full);
    assert(!s.voltageFallback);
    assert(s.percent == 80);
}

void testDesyncedBmsReplayAndRecovery() {
    x1e_batt::BattSnapshot s = {};
    x1e_batt::applyBattInfo(s, makeYogaInfo());

    // 1. Unplugged at 6978 mV while BMS reports fake 65870/65880 (100%) and rate=0.
    x1e_batt::BattStatusPayload st = {};
    st.battery_state = 0u;
    st.capacity = 65870u;
    st.rate = 0u;
    st.battery_voltage = 6978u;
    st.power_state = 0u;
    st.charging_source = 0u;
    st.temperature = 3038u;
    x1e_batt::applyBattStatus(s, st);
    assert(!s.external);
    assert(!s.charging);
    assert(!s.full);
    assert(s.voltageFallback);
    assert(s.rawPercent == 100);
    assert(s.percent >= 5 && s.percent <= 12);
    assert(s.atWarn);

    // 2. Voltage sags to 6554 mV (nearly empty), BMS still claims 100%.
    st.battery_voltage = 6554u;
    for (int i = 0; i < 6; ++i) x1e_batt::applyBattStatus(s, st);
    assert(s.voltageFallback);
    assert(s.percent >= 1 && s.percent <= 4);
    assert(s.atCritical);

    // 3. BMS briefly drops to 6% at 6712 mV, then jumps back to 100% at 6694 mV.
    st.battery_voltage = 6712u;
    st.capacity = 3953u;
    x1e_batt::applyBattStatus(s, st);
    assert(s.percent <= 6);

    st.battery_voltage = 6694u;
    st.capacity = 65870u;
    x1e_batt::applyBattStatus(s, st);
    assert(s.voltageFallback);
    assert(s.percent <= 6);

    // 4. Plugged in at 7143 mV (trickle phase, rate=0), BMS claims 100% & state=0.
    st.battery_voltage = 7143u;
    st.power_state = 1u;
    st.charging_source = 2u;
    st.rate = 0u;
    for (int i = 0; i < 4; ++i) x1e_batt::applyBattStatus(s, st);
    assert(s.external);
    assert(s.charging);
    assert(!s.full);
    assert(s.voltageFallback);
    assert(s.percent >= 5 && s.percent <= 15);

    // 5. Active ~28-30 W charging at 7724 -> 7888 mV while BMS still claims 65870/65880 & state=0.
    st.battery_voltage = 7724u;
    st.rate = 25304u; // ~3276 mA
    for (int i = 0; i < 6; ++i) x1e_batt::applyBattStatus(s, st);
    assert(s.external);
    assert(s.charging);
    assert(!s.full);
    assert(s.voltageFallback);
    assert(s.amperageMa >= 3200 && s.amperageMa <= 3350);
    assert(s.percent >= 20 && s.percent <= 35);
    assert(s.timeRemainingMin > 30);

    int pctEarlier = s.percent;
    st.battery_voltage = 7888u;
    st.rate = 29951u; // ~3797 mA
    for (int i = 0; i < 6; ++i) x1e_batt::applyBattStatus(s, st);
    assert(s.charging);
    assert(!s.full);
    assert(s.voltageFallback);
    assert(s.percent >= pctEarlier && s.percent <= 50);

    // 6. Battery actually finishes charging at 8720 mV and tapers to 0 mA -> exits fallback cleanly.
    st.battery_voltage = 8720u;
    st.rate = 0u;
    st.capacity = 65880u;
    for (int i = 0; i < 10; ++i) x1e_batt::applyBattStatus(s, st);
    assert(s.external);
    assert(!s.charging);
    assert(s.full);
    assert(!s.voltageFallback);
    assert(s.percent == 100);
    assert(s.timeRemainingMin == 0);
}

} // namespace

int main() {
    testCellCountAndOcv();
    testHealthyDischargeSignedRate();
    testHealthyConservationMode();
    testDesyncedBmsReplayAndRecovery();
    printf("test_battery: ALL PASS\n");
    return 0;
}
