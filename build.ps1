[CmdletBinding()]
param(
    [string]$OutputDir,
    [ValidateRange(1,64)][int]$Jobs = 4
)

$ErrorActionPreference = 'Stop'
if (-not $OutputDir) { $OutputDir = Join-Path $PSScriptRoot 'dist' }
$dest = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)
# Keep MinGW paths relative and ASCII even in a Unicode checkout. PowerShell
# handles the final destination, which may be on another volume.
$work = 'build'
Push-Location -LiteralPath $PSScriptRoot
try {
    foreach ($tool in 'g++','windres','mingw32-make') {
        Get-Command $tool -CommandType Application -ErrorAction Stop | Out-Null
    }
    if ((& g++ -dumpmachine) -notmatch '^x86_64-w64-mingw32') {
        throw 'Use the x64 MinGW-w64 toolchain with C++20 support.'
    }
    New-Item -Path $work -ItemType Directory -Force | Out-Null
    $rules = @'
.DELETE_ON_ERROR:
CXXFLAGS := -std=c++20 -Os -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNDEBUG \
            -ffunction-sections -fdata-sections -finput-charset=UTF-8 -fexec-charset=UTF-8 -Wno-narrowing
LDFLAGS := -static -s -municode -mwindows -Wl,--gc-sections
LIBS := -ld2d1 -ldwrite -ldwmapi -luxtheme -lcomctl32 -lcomdlg32 -lsetupapi -ladvapi32 -lshcore -lgdi32 -lole32 -luuid -lshell32
SOURCES := $(sort $(wildcard *.cpp))
OBJECTS := $(patsubst %.cpp,$(OBJ)/%.o,$(SOURCES))
RES := $(OBJ)/portscope.res.o

$(OBJ)/PortScope.exe: $(OBJECTS) $(RES)
	g++ $(LDFLAGS) -o $@ $^ $(LIBS)

$(OBJ)/%.o: %.cpp build.ps1
	g++ $(CXXFLAGS) -MMD -MP -c $< -o $@

$(RES): portscope.rc portscope.manifest app.ico vendor/lucide-LICENSE.txt vendor/json-LICENSE.txt build.ps1
	windres --codepage=65001 -i $< -O coff -o $@

-include $(OBJECTS:.o=.d)
'@
    $rules | & mingw32-make -rR -j $Jobs -f - "OBJ=$work"
    if ($LASTEXITCODE -ne 0) { throw "Native build failed (exit $LASTEXITCODE)." }
    New-Item -Path $dest -ItemType Directory -Force | Out-Null
    $exe = Join-Path $dest 'PortScope.exe'
    Copy-Item -LiteralPath "$work/PortScope.exe" -Destination $exe -Force
    Get-Item -LiteralPath $exe | Select-Object FullName,Length
}
finally {
    Pop-Location
}
