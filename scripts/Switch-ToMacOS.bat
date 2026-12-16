@echo off
setlocal EnableExtensions
:: One-click reboot from Windows 11 ARM64 directly into macOS 27.3
:: on Xiaomi Pad 6S Pro (sheng) Unified Starry-Night Boot Menu.

net session >nul 2>&1
if %errorlevel% neq 0 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)

echo [Switch-ToMacOS] Mounting EFI System Partition (winesp)...
mountvol S: /s >nul 2>&1
if not exist "S:\EFI\UniXNU\unixnu.toml" (
  echo [ERROR] S:\EFI\UniXNU\unixnu.toml not found on EFI System Partition!
  mountvol S: /d >nul 2>&1
  pause
  exit /b 1
)

powershell -NoProfile -Command ^
  "$p = 'S:\sharky-boot.cfg';" ^
  "$lines = @();" ^
  "if (Test-Path $p) { $lines = Get-Content -Path $p -Encoding UTF8 | Where-Object { $_ -notmatch '^\s*(once|boot_once)\s*=' } };" ^
  "$lines += 'once=macos';" ^
  "Set-Content -Path $p -Value $lines -Encoding ASCII"

mountvol S: /d >nul 2>&1
echo [Switch-ToMacOS] One-shot boot set to macOS 27.3. Rebooting in 2 seconds...
shutdown /r /t 2 /c "Rebooting to macOS 27.3"
