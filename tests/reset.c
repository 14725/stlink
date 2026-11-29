/**
  ******************************************************************************
  * @file             reset.c
  * @brief            Tests the software reset-and-halt connection sequence
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * SPDX-License-Identifier: BSD-3-Clause
  ******************************************************************************
  */

#include <stdio.h>

#include <chipid.h>
#include <logging.h>
#include <stlink.h>
#include <stlink_backend.h>
#include <stm32_register.h>

#define CHECK(cond) do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static int32_t failures;

struct target {
    uint32_t demcr;
    bool debug_enabled;
    bool stale_vcatch_cleared;
    bool reset_requested;
    bool report_halted;
    bool reject_catch;
};

static int32_t current_mode(stlink_t *sl) {
    (void)sl;
    return STLINK_DEV_DEBUG_MODE;
}

static int32_t core_id(stlink_t *sl) {
    const struct target *target = sl->backend_data;
    CHECK(target->reset_requested && target->report_halted);
    return 0;
}

static int32_t read_debug(stlink_t *sl, uint32_t addr, uint32_t *value) {
    const struct target *target = sl->backend_data;

    switch (addr) {
    case STM32_REG_CM3_CPUID: *value = 0x410fc241; break;
    case STM32_REG_CM3_DEMCR: *value = target->demcr; break;
    case STM32_REG_DHCSR:
        *value = target->reset_requested && target->report_halted ? STM32_REG_DHCSR_S_HALT : 0;
        break;
    case STM32_REG_DFSR: *value = STM32_REG_DFSR_VCATCH; break;
    case 0xe0042000: *value = 0x413; break; // STM32F405/407
    case 0x1fff7a20: *value = 1024U << 16; break; // flash size in KiB
    default: return -1;
    }
    return 0;
}

static int32_t write_debug(stlink_t *sl, uint32_t addr, uint32_t value) {
    struct target *target = sl->backend_data;

    switch (addr) {
    case STM32_REG_DHCSR:
        target->debug_enabled = (value & STM32_REG_DHCSR_C_DEBUGEN) != 0;
        break;
    case STM32_REG_CM3_DEMCR:
        if(target->reject_catch && (value & STM32_REG_CM3_DEMCR_VC_CORERESET)) { return -1; }
        target->demcr = value;
        break;
    case STM32_REG_DFSR:
        if(!target->reset_requested) {
            target->stale_vcatch_cleared = value == STM32_REG_DFSR_VCATCH;
        }
        break;
    case STM32_REG_AIRCR:
        CHECK(value == (STM32_REG_AIRCR_VECTKEY | STM32_REG_AIRCR_SYSRESETREQ));
        CHECK(target->debug_enabled && target->stale_vcatch_cleared);
        CHECK(target->demcr & STM32_REG_CM3_DEMCR_VC_CORERESET);
        target->reset_requested = true;
        break;
    default: return -1;
    }
    return 0;
}

static void test_connect(bool report_halted, bool reject_catch) {
    static stlink_backend_t backend = {
        .core_id = core_id,
        .current_mode = current_mode,
        .read_debug32 = read_debug,
        .write_debug32 = write_debug,
    };
    struct target target = {
        .demcr = STM32_REG_CM3_DEMCR_TRCENA,
        .report_halted = report_halted,
        .reject_catch = reject_catch,
    };
    static stlink_t sl;
    sl = (stlink_t){.backend = &backend, .backend_data = &target};
    const bool expect_success = report_halted && !reject_catch;

    CHECK((stlink_target_connect(&sl, CONNECT_SOFT_RESET_AND_HALT) == 0) == expect_success);
    CHECK((sl.flash_type != STM32_FLASH_TYPE_UNKNOWN) == expect_success);
    CHECK(target.reset_requested == !reject_catch);
    CHECK(target.debug_enabled == expect_success);
    CHECK(target.demcr == STM32_REG_CM3_DEMCR_TRCENA);
}

int32_t main(int argc, char **argv) {
    if(argc != 2) { return 1; }
    stlink_log_set_level(UERROR);
    init_chipids(argv[1]);

    test_connect(true, false);
    test_connect(false, false);
    test_connect(true, true);

    return failures != 0;
}
