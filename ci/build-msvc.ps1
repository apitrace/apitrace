param (
    [ValidateSet('x86','arm')][string]$arch = 'x86',
    [ValidateSet('win64','win32')][string]$target = 'win64',
    [string]$config,
    [string]$buildRoot,
    [string]$qtRoot = 'Qt'
)

# https://stackoverflow.com/a/48999101
Set-StrictMode -Version latest
$ErrorActionPreference = "Stop"
function Exec {
    param(
        [Parameter(Position=0,Mandatory=1)][scriptblock]$cmd
    )
    Write-Host ("> " + $cmd.ToString().Trim())
    & $cmd
    if ($LastExitCode -ne 0) {
        throw
    }
}

$qtVersion = '6.8.3'
$qtToolchain = 'msvc2022_64'

$qtToolchainPath = ''
$gui = 'OFF'

if ($arch -eq 'x86') {
    if ($target -eq 'win64') {
        $toolset = 'x64'

        $qtToolchainPath = "$qtRoot\$qtVersion\$qtToolchain"
        if (!(Test-Path $qtToolchainPath -PathType Container)) {
            $qtVersionDotless = $qtVersion -replace '\.'
            $baseUrl = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_$qtVersionDotless/qt6_$qtVersionDotless"
            $packageUrl = "$baseUrl/qt.qt6.$qtVersionDotless.win64_$qtToolchain"
            $tag = "0-202503201308"
            $suffix = "Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64"

            # windeployqt is part of qtbase since Qt 6.5
            $modules = @('qtbase')

            $archiveUrls = @()
            foreach ($module in $modules) {
                $archiveUrls += "$packageUrl/$qtVersion-${tag}${module}-${suffix}.7z"
            }

            # Debug symbols (PDBs) are only useful for local debugging, and big
            if ($Env:GITHUB_ACTIONS -ne 'true') {
                $debugPackageUrl = "$baseUrl/qt.qt6.$qtVersionDotless.debug_info.win64_$qtToolchain"
                foreach ($module in $modules) {
                    $archiveUrls += "$debugPackageUrl/$qtVersion-${tag}${module}-${suffix}-debug-symbols.7z"
                }
            }

            foreach ($archiveUrl in $archiveUrls) {
                $archive = $archiveUrl.Split('/')[-1]

                if (!(Test-Path $archive -PathType Leaf)) {
                    Write-Host "Downloading $archiveUrl ..."
                    # https://github.com/PowerShell/PowerShell/issues/2896
                    do {
                        try {
                            Invoke-WebRequest -Uri $archiveUrl -OutFile $archive -UserAgent NativeHost
                            $retry = $false
                        }
                        catch {
                            if (($_.Exception.GetType() -match "HttpResponseException") -and ($_.Exception -match "302")) {
                                $archiveUrl = $_.Exception.Response.Headers.Location.AbsoluteUri
                                Write-Host "Redirected to $archiveUrl ..."
                                $retry = $true
                            }
                            else {
                                throw $_
                            }
                        }
                    } while ($retry)
                }

                # Unlike Qt5, Qt6 archives are relative to the toolchain directory
                Write-Host "Extracting $archive to $qtToolchainPath ..."
                Exec { 7z x -y "-o$qtToolchainPath" $archive | Out-Null }
            }
        }

        $qtToolchainPath = (Resolve-Path $qtToolchainPath).ProviderPath
        $qtBinPath = "$qtToolchainPath\bin"

        $gui = 'ON'
    } else {
        # There are no official Qt6 binaries for 32-bit Windows
        $toolset = 'Win32'
    }
} else {
    # $arch = 'arm'
    if ($target -eq 'win64') {
        $toolset = 'ARM64'
    } else {
        $toolset = 'ARM'
    }
}

