# Fetches the build tools of the GitHub Actions build (.github/workflows/windows.yml), each checked by its SHA-256:
#   llvm-mingw 20261006 (clang, lld, the MinGW-w64 runtime; ucrt, x86_64), CMake 4.4.4, Ninja 1.13.2, the SDL 3.4.18
#   development package for MinGW, and the LunarG Vulkan SDK 1.4.363.0 (installed without questions, copy only; its
#   licence is accepted for that machine), of which only what the build needs is kept: the Vulkan headers, vulkan-1.lib,
#   glslc and glslangValidator, and the SDK's licence and readme.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/ci/fetch_tools.ps1 -Cache <folder> -Tools <folder>
#       [-Offline] [-VulkanSdkInstalled <folder>]
#
# -Cache   the downloads (kept between runs by actions/cache): a file already there is only checked against its SHA-256,
#          never downloaded again; a file whose SHA-256 differs stops the script. The trimmed Vulkan SDK is kept there
#          too (vulkan-sdk-1.4.363.0); its installer is not (it goes to -Tools: only needed while the cache has no
#          trimmed copy).
# -Tools   where the archives are unpacked (a folder per archive; an archive already unpacked from the same file is not
#          unpacked again).
# -Offline nothing is downloaded: a file missing from the cache is reported and left out (to check the script and the
#          files of a computer that has some of them, without downloading anything).
# -VulkanSdkInstalled  an installed Vulkan SDK 1.4.363.0 to take the trimmed copy from, instead of the installer.
#
# Writes <Tools>/tools_env.txt (NAME=value lines, and PATH+=<folder> lines for the folders that go in front of PATH)
# and, on GitHub Actions, the same into GITHUB_ENV and GITHUB_PATH, so the next steps find the tools:
#   clang and the other compilers, cmake, ninja, SDL3_ROOT (find_package(SDL3)), VULKAN_SDK (find_package(Vulkan),
#   glslc, glslangValidator).
# The script removes nothing.
#
# Which hashes were checked where (K18 of the 1.0.0 plan: the SHA-256 values come from the projects' own release pages;
# "checked on the development PC" means the very same file was hashed there):
#   cmake, ninja, SDL3-devel: checked on the development PC.
#   llvm-mingw, the Vulkan SDK installer: not on the development PC (the files are not kept there); the first check is
#   the first run on GitHub.
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$Cache,
  [Parameter(Mandatory = $true)][string]$Tools,
  [switch]$Offline,
  [string]$VulkanSdkInstalled = ""
)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"  # (Windows PowerShell's progress bar makes downloads many times slower)

$downloads = @(
  @{ Name = "llvm-mingw"; File = "llvm-mingw-20261006-ucrt-x86_64.zip"; Size = 190836485
     Url = "https://github.com/mstorsjo/llvm-mingw/releases/download/20261006/llvm-mingw-20261006-ucrt-x86_64.zip"
     Sha256 = "317492c456aa27ee607a5919f1d2d38dcdc1112516a24d0bf4b00d078f52d17a"; Checked = "first run on GitHub" },
  @{ Name = "cmake"; File = "cmake-4.4.4-windows-x86_64.zip"; Size = 54400562
     Url = "https://github.com/Kitware/CMake/releases/download/v4.4.4/cmake-4.4.4-windows-x86_64.zip"
     Sha256 = "bace36e94b31c68ab6fa295f26dfa11219e0701cf7c94b0284a7d1cb13dac536"; Checked = "development PC" },
  @{ Name = "ninja"; File = "ninja-win.zip"; Size = 291570
     Url = "https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip"
     Sha256 = "07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65"; Checked = "development PC" },
  @{ Name = "sdl3"; File = "SDL3-devel-3.4.18-mingw.zip"; Size = 5472877
     Url = "https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-devel-3.4.18-mingw.zip"
     Sha256 = "cd98158c8d025a816f430a600b4e9526524e6219ee884ec72bd498b80fd3bf58"; Checked = "development PC" },
  @{ Name = "vulkan-sdk-installer"; File = "vulkansdk-windows-X64-1.4.363.0.exe"; Size = 303082720
     Url = "https://sdk.lunarg.com/sdk/download/1.4.363.0/windows/vulkansdk-windows-X64-1.4.363.0.exe"
     Sha256 = "94a82d378f7a5e3e54c9db7d2fb7016af136e14ac0a18dbf0f2f67a36352d141"; Checked = "first run on GitHub" }
)
$vulkanVersion = "1.4.363.0"

