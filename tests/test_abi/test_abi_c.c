/*
 * test_abi_c.c — 驗證 sdk/ 所有標頭檔 100% 相容純 C11 編譯
 */

#include "rpa_abi.h"
#include "rpa_types.h"
#include "rpa_module_api.h"
#include "rpa_module_ui_api.h"
#include "rpa_engine_api.h"

#include <stdio.h>
#include <string.h>

int test_sdk_pure_c_entry(void) {
    RpaErrorInfo err;
    memset(&err, 0, sizeof(err));
    err.struct_size = (uint32_t)sizeof(RpaErrorInfo);
    err.code = RPA_OK;

    if (!RPA_STRUCT_CAN_WRITE(err.struct_size, RpaErrorInfo, source)) {
        fprintf(stderr, "RPA_STRUCT_CAN_WRITE failed in C11\n");
        return 1;
    }

    if (RPA_VERSION_MAJOR(RPA_ABI_VERSION_CURRENT) != 1 ||
        RPA_VERSION_MINOR(RPA_ABI_VERSION_CURRENT) != 0) {
        fprintf(stderr, "ABI version macro mismatch in C11\n");
        return 1;
    }

    RpaValue val;
    memset(&val, 0, sizeof(val));
    val.type_id = RPA_TYPE_INT64;
    val.data.as_int = 42;
    if (val.data.as_int != 42) {
        return 1;
    }

    RpaModuleVTable vt;
    memset(&vt, 0, sizeof(vt));
    vt.struct_size = (uint32_t)sizeof(RpaModuleVTable);
    if (!RPA_STRUCT_CAN_WRITE(vt.struct_size, RpaModuleVTable, release_outputs)) {
        return 1;
    }

    return 0;
}
