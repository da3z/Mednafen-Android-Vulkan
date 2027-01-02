param(
    [ValidateSet('auto','on','off')][string]$Acceleration = 'auto',
    [ValidateSet('swiftshader','host','software')][string]$Gpu = 'swiftshader',
    [ValidateRange(5558,5682)][int]$Port = 5558,
    [switch]$PrepareOnly,
    [switch]$WipeData
)
$ErrorActionPreference = 'Stop'
if ($Port % 2) { throw 'Use an even emulator console port.' }
$projectRoot = Split-Path -Parent $PSScriptRoot
$sdkRoot = Join-Path $projectRoot 'tools\android-sdk'
$avdRoot = Join-Path $projectRoot 'tools\avd'
$avdDir = Join-Path $avdRoot 'MednafenVulkan36.avd'
$logDir = Join-Path $projectRoot 'logs'
$env:ANDROID_SDK_ROOT = $sdkRoot
$env:ANDROID_HOME = $sdkRoot
$env:ANDROID_AVD_HOME = $avdRoot
$env:ANDROID_USER_HOME = Join-Path $projectRoot 'tools\android-modern-user'
$env:ANDROID_EMULATOR_HOME = $env:ANDROID_USER_HOME
New-Item -ItemType Directory -Path $avdDir,$logDir,$env:ANDROID_USER_HOME -Force | Out-Null
@"
avd.ini.encoding=UTF-8
path=$avdDir
path.rel=MednafenVulkan36.avd
target=android-36
"@ | Set-Content -LiteralPath (Join-Path $avdRoot 'MednafenVulkan36.ini') -Encoding utf8
if (-not (Test-Path -LiteralPath (Join-Path $avdDir 'config.ini'))) {
    @"
avd.ini.encoding=UTF-8
AvdId=MednafenVulkan36
avd.ini.displayname=Mednafen Vulkan API 36
abi.type=x86_64
hw.cpu.arch=x86_64
hw.cpu.ncore=4
hw.ramSize=3072
hw.gpu.enabled=yes
hw.gpu.mode=$Gpu
hw.keyboard=yes
hw.mainKeys=yes
hw.audioInput=no
hw.audioOutput=no
hw.camera.back=none
hw.camera.front=none
hw.lcd.width=800
hw.lcd.height=600
hw.lcd.density=160
hw.initialOrientation=landscape
hw.battery=yes
hw.sensors.orientation=yes
hw.sensors.proximity=no
hw.trackBall=no
hw.dPad=no
hw.sdCard=no
disk.dataPartition.size=4096M
image.sysdir.1=system-images\android-36\default\x86_64\
tag.id=default
tag.display=Default
PlayStore.enabled=false
showDeviceFrame=no
fastboot.forceColdBoot=yes
fastboot.forceFastBoot=no
runtime.network.latency=none
runtime.network.speed=full
"@ | Set-Content -LiteralPath (Join-Path $avdDir 'config.ini') -Encoding utf8
}
$emulator = Join-Path $sdkRoot 'emulator\emulator.exe'
if (-not (Test-Path -LiteralPath $emulator)) { throw 'Install the project-local Android emulator first.' }
if (-not (Test-Path -LiteralPath (Join-Path $sdkRoot 'system-images\android-36\default\x86_64\system.img'))) { throw 'Install the pinned API 36 default x86_64 system image first.' }
if ($PrepareOnly) {
    Write-Host "Prepared MednafenVulkan36 for emulator-$Port; no emulator started."
    return
}
foreach ($portToCheck in @($Port, ($Port + 1))) {
    if (Get-NetTCPConnection -LocalPort $portToCheck -State Listen -ErrorAction SilentlyContinue) {
        throw "TCP port $portToCheck is occupied; select an unused even console port."
    }
}
$emulatorArgs = @('-avd','MednafenVulkan36','-no-window','-no-snapshot','-no-boot-anim','-no-audio','-gpu',$Gpu,'-feature','Vulkan','-port',"$Port",'-accel',$Acceleration,'-cores','4','-memory','3072','-camera-back','none','-camera-front','none','-no-metrics','-skip-adb-auth')
if ($WipeData) { $emulatorArgs += '-wipe-data' }
Write-Host ('Command: "' + $emulator + '" ' + ($emulatorArgs -join ' '))
$proc = Start-Process -FilePath $emulator -ArgumentList $emulatorArgs -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $logDir 'android-modern-emulator.stdout.log') -RedirectStandardError (Join-Path $logDir 'android-modern-emulator.stderr.log')
$proc.Id | Set-Content -LiteralPath (Join-Path $logDir 'android-modern-emulator.pid')
Write-Host "Started API 36 emulator launcher PID $($proc.Id); serial emulator-$Port"