# Use Mesa's llvmpipe software OpenGL implementation to run the OpenGL tests,
# so that results don't depend on the machine's GPU (or lack thereof).  The
# tracer and glretrace honor TRACE_LIBGL.
#
# Binaries from https://github.com/apitrace/build-mesa/releases (single-DLL
# llvmpipe builds, statically linked, no extra DLL dependencies, with PDBs).
#
# It can also be installed system-wide as the software OpenGL ICD (MSOGL), see
# https://docs.mesa3d.org/drivers/llvmpipe.html#windows
$traceLibGl = $Env:TRACE_LIBGL
if (($arch -eq 'x86' -or $target -eq 'win64') -and !$traceLibGl) {
    # The release tag is the Mesa version, plus -N for rebuilds
    $mesaRelease = '26.3.1-1'
    $mesaVersion = '26.3.1'
    $mesaArch = if ($arch -eq 'arm') { 'arm64' } elseif ($target -eq 'win64') { 'x64' } else { 'x86' }
    # A directory of its own, so archives of other origins with the same names
    # (e.g. formerly from mmozeiko/build-mesa) aren't picked up.
    $mesaDownloadsDir = "downloads\apitrace-build-mesa-$mesaRelease"
    $mesaDir = "$mesaDownloadsDir\$mesaArch"
    # The PDB (about 10 MB) is needed not only for local debugging, but also for
    # symbolized backtraces of crashes in the tests (on x86, without it the
    # stack walk can't even get through Mesa's frames), as replay_crash checks.
    $mesaFiles = @(
        ,@("mesa-llvmpipe-$mesaArch-$mesaVersion.7z", 'opengl32.dll')
        ,@("mesa-llvmpipe-$mesaArch-$mesaVersion-pdb.7z", 'opengl32.pdb')
    )
    $mesaDigests = @{
        "mesa-llvmpipe-arm64-$mesaVersion.7z" = '103a59b009cd2ec808cacadbeff6a0facde5235ec0f5162abe9ffb1a9bfb6539'
        "mesa-llvmpipe-arm64-$mesaVersion-pdb.7z" = 'dc66ccd4831036509c91917a027bbfd3afeaafce35ddf97295f8e20a1b4f2ded'
        "mesa-llvmpipe-x64-$mesaVersion.7z" = '75380fb55a34102b2bd43dfe860ff87caff17a965c3d19de58354c43982ba290'
        "mesa-llvmpipe-x64-$mesaVersion-pdb.7z" = '91d11e9271b1826d5edb55c9f304fa962a5fb8dd993d7469724fa3bc4869920a'
        "mesa-llvmpipe-x86-$mesaVersion.7z" = '1516ed42693d0638eb9336fd178966dd6512d9a2cb964d8150e4fcc348afecf4'
        "mesa-llvmpipe-x86-$mesaVersion-pdb.7z" = '5bd7be47b2d10e28958e03a48faa66ea52fb9c321276a1d5f9120d179dc9d47b'
    }

    foreach ($mesaFile in $mesaFiles) {
        $mesaArchive, $mesaMember = $mesaFile
        if (Test-Path "$mesaDir\$mesaMember" -PathType Leaf) {
            continue
        }

        New-Item -ItemType Directory -Force $mesaDownloadsDir | Out-Null
        $mesaArchivePath = "$mesaDownloadsDir\$mesaArchive"
        if (!(Test-Path $mesaArchivePath -PathType Leaf)) {
            $mesaUrl = "https://github.com/apitrace/build-mesa/releases/download/$mesaRelease/$mesaArchive"
            Write-Host "Downloading $mesaUrl ..."
            Invoke-WebRequest -Uri $mesaUrl -OutFile $mesaArchivePath
        }

        $mesaDigest = (Get-FileHash $mesaArchivePath -Algorithm SHA256).Hash.ToLower()
        if ($mesaDigest -ne $mesaDigests[$mesaArchive]) {
            Remove-Item $mesaArchivePath
            throw "SHA-256 mismatch for ${mesaArchive}: expected $($mesaDigests[$mesaArchive]), got $mesaDigest"
        }

        Write-Host "Extracting $mesaArchive to $mesaDir ..."
        Exec { 7z x -y "-o$mesaDir" $mesaArchivePath $mesaMember | Out-Null }
    }

    $traceLibGl = (Resolve-Path "$mesaDir\opengl32.dll").ProviderPath
}
$extraCmakeArgs = @()
if ($traceLibGl) {
    # Passed to CMake, which propagates it to the tests' environment, so that
    # ctest can also be run directly.
    Write-Host "Using TRACE_LIBGL=$traceLibGl."
    $extraCmakeArgs += "-DTRACE_LIBGL=$traceLibGl"
}

