# install_usd_plugins.bat

Meson passes an install directory and sets `MESON_BUILD_ROOT` and `MESON_SOURCE_ROOT`.
The script copies the built USD plugins, registration files and generated schemas into that directory.
USDG's DLL goes beside the runtime. Every other plugin DLL goes inside its own USD plugin directory.
Existing staged files are replaced. A failed directory creation or copy returns one, and success returns zero.
