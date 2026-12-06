[日本語 (Japanese)](API.ja.md)

# TextureChannelPacker API Documentation

This document provides technical details about the `TextureChannelPacker` module, intended for developers who wish to understand the internal architecture, extend functionality, or contribute to the project.

## Overview

The **TextureChannelPacker** is an Editor-only plugin module that provides a Slate-based UI tool for packing individual grayscale or color textures (Red, Green, Blue, Alpha) into a single RGBA texture asset. Since v1.8.0 it also provides the reverse operation: an **Unpack** tab that splits a packed texture into per-channel grayscale assets.

### Key Features
- **Editor Integration**: Integrated into the Level Editor "Tools" menu.
- **Thread Safety**: Uses explicit data extraction and reconstruction steps to safely handle `UTexture2D` resources on the Game Thread.
- **Parallel Processing**: Uses `ParallelFor` to process and resize texture channels concurrently.
- **Smart Naming**: Automatically generates output filenames based on input assets.
- **Pack / Unpack Modes**: A segmented control at the top of the dock tab switches between the two workflows (`SWidgetSwitcher`).

## Module Architecture

The module's primary class is `FTextureChannelPackerModule` (inherits `IModuleInterface`), which owns the dock tab and the Pack workflow. The Unpack workflow lives in a separate class, `FTextureChannelUnpacker`, instantiated by the module at startup. Processing code shared by both workflows sits in the `TextureChannelPackerUtils` namespace.

*   **Source Path**: `Plugins/TextureChannelPacker/Source/TextureChannelPacker/`
*   **Header**: `Public/TextureChannelPacker.h`
*   **Implementation**: `Private/TextureChannelPacker.cpp`
*   **Shared Utilities**: `Private/TextureChannelPackerShared.h` / `.cpp` (namespace `TextureChannelPackerUtils`)
*   **Unpack Tab**: `Private/TextureChannelUnpacker.h` / `.cpp` (class `FTextureChannelUnpacker`)
*   **Core Pipeline**: `Private/TextureChannelPackerCore.h` / `.cpp` (namespace `TextureChannelPackerCore`) — UI-independent Pack / Unpack, naming, compression options, and preset storage
*   **Request / Result Types**: `Public/TextureChannelPackerTypes.h` (reflected `USTRUCT`s / `UENUM`s)
*   **Function Library**: `Public/TextureChannelPackerLibrary.h` (class `UTextureChannelPackerLibrary`, for Blueprint / Python / Remote Control)
*   **Commandlet**: `Private/TextureChannelPackerCommandlet.h` / `.cpp` (class `UTextureChannelPackerCommandlet`, `-run=TextureChannelPacker`)

### Layers

```
 Slate UI (Pack / Unpack tabs)   UTextureChannelPackerLibrary   UTextureChannelPackerCommandlet
   dialogs, notifications          (Blueprint / Python /          (JSON jobs -> JSON result)
            \                         Remote Control)                     /
             \                              |                            /
              +------------ TextureChannelPackerCore::Pack / Unpack -----+
                                 (no dialogs; returns FChannelPackerResult)
                                             |
                                 TextureChannelPackerUtils (sampling, resize)
```

The UI keeps its confirmation dialogs and notifications, then calls the core with `OverwritePolicy = Overwrite` and `bSave = false` (the user saves the package), plus a cancellable progress dialog. Headless callers use the defaults (`Fail`, `bSave = true`, no dialog). See [Headless Usage](../RGBPackingTool/Plugins/TextureChannelPacker/Docs/Headless.md) for the caller-facing API.

### Public Interface

The public interface is minimal, as the module is primarily consumed via the Editor UI.

```cpp
class FTextureChannelPackerModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;
};
```

- `StartupModule`: Registers the "TextureChannelPacker" tab spawner and extends the "Tools" menu.
- `ShutdownModule`: Unregisters the tab spawner and cleans up menu extensions.

## Internal Implementation

### Core Class: `FTextureChannelPackerModule`

This class manages the UI state, holds references to input textures, and executes the packing logic.

#### Key Methods

*   **`OnSpawnPluginTab`**: Constructs the main Slate UI.
*   **`CreateChannelInputSlot`**: Helper method to create consistent UI widgets for each channel input (Label + Object Picker).
*   **`OnGenerateClicked`**: Validates user inputs (e.g., ensuring at least one texture is selected and resolution is valid) before triggering generation.
*   **`CreateTexture`**: Builds a `FChannelPackerPackRequest` from the UI state (`BuildPackRequest`), runs `TextureChannelPackerCore::Pack` with a cancellable progress dialog, and reports the result as notifications.
*   **`AutoGenerateFileName`**: heuristic logic to determine a suitable output filename based on the Longest Common Prefix of inputs.

