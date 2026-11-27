param(
    [Parameter(Mandatory = $true)][string]$IntermediateDirectory,
    [string]$OutputArchive
)

$ErrorActionPreference = 'Stop'
$msvc = '14.29.30133'
$sdk = '10.0.19041.0'
$compiler = (Get-Command cl.exe -ErrorAction Stop).Source
$librarian = (Get-Command lib.exe -ErrorAction Stop).Source
$tools = Join-Path ([string]$env:VCToolsInstallDir) 'bin/Hostx64/x64'
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or $env:VCToolsVersion.TrimEnd('\') -ne $msvc -or
    $env:WindowsSDKVersion.TrimEnd('\') -ne $sdk -or
    $compiler -ne [IO.Path]::GetFullPath((Join-Path $tools 'cl.exe')) -or
    $librarian -ne [IO.Path]::GetFullPath((Join-Path $tools 'lib.exe'))) {
    throw "Run from a pinned x64 Developer Command Prompt: vcvarsall.bat x64 $sdk -vcvars_ver=$msvc"
}

$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../Source/ThirdParty/quickjs-ng')).Path
$intermediate = (New-Item -ItemType Directory -Path $IntermediateDirectory -Force).FullName
if (!$OutputArchive) {
    $OutputArchive = Join-Path $source 'lib/Win64/UE427/quickjs.lib'
}
$archive = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputArchive)
New-Item -ItemType Directory -Path (Split-Path -Parent $archive) -Force | Out-Null
$objects = @()

Push-Location -LiteralPath $intermediate
try {
    foreach ($unit in 'quickjs', 'libregexp', 'libunicode', 'dtoa') {
        $object = "$unit.obj"
        # Use UE's default dynamic release CRT. /Zl suppresses default-library link directives.
        # Normalize the COFF paths, and give LIB relative object names for its archive directory.
        & $compiler /nologo /c /TC /std:c11 /O2 /MD /Zl /Brepro /experimental:deterministic /D_GNU_SOURCE /DNDEBUG /DWIN32_LEAN_AND_MEAN /wd4702 /wd5105 "/pathmap:$intermediate=." "/pathmap:$source=quickjs-ng" "/Fo$object" (Join-Path $source "$unit.c")
        if ($LASTEXITCODE -ne 0) { throw "QuickJS compilation failed for $unit.c ($LASTEXITCODE)." }
        $objects += $object
    }
    & $librarian /nologo /machine:x64 /Brepro "/out:$archive" @objects
    if ($LASTEXITCODE -ne 0) { throw "QuickJS archive creation failed ($LASTEXITCODE)." }
    Get-FileHash -LiteralPath $archive -Algorithm SHA256
}
finally {
    Pop-Location
}
