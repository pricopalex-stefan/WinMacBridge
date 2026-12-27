[CmdletBinding()]
param([string]$Exe = (Join-Path $PSScriptRoot '..\..\build\Release\WinMacBridge.exe'))
$ErrorActionPreference = 'Stop'
& $Exe --stop
if ($LASTEXITCODE) { throw 'No accessible bridge in this session. Use Ctrl+C in its console.' }
