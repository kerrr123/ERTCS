@echo off
cd /d "%~dp0"

if not exist ".venv\Scripts\python.exe" (
    echo [ERROR] Python environment not found.
    echo Please create it first:
    echo   python -m venv .venv
    echo   .venv\Scripts\pip install -r requirements.txt
    echo.
    pause
    exit /b 1
)

echo Starting STM32 web service...
echo Open http://127.0.0.1:5050 in your browser.
echo Keep this window open while using the web page.
echo.

".venv\Scripts\python.exe" app.py

echo.
echo The service has stopped. Error messages are shown above.
pause