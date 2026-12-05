# Configure DOPE Native Messaging Host manifests inside the installed folder
# Called automatically by the Windows installer (silent, per-user, non-destructive)
param(
    [Parameter(Mandatory = $true)]
    [string]$InstallDir,
    [string]$ChromeWebStoreId = ""
)

$ErrorActionPreference = "SilentlyContinue"
$hostExe = Join-Path $InstallDir "dope-msg-host.exe"
$extDir  = Join-Path $InstallDir "extension"
$chromiumManifest = Join-Path $extDir "com.dope.download_manager.json"
$firefoxManifest  = Join-Path $extDir "com.dope.download_manager.firefox.json"

New-Item -ItemType Directory -Path $extDir -Force | Out-Null

$allowedOrigins = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$allowedOrigins.Add("chrome-extension://iejbidabmbilahhlanjefnoknoiihlke/") | Out-Null
if (-not [string]::IsNullOrWhiteSpace($ChromeWebStoreId)) {
    $allowedOrigins.Add("chrome-extension://$($ChromeWebStoreId.Trim())/") | Out-Null
}

# Preserve any already-loaded DOPE unpacked extension IDs across Chromium browsers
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

@{
    name            = "com.dope.download_manager"
    description     = "DOPE Native Download Manager Host Bridge"
    path            = $hostExe
    type            = "stdio"
    allowed_origins = @($allowedOrigins)
} | ConvertTo-Json -Depth 4 | Set-Content -Path $chromiumManifest -Encoding UTF8

@{
    name               = "com.dope.download_manager"
    description        = "DOPE Native Download Manager Host Bridge (Firefox)"
    path               = $hostExe
    type               = "stdio"
    allowed_extensions = @("dope@dope-downloader.org")
} | ConvertTo-Json -Depth 4 | Set-Content -Path $firefoxManifest -Encoding UTF8
