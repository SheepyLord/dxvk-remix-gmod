// SPDX-License-Identifier: MIT
/*
* Copyright (c) 2026, the GMod native loader project. MIT licence, as the runtime this file belongs to.
*/
// The poster's exports reach the device's poster through the poster itself (ADR 0226 of the GMod native loader
// project): GMod never registers its D3D9 device with the Remix API, so the API's device is not there to ask.
#pragma once
#include "rtx_poster_api.h"

namespace dxvk::poster {
  // The live poster, under a lock its construction and teardown also take; without one, as if no device.
  int apiStart(const rtxposter_Request* request);
  void apiCancel();
  int apiStatus(rtxposter_Status* status);
}
