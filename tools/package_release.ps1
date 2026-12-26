$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
    $version = [regex]::Match((Get-Content CMakeLists.txt -Raw), 'VERSION\s+(\d+\.\d+\.\d+)').Groups[1].Value
    if (!$version) { throw 'Missing project version' }
    cmake -S . -B build-release -A x64 -DAUREON_STATIC_RUNTIME=ON -DBUILD_TESTING=ON
    if ($LASTEXITCODE) { throw 'Configure failed' }
    cmake --build build-release --config Release
    if ($LASTEXITCODE) { throw 'Build failed' }
    ctest --test-dir build-release -C Release --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed' }
    $dist = Join-Path $root 'dist'
    New-Item -ItemType Directory -Force $dist | Out-Null
    $stage = Join-Path $dist ('stage-' + [guid]::NewGuid().ToString('N'))
    $binary = Join-Path $stage "AureonVirtualXover-$version-windows-x64"
    $source = Join-Path $stage "AureonVirtualXover-$version-source"
    New-Item -ItemType Directory -Force $binary, $source | Out-Null
    $documentation = @('README.md','README_EN.md','RELEASE_NOTES.md','LICENSE','THIRD_PARTY_NOTICES.md','README_EQ_RU.md','LOUDNESS_RU.md','PROTECTION_RU.md','docs')
    foreach ($item in $documentation) {
        Copy-Item -LiteralPath (Join-Path $root $item) -Destination $binary -Recurse
        Copy-Item -LiteralPath (Join-Path $root $item) -Destination $source -Recurse
    }
    Copy-Item -LiteralPath 'build-release/Release/AureonVirtualXover.exe' -Destination $binary
    foreach ($item in @('CMakeLists.txt','.gitignore','src','tests','tools','examples')) {
        Copy-Item -LiteralPath (Join-Path $root $item) -Destination $source -Recurse
    }
    $archives = @()
    foreach ($folder in @($binary,$source)) {
        $archive = Join-Path $dist ((Split-Path $folder -Leaf) + '.zip')
        Compress-Archive -LiteralPath $folder -DestinationPath $archive -Force
        $archives += $archive
    }
    $archives | ForEach-Object {
        $hash = Get-FileHash -LiteralPath $_ -Algorithm SHA256
        $hash.Hash.ToLowerInvariant() + '  ' + (Split-Path $_ -Leaf)
    } | Set-Content -LiteralPath (Join-Path $dist 'SHA256SUMS.txt') -Encoding ascii
    Write-Host "Release archives: $dist"
} finally {
    Pop-Location
}
