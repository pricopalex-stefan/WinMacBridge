$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$files = Get-ChildItem (Join-Path $root 'scripts/windows') -Filter '*.ps1'
foreach ($file in $files) {
    $issues = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile($file.FullName, [ref]$null, [ref]$issues)
    if ($issues) { throw ($issues | Out-String) }
}
Write-Host "Parsed $($files.Count) PowerShell files."
