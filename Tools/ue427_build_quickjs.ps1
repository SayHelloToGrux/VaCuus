param([Parameter(Mandatory = $true)][string]$IntermediateDirectory)

$ErrorActionPreference = 'Stop'
$compiler = (Get-Command cl.exe -ErrorAction Stop).Source
$librarian = (Get-Command lib.exe -ErrorAction Stop).Source
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
    throw 'Run from a VS 2022 x64 Developer PowerShell so cl.exe and lib.exe target x64.'
}

$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../Source/ThirdParty/quickjs-ng')).Path
$intermediate = (New-Item -ItemType Directory -Path $IntermediateDirectory -Force).FullName
$archiveDirectory = (New-Item -ItemType Directory -Path (Join-Path $source 'lib/Win64/UE427') -Force).FullName
$archive = Join-Path $archiveDirectory 'quickjs.lib'
$objects = @()

Push-Location -LiteralPath $source
try {
    foreach ($unit in 'quickjs', 'libregexp', 'libunicode', 'dtoa') {
        $object = Join-Path $intermediate "$unit.obj"
        # Use UE's default dynamic release CRT. /Zl suppresses default-library link directives.
        # MSVC C11 without experimental atomics matches the UE5 Win64 configuration.
        & $compiler /nologo /c /TC /std:c11 /O2 /MD /Zl /Brepro /D_GNU_SOURCE /DNDEBUG /DWIN32_LEAN_AND_MEAN /wd4702 "/Fo$object" "$unit.c"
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
