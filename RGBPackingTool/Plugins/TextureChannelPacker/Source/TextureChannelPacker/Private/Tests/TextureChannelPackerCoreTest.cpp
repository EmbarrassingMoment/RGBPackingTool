#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TextureChannelPackerCore.h"
#include "TextureChannelPackerShared.h"
#include "Engine/Texture2D.h"
#include "Math/Float16.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Functional tests for the UI-independent pipeline (TextureChannelPackerCore): the code the
 * function library and the commandlet run. Uses tiny transient inputs and never saves to disk.
 *
 * Run headless with:
 *   UnrealEditor-Cmd.exe <Project.uproject> -ExecCmds="Automation RunTests TextureChannelPacker.Core" \
 *     -unattended -nopause -nosplash -nullrhi -testexit="Automation Test Queue Empty" -log
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerCorePackTest, "TextureChannelPacker.Core.Pack",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerCoreUnpackTest, "TextureChannelPacker.Core.Unpack",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerCoreValidationTest, "TextureChannelPacker.Core.Validation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerCoreFormatsTest, "TextureChannelPacker.Core.Formats",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
    constexpr int32 TestSize = 4;
    constexpr int32 TestPixels = TestSize * TestSize;
    const TCHAR* const TestOutputPath = TEXT("/Game/TCPCoreTest");

    /** Creates a transient TestSize x TestSize texture in Format; Writer fills the locked mip 0. */
    UTexture2D* MakeTexture(const TCHAR* Name, ETextureSourceFormat Format, TFunctionRef<void(uint8*)> Writer)
    {
        UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), FName(Name)), RF_Transient);
        Texture->Source.Init(TestSize, TestSize, 1, 1, Format);

        uint8* Data = Texture->Source.LockMip(0);
        if (Data)
        {
            Writer(Data);
        }
        Texture->Source.UnlockMip(0);
        return Texture;
    }

    /** Creates a transient TestSize x TestSize BGRA8 texture; PixelFn gives the color of each pixel index. */
    UTexture2D* MakeBGRA8Texture(const TCHAR* Name, TFunctionRef<FColor(int32)> PixelFn)
    {
        return MakeTexture(Name, TSF_BGRA8, [&PixelFn](uint8* Data)
        {
            for (int32 Index = 0; Index < TestPixels; ++Index)
            {
                const FColor Color = PixelFn(Index);
                Data[Index * 4 + 0] = Color.B;
                Data[Index * 4 + 1] = Color.G;
                Data[Index * 4 + 2] = Color.R;
                Data[Index * 4 + 3] = Color.A;
            }
        });
    }

    UTexture2D* FindOutput(const FString& ObjectPath)
    {
        return FindObject<UTexture2D>(nullptr, *ObjectPath);
    }

    /** Copies the mip-0 source bytes of Texture; empty if Texture is null or cannot be locked. */
    TArray<uint8> ReadSourceBytes(UTexture2D* Texture)
    {
        TArray<uint8> Bytes;
        if (Texture)
        {
            if (const uint8* Data = Texture->Source.LockMipReadOnly(0))
            {
                Bytes.Append(Data, (int32)Texture->Source.CalcMipSize(0));
                Texture->Source.UnlockMip(0);
            }
        }
        return Bytes;
    }

    /** Releases output assets created by a test so reruns start clean. */
    void ReleaseOutputs(const TArray<FString>& ObjectPaths)
    {
        FTextureCompilingManager::Get().FinishAllCompilation();
        for (const FString& ObjectPath : ObjectPaths)
        {
            UTexture2D* Texture = FindOutput(ObjectPath);
            if (!Texture)
            {
                continue;
            }
            UPackage* Package = Texture->GetPackage();
            Texture->RemoveFromRoot();
            Texture->ClearFlags(RF_Standalone | RF_Public);
            Texture->MarkAsGarbage();
            Package->ClearFlags(RF_Standalone);
            Package->SetDirtyFlag(false);
            Package->MarkAsGarbage();
        }
        CollectGarbage(RF_NoFlags);
    }
}

bool FTextureChannelPackerCorePackTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    TStrongObjectPtr<UTexture2D> TexA(MakeBGRA8Texture(TEXT("T_CoreTest_A"), [](int32 i) { return FColor((uint8)(i * 16), 7, 200, (uint8)(255 - i)); }));
    TStrongObjectPtr<UTexture2D> TexB(MakeBGRA8Texture(TEXT("T_CoreTest_B"), [](int32 i) { return FColor(1, 2, 3, (uint8)(i * 8)); }));

    FChannelPackerPackRequest Request;
    Request.Red.Texture = TexA.Get();
    Request.Red.SourceChannel = EChannelPackerChannel::Red;
    Request.Green.Texture = TexB.Get();
    Request.Green.SourceChannel = EChannelPackerChannel::Alpha;
    Request.Green.bInvert = true;
    // Blue and Alpha stay empty: they must pack as 0 and 255.
    Request.OutputPath = TestOutputPath;
    Request.OutputName = TEXT("T_CoreTest_Packed");
    Request.bSave = false;

    const FChannelPackerResult Result = Pack(Request);
    TestEqual(TEXT("Pack succeeds"), StatusToString(Result.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("Size 0x0 resolves to the input size (width)"), Result.Width, TestSize);
    TestEqual(TEXT("Size 0x0 resolves to the input size (height)"), Result.Height, TestSize);
    TestEqual(TEXT("No warnings"), Result.Warnings.Num(), 0);

    const FString ObjectPath = FString(TestOutputPath) + TEXT("/T_CoreTest_Packed.T_CoreTest_Packed");
    TestTrue(TEXT("Output object path is reported"), Result.OutputAssets.Num() == 1 && Result.OutputAssets[0] == ObjectPath);

    UTexture2D* Output = FindOutput(ObjectPath);
    if (TestNotNull(TEXT("Packed texture exists"), Output))
    {
        TestEqual(TEXT("Output is BGRA8"), (int32)Output->Source.GetFormat(), (int32)TSF_BGRA8);
        TestFalse(TEXT("Output is linear"), (bool)Output->SRGB);
        TestEqual(TEXT("Output uses Masks compression"), (int32)Output->CompressionSettings, (int32)TC_Masks);

        if (const uint8* Bytes = Output->Source.LockMipReadOnly(0))
        {
            bool bAllMatch = true;
            for (int32 i = 0; i < TestPixels; ++i)
            {
                // BGRA8 layout: [B, G, R, A]
                bAllMatch &= Bytes[i * 4 + 2] == (uint8)(i * 16);       // R <- A.Red
                bAllMatch &= Bytes[i * 4 + 1] == (uint8)(255 - i * 8);  // G <- inverted B.Alpha
                bAllMatch &= Bytes[i * 4 + 0] == 0;                     // empty Blue slot
                bAllMatch &= Bytes[i * 4 + 3] == 255;                   // empty Alpha slot
            }
            TestTrue(TEXT("Packed pixels match the inputs"), bAllMatch);
            Output->Source.UnlockMip(0);
        }
    }

    // Overwrite policies against the asset created above.
    FChannelPackerPackRequest Again = Request;
    Again.OverwritePolicy = EChannelPackerOverwritePolicy::Fail;
    const FChannelPackerResult FailResult = Pack(Again);
    TestEqual(TEXT("Fail policy reports an existing asset"), FailResult.ErrorCode, FString(TEXT("ErrorAssetExists")));
    TestEqual(TEXT("A failed request reports no outputs"), FailResult.OutputAssets.Num(), 0);

    Again.OverwritePolicy = EChannelPackerOverwritePolicy::Skip;
    TestEqual(TEXT("Skip policy skips an existing asset"), StatusToString(Pack(Again).Status), FString(TEXT("Skipped")));

    // Dry run: resolves the auto name and the explicit size, creates nothing.
    FChannelPackerPackRequest DryRun = Request;
    DryRun.OutputName.Empty();
    DryRun.FileNameSuffix = TEXT("_DryRunTest");
    DryRun.Width = 2;
    DryRun.Height = 2;
    DryRun.bDryRun = true;
    const FChannelPackerResult DryRunResult = Pack(DryRun);
    TestEqual(TEXT("Dry run status"), StatusToString(DryRunResult.Status), FString(TEXT("DryRun")));
    TestEqual(TEXT("Dry run keeps the explicit size"), DryRunResult.Width, 2);
    TestTrue(TEXT("Dry run reports the auto-generated name"), DryRunResult.OutputAssets.Num() == 1 && DryRunResult.OutputAssets[0].EndsWith(TEXT("_DryRunTest")));
    if (DryRunResult.OutputAssets.Num() == 1)
    {
        TestNull(TEXT("Dry run creates nothing"), FindOutput(DryRunResult.OutputAssets[0]));
    }

    ReleaseOutputs({ ObjectPath });
    return true;
}

bool FTextureChannelPackerCoreUnpackTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // R and G vary; B (100) and A (255) are uniform.
    TStrongObjectPtr<UTexture2D> Source(MakeBGRA8Texture(TEXT("T_CoreTest_Source_ORM"), [](int32 i) { return FColor((uint8)(i * 16), (uint8)(255 - i), 100, 255); }));

    FChannelPackerUnpackRequest Request;
    Request.Source = Source.Get();
    Request.OutputPath = TestOutputPath;
    Request.BaseName = TEXT("T_CoreTest_Unpacked");
    Request.bSave = false;

    const FChannelPackerResult Result = Unpack(Request);
    TestEqual(TEXT("Unpack succeeds"), StatusToString(Result.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("Uniform channels are skipped"), FString::Join(Result.SkippedUniformChannels, TEXT(",")), FString(TEXT("B,A")));
    TestEqual(TEXT("Two outputs"), Result.OutputAssets.Num(), 2);

    const FString RedPath = FString(TestOutputPath) + TEXT("/T_CoreTest_Unpacked_R.T_CoreTest_Unpacked_R");
    const FString GreenPath = FString(TestOutputPath) + TEXT("/T_CoreTest_Unpacked_G.T_CoreTest_Unpacked_G");

    struct FExpectedChannel
    {
        const FString* ObjectPath;
        TFunction<uint8(int32)> Value;
    };
    const FExpectedChannel Expected[] =
    {
        { &RedPath,   [](int32 i) { return (uint8)(i * 16); } },
        { &GreenPath, [](int32 i) { return (uint8)(255 - i); } },
    };

    for (const FExpectedChannel& Channel : Expected)
    {
        UTexture2D* Output = FindOutput(*Channel.ObjectPath);
        if (!TestNotNull(FString::Printf(TEXT("%s exists"), **Channel.ObjectPath), Output))
        {
            continue;
        }
        TestEqual(TEXT("Output is G8"), (int32)Output->Source.GetFormat(), (int32)TSF_G8);
        TestEqual(TEXT("Output uses Grayscale compression"), (int32)Output->CompressionSettings, (int32)TC_Grayscale);
        if (const uint8* Bytes = Output->Source.LockMipReadOnly(0))
        {
            bool bAllMatch = true;
            for (int32 i = 0; i < TestPixels; ++i)
            {
                bAllMatch &= Bytes[i] == Channel.Value(i);
            }
            TestTrue(FString::Printf(TEXT("%s pixels match the source channel"), **Channel.ObjectPath), bAllMatch);
            Output->Source.UnlockMip(0);
        }
    }

    // Dry run of every channel (uniform ones included) with preset suffixes; creates nothing.
    FChannelPackerUnpackRequest DryRun = Request;
    DryRun.bSkipUniformChannels = false;
    DryRun.SuffixBlue = TEXT("_Metallic");
    DryRun.OverwritePolicy = EChannelPackerOverwritePolicy::Overwrite;
    DryRun.bDryRun = true;
    const FChannelPackerResult DryRunResult = Unpack(DryRun);
    TestEqual(TEXT("Dry run status"), StatusToString(DryRunResult.Status), FString(TEXT("DryRun")));
    TestEqual(TEXT("Dry run lists four outputs"), DryRunResult.OutputAssets.Num(), 4);
    TestNull(TEXT("Dry run creates nothing"), FindOutput(FString(TestOutputPath) + TEXT("/T_CoreTest_Unpacked_Metallic.T_CoreTest_Unpacked_Metallic")));

    // Only uniform channels requested: nothing to export.
    FChannelPackerUnpackRequest UniformOnly = Request;
    UniformOnly.bExportRed = false;
    UniformOnly.bExportGreen = false;
    TestEqual(TEXT("Only uniform channels -> ErrorNoChannelsToExport"), Unpack(UniformOnly).ErrorCode, FString(TEXT("ErrorNoChannelsToExport")));

    ReleaseOutputs({ RedPath, GreenPath });
    return true;
}

bool FTextureChannelPackerCoreValidationTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    TStrongObjectPtr<UTexture2D> Input(MakeBGRA8Texture(TEXT("T_CoreTest_Input"), [](int32 i) { return FColor((uint8)i, 0, 0, 255); }));

    auto MakeValidPack = [&Input]()
    {
        FChannelPackerPackRequest Request;
        Request.Red.Texture = Input.Get();
        Request.OutputPath = TestOutputPath;
        Request.OutputName = TEXT("T_CoreTest_NeverCreated");
        Request.bSave = false;
        Request.bDryRun = true;
        return Request;
    };

    TestEqual(TEXT("A valid dry run passes"), StatusToString(Pack(MakeValidPack()).Status), FString(TEXT("DryRun")));

    {
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.Red.Texture.Reset();
        TestEqual(TEXT("No inputs"), Pack(Request).ErrorCode, FString(TEXT("ErrorNoTextures")));
    }
    {
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.Width = 8;
        Request.Height = 0;
        TestEqual(TEXT("Only one dimension set"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidResolution")));
    }
    {
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.Green.Texture = TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Game/TCPCoreTest/DoesNotExist/T_Missing.T_Missing")));
        TestEqual(TEXT("Missing input"), Pack(Request).ErrorCode, FString(TEXT("ErrorInputNotFound")));
    }
    {
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.Compression = TEXT("BC7");
        TestEqual(TEXT("Unknown compression"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidCompression")));
    }
    {
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.OutputPath = TEXT("Game/NoLeadingSlash");
        TestEqual(TEXT("Output path must be a content path"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidOutputPath")));
    }
    {
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.OutputName = TEXT("T Has Spaces");
        TestEqual(TEXT("Output name must be a valid object name"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidOutputName")));
    }
    {
        // Names are not trimmed: the editor tool's overwrite check uses the name as typed.
        FChannelPackerPackRequest Request = MakeValidPack();
        Request.OutputName = TEXT("T_CoreTest_NeverCreated ");
        TestEqual(TEXT("Output name is not trimmed"), Pack(Request).ErrorCode, FString(TEXT("ErrorInvalidOutputName")));
    }
    {
        FChannelPackerUnpackRequest Request;
        Request.Source = Input.Get();
        Request.bExportRed = Request.bExportGreen = Request.bExportBlue = Request.bExportAlpha = false;
        TestEqual(TEXT("Unpack without channels"), Unpack(Request).ErrorCode, FString(TEXT("ErrorNoChannelsSelected")));
    }
    {
        FChannelPackerUnpackRequest Request;
        TestEqual(TEXT("Unpack without source"), Unpack(Request).ErrorCode, FString(TEXT("ErrorNoUnpackSource")));
    }

    // Naming helpers (same rules as the editor tool).
    TestEqual(TEXT("Packed name uses the common prefix"), MakePackedAssetName({ TEXT("T_Rock_AO"), TEXT("T_Rock_Roughness") }, TEXT("_ORM")), FString(TEXT("T_Rock_ORM")));
    TestEqual(TEXT("Packed name enforces T_"), MakePackedAssetName({ TEXT("Rock_AO") }, TEXT("_MRA")), FString(TEXT("T_Rock_AO_MRA")));
    TestEqual(TEXT("Unpack base strips a known suffix"), MakeUnpackBaseName(TEXT("T_Rock_ORM"), { TEXT("_ORM"), TEXT("_MRA") }), FString(TEXT("T_Rock")));
    TestEqual(TEXT("Unpack base suffix match ignores case"), MakeUnpackBaseName(TEXT("Rock_packed"), { TEXT("_Packed") }), FString(TEXT("T_Rock")));
    TestEqual(TEXT("Package name adds one slash"), MakePackageName(TEXT("/Game/Rock"), TEXT("T_X")), FString(TEXT("/Game/Rock/T_X")));
    TestEqual(TEXT("Package name keeps an existing slash"), MakePackageName(TEXT("/Game/Rock/"), TEXT("T_X")), FString(TEXT("/Game/Rock/T_X")));

    // Slot assignment for textures sent from the Content Browser context menu.
    {
        const TArray<FString> OrmSuffixes = { TEXT("_AO"), TEXT("_Roughness"), TEXT("_Metallic"), TEXT("_A") };
        TestTrue(TEXT("Slots follow the name suffixes, not the selection order"),
            AssignNamesToPackSlots({ TEXT("T_Rock_Metallic"), TEXT("T_Rock_roughness"), TEXT("T_Rock_AO") }, OrmSuffixes)
                == TArray<int32>({ 2, 1, 0, INDEX_NONE }));
        TestTrue(TEXT("Unmatched names fill the free slots in order"),
            AssignNamesToPackSlots({ TEXT("T_Rock_Height"), TEXT("T_Rock_Roughness"), TEXT("T_Rock_Mask") }, OrmSuffixes)
                == TArray<int32>({ 0, 1, 2, INDEX_NONE }));
        TestTrue(TEXT("A slot is taken once"),
            AssignNamesToPackSlots({ TEXT("T_A_AO"), TEXT("T_B_AO") }, OrmSuffixes)
                == TArray<int32>({ 0, 1, INDEX_NONE, INDEX_NONE }));
        TestTrue(TEXT("Names beyond four are ignored"),
            AssignNamesToPackSlots({ TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D"), TEXT("E") }, TArray<FString>())
                == TArray<int32>({ 0, 1, 2, 3 }));
    }

    return true;
}

bool FTextureChannelPackerCoreFormatsTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // 16-bit integer RGBA input (e.g. a 16-bit color PNG). Each channel stores its expected 8-bit
    // value in the high byte, which is all the conversion keeps; the low bytes are filler that must
    // be dropped. G uses the exact widening of an 8-bit image (v * 257), which must read back as v.
    auto Expected16 = [](int32 Channel, int32 i) -> uint8
    {
        switch (Channel)
        {
        case 0:  return (uint8)(i * 16);
        case 1:  return (uint8)(255 - i);
        case 2:  return (uint8)(i * 17);
        default: return (uint8)(200 - i * 8);
        }
    };
    TStrongObjectPtr<UTexture2D> Tex16(MakeTexture(TEXT("T_FormatTest_RGBA16"), TSF_RGBA16, [&Expected16](uint8* Data)
    {
        const uint16 LowBytes[4] = { 0xFF, 0x00, 0x00, 0x80 };
        uint16* Pixels = (uint16*)Data;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            for (int32 Channel = 0; Channel < 4; ++Channel)
            {
                const uint16 High = Expected16(Channel, i);
                const uint16 Low = Channel == 1 ? High : LowBytes[Channel];
                Pixels[i * 4 + Channel] = (uint16)((High << 8) | Low);
            }
        }
    }));

    // Half-float RGBA input (e.g. an EXR). The values are exact in half precision, so the 8-bit
    // result of trunc(clamp(v * 255)) is known exactly; B runs from -2 to 1.75 to cover the clamp
    // at both ends.
    auto HalfValue = [](int32 Channel, int32 i) -> float
    {
        switch (Channel)
        {
        case 0:  return i / 16.0f;
        case 1:  return 1.0f - i / 16.0f;
        case 2:  return (i - 8) / 4.0f;
        default: return 0.5f + i / 32.0f;
        }
    };
    auto ExpectedHalf = [](int32 Channel, int32 i) -> uint8
    {
        switch (Channel)
        {
        case 0:  return (uint8)((i * 255) / 16);
        case 1:  return (uint8)(((16 - i) * 255) / 16);
        case 2:  return (uint8)FMath::Clamp(((i - 8) * 255) / 4, 0, 255);
        default: return (uint8)(((16 + i) * 255) / 32);
        }
    };
    TStrongObjectPtr<UTexture2D> TexHalf(MakeTexture(TEXT("T_FormatTest_RGBA16F"), TSF_RGBA16F, [&HalfValue](uint8* Data)
    {
        FFloat16* Pixels = (FFloat16*)Data;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            for (int32 Channel = 0; Channel < 4; ++Channel)
            {
                Pixels[i * 4 + Channel] = FFloat16(HalfValue(Channel, i));
            }
        }
    }));

    // Pack: the source channel selection must follow the R, G, B, A order of both formats.
    FChannelPackerPackRequest Request;
    Request.Red.Texture = Tex16.Get();
    Request.Red.SourceChannel = EChannelPackerChannel::Red;
    Request.Green.Texture = Tex16.Get();
    Request.Green.SourceChannel = EChannelPackerChannel::Alpha;
    Request.Blue.Texture = TexHalf.Get();
    Request.Blue.SourceChannel = EChannelPackerChannel::Blue;
    Request.Alpha.Texture = TexHalf.Get();
    Request.Alpha.SourceChannel = EChannelPackerChannel::Green;
    Request.OutputPath = TestOutputPath;
    Request.OutputName = TEXT("T_FormatTest_Packed");
    Request.bSave = false;

    const FChannelPackerResult PackResult = Pack(Request);
    TestEqual(TEXT("Pack from RGBA16 and RGBA16F succeeds"), StatusToString(PackResult.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("Both formats are read without warnings"), PackResult.Warnings.Num(), 0);

    const FString PackedPath = FString(TestOutputPath) + TEXT("/T_FormatTest_Packed.T_FormatTest_Packed");
    TArray<FString> CreatedPaths = { PackedPath };

    const TArray<uint8> PackedBytes = ReadSourceBytes(FindOutput(PackedPath));
    TestEqual(TEXT("Packed texture holds TestSize x TestSize BGRA8 pixels"), PackedBytes.Num(), TestPixels * 4);
    if (PackedBytes.Num() == TestPixels * 4)
    {
        bool bAllMatch = true;
        for (int32 i = 0; i < TestPixels; ++i)
        {
            // BGRA8 layout: [B, G, R, A]
            bAllMatch &= PackedBytes[i * 4 + 2] == Expected16(0, i);    // R <- RGBA16 Red
            bAllMatch &= PackedBytes[i * 4 + 1] == Expected16(3, i);    // G <- RGBA16 Alpha
            bAllMatch &= PackedBytes[i * 4 + 0] == ExpectedHalf(2, i);  // B <- RGBA16F Blue
            bAllMatch &= PackedBytes[i * 4 + 3] == ExpectedHalf(1, i);  // A <- RGBA16F Green
        }
        TestTrue(TEXT("Packed pixels match the RGBA16 and RGBA16F inputs"), bAllMatch);
    }

    // Unpack: every channel of both formats comes out as a G8 asset with the expected values.
    struct FUnpackCase
    {
        const TCHAR* BaseName;
        UTexture2D* Source;
        TFunction<uint8(int32, int32)> Expected;
    };
    const FUnpackCase UnpackCases[] =
    {
        { TEXT("T_FormatTest_FromRGBA16"),  Tex16.Get(),   Expected16 },
        { TEXT("T_FormatTest_FromRGBA16F"), TexHalf.Get(), ExpectedHalf },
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
        TestEqual(*FString::Printf(TEXT("Unpack to %s succeeds"), Case.BaseName), StatusToString(UnpackResult.Status), FString(TEXT("Succeeded")));
        TestEqual(*FString::Printf(TEXT("Unpack to %s writes four outputs"), Case.BaseName), UnpackResult.OutputAssets.Num(), 4);

        for (int32 Channel = 0; Channel < 4; ++Channel)
        {
            const FString AssetName = FString::Printf(TEXT("%s_%s"), Case.BaseName, ChannelLetters[Channel]);
            const FString ObjectPath = FString::Printf(TEXT("%s/%s.%s"), TestOutputPath, *AssetName, *AssetName);
            CreatedPaths.Add(ObjectPath);

            const TArray<uint8> Bytes = ReadSourceBytes(FindOutput(ObjectPath));
            bool bAllMatch = Bytes.Num() == TestPixels;
            for (int32 i = 0; bAllMatch && i < TestPixels; ++i)
            {
                bAllMatch = Bytes[i] == Case.Expected(Channel, i);
            }
            TestTrue(*FString::Printf(TEXT("%s matches source channel %s"), *AssetName, ChannelLetters[Channel]), bAllMatch);
        }
    }

    ReleaseOutputs(CreatedPaths);
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
