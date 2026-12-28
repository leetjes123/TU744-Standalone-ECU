// Generated from src/calibration.c; one issue for each failed firmware predicate.
#include "calibration_safety.h"
#include <cstdint>
#include <cstdio>
using u8 = uint8_t; using s8 = int8_t; using u16 = uint16_t;
using s16 = int16_t; using u32 = uint32_t;
static u16 get16(const u8* p) { return (p[0]<<8)|p[1]; }
#define CAL_DTC_ENABLE 0x940U
#define CAL_DTC_ENABLE_BYTES 14U
#define CAL_DTC_FAIL_COUNT 0x94EU
#define CAL_DTC_PASS_COUNT 0x94FU
#define CAL_DTC_TRIM_MS 0x950U
#define CAL_DTC_O2_ACTIVITY_MS 0x952U
#define CAL_DTC_O2_SLOW_MS 0x954U
#define CAL_DTC_MISFIRE_PERCENT 0x956U
#define CAL_DTC_MISFIRE_COUNT 0x957U
#define CAL_DTC_PHASE_TIMEOUT_MS 0x958U
#define CAL_DTC_OUTPUT_FAIL_COUNT 0x95AU
#define CAL_DTC_VSS_MAX_KPH 0x95BU
#define CAL_DTC_PHASE_MIN_TICKS 0x95CU
#define CAL_DTC_PHASE_MAX_TICKS 0x95EU
#define CAL_DTC_PHASE_DELTA_TICKS 0x960U
#define CAL_DTC_PHASE_POLARITY 0x962U
#define CAL_DTC_TPS_SLEW 0x964U /* tenths-percent per second */
#define CAL_DTC_MAP_SLEW 0x966U /* kPa per second */
#define CAL_DTC_TEMP_SLEW 0x968U /* degrees C per second */
#define CAL_DTC_BATTERY_SLEW 0x96AU /* mV per second */
#define CAL_DTC_SUBTYPE_ENABLE 0x980U /* 107 low-nibble masks: 1/2/4/8. */
#define CAL_SCHEMA 5U
#define CAL_MAGIC 0x900U
#define CAL_RUN_RPM 0x904U
#define CAL_CRANK_RPM 0x906U
#define CAL_RUN_MS 0x908U
#define CAL_AE_DECAY 0x90AU
#define CAL_STFT_KI 0x90CU
#define CAL_MAX_MAP 0x90EU
#define CAL_IAC_MAX 0x910U
#define CAL_STOICH 0x912U
#define CAL_VSS_PPM 0x914U
#define CAL_FLAGS 0x916U
#define CAL_INJ_PHASE 0x918U
#define CAL_CRANK_ADV 0x91AU
#define CAL_HOME_MS 0x91CU
#define CAL_MIN_BAT 0x91EU
#define CAL_SENSOR_AGE 0x920U
#define CAL_PLAN_AGE 0x922U
#define CAL_IDLE_STEP_MS 0x924U
#define CAL_IAC_HOME_STEPS 0x93CU
#define CAL_DFCO_EXIT_RPM 0x93EU
#define CAL_SYNC_RECOVERY_MS 0x96CU
#define CAL_IDLE_SPARK_RPM 0x96EU
#define CAL_IDLE_FEEDBACK_RPM 0x970U
#define CAL_IDLE_RETARD_FALLING 0x974U
#define CAL_DFCO_MIN_CLT 0x975U
#define CAL_CRANK_DWELL_US 0x976U
#define CAL_DFCO_PREDICT 0x978U
#define CAL_DFCO_BOOST_PERCENT 0x979U
#define CAL_DFCO_BOOST_CYCLES 0x97AU
#define CAL_IDLE_TARGET_TAU 0x97BU
#define CAL_TU5 0xAB8U /* CTL_* switches */
#define CTL_AFTERSTART_REVS 0x01U /* after-start from CAL_ASE_*, by revolutions */
#define CTL_CLOSED_SPARK 0x02U    /* own spark table on a closed throttle */
#define CTL_STFT_RAMP 0x04U       /* narrowband trim: jump and ramp by rpm */
#define CAL_O2_DROP 0xAB9U
#define CAL_O2_SILENT_LOW 0xABAU
#define CAL_O2_SILENT_HIGH 0xABBU
#define CAL_IAC_MIN 0xABCU
#define CAL_IDLE_CLOSE_RPM 0xABDU
#define CAL_IDLE_CLOSE_KI 0xABEU
#define CAL_CRANK_PULSE_MS 0xAC0U
#define CAL_CLOSED_SPARK_MIN 0xAC1U
#define CAL_CLOSED_SPARK_FADE 0xAC2U
#define CAL_CLOSED_SPARK_AXIS 0xAC4U
#define CAL_CLOSED_SPARK 0xAD4U
#define CAL_WB_TRAVEL 0xADCU
#define CAL_WB_SPAN 0xADDU
#define CAL_WB_CUT_AFR 0xADEU
#define CAL_WB_CUT_TIME 0xADFU
#define CAL_STFT_AXIS 0xAE0U
#define CAL_STFT_RAMP 0xAF0U
#define CAL_STFT_JUMP 0xAF8U
#define CAL_STFT_LOCKOUT 0xB00U
#define CAL_ASE_EXTRA 0xB10U
#define CAL_ASE_DECAY 0xB20U
#define CAL_TU5_END 0xB30U
#define IAC_HOME_STEPS_DEFAULT 250U
#define IAC_HOME_MS_PER_STEP 12U /* 10 ms step cadence plus scheduling margin */
#define CFG_ALPHA_N 0x01U
#define CFG_STFT 0x20U
#define CFG_DFCO 0x02U
#define CFG_BOOST 0x10U
#define CFG_LAUNCH 0x04U
#define EQUIP_UPSTREAM_RELAY_HEATER 0x01U
#define EQUIP_DOWNSTREAM_RELAY_HEATER 0x02U
#define CAL_TRANSACTION_MS 5000UL
#define CAL_KNOCK 0xA00U
#define CAL_KNOCK_MODE 0xA00U
#define CAL_KNOCK_FILTER 0xA01U
#define CAL_KNOCK_MIN_RPM 0xA02U
#define CAL_KNOCK_COOLANT 0xA04U
#define CAL_KNOCK_DIVISOR 0xA05U
#define CAL_KNOCK_GAIN 0xA06U
#define CAL_KNOCK_REFERENCE 0xA07U
#define CAL_KNOCK_LATCH_MS 0xA08U
#define CAL_KNOCK_STALE_MS 0xA0AU
#define CAL_KNOCK_DRIFT_LIMIT 0xA0CU
#define CAL_KNOCK_NULL_TOLERANCE 0xA0DU
#define CAL_KNOCK_TEST_SHIFT 0xA0EU
#define CAL_KNOCK_DEBOUNCE 0xA0FU
#define CAL_KNOCK_MANUAL_GAIN 0xA10U
#define CAL_KNOCK_ATTACK_STEP 0xA11U
#define CAL_KNOCK_RETARD_LIMIT 0xA12U
#define CAL_KNOCK_RECOVERY_PERCENT 0xA13U
#define CAL_KNOCK_RPM_AXIS 0xA20U
#define CAL_KNOCK_START 0xA40U
#define CAL_KNOCK_LENGTH 0xA50U
#define CAL_KNOCK_THRESHOLD 0xA60U
#define CAL_KNOCK_LOAD 0xA70U
#define CAL_KNOCK_ATTACK 0xA80U
#define CAL_KNOCK_MAXIMUM 0xA90U
#define CAL_KNOCK_HOLD 0xAA0U
#define CAL_KNOCK_GAIN_CODES 0xAB0U
#define CAL_WB_POLICY 0x926U
#define CAL_WB_WARM_MS 0x928U
#define CAL_WB_GOOD_MS 0x92AU
#define CAL_WB_MIN_MV 0x92CU
#define CAL_WB_MAX_MV 0x92EU
#define CAL_LAUNCH_MS 0x930U
#define CAL_LAUNCH_SOFT_RPM 0x932U
#define CAL_LAUNCH_SOFT_PERCENT 0x934U
#define CAL_ANTILAG_MS 0x936U
#define CAL_ANTILAG_CLT 0x938U
#define CAL_ANTILAG_IAT 0x939U
#define CAL_DWELL_FEEDBACK 0x93AU /* 0=fixed calibrated dwell, 1=qualified CC9 */
#define KNOCK_CONTROL 2U
static u8 knock_validate(const u8 *c, u16 *error) {
    u16 i, rpm;
    *error = CAL_KNOCK;
    if (c[CAL_KNOCK_MODE] > KNOCK_CONTROL ||
        (c[CAL_KNOCK_FILTER] != 0U && c[CAL_KNOCK_FILTER] != 16U) ||
        get16(c + CAL_KNOCK_MIN_RPM) < 600U || get16(c + CAL_KNOCK_MIN_RPM) > 6000U ||
        c[CAL_KNOCK_COOLANT] < 5U || !c[CAL_KNOCK_DIVISOR] ||
        c[CAL_KNOCK_GAIN] > 6U || c[CAL_KNOCK_REFERENCE] < 13U ||
        c[CAL_KNOCK_REFERENCE] > 51U || get16(c + CAL_KNOCK_LATCH_MS) > 5000U ||
        !get16(c + CAL_KNOCK_LATCH_MS) || get16(c + CAL_KNOCK_STALE_MS) < 100U ||
        get16(c + CAL_KNOCK_STALE_MS) > 1000U || c[CAL_KNOCK_DRIFT_LIMIT] > 21U ||
        c[CAL_KNOCK_NULL_TOLERANCE] > 25U || !c[CAL_KNOCK_TEST_SHIFT] ||
        !c[CAL_KNOCK_DEBOUNCE] || c[CAL_KNOCK_DEBOUNCE] > 10U) return 0;
    *error = CAL_KNOCK_MANUAL_GAIN;
    if (c[CAL_KNOCK_MANUAL_GAIN] > 1U || !c[CAL_KNOCK_ATTACK_STEP] ||
        c[CAL_KNOCK_RETARD_LIMIT] > 16U ||
        c[CAL_KNOCK_ATTACK_STEP] > c[CAL_KNOCK_RETARD_LIMIT] ||
        get16(c + CAL_KNOCK_RECOVERY_PERCENT) < 25U ||
        get16(c + CAL_KNOCK_RECOVERY_PERCENT) > 400U) return 0;
    for (i = 0; i < 16U; i++) {
        *error = (u16)(CAL_KNOCK_RPM_AXIS + i * 2U);
        rpm = get16(c + *error);
        if (rpm < 400U || rpm > 12000U || (i && rpm <= get16(c + *error - 2U))) return 0;
        *error = (u16)(CAL_KNOCK_START + i);
        if (c[*error] < 2U || c[*error] > 80U || c[CAL_KNOCK_LENGTH + i] < 13U ||
            c[CAL_KNOCK_LENGTH + i] > 80U || c[*error] + c[CAL_KNOCK_LENGTH + i] > 160U ||
            c[CAL_KNOCK_THRESHOLD + i] < 16U || c[CAL_KNOCK_THRESHOLD + i] > 80U ||
            !c[CAL_KNOCK_ATTACK + i] || c[CAL_KNOCK_MAXIMUM + i] > 16U ||
            c[CAL_KNOCK_ATTACK + i] > c[CAL_KNOCK_MAXIMUM + i] ||
            !c[CAL_KNOCK_HOLD + i] || !c[CAL_KNOCK_LOAD + i]) return 0;
    }
    for (i = 0; i < 7U; i++) {
        *error = (u16)(CAL_KNOCK_GAIN_CODES + i);
        /* Code 4 duplicates x16; skip it to retain the doubling ladder. */
        if (c[*error] != (u8)(i < 4U ? i : i + 1U)) return 0;
    }
    *error = 0;
    return 1;
}
std::vector<CalibrationIssue> ValidateCalibration(const CalBuffer& cal) {
    std::vector<CalibrationIssue> issues;
    if (!cal.loaded) { issues.push_back({IssueSeverity::Error, "Load a calibration first", "unloaded"}); return issues; }
    const u8* c = cal.data;
    auto report = [&](int offset) {
        char id[32]; snprintf(id, sizeof(id), "rule-%03X", offset);
        std::string message = "Firmware validation failed at " + std::string(id + 5);
        CalibrationIssue issue{IssueSeverity::Error, message, id};
        for (int i=0; i<NUM_SCALARS; ++i) if (ALL_SCALARS[i].offset == offset) {
            issue.target=IssueTarget::Scalar; issue.targetIndex=i;
            issue.message += ": " + std::string(ALL_SCALARS[i].name);
            issue.allowed=ALL_SCALARS[i].description;
        }
        issues.push_back(issue);
    };

    u16 i, a, b, base;
    s16 sa, sb;
    if (c[CAL_MAGIC] != 'L' || c[CAL_MAGIC + 1] != 'R' || get16(c + CAL_MAGIC + 2) != CAL_SCHEMA)
        report(CAL_MAGIC);
    for (base = 0x400; base <= 0x460; base += 0x20) {
        for (i = 0; i < 16; i++) {
            a = get16(c + base + 2 * i);
            if (base == 0x460) {
                sa = (s16)a;
                if (sa < -40 || sa > 150)
                    report((u16)(base + 2 * i));
                if (i && sa <= (s16)get16(c + base + 2 * i - 2))
                    report(base);
            } else {
                b = base == 0x400 ? 12000U : (base == 0x420 ? 600U : 100U);
                if (a > b || (i && a <= get16(c + base + 2 * i - 2)))
                    report(base);
            }
        }
    }
    for (i = 0; i < 256; i++) {
        if (c[0x100 + i] > 140)
            report((u16)(0x100 + i)); /* -20..50 deg */
        if (c[0x200 + i] < 70 || c[0x200 + i] > 220)
            report((u16)(0x200 + i));
        if (c[0x300 + i] > 100)
            report((u16)(0x300 + i));
    }
    for (i = 0; i < 16; i++) {
        /* Above 1000 is for CAL_CRANK_PULSE_MS: stock at -20 C is about 2100. */
        if (get16(c + 0x490 + 2 * i) > 4000 || c[0x4B0 + i] < 100 ||
            get16(c + 0x4D0 + 2 * i) < 500 ||
            get16(c + 0x4D0 + 2 * i) > 2500)
            report(0x490);
        if (c[0x4F0 + i] > get16(c + CAL_IAC_MAX) || c[0x500 + i] > get16(c + CAL_IAC_MAX) ||
            c[0x510 + i] > 60 || c[0x5F0 + i] > 100)
            report(0x4F0);
        if (get16(c + 0x594 + 2 * i) > 600 ||
            (i && get16(c + 0x594 + 2 * i) < get16(c + 0x592 + 2 * i)))
            report(0x594);
    }
    for (i = 0; i < 8; i++) {
        a = get16(c + 0x530 + 2 * i);
        b = get16(c + 0x540 + 2 * i);
        if (a < 500 || a > 6000 || b > 5000)
            report(0x530);
        sa = (s16)get16(c + 0x610 + 2 * i);
        if (sa < -3000 || sa > 3000 || (i && sa <= (s16)get16(c + 0x60E + 2 * i)))
            report(0x610);
        if (c[0x620 + i] > 80)
            report(0x620);
        if (get16(c + 0x740 + 2 * i) > 10000 ||
            (i && get16(c + 0x740 + 2 * i) <= get16(c + 0x73E + 2 * i)))
            report(0x740);
        if (get16(c + 0x789 + 2 * i) > 12000 ||
            (i && get16(c + 0x789 + 2 * i) <= get16(c + 0x787 + 2 * i)))
            report(0x789);
    }
    for (base = 0x550; base <= 0x572; base += 0x22) {
        if (!get16(c + base) || get16(c + base) > 20000)
            report(base);
        for (i = 0; i < 16; i++) {
            a = get16(c + base + 2 + 2 * i);
            if (!a || (i && a >= get16(c + base + 2 * i)))
                report(base);
        }
    }
    for (i = 0; i < 6; i++) {
        if (c[0x628 + i] > 240)
            report(0x628);
        if (c[0x750 + i] > 100 || (i && c[0x750 + i] <= c[0x74F + i]))
            report(0x750);
    }
    for (i = 0; i < 48; i++)
        if (c[0x759 + i] < 100)
            report((u16)(0x759 + i));
    if (c[0x5D4] & 0xC8U || c[0x5D8] > 2 || c[0x5E4] != 0 || c[0x600] > 1)
        report(0x5D4);
    if ((s8)c[0x5E2] < 70 || (s8)c[0x5E2] > 120 || (s8)c[0x5E3] >= (s8)c[0x5E2])
        report(0x5E2);
    a = get16(c + 0x5DB);
    b = get16(c + 0x5DD);
    /* Required fuel up to the 60000 us demand cap of fuel_plan: small
       injectors on a large cylinder need more than the former 20000 (1.4 TU3
       at 105 cc/min: ~23 ms). Every fuel scaling saturates before that cap. */
    if (a < 1500 || a > 10000 || b < 1000 || b >= a || get16(c + 0x5DF) > 60000U ||
        !get16(c + 0x5DF))
        report(0x5DB);
    if (get16(c + 0x7B0) >= get16(c + 0x7B2) || get16(c + 0x7B2) > 1023 ||
        get16(c + 0x7B2) - get16(c + 0x7B0) < 100)
        report(0x7B0);
    if (c[0x8CF] < 10 || c[0x8CF] > 95 || c[0x8D0] > 1 || c[0x5E6] > 20 || c[0x5EC] > 100)
        report(0x8CF);
    if (c[0x731] < 128 || c[0x731] > 192 || c[0x732] > 128 || c[0x732] < 64 || !c[0x730])
        report(0x730);
    if (c[0x8C3] >= c[0x8C4] || c[0x8C4] > 200 || !c[0x8C2] || c[0x8C2] > 16 || c[0x8C8] > c[0x8C9])
        report(0x8C3);
    if (c[0x601] < 50 || c[0x602] > 250 || c[0x601] >= c[0x602])
        report(0x601);
    if (get16(c + 0x630) > 10000 || get16(c + 0x632) > 10000 || get16(c + 0x634) != 0)
        report(0x630); /* PI: no unqualified D term */
    if (get16(c + CAL_CRANK_RPM) < 100 || get16(c + CAL_RUN_RPM) <= get16(c + CAL_CRANK_RPM) ||
        get16(c + CAL_RUN_RPM) > 2000)
        report(CAL_RUN_RPM);
    if (get16(c + CAL_RUN_MS) < 100 || get16(c + CAL_RUN_MS) > 5000)
        report(CAL_RUN_MS);
    if (get16(c + CAL_AE_DECAY) < 10 || get16(c + CAL_AE_DECAY) > 5000 ||
        get16(c + CAL_STFT_KI) > 2000)
        report(CAL_AE_DECAY);
    if (get16(c + CAL_MAX_MAP) < 100 || get16(c + CAL_MAX_MAP) > 600 || !get16(c + CAL_IAC_MAX) ||
        get16(c + CAL_IAC_MAX) > 220)
        report(CAL_MAX_MAP);
    if (get16(c + CAL_STOICH) < 70 || get16(c + CAL_STOICH) > 220 || !get16(c + CAL_VSS_PPM) ||
        get16(c + CAL_VSS_PPM) > 100)
        report(CAL_STOICH);
    /* Both paired events must land on present teeth: n and n+30, n <= 27. */
    if (c[CAL_FLAGS] & 0xFCU || get16(c + 0x605) > 3599 || get16(c + CAL_INJ_PHASE) > 1620 ||
        get16(c + CAL_INJ_PHASE) % 60U)
        report(CAL_INJ_PHASE);
    if (c[CAL_DWELL_FEEDBACK] > 1U)
        report(CAL_DWELL_FEEDBACK);
    if ((s16)get16(c + CAL_CRANK_ADV) < -100 || (s16)get16(c + CAL_CRANK_ADV) > 200 ||
        get16(c + CAL_HOME_MS) < 3000 || get16(c + CAL_HOME_MS) > 10000)
        report(CAL_HOME_MS);
    if (get16(c + CAL_MIN_BAT) < 5000 || get16(c + CAL_MIN_BAT) > 12000 ||
        get16(c + CAL_SENSOR_AGE) < 20 || get16(c + CAL_SENSOR_AGE) > 100 ||
        get16(c + CAL_PLAN_AGE) < 20 || get16(c + CAL_PLAN_AGE) > 50)
        report(CAL_MIN_BAT);
    if (c[0x7B7] > 100 || get16(c + 0x7B5) >= get16(c + 0x5DB) ||
        ((c[0x7B4] & 0x80U) && !(c[0x7B4] & 0x40U)))
        report(0x7B4);
    if ((c[0x7B4] & 0x40U) &&
        (!(c[0x5D4] & CFG_LAUNCH) || !get16(c + CAL_LAUNCH_MS) ||
         get16(c + CAL_ANTILAG_MS) < 100U || get16(c + CAL_ANTILAG_MS) > 3000U ||
         c[CAL_ANTILAG_CLT] < 60U || c[CAL_ANTILAG_CLT] > 110U ||
         c[CAL_ANTILAG_IAT] > 80U || c[0x7B8] > 140U || !c[0x7B9]))
        report(CAL_ANTILAG_MS);
    if (get16(c + 0x7BA) > get16(c + 0x7BC) || get16(c + 0x7BC) > 12000 || c[0x7BF] > 100 ||
        c[0x8C5] > 100)
        report(0x7BA);
    if ((c[0x5D4] & CFG_LAUNCH) &&
        (!c[0x7AF] || get16(c + 0x5E7) < 1500 || get16(c + 0x5E7) > get16(c + 0x5DB)))
        report(0x5E7);
    if (get16(c + 0x5E9) > 10000 || !c[0x758] || c[0x758] > 50 || c[0x757])
        report(0x5E9);
    if (get16(c + CAL_DFCO_EXIT_RPM) > 2000U)
        report(CAL_DFCO_EXIT_RPM);
    if (get16(c + CAL_SYNC_RECOVERY_MS) > 2000U)
        report(CAL_SYNC_RECOVERY_MS);
    if (get16(c + CAL_IDLE_SPARK_RPM) > 3000U)
        report(CAL_IDLE_SPARK_RPM);
    if (get16(c + CAL_IDLE_FEEDBACK_RPM) > 3000U)
        report(CAL_IDLE_FEEDBACK_RPM);
    if (c[CAL_IDLE_RETARD_FALLING] > 40U)
        report(CAL_IDLE_RETARD_FALLING);
    if (c[CAL_DFCO_MIN_CLT] > 150U)
        report(CAL_DFCO_MIN_CLT);
    if (c[CAL_DFCO_PREDICT] > 200U)
        report(CAL_DFCO_PREDICT);
    if (c[CAL_DFCO_BOOST_PERCENT] &&
        (c[CAL_DFCO_BOOST_PERCENT] < 101U || c[CAL_DFCO_BOOST_PERCENT] > 200U))
        report(CAL_DFCO_BOOST_PERCENT);
    if (c[CAL_DFCO_BOOST_CYCLES] > 64U ||
        (c[CAL_DFCO_BOOST_PERCENT] && !c[CAL_DFCO_BOOST_CYCLES]))
        report(CAL_DFCO_BOOST_CYCLES);
    if (c[CAL_IDLE_TARGET_TAU] > 200U)
        report(CAL_IDLE_TARGET_TAU);
    if (c[CAL_TU5] & 0xF8U)
        report(CAL_TU5);
    if (c[CAL_O2_DROP] && (c[CAL_O2_SILENT_LOW] < 10U || c[CAL_O2_SILENT_LOW] >= c[CAL_O2_SILENT_HIGH] ||
                           c[CAL_O2_SILENT_HIGH] > 200U))
        report(CAL_O2_SILENT_LOW);
    if (c[CAL_WB_TRAVEL] &&
        (c[CAL_WB_TRAVEL] < 3U || c[CAL_WB_TRAVEL] > 40U ||
         (c[0x600] && (c[CAL_WB_TRAVEL] * 32U > (c[0x731] - 128U) * 25U ||
                       c[CAL_WB_TRAVEL] * 32U > (128U - c[0x732]) * 25U))))
        report(CAL_WB_TRAVEL); /* the trim limits must allow it */
    if (c[CAL_WB_TRAVEL] &&
        (!c[CAL_WB_SPAN] || c[CAL_WB_SPAN] * 200U > c[CAL_WB_TRAVEL] * 147U))
        report(CAL_WB_SPAN); /* at most half the answer of a good sensor */
    if (c[CAL_WB_CUT_AFR] &&
        (c[CAL_WB_CUT_AFR] < 160U || (c[0x600] && c[CAL_WB_CUT_AFR] >= c[0x602])))
        report(CAL_WB_CUT_AFR);
    if (c[CAL_WB_CUT_AFR] && (c[CAL_WB_CUT_TIME] < 5U || c[CAL_WB_CUT_TIME] > 100U))
        report(CAL_WB_CUT_TIME);
    if (c[CAL_IAC_MIN] >= get16(c + CAL_IAC_MAX))
        report(CAL_IAC_MIN);
    if (get16(c + CAL_IDLE_CLOSE_KI) > 30000U)
        report(CAL_IDLE_CLOSE_KI);
    if (c[CAL_CRANK_PULSE_MS] && (c[CAL_CRANK_PULSE_MS] < 25U || c[CAL_CRANK_PULSE_MS] > 250U))
        report(CAL_CRANK_PULSE_MS);
    if (c[CAL_CLOSED_SPARK_MIN] > 140U)
        report(CAL_CLOSED_SPARK_MIN);
    for (i = 0; i < 8; i++) {
        if (c[CAL_CLOSED_SPARK + i] > 140U)
            report(CAL_CLOSED_SPARK);
        sa = (s16)get16(c + CAL_CLOSED_SPARK_AXIS + 2 * i);
        if ((c[CAL_TU5] & CTL_CLOSED_SPARK) &&
            (sa < -3000 || sa > 12000 ||
             (i && sa <= (s16)get16(c + CAL_CLOSED_SPARK_AXIS + 2 * i - 2))))
            report(CAL_CLOSED_SPARK_AXIS);
        a = get16(c + CAL_STFT_AXIS + 2 * i);
        if ((c[CAL_TU5] & CTL_STFT_RAMP) &&
            (a > 12000U || (i && a <= get16(c + CAL_STFT_AXIS + 2 * i - 2))))
            report(CAL_STFT_AXIS);
        if ((c[CAL_TU5] & CTL_STFT_RAMP) && !c[CAL_STFT_RAMP + i])
            report(CAL_STFT_RAMP);
    }
    for (i = 0; i < 16; i++)
        if ((c[CAL_TU5] & CTL_AFTERSTART_REVS) && !c[CAL_ASE_DECAY + i])
            report(CAL_ASE_DECAY); /* it would never end */
    if (get16(c + CAL_CRANK_DWELL_US) &&
        (get16(c + CAL_CRANK_DWELL_US) < 1000U || get16(c + CAL_CRANK_DWELL_US) > 4000U))
        report(CAL_CRANK_DWELL_US);
    if (c[0x5D9] != 5 || c[0x5DA] != 6)
        report(0x5D9); /* fixed development IAC waveform */
    if (get16(c + CAL_IDLE_STEP_MS) < 20 || get16(c + CAL_IDLE_STEP_MS) > 1000)
        report(CAL_IDLE_STEP_MS);
    /* Homing must cover the full travel and finish inside its timeout. */
    a = get16(c + CAL_IAC_HOME_STEPS);
    if (a && (a < get16(c + CAL_IAC_MAX) || a > 800U))
        report(CAL_IAC_HOME_STEPS);
    if ((u32)(a ? a : IAC_HOME_STEPS_DEFAULT) * IAC_HOME_MS_PER_STEP > get16(c + CAL_HOME_MS))
        report(CAL_IAC_HOME_STEPS);
    if (c[CAL_WB_POLICY] > 1U || c[CAL_WB_POLICY + 1U])
        report(CAL_WB_POLICY);
    if (c[0x600] && !(c[CAL_FLAGS] & EQUIP_UPSTREAM_RELAY_HEATER))
        report(CAL_FLAGS);
    if (c[CAL_WB_POLICY] &&
        (get16(c + CAL_WB_WARM_MS) < 10000U || get16(c + CAL_WB_WARM_MS) > 60000U ||
         get16(c + CAL_WB_GOOD_MS) < 500U || get16(c + CAL_WB_GOOD_MS) > 10000U ||
         get16(c + CAL_WB_MIN_MV) < 10U || get16(c + CAL_WB_MAX_MV) > 4990U ||
         get16(c + CAL_WB_MIN_MV) >= get16(c + CAL_WB_MAX_MV)))
        report(CAL_WB_WARM_MS);
    if (get16(c + CAL_LAUNCH_MS) > 30000U ||
        (get16(c + CAL_LAUNCH_MS) && get16(c + CAL_LAUNCH_MS) < 1000U) ||
        c[CAL_LAUNCH_SOFT_PERCENT] > 100U ||
        (get16(c + CAL_LAUNCH_SOFT_RPM) &&
         (get16(c + CAL_LAUNCH_SOFT_RPM) < 1000U ||
          get16(c + CAL_LAUNCH_SOFT_RPM) >= get16(c + 0x5E7))))
        report(CAL_LAUNCH_MS);
     if ((c[CAL_DTC_ENABLE + 13U] & 0xF8U) ||
        c[CAL_DTC_FAIL_COUNT] > 100U || c[CAL_DTC_PASS_COUNT] > 100U ||
        (get16(c + CAL_DTC_TRIM_MS) &&
         (get16(c + CAL_DTC_TRIM_MS) < 1000U || get16(c + CAL_DTC_TRIM_MS) > 60000U)) ||
        (get16(c + CAL_DTC_O2_ACTIVITY_MS) &&
         (get16(c + CAL_DTC_O2_ACTIVITY_MS) < 1000U ||
          get16(c + CAL_DTC_O2_ACTIVITY_MS) > 30000U)) ||
        (get16(c + CAL_DTC_O2_SLOW_MS) &&
         (get16(c + CAL_DTC_O2_SLOW_MS) < 100U || get16(c + CAL_DTC_O2_SLOW_MS) > 10000U)) ||
         c[CAL_DTC_MISFIRE_PERCENT] > 100U || c[CAL_DTC_MISFIRE_COUNT] > 100U ||
         get16(c + CAL_DTC_PHASE_TIMEOUT_MS) > 10000U || c[CAL_DTC_OUTPUT_FAIL_COUNT] > 100U ||
         c[CAL_DTC_PHASE_POLARITY] > 1U)
         report(CAL_DTC_ENABLE);
    for (i = 0; i < 107U; i++)
        if (c[CAL_DTC_SUBTYPE_ENABLE + i] & 0xF0U)
            report((u16)(CAL_DTC_SUBTYPE_ENABLE + i));
    if ((get16(c + CAL_DTC_PHASE_MIN_TICKS) || get16(c + CAL_DTC_PHASE_MAX_TICKS) ||
         get16(c + CAL_DTC_PHASE_DELTA_TICKS)) &&
        (get16(c + CAL_DTC_PHASE_MIN_TICKS) >= get16(c + CAL_DTC_PHASE_MAX_TICKS) ||
         !get16(c + CAL_DTC_PHASE_DELTA_TICKS) ||
         get16(c + CAL_DTC_PHASE_DELTA_TICKS) >= get16(c + CAL_DTC_PHASE_MAX_TICKS)))
        report(CAL_DTC_PHASE_MIN_TICKS);
    for (i = 0; i < 5; i++)
        if (get16(c + 0x7A3 + 2 * i) < 10 || get16(c + 0x7A3 + 2 * i) > 1000)
            report(0x7A3);
    if (get16(c + 0x7A1) < 10 || get16(c + 0x7A1) > 1000 || get16(c + 0x7AD) < 500 ||
        get16(c + 0x7AD) > 4000)
        report(0x7A1);
    u16 knock_error; if (!knock_validate(c, &knock_error)) report(knock_error);
    sb = 0;
    return issues;
}
const CalibrationRange STRUCTURAL_RANGES[] = {
    {0x460, 0x480}, {0x550, 0x5B4}, {0x5D4, 0x5D5}, {0x5E4, 0x5E5},
    {0x600, 0x603}, {0x605, 0x607}, {0x7A1, 0x7AF}, {0x7B0, 0x7B4},
    {0x900, CAL_DFCO_EXIT_RPM}, {CAL_DFCO_EXIT_RPM + 2U, CAL_SYNC_RECOVERY_MS},
    {CAL_IDLE_TARGET_TAU + 1U, CAL_TU5}, {CAL_TU5_END, CAL_SIZE}};
const int NUM_STRUCTURAL_RANGES = sizeof(STRUCTURAL_RANGES)/sizeof(CalibrationRange);
bool IsStructuralOffset(int offset) {
    for (const auto& r : STRUCTURAL_RANGES) if (offset >= r.start && offset < r.end) return true;
    return false;
}