function Say([string]$text) { Write-Host "fetch_tools: $text" }
function Stop-Script([string]$text) { Write-Host "fetch_tools: FAILED: $text"; exit 1 }
function Get-Sha256([string]$path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant() }

New-Item -ItemType Directory -Force -Path $Cache | Out-Null
New-Item -ItemType Directory -Force -Path $Tools | Out-Null
$Cache = (Resolve-Path -LiteralPath $Cache).Path
$Tools = (Resolve-Path -LiteralPath $Tools).Path
$tar = Join-Path $env:SystemRoot "System32\tar.exe"  # (bsdtar: unpacks zip files much faster than Expand-Archive)

# 1. the files: in the cache and checked, or downloaded into the cache and checked
$have = @{}
foreach ($d in $downloads) {
  $folder = $Cache
  if ($d.Name -eq "vulkan-sdk-installer") { $folder = $Tools }
  $path = Join-Path $folder $d.File
  if (-not (Test-Path -LiteralPath $path)) {
    if ($Offline) {
      Say "$($d.File): not in the cache, left out (-Offline)"
      continue
    }
    $trimmed = Join-Path $Cache "vulkan-sdk-$vulkanVersion\pz-trimmed.txt"
    if ($d.Name -eq "vulkan-sdk-installer" -and (Test-Path -LiteralPath $trimmed)) {
      Say "$($d.File): not needed (the trimmed Vulkan SDK is in the cache)"
      continue
    }
    $part = "$path.download"
    Say "downloading $($d.Url)"
    Invoke-WebRequest -UseBasicParsing -Uri $d.Url -OutFile $part
    Move-Item -LiteralPath $part -Destination $path
  }
  $size = (Get-Item -LiteralPath $path).Length
  $sha = Get-Sha256 $path
  if ($sha -ne $d.Sha256 -or $size -ne $d.Size) {
    Stop-Script "$path is not the expected file: SHA-256 $sha, $size bytes (expected $($d.Sha256), $($d.Size) bytes)"
  }
  Say "$($d.File): SHA-256 ok ($size bytes; this hash was first checked on the $($d.Checked))"
  $have[$d.Name] = $path
}

# 2. the archives, unpacked into a folder each (again only when the archive is another file)
$unpacked = @{}
foreach ($name in @("llvm-mingw", "cmake", "ninja", "sdl3")) {
  if (-not $have.ContainsKey($name)) { continue }
  $zip = $have[$name]
  $dest = Join-Path $Tools $name
  $marker = Join-Path $dest "pz-unpacked.txt"
  $sha = ($downloads | Where-Object { $_.Name -eq $name }).Sha256
  if ((Test-Path -LiteralPath $marker) -and ((Get-Content -LiteralPath $marker -Raw).Trim() -eq $sha)) {
    Say "${name}: unpacked already ($dest)"
  } else {
    if ((Test-Path -LiteralPath $dest) -and (Get-ChildItem -LiteralPath $dest -Force | Select-Object -First 1)) {
      Stop-Script "$dest is not empty and holds no unpacked copy of this file (unpack into another -Tools folder)"
    }
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    Say "${name}: unpacking $zip"
    & $tar -xf $zip -C $dest
    if ($LASTEXITCODE -ne 0) { Stop-Script "tar could not unpack $zip ($LASTEXITCODE)" }
    Set-Content -LiteralPath $marker -Value $sha -Encoding ascii
  }
  $unpacked[$name] = $dest
}