# The tests need PIL (a.k.a. pillow) to compare snapshots against reference
# images.  Make sure CMake uses the very same interpreter we install it into, as
# there can be several Pythons around (e.g., on GitHub runners).
$python = (Get-Command python).Source
& $python -c "import PIL" 2>$null
if ($LASTEXITCODE -ne 0) {
    Write-Host "Installing pillow into $python ..."
    Exec { & $python -m pip install --disable-pip-version-check pillow }
}
$extraCmakeArgs += "-DPython3_EXECUTABLE=$python"

# https://github.com/microsoft/vswhere/wiki/Find-VC#powershell
$product = & "${Env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json | Select-Object -First 1
$productVersion = [System.Version]$product.installationVersion
if ($product.DisplayName -notmatch '^.* (?<year>\d\d\d\d)$') {
	throw
}
$generator = "Visual Studio $($productVersion.Major) $($Matches.year)"

if (!$config) {
    if ($arch -eq 'arm') {
        # Avoid fatal error LNK1322: cannot avoid potential ARM hazard (Cortex-A53 MPCore processor bug 843419)
        $config = 'RelWithDebInfo'
    } else {
        $config = 'Debug'
    }
    # Default to release on main and tags for GitHub builds
    if ($Env:GITHUB_EVENT_NAME -eq "push" -And ($Env:GITHUB_REF -eq 'refs/heads/main' -Or $Env:GITHUB_REF.StartsWith('refs/tags/'))) {
        $config = 'RelWithDebInfo'
    }
}

if (!$buildRoot) {
    if ($arch -eq 'x86') {
	    $buildRoot = "build\$target"
    } else {
	    $buildRoot = "build\$target-$arch"
    }
}
Write-Host "Configuring onto $buildRoot ..."
Exec { cmake "-S." "-B$buildRoot" -G $generator -A $toolset "-DCMAKE_PREFIX_PATH=$qtToolchainPath" "-DENABLE_GUI=$gui" -DENABLE_QT6=1  -DENABLE_TESTS=1 @extraCmakeArgs}

if (!$Env:CTEST_PARALLEL_LEVEL) {
    $Env:CTEST_PARALLEL_LEVEL = [Environment]::ProcessorCount
}

$targets = @('--target', 'ALL_BUILD')
if ($arch -eq 'x86') {
    $targets += @('--target', 'check')
}
if ($Env:PACKAGE -eq 'true' -Or $Env:GITHUB_ACTIONS -eq 'true') {
    $targets += @('--target', 'package')
}

Write-Host "Building ..."
Exec { cmake --build $buildRoot --config $config @targets "--" /verbosity:minimal /maxcpucount }

# Arm binaries can only be tested natively, on arm64 hosts (e.g., GitHub's
# windows-11-arm runners), and only arm64 ones, as Windows 11 no longer runs
# 32-bit Arm code.  ctest is run directly, rather than through the check target,
# so that tests can be excluded.
if ($arch -eq 'arm' -and $target -eq 'win64' -and [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture -eq 'Arm64') {
    $ctestArgs = @()
    if (!$traceLibGl) {
        # Without Mesa's llvmpipe (no download for the target), OpenGL goes
        # through Windows' own opengl32.dll, i.e. GDI's OpenGL 1.1, which the
        # OpenGL tests can't run with.
        $ctestArgs += @('--exclude-regex', '^(app_(gl|gles1|egl)_.*|replay_crash)$')
    }
    Write-Host "Testing ..."
    # Time out tests after 5 minutes, so that a hung one fails, instead of
    # stalling the whole build.  Tests take a few seconds at most.
    Exec { ctest --test-dir $buildRoot -C $config --output-on-failure --timeout 300 @ctestArgs }
}
