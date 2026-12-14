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
if ($arch -eq 'x86' -and !$traceLibGl) {
    $mesaRelease = '26.3.1'
    $mesaArch = if ($target -eq 'win64') { 'x64' } else { 'x86' }
    # A directory of its own, so archives of other origins with the same names
    # (e.g. formerly from mmozeiko/build-mesa) aren't picked up.
    $mesaDownloadsDir = "downloads\apitrace-build-mesa-$mesaRelease"
    $mesaDir = "$mesaDownloadsDir\$mesaArch"
    # The PDB (about 10 MB) is needed not only for local debugging, but also for
    # symbolized backtraces of crashes in the tests (on x86, without it the
    # stack walk can't even get through Mesa's frames), as replay_crash checks.
    $mesaFiles = @(
        ,@("mesa-llvmpipe-$mesaArch-$mesaRelease.7z", 'opengl32.dll')
        ,@("mesa-llvmpipe-$mesaArch-$mesaRelease-pdb.7z", 'opengl32.pdb')
    )
    $mesaDigests = @{
        "mesa-llvmpipe-x64-$mesaRelease.7z" = '78747cf3e4f364c8087150d88f1785f514f4168239c4c1a813dc227eb9860e50'
        "mesa-llvmpipe-x64-$mesaRelease-pdb.7z" = '9dd771d5aaee96823be955035cd16ebd7d8ba4cf05a586b9186ae7f7400daf4d'
        "mesa-llvmpipe-x86-$mesaRelease.7z" = 'c8eee81dc02b2b5480db123b278936362348e2da24c567aca8fe8d05ad5cc607'
        "mesa-llvmpipe-x86-$mesaRelease-pdb.7z" = '0aed832fcff4370b1ff33909ec909f9b7d156a8b0f39c69ae519ec062280c7b1'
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
        # Without Mesa's llvmpipe (none is built for arm64 yet), OpenGL goes
        # through Windows' own opengl32.dll, i.e. GDI's OpenGL 1.1, which the
        # OpenGL tests can't run with.
        $ctestArgs += @('--exclude-regex', '^(app_(gl|gles1|egl)_.*|replay_crash)$')
    }
    Write-Host "Testing ..."
    # Time out tests after 5 minutes, so that a hung one fails, instead of
    # stalling the whole build.  Tests take a few seconds at most.
    Exec { ctest --test-dir $buildRoot -C $config --output-on-failure --timeout 300 @ctestArgs }
}
