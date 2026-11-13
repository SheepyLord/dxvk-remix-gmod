// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <wchar.h>
#include "../../util/util_export_macros.h"

struct rtxvr_StartInfo;
struct rtxvr_Eye;
struct rtxvr_FramePose;
struct rtxvr_Quality;
struct rtxvr_Status;
extern "C" {
  REMIXAPI uint32_t REMIXAPI_CALL rtxvr_GetApiVersion(void);
  REMIXAPI int REMIXAPI_CALL rtxvr_Start(const rtxvr_StartInfo*);
  REMIXAPI void REMIXAPI_CALL rtxvr_Stop(void);
  REMIXAPI int REMIXAPI_CALL rtxvr_UpdateEyes(const rtxvr_Eye*);
  REMIXAPI int REMIXAPI_CALL rtxvr_SetQuality(const rtxvr_Quality*);
  REMIXAPI int REMIXAPI_CALL rtxvr_PushFramePose(const rtxvr_FramePose*);
  REMIXAPI int REMIXAPI_CALL rtxvr_SetOverlaySource(uint64_t,uint32_t,uint32_t);
  REMIXAPI int REMIXAPI_CALL rtxvr_SetOverlayWindow(uint64_t,uint32_t);
  REMIXAPI int REMIXAPI_CALL rtxvr_Capture(const wchar_t*,uint32_t);
  REMIXAPI int REMIXAPI_CALL rtxvr_GetStatus(rtxvr_Status*);
}
