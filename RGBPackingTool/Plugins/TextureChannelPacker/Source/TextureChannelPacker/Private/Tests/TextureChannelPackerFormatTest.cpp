// Copyright (c) 2026 EmbarrassingMoment.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TextureChannelPackerCore.h"
#include "TextureChannelPackerShared.h"
#include "TextureChannelPackerTestUtils.h"
#include "Engine/Texture2D.h"
#include "Math/Float16.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Source formats, resizing and the shared channel helpers of the core pipeline: the
 * single-channel and 32-bit float formats, an unsupported format, resizing to the output size,
 * and the utilities in TextureChannelPackerShared.h. Uses tiny transient inputs and never saves.
 *
 * Run headless with "Automation RunTests TextureChannelPacker.Core" (see TextureChannelPackerCoreTest.cpp).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerFormatsSingleChannelTest, "TextureChannelPacker.Core.FormatsSingleChannel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerFormatsRGBA32FTest, "TextureChannelPacker.Core.FormatsRGBA32F",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerFormatsUnsupportedTest, "TextureChannelPacker.Core.FormatsUnsupported",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerResizeTest, "TextureChannelPacker.Core.Resize",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerUtilitiesTest, "TextureChannelPacker.Core.Utilities",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

using namespace TextureChannelPackerTests;

