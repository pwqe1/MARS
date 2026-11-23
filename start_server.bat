@echo off
cd /d "%~dp0"
title MARS Owner Admin and Licensing Server (Port 17880)
taskkill /F /IM python.exe >nul 2>&1
taskkill /F /IM cloudflared.exe >nul 2>&1
del /Q server\cloudflared.log >nul 2>&1
timeout /t 1 /nobreak >nul
start "MARS Cloudflare Tunnel" /min cmd /c "server\cloudflared.exe tunnel --no-autoupdate --url http://127.0.0.1:17880 --logfile server\cloudflared.log"
python -B server\publish_tunnel.py
start "" http://127.0.0.1:17880/admin
python -B server\mars_server.py
pause
