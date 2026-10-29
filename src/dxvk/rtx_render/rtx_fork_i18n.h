// src/dxvk/rtx_render/rtx_fork_i18n.h
//
// Fork-owned file. Options of the menu translations; the fork_hooks:: entry points that use them
// are declared in rtx_fork_hooks.h and implemented in rtx_fork_i18n.cpp. See i18n/README.md.

#pragma once

#include <string>

#include "rtx_option.h"

namespace dxvk {

  class RtxForkI18n {
  public:
    RTX_OPTION_ARGS("rtx.gui", std::string, language, "en",
                    "Language of the Remix menus: en (English), zh-CN (Simplified Chinese), zh-TW (Traditional Chinese), ja (Japanese), ko (Korean), fr (French), ru (Russian).\n"
                    "The translations come from the i18n folder of the runtime's source, built into the runtime.",
                    args.flags = RtxOptionFlags::UserSetting);
    RTX_OPTION_ENV("rtx.gui", bool, logUntranslatedText, false, "RTX_GUI_LOG_UNTRANSLATED_TEXT",
                   "Writes each menu text that has no translation in the selected language to the log, once, to show translators what is missing.");
  };

} // namespace dxvk
