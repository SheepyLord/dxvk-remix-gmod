// SPDX-License-Identifier: MIT
// The poster's exports (ADR 0226 of the GMod native loader project); the types are in rtx_poster_api.h.
#pragma once
#include <stdint.h>
#include "../../util/util_export_macros.h"

struct rtxposter_Request;
struct rtxposter_Status;
extern "C" {
  REMIXAPI uint32_t REMIXAPI_CALL rtxposter_GetApiVersion(void);
  REMIXAPI int REMIXAPI_CALL rtxposter_Start(const rtxposter_Request*);
  REMIXAPI void REMIXAPI_CALL rtxposter_Cancel(void);
  REMIXAPI int REMIXAPI_CALL rtxposter_GetStatus(rtxposter_Status*);
}
