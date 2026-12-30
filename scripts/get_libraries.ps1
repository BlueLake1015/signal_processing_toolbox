# Fetches and builds the libraries behind the plugins, for Visual Studio. Everything goes into deps\,
# nothing is installed on the system. Takes a while the first time.
#   powershell -ExecutionPolicy Bypass -File scripts\get_libraries.ps1 [-Jobs 8]
# Not included, because Visual Studio cannot compile them: libplacebo, WebRTC, VMAF and DeepFilterNet.
# scripts/get_libraries.sh x64-mingw builds those on Linux.
param([int]$Jobs = [Environment]::ProcessorCount)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue' # makes downloads much faster
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$vcpkgCommit = '9533fbaf585901c1614020b8e7e283b510f6ce3d'
$root = Split-Path -Parent $PSScriptRoot
$deps = Join-Path $root 'deps'
$models = Join-Path $deps 'models'
$downloads = Join-Path $deps 'downloads'
New-Item -ItemType Directory -Force $models, $downloads | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Download($name) {
    $line = Get-Content (Join-Path $PSScriptRoot 'downloads.txt') | Where-Object { $_.StartsWith("$name ") }
    $null, $null, $sum, $address = $line -split ' '
    $file = Join-Path $downloads $name
    if (-not (Test-Path $file) -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $sum) {
        Invoke-WebRequest -UseBasicParsing $address -OutFile $file
        if ((Get-FileHash $file -Algorithm SHA256).Hash -ne $sum) { throw "${name}: wrong checksum" }
    }
    $file
}

# ---- most of the libraries, see plugins\vcpkg.json
$vcpkg = Join-Path $deps 'vcpkg'
if (-not (Test-Path "$vcpkg\vcpkg.exe")) {
    if (-not (Test-Path $vcpkg)) {
        Invoke-WebRequest -UseBasicParsing "https://github.com/microsoft/vcpkg/archive/$vcpkgCommit.zip" -OutFile "$downloads\vcpkg.zip"
        [IO.Compression.ZipFile]::ExtractToDirectory("$downloads\vcpkg.zip", $deps)
        Rename-Item (Join-Path $deps "vcpkg-$vcpkgCommit") 'vcpkg'
    }
    & "$vcpkg\bootstrap-vcpkg.bat" -disableMetrics
}
$env:VCPKG_DISABLE_METRICS = '1'
$env:VCPKG_MAX_CONCURRENCY = "$Jobs"
Push-Location (Join-Path $root 'plugins')
& "$vcpkg\vcpkg.exe" install --clean-buildtrees-after-build --overlay-triplets=triplets --triplet x64-windows-xv --host-triplet x64-windows-xv "--x-install-root=$deps\installed-x64-windows"
$failed = $LASTEXITCODE
Pop-Location
if ($failed) { throw 'vcpkg could not build all libraries' }

# ---- neural networks and shaders
New-Item -ItemType Directory -Force "$deps\rnnoise" | Out-Null
& tar -xzf (Download 'rnnoise.tar.gz') -C "$deps\rnnoise"
$zip = [IO.Compression.ZipFile]::OpenRead((Download 'realesrgan.zip'))
foreach ($entry in $zip.Entries) {
    if ($entry.FullName -like 'models/realesr*') { [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $models $entry.Name), $true) }
}
$zip.Dispose()
foreach ($name in 'rife-v4.6.bin', 'rife-v4.6.param', 'gtcrn.onnx', 'Anime4K_Upscale_CNN_x2_M.glsl', 'Anime4K_Restore_CNN_M.glsl', 'NVScaler.glsl', 'NVSharpen.glsl', 'FSR.glsl') {
    Copy-Item (Download $name) $models
}
$third = Join-Path $root 'plugins\third_party'
Copy-Item "$third\tonemapping\PBR_Neutral\pbrNeutral.cube", "$third\znedi3\nnedi3_weights.bin" $models
Copy-Item -Recurse -Force "$third\hdr-toys\shaders\hdr-toys" $models
$runtime = Join-Path $deps 'onnxruntime-x64-windows'
if (-not (Test-Path $runtime)) {
    [IO.Compression.ZipFile]::ExtractToDirectory((Download 'onnxruntime.zip'), $deps)
    Rename-Item (Join-Path $deps 'onnxruntime-win-x64-1.32.0') 'onnxruntime-x64-windows'
}
Write-Output 'Finished'
