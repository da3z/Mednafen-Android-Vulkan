param(
    [string[]]$Abi = @('arm64-v8a'),
    [string]$JavaHome,
    [string]$OutputName = 'Mednafen-Vulkan-1.32.1-android-debug.apk'
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$SdkRoot = Join-Path $ProjectRoot 'tools/android-sdk'
$BuildTools = Join-Path $SdkRoot 'build-tools/35.0.0'
$AndroidJar = Join-Path $SdkRoot 'platforms/android-35/android.jar'
$BuildRoot = Join-Path $ProjectRoot 'build/apk'
$OutputRoot = Join-Path $ProjectRoot 'artifacts'
if (!$JavaHome) {
    $Candidates = @($env:JAVA_HOME, (Split-Path -Parent (Split-Path -Parent (Get-Command javac.exe).Source)))
    $Candidates += @(Get-ChildItem 'C:/Program Files/Java', 'C:/Program Files/Eclipse Adoptium' -Directory -ErrorAction SilentlyContinue | ForEach-Object FullName)
    $JavaHome = $Candidates | Where-Object { $_ -and (Test-Path -LiteralPath "$_/bin/javac.exe") -and (Test-Path -LiteralPath "$_/bin/java.exe") } | Select-Object -First 1
    if (!$JavaHome) { throw 'JDK not found. Supply -JavaHome <JDK directory>.' }
}
$Java = Join-Path $JavaHome 'bin/java.exe'
$Javac = Join-Path $JavaHome 'bin/javac.exe'
$Keytool = Join-Path $JavaHome 'bin/keytool.exe'
New-Item -ItemType Directory -Force -Path $BuildRoot, $OutputRoot, "$BuildRoot/classes" | Out-Null
$Sources = @(Get-ChildItem -Recurse -Filter '*.java' -LiteralPath (Join-Path $ProjectRoot 'tools/deps/SDL2-2.32.10/android-project/app/src/main/java'), (Join-Path $PSScriptRoot 'src') | ForEach-Object FullName)
& $Javac -encoding UTF-8 -source 8 -target 8 -classpath $AndroidJar -d "$BuildRoot/classes" @Sources
if ($LASTEXITCODE -ne 0) { throw 'Java compilation failed' }
$Classes = @(Get-ChildItem -Recurse -Filter '*.class' -LiteralPath "$BuildRoot/classes" | ForEach-Object FullName)
& $Java -cp "$BuildTools/lib/d8.jar" com.android.tools.r8.D8 --lib $AndroidJar --min-api 28 --output "$BuildRoot/classes.zip" @Classes
if ($LASTEXITCODE -ne 0) { throw 'DEX compilation failed' }
& "$BuildTools/aapt2.exe" compile --dir "$PSScriptRoot/res" -o "$BuildRoot/resources.zip"
if ($LASTEXITCODE -ne 0) { throw 'APK resource compilation failed' }
& "$BuildTools/aapt2.exe" link -I $AndroidJar --manifest "$PSScriptRoot/AndroidManifest.xml" -o "$BuildRoot/base.apk" "$BuildRoot/resources.zip"
if ($LASTEXITCODE -ne 0) { throw 'APK resource linking failed' }
$env:MEDNAFEN_APK_ROOT = $ProjectRoot
$env:MEDNAFEN_APK_ABIS = $Abi -join ','
@'
import os, zipfile
from pathlib import Path
root=Path(os.environ['MEDNAFEN_APK_ROOT'])
build=root/'build/apk'
with zipfile.ZipFile(build/'base.apk') as src, zipfile.ZipFile(build/'unsigned.apk','w',zipfile.ZIP_DEFLATED) as dst:
    for info in src.infolist():
        dst.writestr(info,src.read(info.filename))
    with zipfile.ZipFile(build/'classes.zip') as dex:
        for name in dex.namelist():
            dst.writestr(name,dex.read(name))
    for abi in os.environ['MEDNAFEN_APK_ABIS'].split(','):
        libraries=root/'android/app/src/main/jniLibs'/abi
        for name in ['libmain.so','libSDL2.so','libc++_shared.so','liblibrashader_capi.so']:
            dst.write(libraries/name, f'lib/{abi}/{name}')
    for asset in (root/'android/assets').rglob('*'):
        if asset.is_file(): dst.write(asset, 'assets/'+asset.relative_to(root/'android/assets').as_posix())
    dst.write(root/'mednaffe-0.9.3/COPYING','assets/licenses/Mednaffe-COPYING')
    dst.writestr('assets/licenses/Mednaffe-NOTICE.txt', 'Android UI adapted from Mednaffe 0.9.3. Copyright AmatCoder. GPL-3.0-or-later. https://github.com/AmatCoder/mednaffe\n')
    dst.write(root/'source/mednafen/COPYING','assets/licenses/Mednafen-COPYING')
    for notice in (root/'licenses').rglob('*'):
        if notice.is_file(): dst.write(notice, 'assets/licenses/N64-'+notice.relative_to(root/'licenses').as_posix().replace('/','-'))
    dst.write(root/'gamepads/COPYING','assets/licenses/common-overlays-COPYING')
    dst.write(root/'gamepads/NOTICE.md','assets/licenses/common-overlays-NOTICE.md')
    for folder, names in {
        'SDL2-2.32.10': ['LICENSE.txt'],
        'flac-1.5.0': ['COPYING.Xiph'],
        'zlib-1.3.1': ['LICENSE'],
        'libiconv-1.18': ['COPYING.LIB'],
    }.items():
        for name in names:
            dst.write(root/'tools/deps'/folder/name, f'assets/licenses/{folder}-{name}')
    for name in ['LICENSE.md','LICENSE-GPL.md']:
        path=root/'tools/deps/librashader-0.12.0'/name
        dst.write(path, f'assets/licenses/librashader-{name}')
'@ | python -
if ($LASTEXITCODE -ne 0) { throw 'APK assembly failed' }
& "$BuildTools/zipalign.exe" -f -P 16 4 "$BuildRoot/unsigned.apk" "$BuildRoot/aligned.apk"
if ($LASTEXITCODE -ne 0) { throw 'APK alignment failed' }
$Keystore = Join-Path $ProjectRoot 'tools/android-debug.keystore'
if (!(Test-Path -LiteralPath $Keystore)) {
    & $Keytool -genkeypair -keystore $Keystore -storepass android -alias androiddebugkey -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=Android Debug,O=Mednafen Android,C=US'
    if ($LASTEXITCODE -ne 0) { throw 'Debug key generation failed' }
}
$Apk = Join-Path $OutputRoot $OutputName
& $Java -jar "$BuildTools/lib/apksigner.jar" sign --ks $Keystore --ks-pass pass:android --key-pass pass:android --out $Apk "$BuildRoot/aligned.apk"
if ($LASTEXITCODE -ne 0) { throw 'APK signing failed' }
& $Java -jar "$BuildTools/lib/apksigner.jar" verify --verbose $Apk
if ($LASTEXITCODE -ne 0) { throw 'APK signature verification failed' }
Write-Host "APK ready: $Apk"
