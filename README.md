[日本語 (Japanese)](README.ja.md)

# TextureChannelPacker

[![Available on Fab](https://img.shields.io/badge/Fab-Available-0096FF?style=flat&logo=epicgames&logoColor=white)](https://www.fab.com/listings/7b231ecc-079f-45dc-9b8e-45dacc6b0771)
[![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-5.5%20--%205.8-black?style=flat&logo=unrealengine&logoColor=white)](https://www.unrealengine.com/)
[![Version](https://img.shields.io/badge/Version-1.10.0-brightgreen?style=flat)](CHANGELOG.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow?style=flat)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Win64%20%7C%20Mac%20%7C%20Linux-blue?style=flat)](RGBPackingTool/Plugins/TextureChannelPacker/TextureChannelPacker.uplugin)
[![Sponsor](https://img.shields.io/badge/Sponsor-EmbarrassingMoment-ff69b4?style=flat&logo=github-sponsors&logoColor=white)](https://github.com/sponsors/EmbarrassingMoment)

**TextureChannelPacker** is an Unreal Engine 5.8 plugin designed to efficiently pack separate grayscale textures into the Red, Green, Blue, and Alpha channels of a single output texture. This is commonly used for creating ORM (Occlusion, Roughness, Metallic) maps or other channel-packed textures. It can also do the reverse: the **Unpack** mode splits a packed texture back into separate per-channel grayscale textures.

>  **First time? Check out the [Quick Start Guide](QUICK_START.md) to get started in seconds!**

![Tool Overview](Docs/Images/ui_overview.webp)

## Features

- **4-Channel Packing (RGBA)**: Takes up to four input textures and packs the selected channel of each (Red by default) into the output's Red, Green, Blue, and Alpha channels respectively.
- **Auto-Resizing**: Automatically resizes input textures to match the specified target resolution. Only the selected channel is resized, using a multi-threaded box filter (`FImageCore::ResizeImage`).
- **Input Handling**:
  - Reads the selected channel from each source texture (defaults to **Red**).
  - **Source Channel Selector**: A per-slot dropdown lets you pick R/G/B/A from the input texture, so you can source data from a color or already-packed texture without first splitting it. Ignored for single-channel grayscale formats.
  - If an input texture is missing, the corresponding channel is filled with Black (0).
  - **Optional Alpha Channel**: If an Alpha texture is assigned, the selected channel of that texture is used. If left empty, the Alpha channel defaults to White (255) for full opacity.
- **Invert Toggle**: Each channel slot includes an Invert checkbox. When enabled, the channel values are flipped (`255 - Value`), useful for conversions like Roughness to Smoothness without a separate texture.
- **Preset Management**: Save, load, and share channel packing configurations via a preset dropdown. Built-in presets include ORM and MRA. Custom presets are persisted as JSON files in `Saved/TextureChannelPacker/Presets/`, making it easy to share configurations across a team.
- **Extended Format Support**:
  - Supports **16-bit** (grayscale and color) and **floating-point** (half and 32-bit, e.g. EXR and SDF) source formats, ensuring high-precision data is processed correctly without "black texture" issues.
- **Output Configuration**:
  - **Non-Square Output**: Width and Height can be specified independently (up to 16384), enabling non-square packed textures for UI atlases and other use cases.
  - **Compression Settings**: Select from `Masks (Recommended)`, `Grayscale`, or `Default` via a dropdown menu.
  - Customizes Output Path, File Name, and Resolution.
  - Generates `UTexture2D` assets with `sRGB = false` (linear color).
- **High Performance**:
  - Utilizes **Parallel Processing** (multi-threading) to significantly speed up texture resizing and conversion.
- **Live Preview**: A Preview panel shows a low-resolution composite of the packed result before you generate an asset. Click **Update Preview** to reflect the current inputs, invert flags, and source-channel selections. A **View** dropdown switches between the RGB composite and any single channel (R/G/B/A) shown as grayscale, so data packed into Green/Blue/Alpha can be inspected individually (switching is instant and does not re-read the textures). The preview is capped to a small resolution (so it stays fast even for 16K targets) and renders linear (sRGB off) to match the generated asset.
- **Unpack Mode (Reverse Packing)**: A **Pack / Unpack** switcher at the top of the tool window toggles between the two workflows. The Unpack tab splits a packed RGBA texture into separate grayscale assets:
  - **Instant Channel Preview**: Selecting a source texture immediately shows its R/G/B/A contents as a 2×2 grid of grayscale previews.
  - **Per-Channel Export Toggles**: Choose which channels are exported as assets.
  - **Unused Channel Detection**: Channels whose pixels all share one value (e.g. an alpha that is uniformly 255) are flagged with a "Uniform" badge and excluded from export automatically (re-check the box to export them anyway).
  - **Smart Naming**: The base name is derived from the source name with known packed suffixes stripped (`T_Rock_ORM` → `T_Rock`), and each channel appends a preset-driven suffix (with ORM: `_AO`, `_Roughness`, `_Metallic`).
  - **Preset-Driven Suffixes**: Presets carry per-channel unpack suffixes; older preset files load with `_R`/`_G`/`_B`/`_A` defaults.
  - **Memory-Efficient**: The preview and the extraction read straight from the source without full-resolution intermediate buffers, so previewing a 16K texture costs a few hundred KB rather than gigabytes.
  - Extracted assets are single-channel (G8) textures with `Grayscale` compression and `sRGB = false`, created at the source resolution.
- **Headless Execution**: Pack and Unpack can run without the tool window — from a commandlet (JSON job file in, JSON result out), Editor Python, Editor Utility Blueprints, or Remote Control — so they fit into scripts, CI, and AI-agent workflows. No dialogs are shown; results carry stable error codes. See [Headless Usage](RGBPackingTool/Plugins/TextureChannelPacker/Docs/Headless.md).
- **User Interface**:
  - **UI Localization**: The interface automatically switches between English and Japanese based on the Editor's language preference.
  - **Cancellable Progress**: A progress dialog with a cancel button appears during generation, allowing you to abort long operations.
  - **Overwrite Confirmation**: A confirmation dialog appears when the output asset already exists, preventing accidental data loss.
  - **Path Picker**: Easily select the output directory from the Content Browser using the folder icon button.
  - **Toast Notifications**: Provides clear feedback (Success/Error) via non-intrusive notifications instead of just log messages.
  - **Easy to Open**: Available from the **Tools** menu of the level editor and of asset editor windows, with a keyboard shortcut (`Ctrl+Alt+R` by default, rebindable), and from the right-click menu of texture assets in the Content Browser.

## Requirements

- **Unreal Engine 5.5+** (Developed and tested on 5.8)
- C++ Project (to compile the plugin)

## Why use this tool?

- **Texture Samplers Limit**: Materials have a limit on how many textures they can read simultaneously (usually 16). Packing 3 textures (AO, Roughness, Metallic) into 1 saves sampler slots, avoiding material errors.
- **Memory Efficiency**: Combining files reduces the memory overhead compared to loading multiple separate files.
- **File Management**: It keeps the Content Browser organized by reducing the file count.

## Supported Input Formats

The tool supports a variety of source texture formats, ensuring compatibility with different workflows:

- **8-bit**: `BGRA8`, `Gray8 (G8)` - Standard texture formats.
- **16-bit**: `Gray16 (G16)`, `RGBA16` - Useful for **Heightmaps** requiring higher precision. `RGBA16` is 16-bit color, e.g. a 16-bit PNG, TIFF, or PSD exported from a texturing tool.
- **Float**: `R16F`, `RGBA16F`, `R32F`, `RGBA32F` - Useful for **SDFs (Signed Distance Fields)** and **LUTs**. `RGBA16F` is half-float color, e.g. from an EXR file.

## Limitations

- **Floating Point Textures**: Floating point textures (e.g., SDF, Heightmaps) are **clamped** to the `0.0 - 1.0` range during packing. Values outside this range will be clipped.
- **8-bit Output**: Packed and unpacked textures hold 8 bits per channel, so 16-bit and floating point sources are reduced to 8 bits.

## Installation

### Option A: Install via Fab (Recommended)
The easiest way to install is via the Fab Store. This ensures you get the correct version for your engine.
[**Get it on Fab**](https://www.fab.com/listings/7b231ecc-079f-45dc-9b8e-45dacc6b0771)

### Option B: Manual Installation (GitHub)
If you want the latest development version or need to modify the source code:

1. **Clone or Download**:
   Download this repository and place the `TextureChannelPacker` folder into your project's `Plugins` directory.
   - If the `Plugins` folder does not exist, create it in your project's root directory (next to `.uproject`).

   Directory structure:
   ```
   MyProject/
   ├── MyProject.uproject
   ├── Plugins/
   │   └── TextureChannelPacker/
   │       ├── TextureChannelPacker.uplugin
   │       └── Source/
   └── Source/
   ```

2. **Generate Project Files**:
   Right-click on your `.uproject` file and select **Generate Visual Studio project files**.

3. **Build the Project**:
   Open the generated `.sln` file in your IDE (e.g., Visual Studio or Rider) and build your project. This will compile the plugin.

4. **Enable the Plugin**:
   Launch the Unreal Engine Editor. If the plugin is not enabled automatically, go to **Edit > Plugins**, search for **TextureChannelPacker**, and enable it. Restart the editor if prompted.

## Usage Guide

1. **Open the Tool**:
   Use any of the following. Each one opens the Texture Channel Packer tab, which you can dock anywhere in your editor layout.
   - **Menu**: Select **Tools > Texture Channel Packer** from the main menu bar. The entry is in the Tools menu of the level editor and of asset editor windows (Material Editor, Texture Editor, and so on).
   - **Keyboard shortcut**: Press `Ctrl+Alt+R` (`Cmd+Option+R` on Mac). To change it, open **Editor Preferences > Keyboard Shortcuts** and search for "Texture Channel Packer".
   - **Content Browser**: Right-click texture assets and choose one of:
     - **Pack with Texture Channel Packer** (1 to 4 textures selected): opens the Pack mode with the selection as the inputs, replacing the current inputs. A texture whose name ends with a channel suffix of the current preset (e.g. `_AO`, `_Roughness`, `_Metallic` for ORM) goes to that channel; the others fill the remaining channels in order.
     - **Unpack with Texture Channel Packer** (1 texture selected): opens the Unpack mode with that texture as the source.

2. **Select a Preset** (Optional):
   At the top of the tool, choose a preset from the **Preset** dropdown to quickly configure channel labels and settings for your workflow:
   - **ORM** (default): R=Ambient Occlusion, G=Roughness, B=Metallic — suffix `_ORM`
   - **MRA**: R=Metallic, G=Roughness, B=Ambient Occlusion — suffix `_MRA`
   - **Custom**: Appears automatically when you manually change settings away from a preset.

   You can also:
   - **Save As...**: Save the current configuration (channel labels, compression, invert flags, source-channel selections, filename suffix, and per-channel unpack suffixes) as a named preset.
   - **Delete**: Remove a user-created preset (built-in presets cannot be deleted).

   User presets are stored as JSON files in `<ProjectDir>/Saved/TextureChannelPacker/Presets/`. To share presets with your team, simply copy these files to other team members' projects.

3. **Assign Inputs**:
   - **Red Channel Input**: Select a texture for the Red channel (e.g., Ambient Occlusion).
   - **Green Channel Input**: Select a texture for the Green channel (e.g., Roughness).
   - **Blue Channel Input**: Select a texture for the Blue channel (e.g., Metallic).
   - **Alpha Channel Input** (Optional): Select a texture for the Alpha channel. If empty, it defaults to White (255).

   Each channel slot also has an **Invert** checkbox. Enable it to flip the channel values (`255 - Value`), which is useful for converting between Roughness and Smoothness without needing a separate texture.

   *Note: You can **Drag & Drop** textures directly from the Content Browser into the slots. You can also leave any input empty; R/G/B channels will be filled with black if missing.*

4. **Configure Output**:
   - **Resolution (Width × Height)**: Set the target width and height for the output texture independently (e.g., 2048 × 2048). Non-square resolutions are supported.
   - **Compression Settings**: Choose the compression type (default is `Masks`).
   - **Output Path**: Specify the game folder path. You can type it manually or click the **Folder Icon** to select a directory from the Content Browser.
   - **File Name**: Enter the desired name for the new texture asset.

5. **Generate**:
   Click the **Generate Texture** button.
   - The tool will process the textures and create a new asset in the Content Browser at the specified location.
   - A Toast Notification will confirm if the operation was successful.

## Unpacking a Packed Texture

The **Unpack** tab reverses the packing process: it extracts the R/G/B/A channels of a packed texture into separate grayscale assets.

1. **Switch to Unpack**:
   Click **Unpack** in the switcher at the top of the tool window.

2. **Select a Preset** (Optional):
   The preset determines the per-channel output suffixes (e.g., ORM: `_AO` / `_Roughness` / `_Metallic`). Presets are managed in the Pack tab; the Unpack tab's selection is independent.

3. **Select the Source Texture**:
   Pick the packed texture to split. Its four channels are previewed immediately as a 2×2 grayscale grid.
   - Channels detected as **Uniform** (every pixel has the same value, e.g. an unused alpha at 255) show a badge and are unchecked automatically.

4. **Choose Channels & Output**:
   - Use the checkbox on each channel cell to control which channels are exported.
   - The **Base File Name** is auto-generated from the source name with known packed suffixes stripped (`T_Rock_ORM` → `T_Rock`); each cell shows the final asset name (e.g., `T_Rock_AO`). You can edit the base name manually.
   - Set the **Output Path** by typing or via the folder icon.

5. **Unpack**:
   Click **Unpack Textures**. One grayscale (G8, `Grayscale` compression, `sRGB = false`) asset is created per selected channel at the source resolution. Existing assets are listed in a single overwrite-confirmation dialog before anything is written.

## Headless / Automation

Pack and Unpack can also run without the tool window, for scripts, CI, and AI agents. For example, a batch of jobs can be run from the command line:

```
UnrealEditor-Cmd.exe MyProject.uproject -run=TextureChannelPacker -Job=jobs.json -Result=result.json -unattended -nullrhi
```

The same operations are available to Editor Python (`unreal.TextureChannelPackerLibrary.pack_textures(...)`) and Editor Utility Blueprints. Headless runs never open dialogs: overwriting is controlled by an explicit policy (`fail` / `overwrite` / `skip`), outputs are saved to disk by default, and every result reports a status and a stable error code. See **[Headless Usage](RGBPackingTool/Plugins/TextureChannelPacker/Docs/Headless.md)** for the job file format, the Python API, and the error codes.

**AI coding agents**: the plugin folder ships an [`AGENTS.md`](RGBPackingTool/Plugins/TextureChannelPacker/AGENTS.md) (vendor-neutral, read by Codex, Cursor, GitHub Copilot, Gemini CLI, Jules, and others) and a `CLAUDE.md` that imports it for Claude Code. They tell an agent what the plugin does, to read `Docs/Headless.md` before writing a job file, and how to run and check a headless job. Agents only load these files on their own when they work inside the plugin folder, so point yours at them with one line in your project's own `AGENTS.md` / `CLAUDE.md`, for example `For Texture Channel Packer, read Plugins/TextureChannelPacker/AGENTS.md` (when installed from Fab the path is `<Engine>/Plugins/Marketplace/TextureChannelPacker/AGENTS.md`).

## Compression Settings Explained

| Setting | Best For | Description |
| :--- | :--- | :--- |
| **Masks (Recommended)** | **ORM Maps**, Packed Masks | Disables sRGB. Prevents color artifacts between channels. Best for standard PBR workflows. |
| **Grayscale** | **Height Maps**, Single Masks | Keeps values linear. Good for single-channel data. |
| **Default** | Color Textures | Standard compression. Usually for Albedo/Diffuse. Not recommended for channel packing. |

## FAQ

**Q: Can I use this plugin at runtime (in-game)?**
**A:** No, this is an **Editor-only** tool designed for asset creation during development. It does not run in packaged games.

**Q: Do input textures need to be the same resolution?**
**A:** No. The tool automatically resizes all inputs (e.g., mixing 1024p and 2048p sources) to match your specified target resolution using high-quality sampling.

**Q: What happens if I leave a slot empty?**
**A:**
* **Red, Green, Blue:** Filled with **Black (0)**.
* **Alpha:** Filled with **White (255 / Opaque)** by default, so you don't need to create a dummy white texture for opacity.

**Q: Why is 'sRGB' disabled on the output texture?**
**A:** Channel-packed textures (like ORM maps) contain data, not color, so they must be Linear (sRGB = false). This tool automatically applies the correct settings (Compression: Masks) for you.

**Q: Does it support high-resolution textures like 8K?**
**A:** Yes, it now supports up to 16K resolution. The processing pipeline uses memory-optimized techniques to safely handle large assets. However, a memory consumption warning dialog will be displayed for resolutions exceeding 8K.

**Q: What input formats are supported?**
**A:** It supports standard formats (PNG, TGA, JPEG, PSD) as well as **16-bit** (grayscale and color) and **floating-point** (half and 32-bit, e.g., EXR) formats, so Heightmaps, SDFs, and 16-bit exports from texturing tools can be used directly. See [Supported Input Formats](#supported-input-formats).

**Q: What does the Invert checkbox do?**
**A:** It flips the channel values (`255 - Value`). This is useful for converting between Roughness and Smoothness, or inverting any mask without needing to edit the source texture.

**Q: Can I create non-square textures?**
**A:** Yes. Since v1.3.0, Width and Height can be specified independently, allowing you to create textures like 2048×1024.

**Q: How do I share presets with my team?**
**A:** User-created presets are saved as individual JSON files in `<ProjectDir>/Saved/TextureChannelPacker/Presets/`. Copy these `.json` files to the same directory in other team members' projects. They will appear in the Preset dropdown the next time the editor is launched.

**Q: What settings are saved in a preset?**
**A:** A preset stores: channel label descriptions (in English and Japanese), the auto-filename suffix (e.g., `_ORM`), the default compression setting, default invert flags for each channel, default source-channel selections, and per-channel unpack suffixes (e.g., `_AO`). Input textures and output paths are **not** included in presets.

**Q: Can I split a packed texture back into individual textures?**
**A:** Yes. Switch to the **Unpack** tab, select the packed texture, and click **Unpack Textures**. Each selected channel is saved as a separate grayscale (G8) asset. Channels that appear unused (uniform value) are excluded automatically, and output names follow the preset's per-channel suffixes.

## License

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for details.
