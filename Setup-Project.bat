@echo off
setlocal enabledelayedexpansion
title Triad Wars Reloaded - Setup Automatizado
set "ROOT=%~dp0"

echo =====================================================================
echo           TRIAD WARS RELOADED - CONFIGURACION AUTOMATICA
echo =====================================================================
echo.

echo [1/6] Comprobando instalacion de Python...
python --version >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Python no fue encontrado en el PATH. Por favor instala Python 3.9 o superior.
    pause
    exit /b 1
)
echo       Python detectado correctamente.

echo [2/6] Comprobando carpeta beta del juego...
if not exist "%ROOT%beta\TriadWars.exe" (
    echo [AVISO] No se encontro TriadWars.exe en "%ROOT%beta\".
    echo         Por favor, copia los archivos de tu instalacion original de Triad Wars
    echo         (archivos .big, Data/, TriadWars.exe, etc.) en la carpeta 'beta'.
    echo.
) else (
    echo       Archivos originales de Triad Wars detectados en 'beta\'.
)

echo [3/6] Configurando UserOptions.dat (Servidor Localhost e Idioma Espanol)...
if exist "%ROOT%beta\UserOptions.dat" (
    python "%ROOT%server\LocalServer\LocalServer\useroptions.py" set Environment localhost >nul 2>&1
    python "%ROOT%server\LocalServer\LocalServer\useroptions.py" set Language Spanish >nul 2>&1
    echo       UserOptions.dat configurado (Environment=localhost, Language=Spanish).
) else (
    echo       Aviso: UserOptions.dat no encontrado todavia. Se configurara al anadir la beta.
)

echo [4/6] Aplicando parche de estabilidad de sombras (Spot-shadow crash fix)...
if exist "%ROOT%beta\TriadWars.exe" (
    python "%ROOT%server\LocalServer\LocalServer\tools\patch_exe.py" apply >nul 2>&1
    echo       Parche de sombras aplicado con exito a TriadWars.exe.
)

echo [5/6] Comprobando lanzador independiente (TriadWarsLauncher.exe)...
if not exist "%ROOT%launcher\TriadWarsLauncher.exe" (
    echo       Compilando lanzador C#...
    C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /target:winexe /out:"%ROOT%launcher\TriadWarsLauncher.exe" /platform:x64 /reference:System.Windows.Forms.dll,System.Drawing.dll,System.dll "%ROOT%launcher\src\Launcher.cs" >nul 2>&1
    copy /Y "%ROOT%launcher\TriadWarsLauncher.exe" "%ROOT%TriadWarsLauncher.exe" >nul 2>&1
)
echo       Lanzador listo.

echo [6/6] Distritos de Sleeping Dogs: Central, Kennedy Town y Aberdeen...
rem Requires the Sleeping Dogs DE files in sleeping-dogs\ and the hook (dinput8.dll) in beta\.
rem The archive is built once into build\districts\ and hard-linked into beta\; delete
rem build\districts\ to rebuild it. See docs\PROJECT_CONTINUITY.md section 7.
if not exist "%ROOT%sleeping-dogs\Game.bix" (
    echo       No hay datos en sleeping-dogs\: distritos desactivados.
) else if not exist "%ROOT%beta\Game.bix" (
    echo       Falta la beta de Triad Wars: distritos desactivados.
) else (
    if not exist "%ROOT%beta\dinput8.dll" (
        echo       Compilando e instalando el hook dinput8.dll...
        call "%ROOT%tools\SafehouseHook\build.bat" >nul 2>&1
    )
    if not exist "%ROOT%beta\dinput8.dll" (
        echo       [AVISO] No se pudo compilar el hook: hacen falta las Build Tools de Visual Studio 2022.
        echo       Sin el hook los distritos no se cargan.
    )
    if not exist "%ROOT%build\districts\TWDistricts.bix" (
        echo       Generando build\districts\TWDistricts.big: 6,6 GB, unos 5 minutos...
        python "%ROOT%tools\WorldTools\build_districts.py" all
    )
    if exist "%ROOT%build\districts\TWDistricts.bix" (
        del /Q "%ROOT%beta\TWDistricts.big" "%ROOT%beta\TWDistricts.bix" >nul 2>&1
        mklink /H "%ROOT%beta\TWDistricts.big" "%ROOT%build\districts\TWDistricts.big" >nul 2>&1 || copy /Y "%ROOT%build\districts\TWDistricts.big" "%ROOT%beta\TWDistricts.big" >nul
        mklink /H "%ROOT%beta\TWDistricts.bix" "%ROOT%build\districts\TWDistricts.bix" >nul 2>&1 || copy /Y "%ROOT%build\districts\TWDistricts.bix" "%ROOT%beta\TWDistricts.bix" >nul
        echo       Distritos activados: beta\TWDistricts.big/.bix.
    ) else (
        echo       [AVISO] No se pudo generar el archivo de distritos. Revisa la salida de build_districts.py.
    )
)

echo.
echo =====================================================================
echo  Configuracion completada con exito.
echo  Para jugar, ejecuta Play-TriadWars.bat o TriadWarsLauncher.exe.
echo =====================================================================
echo.
pause
