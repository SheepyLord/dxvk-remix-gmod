// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <wchar.h>
#include "../../util/util_export_macros.h"

// The runtime exports these. Elsewhere (unit tests include remix_c.h, which makes REMIXAPI an import) they are plain
// declarations, as rtx_vr_api.h has them, so a file that sees both headers gets no inconsistent linkage.
#if defined(REMIX_LIBRARY_EXPORTS)
  #define RTXVR_EXPORT REMIXAPI
#else
  #define RTXVR_EXPORT
#endif

struct rtxvr_StartInfo;
struct rtxvr_Eye;
struct rtxvr_FramePose;
struct rtxvr_Quality;
struct rtxvr_Status;
extern "C" {
  RTXVR_EXPORT uint32_t REMIXAPI_CALL rtxvr_GetApiVersion(void);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_Start(const rtxvr_StartInfo*);
  RTXVR_EXPORT void REMIXAPI_CALL rtxvr_Stop(void);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_UpdateEyes(const rtxvr_Eye*);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_SetQuality(const rtxvr_Quality*);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_PushFramePose(const rtxvr_FramePose*);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_SetOverlaySource(uint64_t,uint32_t,uint32_t);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_SetOverlayWindow(uint64_t,uint32_t);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_Capture(const wchar_t*,uint32_t);
  RTXVR_EXPORT int REMIXAPI_CALL rtxvr_GetStatus(rtxvr_Status*);
}
