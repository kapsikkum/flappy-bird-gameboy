@echo off
REM Build Flappy Bird for Game Boy with GBDK-2020 4.6.0 or newer.
REM Set GBDK_HOME to your GBDK folder if it is not ..\gbdk
if "%GBDK_HOME%"=="" set GBDK_HOME=..\gbdk

"%GBDK_HOME%\bin\lcc.exe" -Wa-l -Wl-m -Wl-j -Wf--opt-code-speed -DUSE_SFR_FOR_REG -Wm-yc -Wm-yt0x03 -Wm-ya1 -Wm-yo2 -o main.gb main.c assets\game_assets.c
if errorlevel 1 exit /b 1
echo Built main.gb
