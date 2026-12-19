/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Single direct User PD test for the T03 ABI v2 runtime, before npud. */
#include "x1e_npu.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    x1e_npu_session_t *s = NULL;
    x1e_npu_info_t info = {0};
    uint32_t handle = 0;
    char err[256] = {0};
    const char *uri = "file:///libx1e_npu_skel.so?x1e_npu_skel_handle_invoke&_modver=1.0";
    setvbuf(stdout, NULL, _IONBF, 0);
    if (setenv("X1E_NPU_DAEMON", "0", 1) || setenv("X1E_NPU_DEBUG", "1", 1))
        return 1;
    int rc = x1e_npu_open(&s, 1);
    printf("session_open rc=%d\n", rc);
    if (rc || !s) return 1;
    int status = 2;
    rc = x1e_npu_get_info(s, &info);
    printf("get_info rc=%d abi=%u ready=%u glink=%u\n",
           rc, info.abi_version, info.cdsp_ready, info.glink_up);
    if (rc || info.abi_version != 2 || !info.cdsp_ready || !info.glink_up) goto done;
    rc = x1e_npu_perf_vote(s, 1, 0);
    printf("perf_vote rc=%d\n", rc);
    if (rc) goto done;
    rc = x1e_npu_module_open(s, uri, &handle, err, sizeof(err));
    printf("module_open rc=%d handle=%u error=%.255s\n", rc, handle, err);
    if (!rc && handle) {
        rc = x1e_npu_module_close(s, handle);
        printf("module_close rc=%d\n", rc);
        if (!rc) status = 0;
    }
    rc = x1e_npu_perf_vote(s, 0, 0);
    if (rc) {
        printf("perf_release rc=%d\n", rc);
        status = 3;
    }
done:
    x1e_npu_close(s);
    puts("session_closed");
    return status;
}
