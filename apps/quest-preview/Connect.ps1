# Start a dedicated editor linked to one USB headset.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Device,
    [Parameter(Mandatory)][string]$Editor,
    [Parameter(Mandatory)][string]$Project,
    [string]$Adb = 'adb.exe',
    [string]$InstallApk
)
$ErrorActionPreference = 'Stop'
if ($Device -notmatch '^[a-zA-Z0-9._-]+$') { throw 'Specify a USB serial' }
$exe = (Resolve-Path -LiteralPath $Editor).Path
$root = (Resolve-Path -LiteralPath $Project).Path
if (!(Test-Path -LiteralPath "$root/.horo/project.json")) { throw 'Choose a Horo project' }
if ((& $Adb -s $Device get-state) -ne 'device') { throw 'Selected device is not ready' }
if ($InstallApk) {
    & $Adb -s $Device install --no-incremental -r (Resolve-Path -LiteralPath $InstallApk).Path
    if ($LASTEXITCODE) { throw 'APK update failed' }
}
& $Adb -s $Device shell am start -W -n org.horocore.questpreview/.EditorActivity
if ($LASTEXITCODE) { throw 'Headset app launch failed' }
$port = & $Adb -s $Device forward tcp:0 localabstract:horo.editor.link.v2
if ($LASTEXITCODE -or $port -notmatch '^[0-9]{1,5}$') { throw 'USB forwarding failed' }
try {
    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = $exe
    $start.UseShellExecute = $false
    $start.EnvironmentVariables['HORO_QUEST_PANEL_PORT'] = "$port"
    $start.Arguments = '--renderer=opengl --project "' + $root + '"'
    $process = [Diagnostics.Process]::Start($start)
    $process.WaitForExit()
    if ($process.ExitCode) { throw 'Editor exited with an error' }
} finally {
    & $Adb -s $Device forward --remove "tcp:$port"
}
