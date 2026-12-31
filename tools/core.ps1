# Збірка плати (перший аргумент, типово cardputer; knob_core) зі своїм ядром ESP-IDF: pioarduino перезбирає бібліотеки ядра у теці пакетів, тож вона тут окрема -
# інакше звичайні збірки й extbridge щоразу перевстановлювали б їх назад. Аргументи - для pio run: -t upload --upload-port COM11
$root = Split-Path $PSScriptRoot
$name = 'cardputer'
if ($args.Count -and $args[0] -notlike '-*') { $name = $args[0]; $args = @($args | Select-Object -Skip 1) }
# У кожного ядра - своя тека пакетів: спільна перезбиралася б щоразу, як міняється плата
$core = if ($name -eq 'cardputer') { "$env:USERPROFILE\.pio-nilka" } else { "$env:USERPROFILE\.pio-nilka-knob" }
$env:PLATFORMIO_CORE_DIR = $core
# Своя тека збірки: інша тека PlatformIO для pio - інший проєкт, і він стирав би зібране для решти плат
$env:PLATFORMIO_BUILD_DIR = "$root\.pio\build-core$(if ($name -ne 'cardputer') { "-$name" })"
$env:NILKA_CORE = '1' # tools/core_flags.py: збірка звідси
$env:PYTHONUTF8 = '1'
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
# Порт - ще й змінною: її бачить і вкладений pio. Прошивати без порту не даємо
$i = [array]::IndexOf($args, '--upload-port')
if ($i -ge 0) { $env:PLATFORMIO_UPLOAD_PORT = $args[$i + 1] }
elseif ($args -contains 'upload') { Write-Host 'core.ps1: -t upload needs --upload-port COMn'; exit 1 }
# Змінили налаштування - ядро збирається наново; tools/iram.py дізнається про це з того, що sdkconfig.orig немає
$conf = Get-Item "$PSScriptRoot\sdkconfig.$name"
$mark = "$core\nilka-core.txt"
$now = "$($conf.LastWriteTimeUtc.Ticks) $((Get-FileHash $conf).Hash)"
# Чи своє це ядро, pioarduino дізнається з sdkconfig.defaults у корені проєкту - одного на всі плати, тож тримаємо по копії на ядро:
# інакше після збірки іншої плати він перебудовував би ядро щоразу, та ще й поверх готового (tusb.h: No such file)
$defaults = "$root\sdkconfig.defaults"
$saved = "$core\nilka-sdkconfig.defaults"
if ((Test-Path $mark) -and (Test-Path $saved) -and (Get-Content $mark) -eq $now) { Copy-Item $saved $defaults -Force }
else {
    # Перенести, а не стерти: інакше за штатні налаштування правили б уже змінені минулого разу
    $libs = "$core\packages\framework-arduinoespressif32-libs\esp32s3"
    if (Test-Path "$libs\sdkconfig.orig") { Move-Item "$libs\sdkconfig.orig" "$libs\sdkconfig" -Force }
    Remove-Item $defaults, $saved -ErrorAction SilentlyContinue # немає - pioarduino точно збере ядро
    # Перебудувавши ядро, pioarduino запускає pio вдруге - без --upload-port, і той прошив би перший-ліпший порт. Тож спершу - лише збірка
    & $pio run -d $root -e $name
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    # Без нього core_flags.py не поверне TinyUSB, і USB-клавіатура з флешкою мовчки зникнуть
    if (-not (Test-Path "$libs\sdkconfig.orig")) { Write-Host 'core.ps1: the core was not rebuilt (no sdkconfig.orig)'; exit 1 }
    Copy-Item $defaults $saved -Force
    Set-Content $mark $now -Encoding ascii
}
& $pio run -d $root -e $name @args
exit $LASTEXITCODE