### Unpack Class: `FTextureChannelUnpacker`

Owns all Unpack tab state and UI. Created in `StartupModule` and kept alive until `ShutdownModule`, so its widget lambdas can safely capture the raw `this` pointer (the same lifetime contract the module uses).

#### Key Methods

*   **`CreateContent`**: Builds the Unpack tab Slate UI (preset dropdown, source picker, 2×2 channel grid, output settings, Unpack button).
*   **`UpdatePreview`**: Locks Mip 0 and walks it exactly once, box-downsampling all four channels into the small preview buffers while detecting uniform channels in the same pass, then builds four grayscale preview textures. No full-resolution copy or `FColor` buffer is allocated (see *Memory Behavior* below).
*   **`OnExtractClicked`**: Validates inputs, confirms overwrites (single dialog listing all affected assets), then runs `TextureChannelPackerCore::Unpack`, which writes one `TSF_G8` texture asset per selected channel (`TC_Grayscale`, `SRGB = false`) at the source resolution.
*   **`AutoGenerateBaseName`**: Strips any known packed suffix (every preset's `FileNameSuffix`) from the source name and enforces the `T_` prefix. Per-channel output names are `<Base><UnpackSuffix>` using the selected preset's suffixes.

The Unpack tab shares the module-owned preset array (`FChannelPackerPreset` gained `UnpackSuffixR/G/B/A` fields; older JSON files load with `_R`/`_G`/`_B`/`_A` defaults). The module calls `OnPresetListChanged` after saving/deleting presets to keep the Unpack dropdown in sync.

### Data Structures

The pack path reads input pixels in place: nothing is copied at full resolution. Two helper structs defined in the `TextureChannelPackerUtils` namespace (`TextureChannelPackerShared.h`) carry data between the Game Thread and the worker threads:

#### `FLockedTextureSource`
A read-only view of an input texture's Mip 0. `Lock` (Game Thread) validates the dimensions/format and locks the mip with `LockMipReadOnly`; `Release` or destruction unlocks it. Workers read straight from `Data` in between, which the engine's texture threading rules allow for read access.
```cpp
struct FLockedTextureSource
{
    const uint8* Data;          // Locked Mip 0 bytes (valid until Release)
    int32 Width;                // Texture Width
    int32 Height;               // Texture Height
    ETextureSourceFormat Format;// e.g., TSF_BGRA8, TSF_G8
    FString TextureName;        // For logging/debugging
    bool bIsValid;              // True if the lock succeeded
    FText ErrorMessage;         // User-facing error message if locking failed
};
```
Read locks are recursive, so the same texture assigned to several slots can be locked several times. A read-only lock also avoids the payload re-hash and source-GUID regeneration that `UnlockMip` performs after a write lock, so packing no longer modifies its input assets.

#### `FTextureProcessResult`
Used to return processed single-channel data from worker threads to the Game Thread.
```cpp
struct FTextureProcessResult
{
    TArray<uint8> ProcessedData; // Always 8-bit single channel (0-255)
    FText ErrorMessage;          // Error message if failed
    bool bSuccess;               // Success flag
};
```

## Processing Flow

The texture generation pipeline (`TextureChannelPackerCore::Pack`, which `CreateTexture` and the headless entry points call) is designed to be responsive and thread-safe.

1.  **Locking (Game Thread)**
    -   `FLockedTextureSource::Lock` is called for each input (R, G, B, A).
    -   It validates the dimensions/format and locks the `Source` mipmap of the `UTexture2D` read-only. No pixel data is copied.

2.  **Processing (Parallel Threads)**
    -   `ParallelFor` is used to invoke `ProcessTextureSourceData` for all 4 channels concurrently.
    -   **Channel Extraction**: `ExtractChannelToG8` reads the selected channel straight out of the locked mip through `VisitChannelSampler` (one task per row, plain inner loop), producing a one-byte-per-pixel buffer. Supports `TSF_BGRA8` (selected source channel, Red by default), `TSF_RGBA16` (16-bit color), `TSF_G8` (Grayscale), `TSF_G16` (16-bit Grayscale), and Float formats (`TSF_R16F`, `TSF_RGBA16F`, `TSF_R32F`, `TSF_RGBA32F`). All are converted to 8-bit `uint8`: 16-bit integer formats keep their high byte, and float formats are scaled by 255 and clamped to 0-255.
    -   **Resizing**: If the input resolution differs from the `TargetWidth` and `TargetHeight`, the extracted 8-bit channel is resized with `FImageCore::ResizeImage` (Box filter, multi-threaded). Resizing a single channel after extraction is exact because the filter is linear and per-channel, and it does a quarter of the work of resizing all four channels as `FColor`.
    -   An empty slot (or an unsupported format) yields an empty result; the reconstruction step substitutes the slot default (0 for R/G/B, 255 for Alpha).
    -   The source locks are released as soon as all four results exist.

3.  **Reconstruction (Game Thread)**
    -   A new `UTexture2D` is created (or updated) in the package.
    -   The `Source` mip is locked for writing.
    -   Data from the 4 `FTextureProcessResult` arrays is interleaved into the final `BGRA8` memory layout.
    -   `UpdateResource()` and `PostEditChange()` are called to finalize the asset.

### Unpack Flow

The unpack path (`TextureChannelPackerCore::Unpack`) does not go through `ProcessTextureSourceData`. Because the output resolution always equals the source resolution, no resize is required, so channels are read straight out of the mip (locked with `LockMipReadOnly`) through the same sampler the pack path uses:

1.  **Sampler Dispatch**: `VisitChannelSampler` (shared, in `TextureChannelPackerShared.h`) switches on `ETextureSourceFormat` once and hands the caller a `uint8 (int64 PixelIndex, int32 ChannelIndex)` sampler that converts to 8-bit inline. Dispatching outside the pixel loop keeps the inner loop branch-free, and 64-bit pixel indices mean sources larger than 2 GB (e.g. 16K `RGBA32F`) are handled without an intermediate buffer.
2.  **Uniform Detection (headless only)**: With `bSkipUniformChannels`, `DetectUniformChannels` scans each requested channel at full resolution (stopping at the first differing pixel) and leaves out channels that hold a single value. The Unpack tab passes its checkbox state instead, since its preview already detected them.
3.  **Extraction (Parallel Threads)**: `ExtractChannelBytes` fills one byte-per-pixel array per selected channel via `ParallelFor`, reading through the sampler. The mip stays locked for the duration.
4.  **Asset Creation (Game Thread)**: For each selected channel, a `TSF_G8` source is initialized, the channel bytes are memcpy'd in, and the asset is finalized with `TC_Grayscale` compression and `SRGB = false`.

Single-channel source formats (`G8`/`G16`/`R16F`/`R32F`) report their lone value on R/G/B and an opaque `255` on Alpha. (The pack path's `ExtractChannelToG8` deliberately keeps its own rule of returning the luminance for *any* requested channel — the Pack tab relies on that when a grayscale mask is assigned to the Alpha slot.)

### Memory Behavior

Both unpack paths are designed so peak memory does not scale with the source's bytes-per-pixel:

*   **Preview**: `ScanAndDownsampleChannels` visits every source pixel exactly once, accumulating box-filter sums directly into the four `DstW*DstH` output arrays. Work is split across destination rows; each row owns a disjoint band of source rows and writes only its own output slice, so no synchronization or merging is needed. Uniform detection is folded into the same pass and stays exact (per-row verdicts are merged afterwards) — averaging alone could otherwise hide a single differing pixel. Allocation is ~256 KB regardless of source size, so selecting a 16K texture does not spike memory.
*   **Extraction**: peak is one byte per pixel per selected channel (e.g. 4 × 67 MB for a fully unpacked 8K source), independent of the source format.

Note that the *outputs* still consume VRAM once created: `TC_Grayscale` yields uncompressed `PF_G8`, so an 8K channel is ~67 MB plus mips.

## Extension Points

### Adding New Compression Settings
Add a new `FCompressionOption` entry in `TextureChannelPackerCore::GetCompressionOptions()` (`TextureChannelPackerCore.cpp`).
```cpp
FCompressionOption& MyOption = Options.AddDefaulted_GetRef();
MyOption.InternalName = TEXT("MyNewSetting");
MyOption.CompressionSetting = TC_HDR; // The TextureCompressionSettings enum to apply
MyOption.DisplayNameEn = TEXT("My New Setting");
MyOption.DisplayNameJa = TEXT("新しい設定");
```
No further changes are needed: the dropdown is built from this list, and headless callers can select the option by its `InternalName` (`"compression": "MyNewSetting"`).

### Supporting New Input Formats
Add a case to `VisitChannelSampler` in `TextureChannelPackerShared.h` to handle additional `ETextureSourceFormat` types (e.g., `TSF_BC1`). Both the pack and unpack paths pick it up automatically.

### Localization
The module uses `LOCTEXT_NAMESPACE` and a helper function `GetLocalizedMessage` to support English and Japanese. All new user-facing strings should use this pattern to maintain bilingual support.
