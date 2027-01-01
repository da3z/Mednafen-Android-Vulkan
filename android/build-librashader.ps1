param([string[]]$Abi = @('arm64-v8a'))
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$env:RUSTUP_HOME = "$ProjectRoot/tools/rustup"
$env:CARGO_HOME = "$ProjectRoot/tools/cargo"
$env:PATH = "$env:CARGO_HOME/bin;$env:PATH"
if (!(Test-Path "$env:CARGO_HOME/bin/cargo.exe")) {
 $Downloads = "$ProjectRoot/tools/downloads"
 New-Item -ItemType Directory -Force $Downloads | Out-Null
 $Installer = "$Downloads/rustup-init.exe"
 if (!(Test-Path $Installer)) { Invoke-WebRequest 'https://win.rustup.rs/x86_64' -OutFile $Installer }
 & $Installer -y --no-modify-path --profile minimal --default-toolchain stable --target aarch64-linux-android,x86_64-linux-android
 if ($LASTEXITCODE) { throw 'Rust installation failed' }
}
$NdkBin = "$ProjectRoot/tools/android-sdk/ndk/27.3.13750724/toolchains/llvm/prebuilt/windows-x86_64/bin"
$env:CMAKE_GENERATOR = 'Ninja'
foreach ($Architecture in $Abi) {
 $Triple = if ($Architecture -eq 'arm64-v8a') {'aarch64-linux-android'} else {'x86_64-linux-android'}
 $Key = $Triple.Replace('-','_')
 [Environment]::SetEnvironmentVariable("CC_$Key", "$NdkBin/clang.exe")
 [Environment]::SetEnvironmentVariable("CXX_$Key", "$NdkBin/clang++.exe")
 [Environment]::SetEnvironmentVariable("AR_$Key", "$NdkBin/llvm-ar.exe")
 [Environment]::SetEnvironmentVariable("CFLAGS_$Key", "--target=${Triple}28")
 [Environment]::SetEnvironmentVariable("CXXFLAGS_$Key", "--target=${Triple}28")
 [Environment]::SetEnvironmentVariable("CARGO_TARGET_$($Key.ToUpper())_LINKER", "$NdkBin/clang.exe")
 [Environment]::SetEnvironmentVariable("CARGO_TARGET_$($Key.ToUpper())_RUSTFLAGS", "-C link-arg=--target=${Triple}28 -C link-arg=-Wl,-z,max-page-size=16384 -C link-arg=-lc++_shared")
 Push-Location "$ProjectRoot/tools/deps/librashader-0.12.0"
 try {
  & cargo build --locked -p librashader-capi --release --no-default-features --features runtime-vulkan --target $Triple -j 8
  if ($LASTEXITCODE) { throw "librashader build failed: $Triple" }
  $Dest = "$ProjectRoot/android/app/src/main/jniLibs/$Architecture"
  New-Item -ItemType Directory -Force $Dest | Out-Null
  Copy-Item "target/$Triple/release/liblibrashader_capi.so" $Dest -Force
 } finally { Pop-Location }
}
