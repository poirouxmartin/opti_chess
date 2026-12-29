<#
Points the desktop shortcut and the taskbar pin at the version just installed, then reads both back.

  powershell -ExecutionPolicy Bypass -File scripts\set_installed_version.ps1 -InstallDir C:\path\optichess-test-<commit>

Exit code: 0 both open this version and it is the only OptiChess pin; 1 another OptiChess pin or another target
is left; 2 no OptiChess pin yet: the shortcut is ready, the message gives the gesture to do by hand.

Windows 11 has no supported way to add or remove a pin from a script: TaskbarManager only lets an app ask for its
own pin, with a confirmation of the user, and the layout policy replaces the user's pins. So an existing pin is
updated in place, a missing or extra one is left to the user. Other pins are only read, no folder is deleted.
#>
param(
	[Parameter(Mandatory = $true)][string]$InstallDir,
	[string]$DesktopDir = [Environment]::GetFolderPath('Desktop'),
	[string]$PinDir = "$env:APPDATA\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar"
)
$ErrorActionPreference = 'Stop'

$dir = (Resolve-Path -LiteralPath $InstallDir).ProviderPath.TrimEnd('\')
$exe = Join-Path $dir 'opti_chess.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "No opti_chess.exe in $dir" }
$icon = Join-Path $dir 'resources\images\icons\grogros_zero.ico'
if (-not (Test-Path -LiteralPath $icon)) { $icon = $exe }

$shell = New-Object -ComObject WScript.Shell
$desktop = Join-Path $DesktopDir 'OptiChess (test).lnk'

# The program decides, not the name: a pin of the repository in another tool is not an OptiChess pin
function Get-OptiChessPin {
	Get-ChildItem -LiteralPath $PinDir -Filter *.lnk -ErrorAction SilentlyContinue |
		Where-Object { ($shell.CreateShortcut($_.FullName).TargetPath -split '\\')[-1] -match '^opti_?chess.*\.exe$' } |
		ForEach-Object { $_.FullName }
}

foreach ($path in @($desktop) + @(Get-OptiChessPin)) {
	$link = $shell.CreateShortcut($path)
	$link.TargetPath = $exe
	$link.WorkingDirectory = $dir
	$link.IconLocation = "$icon,0"
	$link.Description = "OptiChess, $(Split-Path $dir -Leaf)"
	$link.Save()
}

$pins = @(Get-OptiChessPin)
$failed = $false
foreach ($path in @($desktop) + $pins) {
	$target = $shell.CreateShortcut($path).TargetPath
	Write-Output "$path -> $target"
	if ($target -ne $exe) { Write-Output "FAILED: this shortcut does not open $exe"; $failed = $true }
}
if ($pins.Count -gt 1) {
	Write-Output "FAILED: $($pins.Count) OptiChess pins. Right-click the extra ones on the taskbar > Unpin from taskbar, then run this script again."
	$failed = $true
}
if ($failed) { exit 1 }
if ($pins.Count -eq 0) {
	Write-Output "TO DO: OptiChess is not pinned. Right-click '$desktop' > Show more options > Pin to taskbar, then run this script again."
	exit 2
}
Write-Output 'OK: the desktop shortcut and the only OptiChess pin open this version.'
exit 0
