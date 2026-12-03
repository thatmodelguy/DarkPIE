<#
.SYNOPSIS
Build, package, and publish a DarkPIE release.

.DESCRIPTION
Requires a clean main branch, authenticated GitHub CLI, and the local Qt/MSVC
toolchain. The CMake project version is the source of truth. By default the
patch version is incremented; pass -Version to choose a specific release.
The script builds and tests, creates the same portable ZIP layout used by
previous releases, commits the version bump, pushes main and the annotated
tag, then creates the GitHub release.

.PARAMETER Version
Exact release version to publish, for example 0.2.0. Defaults to the next patch.

.PARAMETER ReleaseNotesFile
Optional Markdown file for the GitHub release body. A SHA-256 line is appended
when the file does not already contain one.

.PARAMETER DryRun
Run the version bump, build, tests, packaging, and checks, then restore
CMakeLists.txt. No commit, tag, push, or GitHub release is created.

.EXAMPLE
.\scripts\release.ps1

.EXAMPLE
.\scripts\release.ps1 -DryRun

.EXAMPLE
.\scripts\release.ps1 -Version 0.2.0 -ReleaseNotesFile .\release-notes.md
#>
[CmdletBinding()]
param(
    [string]$Version,
    [string]$ReleaseNotesFile,
    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $RepoRoot

function Write-Step {
    param([string]$Message)
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Assert-LastExit {
    param([string]$Action)
    if ($LASTEXITCODE -ne 0) {
        throw "$Action failed with exit code $LASTEXITCODE."
    }
}

function Find-VisualStudioInstall {
    $vswhere = $null
    if (${env:ProgramFiles(x86)}) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    }
    if ($vswhere -and (Test-Path -LiteralPath $vswhere)) {
        $installation = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath |
            Select-Object -First 1
        if ($installation) { return $installation.Trim() }
    }
    return $null
}

function Find-CMake {
    $command = Get-Command cmake.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { return $command.Source }

    $installation = Find-VisualStudioInstall
    if ($installation) {
        $candidate = Join-Path $installation "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }

    $fallbacks = @(
        "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    )
    foreach ($candidate in $fallbacks) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    throw "CMake was not found. Install CMake or run this from a Visual Studio developer shell."
}

function Find-WinDeployQt {
    $local = Join-Path $RepoRoot "qt\6.8.3\msvc2022_64\bin\windeployqt.exe"
    if (Test-Path -LiteralPath $local) { return $local }

    $command = Get-Command windeployqt.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { return $command.Source }

    throw "windeployqt.exe was not found. Install Qt 6.8 or put its bin folder on PATH."
}

function Copy-MsvcRuntime {
    param([string]$Destination)

    $roots = @()
    if ($env:VCToolsRedistDir) { $roots += $env:VCToolsRedistDir }
    if ($env:VCINSTALLDIR) { $roots += (Join-Path $env:VCINSTALLDIR "Redist\MSVC") }
    $installation = Find-VisualStudioInstall
    if ($installation) { $roots += (Join-Path $installation "VC\Redist\MSVC") }

    foreach ($root in $roots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }

        $versionDirectory = Get-Item -LiteralPath $root
        if (-not (Test-Path -LiteralPath (Join-Path $versionDirectory.FullName "x64"))) {
            $versionDirectory = Get-ChildItem -LiteralPath $root -Directory |
                Where-Object { $_.Name -match '^\d+(\.\d+)+$' } |
                Sort-Object { [version]$_.Name } -Descending |
                Select-Object -First 1
        }
        if (-not $versionDirectory) { continue }

        $crtDirectory = Get-ChildItem -LiteralPath (Join-Path $versionDirectory.FullName "x64") `
            -Directory -Filter "Microsoft.VC*.CRT" | Select-Object -First 1
        if (-not $crtDirectory) { continue }

        $runtimeDlls = Get-ChildItem -LiteralPath $crtDirectory.FullName -Filter "*.dll" -File
        if (-not $runtimeDlls) { continue }

        Copy-Item -LiteralPath $runtimeDlls.FullName -Destination $Destination
        return
    }

    throw "Visual C++ runtime DLLs were not found. Install the MSVC build tools with the x64 redistributable."
}

function New-PortablePackage {
    param(
        [string]$ReleaseVersion,
        [string]$BuildDirectory,
        [string]$WindDeployQt
    )

    $distRoot = Join-Path $RepoRoot "dist"
    $stagingRoot = Join-Path $distRoot ".release-$ReleaseVersion"
    $stagedApp = Join-Path $stagingRoot "DarkPIE"
    $finalApp = Join-Path $distRoot "DarkPIE"
    $finalZip = Join-Path $distRoot "DarkPIE-$ReleaseVersion-windows.zip"

    if (Test-Path -LiteralPath $stagingRoot) {
        Remove-Item -LiteralPath $stagingRoot -Recurse -Force
    }
    New-Item -ItemType Directory -Path $stagedApp -Force | Out-Null

    $stagedExe = Join-Path $stagedApp "DarkPIE.exe"
    Copy-Item -LiteralPath (Join-Path $BuildDirectory "Release\DarkPIE.exe") -Destination $stagedExe
    Copy-MsvcRuntime -Destination $stagedApp

    # windeployqt writes non-fatal warnings to stderr; do not let
    # $ErrorActionPreference turn them into terminating errors.
    $previousErrorAction = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        & $WindDeployQt --release $stagedExe | Out-Host
        $deployExit = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previousErrorAction
    }
    if ($deployExit -ne 0) {
        throw "windeployqt failed with exit code $deployExit."
    }

    if (-not (Test-Path -LiteralPath (Join-Path $stagedApp "vcruntime140.dll"))) {
        throw "The portable package is missing the Visual C++ runtime."
    }

    $metadata = (Get-Item -LiteralPath $stagedExe).VersionInfo
    if ($metadata.FileVersion -notlike "$ReleaseVersion*" -or
        $metadata.ProductVersion -notlike "$ReleaseVersion*") {
        throw "The packaged executable reports FileVersion '$($metadata.FileVersion)' and ProductVersion '$($metadata.ProductVersion)', not $ReleaseVersion."
    }

    $stagedZip = Join-Path $stagingRoot "DarkPIE-$ReleaseVersion-windows.zip"
    Compress-Archive -Path $stagedApp -DestinationPath $stagedZip -CompressionLevel Optimal

    if (Test-Path -LiteralPath $finalApp) {
        Remove-Item -LiteralPath $finalApp -Recurse -Force
    }
    Move-Item -LiteralPath $stagedApp -Destination $finalApp
    if (Test-Path -LiteralPath $finalZip) {
        Remove-Item -LiteralPath $finalZip -Force
    }
    Move-Item -LiteralPath $stagedZip -Destination $finalZip
    Remove-Item -LiteralPath $stagingRoot -Recurse -Force

    $hash = (Get-FileHash -LiteralPath $finalZip -Algorithm SHA256).Hash.ToLowerInvariant()
    return [pscustomobject]@{
        Zip = $finalZip
        Hash = $hash
    }
}

if (-not (Get-Command git.exe -ErrorAction SilentlyContinue)) {
    throw "git.exe was not found."
}
if (-not (Get-Command gh.exe -ErrorAction SilentlyContinue)) {
    throw "GitHub CLI (gh.exe) was not found."
}

Write-Step "Checking GitHub CLI authentication"
& gh auth status 2>&1 | Out-Null
Assert-LastExit "gh auth status"

Write-Step "Checking repository state"
$dirty = & git status --porcelain
Assert-LastExit "git status"
if ($dirty) {
    throw "The working tree is not clean. Commit or stash changes before releasing.`n$dirty"
}

$branch = (& git rev-parse --abbrev-ref HEAD).Trim()
Assert-LastExit "git branch lookup"
if ($branch -ne "main") {
    throw "Releases must be prepared from main, not '$branch'."
}

& git fetch origin --tags
Assert-LastExit "git fetch"
$behind = [int]((& git rev-list --count HEAD..origin/main).Trim())
Assert-LastExit "git remote comparison"
if ($behind -ne 0) {
    throw "Local main is behind origin/main by $behind commit(s). Pull before releasing."
}

$cmakeFile = Join-Path $RepoRoot "CMakeLists.txt"
$cmakeText = [System.IO.File]::ReadAllText($cmakeFile)
$versionPattern = 'project\(DarkPIE VERSION (?<version>\d+\.\d+\.\d+)'
$versionMatch = [regex]::Match($cmakeText, $versionPattern)
if (-not $versionMatch.Success) {
    throw "Could not find project(DarkPIE VERSION x.y.z) in CMakeLists.txt."
}

$currentVersion = [version]$versionMatch.Groups["version"].Value
if ($Version) {
    if ($Version -notmatch '^\d+\.\d+\.\d+$') {
        throw "Version must use x.y.z format, got '$Version'."
    }
    $targetVersion = [version]$Version
    if ($targetVersion -le $currentVersion) {
        throw "Version $Version must be greater than the current version $currentVersion."
    }
    $Version = "$($targetVersion.Major).$($targetVersion.Minor).$($targetVersion.Build)"
} else {
    $Version = "$($currentVersion.Major).$($currentVersion.Minor).$($currentVersion.Build + 1)"
}

$tagName = "v$Version"
& git rev-parse --verify --quiet "refs/tags/$tagName" | Out-Null
if ($LASTEXITCODE -eq 0) {
    throw "Tag $tagName already exists."
}

$releaseList = & gh release list --limit 100 --json tagName
Assert-LastExit "gh release list"
$existingRelease = $releaseList | ConvertFrom-Json | Where-Object { $_.tagName -eq $tagName }
if ($existingRelease) {
    throw "GitHub release $tagName already exists."
}

if ($ReleaseNotesFile) {
    if (-not (Test-Path -LiteralPath $ReleaseNotesFile)) {
        throw "Release notes file '$ReleaseNotesFile' was not found."
    }
    $ReleaseNotesFile = (Resolve-Path -LiteralPath $ReleaseNotesFile).Path
}

$cmake = Find-CMake
$windeployqt = Find-WinDeployQt
$buildDirectory = Join-Path $RepoRoot "build"
$versionBumped = $false
$notesFile = $null

try {
    Write-Step "Setting version to $Version"
    $updatedCmake = [regex]::new($versionPattern).Replace(
        $cmakeText,
        "project(DarkPIE VERSION $Version",
        1)
    [System.IO.File]::WriteAllText($cmakeFile, $updatedCmake, [System.Text.UTF8Encoding]::new($false))
    $versionBumped = $true

    Write-Step "Checking the version change"
    & git diff --check
    Assert-LastExit "git diff --check"

    Write-Step "Configuring"
    & $cmake -S $RepoRoot -B $buildDirectory
    Assert-LastExit "CMake configure"

    Write-Step "Building DarkPIE and tests"
    & $cmake --build $buildDirectory --config Release --target DarkPIE darkpie_tests
    Assert-LastExit "CMake build"

    Write-Step "Running tests"
    $testExe = Join-Path $buildDirectory "Release\darkpie_tests.exe"
    if (-not (Test-Path -LiteralPath $testExe)) {
        throw "Test executable '$testExe' was not produced."
    }
    & $testExe
    Assert-LastExit "darkpie_tests"

    Write-Step "Packaging portable Windows ZIP"
    $package = New-PortablePackage -ReleaseVersion $Version -BuildDirectory $buildDirectory -WindDeployQt $windeployqt
    Write-Host "    $($package.Zip)"
    Write-Host "    SHA-256: $($package.Hash)"

    if ($DryRun) {
        Write-Step "Dry run complete; restoring CMakeLists.txt"
        & git restore --source=HEAD --staged --worktree -- CMakeLists.txt
        Assert-LastExit "git restore CMakeLists.txt"
        $versionBumped = $false
        $remaining = & git status --porcelain
        Assert-LastExit "git status"
        if ($remaining) {
            throw "Dry run left tracked changes behind:`n$remaining"
        }
        Write-Host ""
        Write-Host "Dry run validated DarkPIE $Version" -ForegroundColor Green
        Write-Host "  Package: $($package.Zip)"
        Write-Host "  SHA-256: $($package.Hash)"
        Write-Host "  Not committed, tagged, pushed, or released."
        return
    }

    Write-Step "Committing version bump"
    & git add -- CMakeLists.txt
    Assert-LastExit "git add"
    & git commit -m "Release DarkPIE $Version."
    Assert-LastExit "git commit"
    $versionBumped = $false

    Write-Step "Pushing main"
    & git push origin main
    Assert-LastExit "git push main"

    Write-Step "Creating and pushing tag $tagName"
    & git tag -a $tagName -m "DarkPIE $Version"
    Assert-LastExit "git tag"
    & git push origin $tagName
    Assert-LastExit "git push tag"

    Write-Step "Publishing GitHub release"
    $hashLine = "**SHA-256:** ``$($package.Hash)``"
    if ($ReleaseNotesFile) {
        $notes = [System.IO.File]::ReadAllText($ReleaseNotesFile).TrimEnd()
        $hashPattern = '(?im)^\*\*SHA-256:\*\*.*$'
        if ($notes -match $hashPattern) {
            $notes = [regex]::Replace($notes, $hashPattern, $hashLine)
        } else {
            $notes = "$notes`n`n$hashLine"
        }
    } else {
        $notes = "DarkPIE $Version`n`nWindows portable build.`n`n$hashLine"
    }

    $notesFile = [System.IO.Path]::GetTempFileName()
    [System.IO.File]::WriteAllText($notesFile, "$notes`n", [System.Text.UTF8Encoding]::new($false))

    & gh release create $tagName $package.Zip --title "DarkPIE $Version" --notes-file $notesFile --verify-tag --latest
    Assert-LastExit "gh release create"

    $releaseJson = & gh release view $tagName --json url,assets
    Assert-LastExit "gh release view"
    $release = $releaseJson | ConvertFrom-Json
    $assetName = [System.IO.Path]::GetFileName($package.Zip)
    $asset = $release.assets | Where-Object { $_.name -eq $assetName } | Select-Object -First 1
    if (-not $asset) {
        throw "Release $tagName was created, but asset $assetName is missing."
    }

    Write-Host ""
    Write-Host "Published DarkPIE $Version" -ForegroundColor Green
    Write-Host "  $($release.url)"
    Write-Host "  $assetName"
    Write-Host "  SHA-256: $($package.Hash)"
}
catch {
    if ($versionBumped) {
        Write-Warning "Restoring CMakeLists.txt after the failed release."
        & git restore --source=HEAD --staged --worktree -- CMakeLists.txt
    }
    throw
}
finally {
    if ($notesFile -and (Test-Path -LiteralPath $notesFile)) {
        Remove-Item -LiteralPath $notesFile -Force
    }
}