bool FTextureChannelPackerFormatsSingleChannelTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // One ramp per format. The float values are exact in their format, so the 8-bit result of
    // trunc(clamp(v * 255)) is known exactly; both float ramps run below 0 and above 1 to cover
    // the clamp. G16 keeps the high byte; its low byte is filler that must be dropped.
    auto ExpectedG8 = [](int32 i) -> uint8 { return (uint8)(i * 16 + 3); };
    auto ExpectedG16 = [](int32 i) -> uint8 { return (uint8)(i * 15); };
    auto ExpectedR16F = [](int32 i) -> uint8 { return (uint8)FMath::Clamp(((i - 4) * 255) / 8, 0, 255); };
    auto ExpectedR32F = [](int32 i) -> uint8 { return (uint8)FMath::Clamp(((i - 2) * 255) / 8, 0, 255); };

    TStrongObjectPtr<UTexture2D> TexG8(MakeTexture(TEXT("T_FormatTest_G8"), TSF_G8, [&ExpectedG8](uint8* Data)
    {
        for (int32 i = 0; i < TestPixels; ++i)
        {
            Data[i] = ExpectedG8(i);
        }
    }));
    TStrongObjectPtr<UTexture2D> TexG16(MakeTexture(TEXT("T_FormatTest_G16"), TSF_G16, [](uint8* Data)
    {
        uint16* Pixels = (uint16*)Data;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            Pixels[i] = (uint16)(((i * 15) << 8) | 0xAB);
        }
    }));
    TStrongObjectPtr<UTexture2D> TexR16F(MakeTexture(TEXT("T_FormatTest_R16F"), TSF_R16F, [](uint8* Data)
    {
        FFloat16* Pixels = (FFloat16*)Data;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            Pixels[i] = FFloat16((i - 4) / 8.0f);
        }
    }));
    TStrongObjectPtr<UTexture2D> TexR32F(MakeTexture(TEXT("T_FormatTest_R32F"), TSF_R32F, [](uint8* Data)
    {
        float* Pixels = (float*)Data;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            Pixels[i] = (i - 2) / 8.0f;
        }
    }));

    // Pack: the channel selection is ignored for single-channel formats, so even an Alpha
    // selection reads the lone value instead of the opaque alpha these formats report.
    FChannelPackerPackRequest Request;
    Request.Red.Texture = TexG8.Get();
    Request.Red.SourceChannel = EChannelPackerChannel::Blue;
    Request.Green.Texture = TexG16.Get();
    Request.Green.SourceChannel = EChannelPackerChannel::Alpha;
    Request.Blue.Texture = TexR16F.Get();
    Request.Blue.SourceChannel = EChannelPackerChannel::Green;
    Request.Alpha.Texture = TexR32F.Get();
    Request.Alpha.SourceChannel = EChannelPackerChannel::Alpha;
    Request.OutputPath = TestOutputPath;
    Request.OutputName = TEXT("T_FormatTest_SingleChannelPacked");
    Request.bSave = false;

    const FChannelPackerResult PackResult = Pack(Request);
    TestEqual(TEXT("Pack from G8, G16, R16F and R32F succeeds"), StatusToString(PackResult.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("Single-channel formats are read without warnings"), PackResult.Warnings.Num(), 0);

    const FString PackedPath = MakeOutputObjectPath(Request.OutputName);
    TArray<FString> CreatedPaths = { PackedPath };

    TestTrue(TEXT("Packed pixels hold the lone value of each input"), BytesMatch(ReadSourceBytes(FindOutput(PackedPath)), TestPixels * 4,
        [&](int32 Byte) -> uint8
        {
            const int32 i = Byte / 4;
            switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
            {
            case 0:  return ExpectedR16F(i);
            case 1:  return ExpectedG16(i);
            case 2:  return ExpectedG8(i);
            default: return ExpectedR32F(i);
            }
        }));

    // Unpack: the lone value is replicated across R, G and B, and alpha is opaque.
    struct FUnpackCase
    {
        const TCHAR* BaseName;
        UTexture2D* Source;
        TFunction<uint8(int32)> Expected;
    };
    const FUnpackCase UnpackCases[] =
    {
        { TEXT("T_FormatTest_FromG8"),   TexG8.Get(),   ExpectedG8 },
        { TEXT("T_FormatTest_FromG16"),  TexG16.Get(),  ExpectedG16 },
        { TEXT("T_FormatTest_FromR16F"), TexR16F.Get(), ExpectedR16F },
        { TEXT("T_FormatTest_FromR32F"), TexR32F.Get(), ExpectedR32F },
    };
    const TCHAR* const ChannelLetters[4] = { TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A") };

    for (const FUnpackCase& Case : UnpackCases)
    {
        FChannelPackerUnpackRequest UnpackRequest;
        UnpackRequest.Source = Case.Source;
        UnpackRequest.bSkipUniformChannels = false;
        UnpackRequest.OutputPath = TestOutputPath;
        UnpackRequest.BaseName = Case.BaseName;
        UnpackRequest.bSave = false;

        const FChannelPackerResult UnpackResult = Unpack(UnpackRequest);
        TestEqual(FString::Printf(TEXT("Unpack to %s succeeds"), Case.BaseName), StatusToString(UnpackResult.Status), FString(TEXT("Succeeded")));

        for (int32 Channel = 0; Channel < 4; ++Channel)
        {
            const FString AssetName = FString::Printf(TEXT("%s_%s"), Case.BaseName, ChannelLetters[Channel]);
            const FString ObjectPath = MakeOutputObjectPath(AssetName);
            CreatedPaths.Add(ObjectPath);

            const TArray<uint8> Bytes = ReadSourceBytes(FindOutput(ObjectPath));
            const bool bMatch = Channel == 3
                ? BytesMatch(Bytes, TestPixels, [](int32) -> uint8 { return 255; })
                : BytesMatch(Bytes, TestPixels, [&Case](int32 i) { return Case.Expected(i); });
            TestTrue(FString::Printf(TEXT("%s holds %s"), *AssetName, Channel == 3 ? TEXT("an opaque alpha") : TEXT("the source value")), bMatch);
        }
    }

    // With uniform skipping (the Unpack tab's default) the constant alpha is left out.
    FChannelPackerUnpackRequest SkipRequest;
    SkipRequest.Source = TexG8.Get();
    SkipRequest.OutputPath = TestOutputPath;
    SkipRequest.BaseName = TEXT("T_FormatTest_FromG8");
    SkipRequest.OverwritePolicy = EChannelPackerOverwritePolicy::Overwrite;
    SkipRequest.bDryRun = true;
    const FChannelPackerResult SkipResult = Unpack(SkipRequest);
    TestEqual(TEXT("A single-channel source has a uniform alpha"), FString::Join(SkipResult.SkippedUniformChannels, TEXT(",")), FString(TEXT("A")));
    TestEqual(TEXT("Its three color channels are exported"), SkipResult.OutputAssets.Num(), 3);

    ReleaseOutputs(CreatedPaths);
    return true;
}

bool FTextureChannelPackerFormatsRGBA32FTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // 32-bit float RGBA, one FLinearColor per pixel. The values are exact in float; R and B run
    // past 0 and 1 to cover the clamp, and A is constant (0.5 * 255 = 127.5, truncated to 127).
    auto Expected = [](int32 Channel, int32 i) -> uint8
    {
        switch (Channel)
        {
        case 0:  return (uint8)FMath::Clamp(((i - 4) * 255) / 8, 0, 255);
        case 1:  return (uint8)((i * 255) / 16);
        case 2:  return (uint8)FMath::Clamp(((16 - i) * 255) / 8, 0, 255);
        default: return 127;
        }
    };
    TStrongObjectPtr<UTexture2D> Source(MakeTexture(TEXT("T_FormatTest_RGBA32F"), TSF_RGBA32F, [](uint8* Data)
    {
        FLinearColor* Pixels = (FLinearColor*)Data;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            Pixels[i] = FLinearColor((i - 4) / 8.0f, i / 16.0f, 2.0f - i / 8.0f, 0.5f);
        }
    }));

    // Pack: every slot reads a different channel, to check the channel order.
    FChannelPackerPackRequest Request;
    Request.Red.Texture = Source.Get();
    Request.Red.SourceChannel = EChannelPackerChannel::Alpha;
    Request.Green.Texture = Source.Get();
    Request.Green.SourceChannel = EChannelPackerChannel::Red;
    Request.Blue.Texture = Source.Get();
    Request.Blue.SourceChannel = EChannelPackerChannel::Blue;
    Request.Alpha.Texture = Source.Get();
    Request.Alpha.SourceChannel = EChannelPackerChannel::Green;
    Request.OutputPath = TestOutputPath;
    Request.OutputName = TEXT("T_FormatTest_RGBA32FPacked");
    Request.bSave = false;

    const FChannelPackerResult PackResult = Pack(Request);
    TestEqual(TEXT("Pack from RGBA32F succeeds"), StatusToString(PackResult.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("RGBA32F is read without warnings"), PackResult.Warnings.Num(), 0);

    const FString PackedPath = MakeOutputObjectPath(Request.OutputName);
    TArray<FString> CreatedPaths = { PackedPath };

    TestTrue(TEXT("Packed pixels match the selected RGBA32F channels"), BytesMatch(ReadSourceBytes(FindOutput(PackedPath)), TestPixels * 4,
        [&Expected](int32 Byte) -> uint8
        {
            const int32 i = Byte / 4;
            switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
            {
            case 0:  return Expected(2, i);
            case 1:  return Expected(0, i);
            case 2:  return Expected(3, i);
            default: return Expected(1, i);
            }
        }));

    // Unpack with uniform skipping: the constant alpha is left out, R/G/B are exported.
    FChannelPackerUnpackRequest UnpackRequest;
    UnpackRequest.Source = Source.Get();
    UnpackRequest.OutputPath = TestOutputPath;
    UnpackRequest.BaseName = TEXT("T_FormatTest_FromRGBA32F");
    UnpackRequest.bSave = false;

    const FChannelPackerResult UnpackResult = Unpack(UnpackRequest);
    TestEqual(TEXT("Unpack from RGBA32F succeeds"), StatusToString(UnpackResult.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("The constant alpha is skipped"), FString::Join(UnpackResult.SkippedUniformChannels, TEXT(",")), FString(TEXT("A")));

    const TCHAR* const ChannelLetters[3] = { TEXT("R"), TEXT("G"), TEXT("B") };
    for (int32 Channel = 0; Channel < 3; ++Channel)
    {
        const FString AssetName = FString::Printf(TEXT("T_FormatTest_FromRGBA32F_%s"), ChannelLetters[Channel]);
        const FString ObjectPath = MakeOutputObjectPath(AssetName);
        CreatedPaths.Add(ObjectPath);
        TestTrue(FString::Printf(TEXT("%s matches source channel %s"), *AssetName, ChannelLetters[Channel]),
            BytesMatch(ReadSourceBytes(FindOutput(ObjectPath)), TestPixels, [&Expected, Channel](int32 i) { return Expected(Channel, i); }));
    }

    ReleaseOutputs(CreatedPaths);
    return true;
}

bool FTextureChannelPackerFormatsUnsupportedTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // TSF_BGRE8 (RGBE-encoded HDR) is a valid source format that the plugin does not read.
    TStrongObjectPtr<UTexture2D> Unsupported(MakeTexture(TEXT("T_FormatTest_BGRE8"), TSF_BGRE8, [](uint8* Data)
    {
        FMemory::Memset(Data, 0x80, TestPixels * 4);
    }));
    TStrongObjectPtr<UTexture2D> Supported(MakeBGRA8Texture(TEXT("T_FormatTest_Supported"), [](int32 i) { return FColor(0, (uint8)(i * 10), 0, 255); }));

    // Every attempt to read the format logs an error (on whichever thread processes the slot),
    // and each unreadable pack input adds a warning to the result.
    AddExpectedErrorPlain(TEXT("Unsupported Source Format"), EAutomationExpectedErrorFlags::Contains, 0);
    AddExpectedErrorPlain(TEXT("[ErrorUnsupportedFormat] ("), EAutomationExpectedErrorFlags::Contains, 2);

    // Pack: an unreadable input does not fail the request; its slot is filled with the default.
    FChannelPackerPackRequest Request;
    Request.Red.Texture = Unsupported.Get();
    Request.Green.Texture = Supported.Get();
    Request.Green.SourceChannel = EChannelPackerChannel::Green;
    Request.Alpha.Texture = Unsupported.Get();
    Request.OutputPath = TestOutputPath;
    Request.OutputName = TEXT("T_FormatTest_UnsupportedPacked");
    Request.bSave = false;

    const FChannelPackerResult PackResult = Pack(Request);
    TestEqual(TEXT("Pack with an unsupported input still succeeds"), StatusToString(PackResult.Status), FString(TEXT("Succeeded")));
    if (TestEqual(TEXT("One warning per unreadable slot"), PackResult.Warnings.Num(), 2))
    {
        TestEqual(TEXT("First warning code"), PackResult.Warnings[0].Code, FString(TEXT("ErrorUnsupportedFormat")));
        TestEqual(TEXT("First warning names the R slot"), PackResult.Warnings[0].Channel, FString(TEXT("R")));
        TestEqual(TEXT("Second warning code"), PackResult.Warnings[1].Code, FString(TEXT("ErrorUnsupportedFormat")));
        TestEqual(TEXT("Second warning names the A slot"), PackResult.Warnings[1].Channel, FString(TEXT("A")));
    }

    const FString PackedPath = MakeOutputObjectPath(Request.OutputName);
    TestTrue(TEXT("Unreadable slots hold their defaults (R 0, A 255)"), BytesMatch(ReadSourceBytes(FindOutput(PackedPath)), TestPixels * 4,
        [](int32 Byte) -> uint8
        {
            switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
            {
            case 1:  return (uint8)((Byte / 4) * 10);
            case 3:  return 255;
            default: return 0;
            }
        }));

    // Unpack: an unsupported source fails the request and writes nothing.
    FChannelPackerUnpackRequest UnpackRequest;
    UnpackRequest.Source = Unsupported.Get();
    UnpackRequest.OutputPath = TestOutputPath;
    UnpackRequest.BaseName = TEXT("T_FormatTest_FromBGRE8");
    UnpackRequest.bSave = false;

    const FChannelPackerResult UnpackResult = Unpack(UnpackRequest);
    TestEqual(TEXT("Unpacking an unsupported format fails"), UnpackResult.ErrorCode, FString(TEXT("ErrorUnsupportedFormat")));
    TestEqual(TEXT("The failed unpack reports no outputs"), UnpackResult.OutputAssets.Num(), 0);
    TestNull(TEXT("The failed unpack creates nothing"), FindOutput(MakeOutputObjectPath(TEXT("T_FormatTest_FromBGRE8_R"))));

    ReleaseOutputs({ PackedPath });
    return true;
}

bool FTextureChannelPackerResizeTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // A 4x4 texture made of four uniform 2x2 blocks: halving it along either axis only averages
    // equal values, so the Box filter's result is exact.
    static const uint8 BlockValues[4] = { 10, 60, 120, 250 }; // top left, top right, bottom left, bottom right
    auto BlockValue = [](int32 X, int32 Y) -> uint8 { return BlockValues[(Y / 2) * 2 + (X / 2)]; };
    TStrongObjectPtr<UTexture2D> Blocks(MakeBGRA8Texture(TEXT("T_ResizeTest_Blocks"), [&BlockValue](int32 i)
    {
        return FColor(BlockValue(i % TestSize, i / TestSize), 0, 0, 255);
    }));

    // Uniform inputs of other sizes and shapes: resizing keeps a uniform value.
    TStrongObjectPtr<UTexture2D> Small(MakeBGRA8Texture(TEXT("T_ResizeTest_2x2"), [](int32) { return FColor(77, 0, 0, 255); }, 2, 2));
    TStrongObjectPtr<UTexture2D> Wide(MakeBGRA8Texture(TEXT("T_ResizeTest_8x1"), [](int32) { return FColor(30, 0, 0, 255); }, 8, 1));

    TArray<FString> CreatedPaths;

    // 0 x 0: the size of the largest input by pixel count (4x4 = 16 pixels beats the wider 8x1 = 8).
    {
        FChannelPackerPackRequest Request;
        Request.Red.Texture = Small.Get();
        Request.Green.Texture = Blocks.Get();
        Request.Blue.Texture = Wide.Get();
        Request.OutputPath = TestOutputPath;
        Request.OutputName = TEXT("T_ResizeTest_Auto");
        Request.bSave = false;

        const FChannelPackerResult Result = Pack(Request);
        TestEqual(TEXT("Auto-size pack succeeds"), StatusToString(Result.Status), FString(TEXT("Succeeded")));
        TestEqual(TEXT("Auto size takes the width of the input with the most pixels"), Result.Width, TestSize);
        TestEqual(TEXT("Auto size takes the height of the input with the most pixels"), Result.Height, TestSize);

        const FString ObjectPath = MakeOutputObjectPath(Request.OutputName);
        CreatedPaths.Add(ObjectPath);
        TestTrue(TEXT("Other inputs are resized to the output size"), BytesMatch(ReadSourceBytes(FindOutput(ObjectPath)), TestPixels * 4,
            [&BlockValue](int32 Byte) -> uint8
            {
                const int32 i = Byte / 4;
                switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
                {
                case 0:  return 30;                                      // 8x1, resized
                case 1:  return BlockValue(i % TestSize, i / TestSize);  // 4x4, unchanged
                case 2:  return 77;                                      // 2x2, resized
                default: return 255;                                     // empty Alpha slot
                }
            }));
    }

    // Explicit sizes: half in both axes, then only the height (a non-square output). The empty
    // Blue and Alpha slots are inverted, so they hold the inverted defaults (255 and 0).
    struct FSizeCase
    {
        int32 Width;
        int32 Height;
        const TCHAR* OutputName;
    };
    const FSizeCase SizeCases[] =
    {
        { 2, 2, TEXT("T_ResizeTest_2x2Output") },
        { 4, 2, TEXT("T_ResizeTest_4x2Output") },
    };
    for (const FSizeCase& Case : SizeCases)
    {
        FChannelPackerPackRequest Request;
        Request.Red.Texture = Blocks.Get();
        Request.Blue.bInvert = true;
        Request.Alpha.bInvert = true;
        Request.Width = Case.Width;
        Request.Height = Case.Height;
        Request.OutputPath = TestOutputPath;
        Request.OutputName = Case.OutputName;
        Request.bSave = false;

        const FChannelPackerResult Result = Pack(Request);
        TestEqual(FString::Printf(TEXT("%s succeeds"), Case.OutputName), StatusToString(Result.Status), FString(TEXT("Succeeded")));
        TestTrue(FString::Printf(TEXT("%s reports its explicit size"), Case.OutputName), Result.Width == Case.Width && Result.Height == Case.Height);

        const FString ObjectPath = MakeOutputObjectPath(Case.OutputName);
        CreatedPaths.Add(ObjectPath);

        UTexture2D* Output = FindOutput(ObjectPath);
        if (TestNotNull(FString::Printf(TEXT("%s exists"), Case.OutputName), Output))
        {
            TestTrue(FString::Printf(TEXT("%s has the requested source size"), Case.OutputName),
                Output->Source.GetSizeX() == Case.Width && Output->Source.GetSizeY() == Case.Height);
        }

        const int32 ScaleX = TestSize / Case.Width;
        const int32 ScaleY = TestSize / Case.Height;
        TestTrue(FString::Printf(TEXT("%s averages the source blocks"), Case.OutputName), BytesMatch(ReadSourceBytes(Output), Case.Width * Case.Height * 4,
            [&](int32 Byte) -> uint8
            {
                const int32 i = Byte / 4;
                switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
                {
                case 0:  return 255; // empty Blue slot, inverted
                case 1:  return 0;   // empty Green slot
                case 2:  return BlockValue((i % Case.Width) * ScaleX, (i / Case.Width) * ScaleY);
                default: return 0;   // empty Alpha slot, inverted
                }
            }));
    }

    // Each dimension must be 1-16384 (checked before any pixel is read).
    {
        FChannelPackerPackRequest Request;
        Request.Red.Texture = Blocks.Get();
        Request.OutputPath = TestOutputPath;
        Request.OutputName = TEXT("T_ResizeTest_NeverCreated");
        Request.bDryRun = true;

        Request.Width = 16384;
        Request.Height = 16384;
        const FChannelPackerResult MaxResult = Pack(Request);
        TestEqual(TEXT("16384 x 16384 is accepted"), StatusToString(MaxResult.Status), FString(TEXT("DryRun")));
        TestEqual(TEXT("A dry run reports the resolved width"), MaxResult.Width, 16384);

        Request.Width = 16385;
        Request.Height = 4;
        TestEqual(TEXT("A width above 16384 is rejected"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidResolution")));

        Request.Width = 4;
        Request.Height = -1;
        TestEqual(TEXT("A negative height is rejected"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidResolution")));
    }

    ReleaseOutputs(CreatedPaths);
    return true;
}

bool FTextureChannelPackerUtilitiesTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;
    using namespace TextureChannelPackerUtils;

    // Status names (the result file's "status") and which statuses count as success.
    struct FStatusCase
    {
        EChannelPackerStatus Status;
        const TCHAR* Name;
        bool bSuccess;
    };
    const FStatusCase StatusCases[] =
    {
        { EChannelPackerStatus::Succeeded, TEXT("Succeeded"), true },
        { EChannelPackerStatus::Skipped,   TEXT("Skipped"),   true },
        { EChannelPackerStatus::DryRun,    TEXT("DryRun"),    true },
        { EChannelPackerStatus::Failed,    TEXT("Failed"),    false },
        { EChannelPackerStatus::Cancelled, TEXT("Cancelled"), false },
    };
    for (const FStatusCase& Case : StatusCases)
    {
        TestEqual(FString::Printf(TEXT("StatusToString(%s)"), Case.Name), StatusToString(Case.Status), FString(Case.Name));

        FChannelPackerResult Result;
        Result.Status = Case.Status;
        TestEqual(FString::Printf(TEXT("IsSuccess() for %s"), Case.Name), Result.IsSuccess(), Case.bSuccess);
    }

    // Channel helpers.
    const FColor Color(10, 20, 30, 40);
    const ESourceChannel Channels[4] = { ESourceChannel::Red, ESourceChannel::Green, ESourceChannel::Blue, ESourceChannel::Alpha };
    const int32 ExpectedOffsets[4] = { 2, 1, 0, 3 };
    const uint8 ExpectedValues[4] = { 10, 20, 30, 40 };
    const TCHAR* const ExpectedLetters[4] = { TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A") };
    for (int32 Index = 0; Index < 4; ++Index)
    {
        TestEqual(FString::Printf(TEXT("BGRA8 byte offset of %s"), ExpectedLetters[Index]), GetBGRAChannelOffset(Channels[Index]), ExpectedOffsets[Index]);
        TestEqual(FString::Printf(TEXT("FColor value of %s"), ExpectedLetters[Index]), ExtractChannelFromFColor(Color, Channels[Index]), ExpectedValues[Index]);
        TestEqual(FString::Printf(TEXT("Short name of %s"), ExpectedLetters[Index]), SourceChannelToShortString(Channels[Index]), FString(ExpectedLetters[Index]));
    }

    const ETextureSourceFormat SingleChannelFormats[] = { TSF_G8, TSF_G16, TSF_R16F, TSF_R32F };
    for (ETextureSourceFormat Format : SingleChannelFormats)
    {
        TestTrue(FString::Printf(TEXT("Format %d is single-channel"), (int32)Format), IsSingleChannelFormat(Format));
    }
    const ETextureSourceFormat MultiChannelFormats[] = { TSF_BGRA8, TSF_RGBA16, TSF_RGBA16F, TSF_RGBA32F };
    for (ETextureSourceFormat Format : MultiChannelFormats)
    {
        TestFalse(FString::Printf(TEXT("Format %d is not single-channel"), (int32)Format), IsSingleChannelFormat(Format));
    }

    // Locking: a null texture is an empty slot (invalid, but not an error) that processes to no data.
    {
        const FLockedTextureSource Empty = FLockedTextureSource::Lock(nullptr);
        TestFalse(TEXT("A null texture locks as invalid"), Empty.bIsValid);
        TestTrue(TEXT("A null texture is not an error"), Empty.ErrorCode.IsEmpty());

        const FTextureProcessResult Processed = ProcessTextureSourceData(Empty, TestSize, TestSize, ESourceChannel::Red);
        TestTrue(TEXT("An empty slot processes to no data, without an error"), Processed.bSuccess && Processed.ProcessedData.Num() == 0);
    }

    // A real texture (non-square, to catch swapped dimensions) is readable until released.
    {
        TStrongObjectPtr<UTexture2D> Texture(MakeBGRA8Texture(TEXT("T_UtilityTest_BGRA8"), [](int32 i)
        {
            return FColor((uint8)i, (uint8)(i * 2), (uint8)(i * 3), (uint8)(255 - i));
        }, 2, 3));

        FLockedTextureSource Locked = FLockedTextureSource::Lock(Texture.Get());
        TestTrue(TEXT("A BGRA8 texture locks"), Locked.bIsValid && Locked.Data != nullptr);
        TestTrue(TEXT("The lock reports the source size and format"), Locked.Width == 2 && Locked.Height == 3 && Locked.Format == TSF_BGRA8);

        TArray<uint8> Green;
        TestTrue(TEXT("ExtractChannelToG8 reads BGRA8"), ExtractChannelToG8(Locked, ESourceChannel::Green, Green));
        TestTrue(TEXT("ExtractChannelToG8 copies the selected channel"), BytesMatch(Green, 6, [](int32 i) { return (uint8)(i * 2); }));

        // Moving hands the lock over: the moved-from source is invalid and does not unlock again.
        FLockedTextureSource Moved = MoveTemp(Locked);
        TestTrue(TEXT("The moved-to source holds the lock"), Moved.bIsValid);
        TestFalse(TEXT("The moved-from source is invalid"), Locked.bIsValid);

        Moved.Release();
        TestFalse(TEXT("Release invalidates the source"), Moved.bIsValid);
        Moved.Release(); // Safe to call repeatedly.
    }

    // A grayscale source read for the Alpha slot yields its value, not the opaque alpha.
    {
        TStrongObjectPtr<UTexture2D> Gray(MakeTexture(TEXT("T_UtilityTest_G8"), TSF_G8, [](uint8* Data)
        {
            for (int32 i = 0; i < TestPixels; ++i)
            {
                Data[i] = (uint8)(i * 7);
            }
        }));
        const FLockedTextureSource Locked = FLockedTextureSource::Lock(Gray.Get());
        TArray<uint8> Alpha;
        TestTrue(TEXT("ExtractChannelToG8 reads G8"), ExtractChannelToG8(Locked, ESourceChannel::Alpha, Alpha));
        TestTrue(TEXT("A G8 source read as Alpha yields its value"), BytesMatch(Alpha, TestPixels, [](int32 i) { return (uint8)(i * 7); }));
    }

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
