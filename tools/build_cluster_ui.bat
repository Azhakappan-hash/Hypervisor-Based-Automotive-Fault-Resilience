@echo off
rem Build cluster_ui for the Raspberry Pi 4 (aarch64) with QNX SDP 8.0 installed on Windows.
if "%QNX_SDP%"=="" set QNX_SDP=%USERPROFILE%\qnx800
call "%QNX_SDP%\qnxsdp-env.bat"
cd /d "%~dp0.."
qcc -V gcc_ntoaarch64le -Wall -O2 -o cluster_ui cluster_ui.c -lscreen -lsocket -lm > build.txt 2>&1
type build.txt
if exist cluster_ui (echo BUILD OK) else (echo BUILD FAILED)
pause