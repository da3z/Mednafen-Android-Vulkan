param(
    [ValidateSet('arm64-v8a', 'x86_64')][string[]]$Abi = @('arm64-v8a'),
    [int]$Jobs = 8,
    [string]$Configuration = 'Release'
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$NdkRoot = Join-Path $ProjectRoot 'tools/android-sdk/ndk/27.3.13750724'
foreach ($Architecture in $Abi) {
    $BuildRoot = Join-Path $ProjectRoot "build/android/$Architecture"
    & cmake -S $PSScriptRoot -B $BuildRoot -G Ninja `
        "-DCMAKE_TOOLCHAIN_FILE=$NdkRoot/build/cmake/android.toolchain.cmake" `
        "-DANDROID_ABI=$Architecture" '-DANDROID_PLATFORM=android-28' `
        '-DANDROID_STL=c++_shared' "-DCMAKE_BUILD_TYPE=$Configuration"
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $Architecture" }
    & cmake --build $BuildRoot --parallel $Jobs --target main
    if ($LASTEXITCODE -ne 0) { throw "Native build failed for $Architecture" }
    $OutputRoot = Join-Path $ProjectRoot "android/app/src/main/jniLibs/$Architecture"
    New-Item -ItemType Directory -Force -Path $OutputRoot | Out-Null
    Copy-Item -LiteralPath (Join-Path $BuildRoot 'lib/libmain.so') -Destination $OutputRoot -Force
    Copy-Item -LiteralPath (Join-Path $BuildRoot 'lib/libSDL2.so') -Destination $OutputRoot -Force
    $Triple = if ($Architecture -eq 'arm64-v8a') { 'aarch64-linux-android' } else { 'x86_64-linux-android' }
    Copy-Item -LiteralPath (Join-Path $NdkRoot "toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/lib/$Triple/libc++_shared.so") -Destination $OutputRoot -Force
    # Keep the linked binaries with debug information under build/android; only
    # the copies packaged in the APK are stripped.
    $StripTool = Join-Path $NdkRoot 'toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-strip.exe'
    foreach ($Library in @('libmain.so', 'libSDL2.so', 'libc++_shared.so', 'liblibrashader_capi.so')) {
        & $StripTool --strip-unneeded (Join-Path $OutputRoot $Library)
        if ($LASTEXITCODE -ne 0) { throw "Strip failed for $Architecture/$Library" }
    }
}
