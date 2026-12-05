# Windows x64 portable ZIP

The **Windows x64 portable** workflow in GitHub Actions builds the port with Visual Studio 2022,
clang-cl, CMake and Ninja on the GitHub runner.

## Build on GitHub

The runner downloads the single `.z64` asset from release `rom-v1` in the private ROM
repository and checks its SHA-1 against the value in the [README](../README.md). It then builds
the game and checks the extracted ZIP for x64 binaries, runtime DLLs, and sampled ROM bytes.
Download **Ultimate-VPW-Deluxe-Windows-x64.zip** from the run's **Artifacts** section.
The workflow also tests the native file chooser with a ROM path containing spaces and non-ASCII
characters. It captures the Windows Vulkan session in **Windows-x64-launch-evidence**.

The expanded roster preview is built from `codex/full-roster-integration` by the private ROM
repository's `codex/full-roster-integration-build` caller. The `codex/full-roster-artifact-check`
workflow downloads the resulting ZIP and runs additional match selectors against the same
executable. Per-mode screenshots and logs are available as **Windows-roster-evidence-*** artifacts.
The runner uses a software Vulkan driver for these gameplay tests. The ZIP is intended to be
extracted and run through `VPW64Deluxe.exe` with a local Deluxe ROM.

- The caller workflow in the private ROM repository runs on `codex/windows-x64-build`. It uses the
  private repository's GitHub Actions token with `permissions: contents: read` and calls
  this workflow at a pinned source commit.
- To start a build directly from **Ultimate-VPW-Deluxe**, open **Settings → Secrets and variables
  → Actions** in the project repository. Set the `VPW64DELUXE_ROM_REPOSITORY` variable to the
  private repository's `OWNER/REPO`. Create a fine-grained personal access token under GitHub
  **Settings → Developer settings → Personal access tokens**, select the ROM repository's owner,
  choose **Only select repositories** and select the ROM repository, then grant **Contents →
  Read-only**. Store it as the `VPW64DELUXE_ROM_TOKEN` Actions secret in the project repository.
  Select **Run workflow** under **Actions → Windows x64 portable** on the workflow's branch.

A push that changes the Windows build setup runs the recompiler toolchain check.

## Play on Windows

Extract the ZIP on a Windows 10 or 11 x64 PC with a Direct3D 12-capable graphics card. Open the
extracted folder and double-click **VPW64Deluxe.exe**. Choose **LOAD ROM** and select your local
Deluxe `.z64` file. The game starts as soon as verification and copying finish. Use **PLAY** on
later launches. The ZIP carries the runtime DLLs and `portable.txt`, which keeps the verified ROM,
settings and saves in the extracted folder. `debug.log` beside the EXE records ROM and graphics
startup details for each launch.

## Build from the local kit

Why you: the Windows version needs Microsoft's own compiler and DirectX tools, and those only run on
Windows. Everything is prepared on the Mac; the PC just compiles. Nothing from the ROM is in the kit.

You need: the file **VPW64DeluxeBuildKit.zip** from the Mac's Downloads folder (made by
`tools/make_windows_kit.sh`), a PC on Windows 10 or 11 with about 10 GB free, and an internet connection
for the first step.

### 1. Install Microsoft's build tools (once per PC, about 15 minutes)

1. Press the **Windows key**, type `powershell`, right-click **Windows PowerShell** and choose
   **Run as administrator**. Click **Yes** on the blue question box.
2. Copy this whole line, paste it into the blue window (right-click pastes) and press **Enter**:

   ```
   winget install --id Microsoft.VisualStudio.2022.BuildTools --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.VC.Llvm.Clang --add Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset --add Microsoft.VisualStudio.Component.VC.CMake.Project --includeRecommended"
   ```

3. A Visual Studio Installer window opens and fills a progress bar. When it closes and the blue window
   shows a new prompt line, it is done. If it asks you to agree to terms, click **Agree**.

   If it says `winget` is not recognized: open the Microsoft Store, search **App Installer**, install or
   update it, then try step 2 again.

### 2. Put the kit on the PC

1. Copy **VPW64DeluxeBuildKit.zip** to the PC (a USB stick, or share it from the Mac).
2. Make a folder **C:\vpw** (open **This PC**, double-click the **C:** drive, right-click an empty spot,
   **New → Folder**, name it `vpw`). A short path matters: long paths break the build.
3. Move the zip into **C:\vpw**, right-click it, **Extract All...**, and in the box change the location to
   `C:\vpw` and click **Extract**. You end up with **C:\vpw\VPW64DeluxeBuildKit**.

### 3. Build it (one double-click, 10 to 25 minutes)

1. Open **C:\vpw\VPW64DeluxeBuildKit** and double-click **build.bat**.
   If Windows shows "Windows protected your PC", click **More info**, then **Run anyway** (it is our
   own script; Windows says this for anything not from the Store).
2. A black window appears and says *Step 1 of 3*, then *Step 2 of 3* (the long one; the window looks
   frozen, that is normal), then *Step 3 of 3*.
3. When it ends with **DONE**, the finished **VPW64Deluxe-Windows.zip** is on your Desktop.
   If it ends with **PROBLEM** instead, read the line: it names a `.log` file in the same folder. Send
   that file back to the Mac and I'll fix it.

### 4. Try it on the PC (optional, two minutes)

Open **C:\vpw\VPW64DeluxeBuildKit\dist\VPW64Deluxe-Windows** and double-click **VPW64Deluxe.exe**.
The launcher opens. Click **Browse for ROM**, pick your VPW64 Deluxe `.z64` file, then **PLAY**. You should
reach the title screen within about 30 seconds. Press **Esc** for this port's menu, close it from there.

### 5. Send the zip to the Mac

Copy **VPW64Deluxe-Windows.zip** from the PC's Desktop into the Mac's **Downloads** folder (USB stick or
share). Tell me when it is there; I scan it for game bytes and attach it to the release with the Mac and
Linux builds.
