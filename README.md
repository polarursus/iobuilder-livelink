## Supported Unreal Engine versions

One source tree builds for all supported engines. Verified builds:
**UE 5.5, 5.6, 5.7, 5.8**. UE 5.3 and 5.4 were supported earlier but were not re-tested after the 5.8 fix.

> UE 5.8 changed `FJsonObject` keys from `FString` to `UE::FSharedString`.
> The source iterates JSON fields with `auto` so it compiles on both the old
> and the new key type. Keep it that way when touching JSON parsing code.

## Installation

### Prerequisites
Before you start, ensure that you have Visual Studio installed with the C++
toolchain matching your Unreal Engine version.

- **Follow the Unreal Engine official documentation for the setup:**
  [Setting up Visual Studio for Unreal Engine](https://dev.epicgames.com/documentation/en-us/unreal-engine/setting-up-visual-studio-development-environment-for-cplusplus-projects-in-unreal-engine)

    > Note: You don't need to do the "Recommended Settings" part!

  - **Tip**: You can select your exact engine version on the documentation page (top left corner).

### Build the Plugin

1. Run `build.bat` (it launches `build.ps1`).
2. Pick an engine from the list of detected Unreal Engine installations
   (Epic Launcher installs and `UE_x.y` folders under the usual
   `Epic Games` roots).
3. The plugin is built with UAT and written to
   `%USERPROFILE%\Documents\IOBuilderLiveLink_Builds\IOBuilderLiveLink_v<version>_UE<engine>`,
   plus a zip of the same name. The NIC low-latency tools are bundled into
   the plugin's `Tools` folder.
4. Optionally answer `y` to install it as an engine plugin
   (`Engine\Plugins\Marketplace\IOBuilderLiveLink`). This needs administrator
   rights (UAC prompt). Close the Unreal Editor first, or use the retry
   prompt if the copy fails because files are locked.

> Note: keep the build output on a short path. Very long paths (over 260
> characters) make UBT fail with `OtherCompilationError`.

## Lens distortion (optional)

The `LiveLink Camera` node in IO Builder can additionally stream a calibrated
lens model (from the Lens Calibration node) alongside the camera tracking. It
is **optional** — graphs without a lens connected behave exactly as before and
older plugin builds simply ignore it.

When lens data is present the source publishes a second LiveLink subject named
`<Camera> Lens` using the **IOBuilder Lens** role (Brown-Conrady / "Spherical"
distortion: `K1,K2,K3,P1,P2`, principal point `Cx,Cy`, focal length, FOV,
focus, aperture, plus sensor/resolution when available).

To apply it in Unreal (UE 5.3+, requires the **Camera Calibration** and
**Live Link** engine plugins, which this plugin enables):

1. Add a `Cine Camera Actor` and a **Lens Component** to it; set the Lens
   Component's distortion model to **Spherical** (or assign a Lens File that
   uses it).
2. Add a **Live Link Component Controller**, set its subject to
   `<Camera> Lens`; it picks the **IOBuilder Lens Controller**, which streams
   the live distortion state into the Lens Component each frame.
3. Keep the existing **Camera** subject bound for transform/FOV/focus as
   before — the two subjects work together.
