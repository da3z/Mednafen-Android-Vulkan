param(
    [ValidateSet('auto','on','off')][string]$Acceleration = 'auto',
    [ValidateSet('swiftshader','host','software')][string]$Gpu = 'swiftshader',
    [string]$Features = 'Vulkan,-GLDirectMem,-VirtioGpuNext',
    [int]$Port = 5554,
    [switch]$WipeData
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$sdkRoot = Join-Path $projectRoot 'tools\android-sdk'
$avdRoot = Join-Path $projectRoot 'tools\avd'
$avdDir = Join-Path $avdRoot 'MednafenVulkan.avd'
$logDir = Join-Path $projectRoot 'logs'
$env:ANDROID_SDK_ROOT = $sdkRoot
$env:ANDROID_HOME = $sdkRoot
$env:ANDROID_AVD_HOME = $avdRoot
$env:ANDROID_USER_HOME = Join-Path $projectRoot 'tools\android-user'
$env:ANDROID_EMULATOR_HOME = $env:ANDROID_USER_HOME
New-Item -ItemType Directory -Path $avdDir,$logDir,$env:ANDROID_USER_HOME -Force | Out-Null
$iniPath = Join-Path $avdRoot 'MednafenVulkan.ini'
@"
avd.ini.encoding=UTF-8
path=$avdDir
path.rel=MednafenVulkan.avd
target=android-30
"@ | Set-Content -LiteralPath $iniPath -Encoding utf8
if (-not (Test-Path -LiteralPath (Join-Path $avdDir 'config.ini'))) {
    @"
avd.ini.encoding=UTF-8
AvdId=MednafenVulkan
avd.ini.displayname=Mednafen Vulkan API 30
abi.type=x86_64
hw.cpu.arch=x86_64
hw.cpu.ncore=4
hw.ramSize=2048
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
disk.dataPartition.size=2048M
image.sysdir.1=system-images\android-30\default\x86_64\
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
$adb = Join-Path $sdkRoot 'platform-tools\adb.exe'
if (-not (Test-Path -LiteralPath $emulator)) { throw 'Install the project-local Android emulator first.' }
if (-not (Test-Path -LiteralPath (Join-Path $sdkRoot 'system-images\android-30\default\x86_64\system.img'))) { throw 'Install the API 30 default x86_64 system image first.' }
$emulatorArgs = @('-avd','MednafenVulkan','-no-window','-no-snapshot','-no-boot-anim','-no-audio','-gpu',$Gpu,'-feature',$Features,'-port',"$Port",'-accel',$Acceleration,'-cores','4','-memory','2048','-camera-back','none','-camera-front','none','-no-metrics','-skip-adb-auth')
if ($WipeData) { $emulatorArgs += '-wipe-data' }
Write-Host ('Command: "' + $emulator + '" ' + ($emulatorArgs -join ' '))
$proc = Start-Process -FilePath $emulator -ArgumentList $emulatorArgs -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $logDir 'android-emulator.stdout.log') -RedirectStandardError (Join-Path $logDir 'android-emulator.stderr.log')
$proc.Id | Set-Content -LiteralPath (Join-Path $logDir 'android-emulator-launcher.pid')
Write-Host "Started Android emulator launcher PID $($proc.Id); serial emulator-$Port"
& $adb start-server
Write-Host "Check boot with: & '$adb' -s emulator-$Port shell getprop sys.boot_completed"
