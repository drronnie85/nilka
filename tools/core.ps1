# Збірка Cardputer зі своїм ядром ESP-IDF: pioarduino перезбирає бібліотеки ядра у теці пакетів, тож вона тут окрема -
# інакше звичайні збірки й extbridge щоразу перевстановлювали б їх назад. Аргументи - для pio run: -t upload --upload-port COM11
$core = "$env:USERPROFILE\.pio-nilka"
$env:PLATFORMIO_CORE_DIR = $core
# Своя тека збірки: інша тека PlatformIO для pio - інший проєкт, і він стирав би зібране для решти плат
$env:PLATFORMIO_BUILD_DIR = "$(Split-Path $PSScriptRoot)\.pio\build-core"
$env:NILKA_CORE = '1' # tools/core_flags.py: збірка звідси
$env:PYTHONUTF8 = '1'
# Змінили налаштування - ядро збирається наново; tools/iram.py дізнається про це з того, що sdkconfig.orig немає
$conf = Get-Item "$PSScriptRoot\sdkconfig.cardputer"
$mark = "$core\nilka-core.txt"
$now = "$($conf.LastWriteTimeUtc.Ticks) $((Get-FileHash $conf).Hash)"
if (-not (Test-Path $mark) -or (Get-Content $mark) -ne $now) {
    Remove-Item "$core\packages\framework-arduinoespressif32-libs\esp32s3\sdkconfig.orig" -ErrorAction SilentlyContinue
}
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -d (Split-Path $PSScriptRoot) -e cardputer @args
$r = $LASTEXITCODE
if ($r -eq 0) { Set-Content $mark $now -Encoding ascii }
exit $r
