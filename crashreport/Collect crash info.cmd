@echo off
rem Collects start-up and crash information for OSOVR and saves it in this folder.
title OSOVR - collecting crash info
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0collect.ps1"
if errorlevel 1 pause
