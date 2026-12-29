# Збірка Cardputer зі своїм ядром ESP-IDF: pioarduino перезбирає бібліотеки ядра у теці пакетів, тож вона тут окрема -
# інакше звичайні збірки й extbridge щоразу перевстановлювали б їх назад. Аргументи - для pio run: -t upload --upload-port COM11
$root = Split-Path $PSScriptRoot
$core = "$env:USERPROFILE\.pio-nilka"
$env:PLATFORMIO_CORE_DIR = $core
# Своя тека збірки: інша тека PlatformIO для pio - інший проєкт, і він стирав би зібране для решти плат
$env:PLATFORMIO_BUILD_DIR = "$root\.pio\build-core"
$env:NILKA_CORE = '1' # tools/core_flags.py: збірка звідси
$env:PYTHONUTF8 = '1'
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
# Порт - ще й змінною: її бачить і вкладений pio. Прошивати без порту не даємо
$i = [array]::IndexOf($args, '--upload-port')
if ($i -ge 0) { $env:PLATFORMIO_UPLOAD_PORT = $args[$i + 1] }
elseif ($args -contains 'upload') { Write-Host 'core.ps1: -t upload needs --upload-port COMn'; exit 1 }
# Змінили налаштування - ядро збирається наново; tools/iram.py дізнається про це з того, що sdkconfig.orig немає
$conf = Get-Item "$PSScriptRoot\sdkconfig.cardputer"
$mark = "$core\nilka-core.txt"
$now = "$($conf.LastWriteTimeUtc.Ticks) $((Get-FileHash $conf).Hash)"
if (-not (Test-Path $mark) -or (Get-Content $mark) -ne $now) {
    Remove-Item "$core\packages\framework-arduinoespressif32-libs\esp32s3\sdkconfig.orig" -ErrorAction SilentlyContinue
    # Перебудувавши ядро, pioarduino запускає pio вдруге - без --upload-port, і той прошив би перший-ліпший порт. Тож спершу - лише збірка
    & $pio run -d $root -e cardputer
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Set-Content $mark $now -Encoding ascii
}
& $pio run -d $root -e cardputer @args
exit $LASTEXITCODE
