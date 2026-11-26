@echo off
setlocal DisableDelayedExpansion

set "BUILD_ROOT=%MESON_BUILD_ROOT%"
set "INSTALL_ROOT=%~1"

set "SRC_BASE=%BUILD_ROOT%\src\usd-plugins"
set "DST_BASE=%INSTALL_ROOT%\usd\plugins"

REM Make sure the top level plugins folder exists
if not exist "%DST_BASE%" (
    mkdir "%DST_BASE%" || exit /b 1
)

for /D %%D in ("%SRC_BASE%\*") do (
    REM Ensure plugin directory exists
    if not exist "%DST_BASE%\%%~nxD" (
        mkdir "%DST_BASE%\%%~nxD" || exit /b 1
    )

    REM Ensure resources directory exists
    if not exist "%DST_BASE%\%%~nxD\resources" (
        mkdir "%DST_BASE%\%%~nxD\resources" || exit /b 1
    )

    REM USDG is special since it does not have generated plugInfo.json and goes to Remix root
    if /I "%%~nxD" == "usdg" (
        REM Copy plugInfo.json
        copy /y "%MESON_SOURCE_ROOT%\src\usd-plugins\usdg\plugInfo.json" "%DST_BASE%\%%~nxD\resources\" >nul || exit /b 1

        REM Copy USDG plugin binaries to Remix root
        for %%L in ("%%~fD\*.dll") do (
            copy /y "%%~L" "%INSTALL_ROOT%\" >nul || exit /b 1
        )
    ) else (
        REM Copy plugInfo.json into resources - required
        copy /y "%%~fD\plugInfo.json" "%DST_BASE%\%%~nxD\resources\" >nul || exit /b 1

        REM Copy plugin binaries
        for %%L in ("%%~fD\*.dll") do (
            copy /y "%%~L" "%DST_BASE%\%%~nxD\" >nul || exit /b 1
        )

        REM generatedSchema.usda lives at the plugin root, ResourcePath is the dot.
        if exist "%%~fD\generatedSchema.usda" (
            copy /y "%%~fD\generatedSchema.usda" "%DST_BASE%\%%~nxD\" >nul || exit /b 1
        )
    )
)

endlocal
exit /b 0
