param([int]$Port=5556)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$sdkRoot = Join-Path $projectRoot 'tools\android-sdk'
$emuRoot = Join-Path $sdkRoot 'emulator'
$env:ANDROID_SDK_ROOT = $sdkRoot
$env:ANDROID_HOME = $sdkRoot
$env:ANDROID_AVD_HOME = Join-Path $projectRoot 'tools\avd'
$env:ANDROID_USER_HOME = Join-Path $projectRoot 'tools\android-arm-user'
$env:ANDROID_EMULATOR_HOME = $env:ANDROID_USER_HOME
$env:ANDROID_I_WANT_MY_TCG = 'yes'
$env:ANDROID_EMULATOR_LAUNCHER_DIR = $emuRoot
$env:VK_ICD_FILENAMES = Join-Path $emuRoot 'lib64\vulkan\vk_swiftshader_icd.json'
$env:PATH = $emuRoot + ';' + (Join-Path $emuRoot 'lib64') + ';' + $env:PATH
$avdName = 'MednafenARM64TCG'
$avdDir = Join-Path $env:ANDROID_AVD_HOME ($avdName + '.avd')
New-Item -ItemType Directory -Path $env:ANDROID_USER_HOME,$avdDir -Force | Out-Null
# This is launcher metadata only. The unmodified system image is Android 11/API30.
# API25 prevents the ARM ranchu backend from adding an unsupported PCI HDA card.
@"
avd.ini.encoding=UTF-8
path=$avdDir
path.rel=$avdName.avd
target=android-25
"@ | Set-Content -LiteralPath (Join-Path $env:ANDROID_AVD_HOME ($avdName + '.ini')) -Encoding utf8
if (-not (Test-Path -LiteralPath (Join-Path $avdDir 'config.ini'))) {
@"
avd.ini.encoding=UTF-8
AvdId=$avdName
avd.ini.displayname=Mednafen ARM64 API30 TCG
abi.type=arm64-v8a
hw.cpu.arch=arm64
hw.cpu.ncore=1
hw.ramSize=1536
hw.gpu.enabled=yes
hw.gpu.mode=swiftshader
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
hw.sdCard=no
disk.dataPartition.size=2048M
image.sysdir.1=system-images\android-30\default\arm64-v8a\
tag.id=default
PlayStore.enabled=false
showDeviceFrame=no
fastboot.forceColdBoot=yes
"@ | Set-Content -LiteralPath (Join-Path $avdDir 'config.ini') -Encoding utf8
}
$backend = Join-Path $emuRoot 'qemu\windows-x86_64\qemu-system-aarch64-headless.exe'
$emuArgs = @('-avd',$avdName,'-no-window','-no-snapshot','-no-boot-anim','-show-kernel','-no-audio','-gpu','swiftshader','-feature','Vulkan,-VirtioInput','-port',"$Port",'-accel','off','-cores','1','-memory','1536','-camera-back','none','-camera-front','none','-skip-adb-auth','-verbose')
Write-Host ('Command: "' + $backend + '" ' + ($emuArgs -join ' '))
$proc = Start-Process -FilePath $backend -ArgumentList $emuArgs -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $projectRoot 'logs\arm64-emulator.stdout.log') -RedirectStandardError (Join-Path $projectRoot 'logs\arm64-emulator.stderr.log')
$proc.Id | Set-Content -LiteralPath (Join-Path $projectRoot 'logs\arm64-emulator.pid')
Write-Host "Started ARM64 backend PID $($proc.Id), serial emulator-$Port"
