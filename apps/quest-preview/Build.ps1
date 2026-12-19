# Run with a JDK and Android SDK. The desktop endpoint is built into HoroEditor.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Sdk,
    [Parameter(Mandatory)][string]$Scene,
    [Parameter(Mandatory)][string]$OpenXrHeaders,
    [Parameter(Mandatory)][string]$Loader,
    [string]$Output = "$PSScriptRoot/../../build/quest-local"
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Sdk).Path
$Scene = (Resolve-Path -LiteralPath $Scene).Path
$OpenXrHeaders = (Resolve-Path -LiteralPath $OpenXrHeaders).Path
$Loader = (Resolve-Path -LiteralPath $Loader).Path
$lock = Get-Content "$PSScriptRoot/../../android/openxr-loader-lock.json" -Raw | ConvertFrom-Json
if ((Get-FileHash -LiteralPath $Loader).Hash -ne $lock.abiSha256.'arm64-v8a') {
    throw 'Unexpected arm64 OpenXR loader digest'
}
$ndk = "$root/android-ndk-r28c"
$bin = "$ndk/toolchains/llvm/prebuilt/windows-x86_64/bin"
$glue = "$ndk/sources/android/native_app_glue"
$bt = Join-Path $root 'build-tools/36.0.0'
$android = Join-Path $root 'platforms/android-36/android.jar'
if (!(Test-Path -LiteralPath $android)) { $android = Join-Path $root 'android-36/android.jar' }
New-Item -ItemType Directory -Force $Output | Out-Null
Push-Location $Output
try {
    $stage = New-Item -ItemType Directory ([guid]::NewGuid().ToString('N'))
    $abi = New-Item -ItemType Directory -Force "$stage/lib/arm64-v8a"
    $assets = New-Item -ItemType Directory "$stage/assets"
    Copy-Item -LiteralPath $Loader "$abi/libopenxr_loader.so"
    Copy-Item -LiteralPath $Scene "$assets/main.horo"
    Copy-Item -LiteralPath "$OpenXrHeaders/../LICENSE" "$assets/OpenXR-LICENSE"
    # Adapt only the GLSL preamble. The cloud field stays identical to the editor.
    $shaders = Get-Content "$PSScriptRoot/../../src/editor/renderer/opengl/OpenGLViewportShaders.h" -Raw
    $sky = [regex]::Match($shaders, '(?s)DaylightSkyFragment\[\] = R"glsl\(#version 150 core(.*?)\)glsl"')
    if (!$sky.Success) { throw 'Editor daylight shader unavailable' }
    $source = 'inline constexpr char daylightShader[] = R"glsl(#version 300 es' + "`nprecision highp float;`n" + $sky.Groups[1].Value + ')glsl";'
    Set-Content -LiteralPath "$stage/Daylight.h" -Value $source -Encoding ascii
    & "$bin/clang.exe" --target=aarch64-linux-android30 -fPIC -c "$glue/android_native_app_glue.c" -o "$stage/glue.o"
    if ($LASTEXITCODE) { throw 'Android glue compilation failed' }
    & "$bin/clang++.exe" --target=aarch64-linux-android30 -fPIC -std=c++20 -O2 -shared -static-libstdc++ -I $OpenXrHeaders -I $glue `
        -I "$PSScriptRoot/../../src/editor/screens/workspace/panels/viewport/gizmo/snap" -I $stage "$PSScriptRoot/QuestWorkspace.cpp" "$stage/glue.o" -L $abi -lopenxr_loader -landroid -llog -ljnigraphics -lEGL -lGLESv3 `
        '-Wl,--no-undefined' -o "$abi/libhoroquest.so"
    if ($LASTEXITCODE) { throw 'Native workspace build failed' }
    $classes = New-Item -ItemType Directory "$stage/classes"
    $dex = New-Item -ItemType Directory "$stage/dex"
    & "$bt/aapt2.exe" link -I $android --manifest "$PSScriptRoot/AndroidManifest.xml" -o "$stage/base.apk"
    if ($LASTEXITCODE) { throw 'Manifest compilation failed' }
    javac -encoding UTF-8 --release 11 -classpath $android -d $classes "$PSScriptRoot/EditorActivity.java"
    if ($LASTEXITCODE) { throw 'Activity compilation failed' }
    java -cp "$bt/lib/d8.jar" com.android.tools.r8.D8 --min-api 30 --lib $android --output $dex (Get-ChildItem $classes -Recurse -Filter *.class).FullName
    if ($LASTEXITCODE) { throw 'DEX generation failed' }
    jar uf "$stage/base.apk" -C $dex classes.dex -C $stage lib -C $stage assets
    if ($LASTEXITCODE) { throw 'APK assembly failed' }
    & "$bt/zipalign.exe" -f 4 "$stage/base.apk" "$stage/aligned.apk"
    if ($LASTEXITCODE) { throw 'APK alignment failed' }
    if (!(Test-Path link.p12)) {
        $env:HORO_LINK_PASS = [guid]::NewGuid().ToString("N")
        ConvertTo-SecureString $env:HORO_LINK_PASS -AsPlainText -Force | ConvertFrom-SecureString | Set-Content link.local
        keytool -genkeypair -keystore link.p12 -alias preview -keyalg RSA -keysize 3072 -validity 365 -dname "CN=Horo Local Preview" -storepass:env HORO_LINK_PASS
        if ($LASTEXITCODE) { throw 'Local development signing identity unavailable' }
    } else {
        $env:HORO_LINK_PASS = [Net.NetworkCredential]::new('',(Get-Content link.local | ConvertTo-SecureString)).Password
    }
    java -jar "$bt/lib/apksigner.jar" sign --ks link.p12 --ks-pass env:HORO_LINK_PASS --out HoroEditorLink.apk "$stage/aligned.apk"
    if ($LASTEXITCODE) { throw 'Signing failed' }
    java -jar "$bt/lib/apksigner.jar" verify HoroEditorLink.apk
    if ($LASTEXITCODE) { throw 'APK verification failed' }
} finally {
    Remove-Item Env:HORO_LINK_PASS -ErrorAction SilentlyContinue
    Pop-Location
}