# 3. the Vulkan SDK: installed (copy only) and trimmed to what the build needs, kept in the cache
$sdk = Join-Path $Cache "vulkan-sdk-$vulkanVersion"
$sdkMarker = Join-Path $sdk "pz-trimmed.txt"
if (Test-Path -LiteralPath $sdkMarker) {
  Say "Vulkan SDK: the trimmed copy is in the cache ($sdk)"
} else {
  $installed = $VulkanSdkInstalled
  if ($installed -eq "") {
    if (-not $have.ContainsKey("vulkan-sdk-installer")) {
      Say "Vulkan SDK: no installer and no installed SDK (-Offline): left out"
      $sdk = ""
    } else {
      $installed = Join-Path $Tools "vulkan-sdk-install"
      Say "Vulkan SDK: installing (copy only, licence accepted) into $installed"
      $p = Start-Process -FilePath $have["vulkan-sdk-installer"] -Wait -PassThru -NoNewWindow -ArgumentList @(
        "--root", $installed, "--accept-licenses", "--default-answer", "--confirm-command", "install", "copy_only=1")
      if ($p.ExitCode -ne 0) { Stop-Script "the Vulkan SDK installer ended with $($p.ExitCode)" }
    }
  }
  if ($sdk -ne "") {
    if ((Test-Path -LiteralPath $sdk) -and (Get-ChildItem -LiteralPath $sdk -Force | Select-Object -First 1)) {
      Stop-Script "$sdk is not empty and holds no trimmed copy (pz-trimmed.txt missing)"
    }
    $keep = @("Include\vulkan", "Include\vk_video", "Lib\vulkan-1.lib", "Bin\glslc.exe", "Bin\glslangValidator.exe",
              "Licenses", "README.txt")
    foreach ($rel in $keep) {
      $from = Join-Path $installed $rel
      if (-not (Test-Path -LiteralPath $from)) { Stop-Script "the Vulkan SDK in $installed has no $rel" }
      $to = Join-Path $sdk $rel
      New-Item -ItemType Directory -Force -Path (Split-Path -Parent $to) | Out-Null
      Copy-Item -LiteralPath $from -Destination $to -Recurse
    }
    $note = "Vulkan SDK $vulkanVersion, trimmed by tools/ci/fetch_tools.ps1 from $installed"
    Set-Content -LiteralPath $sdkMarker -Value $note -Encoding ascii
    Say "Vulkan SDK: trimmed copy made ($sdk)"
  }
}

# 4. where the tools are: tools_env.txt, and GITHUB_ENV / GITHUB_PATH on GitHub Actions
$paths = @()
$vars = [ordered]@{}
if ($unpacked.ContainsKey("llvm-mingw")) {
  $paths += (Join-Path $unpacked["llvm-mingw"] "llvm-mingw-20261006-ucrt-x86_64\bin")
}
if ($unpacked.ContainsKey("cmake")) { $paths += (Join-Path $unpacked["cmake"] "cmake-4.4.4-windows-x86_64\bin") }
if ($unpacked.ContainsKey("ninja")) { $paths += $unpacked["ninja"] }
if ($unpacked.ContainsKey("sdl3")) {
  $vars["SDL3_ROOT"] = (Join-Path $unpacked["sdl3"] "SDL3-3.4.18\x86_64-w64-mingw32")
}
if ($sdk -ne "") { $vars["VULKAN_SDK"] = $sdk }
foreach ($p in $paths) {
  if (-not (Test-Path -LiteralPath $p)) { Stop-Script "the unpacked tools have no folder $p" }
}
foreach ($k in $vars.Keys) {
  if (-not (Test-Path -LiteralPath $vars[$k])) { Stop-Script "the unpacked tools have no folder $($vars[$k]) ($k)" }
}
$lines = @()
foreach ($k in $vars.Keys) { $lines += "$k=$($vars[$k])" }
foreach ($p in $paths) { $lines += "PATH+=$p" }
Set-Content -LiteralPath (Join-Path $Tools "tools_env.txt") -Value $lines -Encoding ascii
if ($env:GITHUB_ENV) {
  foreach ($k in $vars.Keys) { Add-Content -LiteralPath $env:GITHUB_ENV -Value "$k=$($vars[$k])" -Encoding utf8 }
}
# (GITHUB_PATH puts the folders in front of the machine's PATH, so they come before the runner's own clang, cmake and
# ninja; tools/ci/build_and_test.sh checks which clang it gets)
if ($env:GITHUB_PATH) { foreach ($p in $paths) { Add-Content -LiteralPath $env:GITHUB_PATH -Value $p -Encoding utf8 } }
foreach ($l in $lines) { Say $l }
Say "done"
