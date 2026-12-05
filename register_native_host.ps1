# Register DOPE Native Messaging Host across all Chromium browsers & Mozilla Firefox
$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Definition
$hostExe = Join-Path $scriptRoot "build\dope-msg-host.exe"
$chromiumManifest = Join-Path $scriptRoot "extension\com.dope.download_manager.json"
$firefoxManifest  = Join-Path $scriptRoot "extension\com.dope.download_manager.firefox.json"

# Auto-discover any loaded DOPE unpacked extension IDs across Chromium profiles
$allowedOrigins = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$allowedOrigins.Add("chrome-extension://iejbidabmbilahhlanjefnoknoiihlke/") | Out-Null

$profileRoots = @(
    "$env:LOCALAPPDATA\Google\Chrome\User Data",
    "$env:LOCALAPPDATA\BraveSoftware\Brave-Browser\User Data",
    "$env:LOCALAPPDATA\Microsoft\Edge\User Data",
    "$env:APPDATA\Opera Software\Opera Stable",
    "$env:APPDATA\Opera Software\Opera GX Stable",
    "$env:LOCALAPPDATA\Vivaldi\User Data"
)

foreach ($root in $profileRoots) {
    if (-not (Test-Path $root)) { continue }
    Get-ChildItem -Path $root -Filter "Preferences" -Recurse -Depth 2 -ErrorAction SilentlyContinue | ForEach-Object {
        try {
            $json = Get-Content $_.FullName -Raw | ConvertFrom-Json
            if ($json.extensions -and $json.extensions.settings) {
                $json.extensions.settings.PSObject.Properties | ForEach-Object {
                    $extId = $_.Name
                    $extObj = $_.Value
                    if ($extObj.manifest -and $extObj.manifest.name -like "*DOPE Download Manager*") {
                        $allowedOrigins.Add("chrome-extension://$extId/") | Out-Null
                    }
                }
            }
        } catch {}
    }
}

$chromiumObj = @{
    name = "com.dope.download_manager"
    description = "DOPE Native Download Manager Host Bridge"
    path = $hostExe
    type = "stdio"
    allowed_origins = @($allowedOrigins)
}
$chromiumObj | ConvertTo-Json -Depth 4 | Set-Content -Path $chromiumManifest -Encoding UTF8

$firefoxObj = @{
    name = "com.dope.download_manager"
    description = "DOPE Native Download Manager Host Bridge (Firefox)"
    path = $hostExe
    type = "stdio"
    allowed_extensions = @("dope@dope-downloader.org")
}
$firefoxObj | ConvertTo-Json -Depth 4 | Set-Content -Path $firefoxManifest -Encoding UTF8

$chromiumTargets = @(
    "HKCU:\Software\Google\Chrome\NativeMessagingHosts\com.dope.download_manager",
    "HKCU:\Software\BraveSoftware\Brave-Browser\NativeMessagingHosts\com.dope.download_manager",
    "HKCU:\Software\Microsoft\Edge\NativeMessagingHosts\com.dope.download_manager",
    "HKCU:\Software\Opera Software\Opera Stable\NativeMessagingHosts\com.dope.download_manager",
    "HKCU:\Software\Vivaldi\NativeMessagingHosts\com.dope.download_manager",
    "HKCU:\Software\Chromium\NativeMessagingHosts\com.dope.download_manager"
)

foreach ($target in $chromiumTargets) {
    if (-not (Test-Path $target)) { New-Item -Path $target -Force | Out-Null }
    Set-ItemProperty -Path $target -Name "(Default)" -Value $chromiumManifest -Force
    Write-Host "[OK] Chromium Native Host -> $target"
}

$firefoxTarget = "HKCU:\Software\Mozilla\NativeMessagingHosts\com.dope.download_manager"
if (-not (Test-Path $firefoxTarget)) { New-Item -Path $firefoxTarget -Force | Out-Null }
Set-ItemProperty -Path $firefoxTarget -Name "(Default)" -Value $firefoxManifest -Force
Write-Host "[OK] Firefox Native Host  -> $firefoxTarget"

Write-Host "DOPE Native Messaging Host registered for all browsers (origins: $($allowedOrigins -join ', '))."
