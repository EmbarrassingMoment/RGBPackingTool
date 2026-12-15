// Copyright (c) 2026 EmbarrassingMoment.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TextureChannelPackerCore.h"
#include "TextureChannelPackerTestUtils.h"
#include "Curves/CurveFloat.h"
#include "Engine/Texture2D.h"
#include "Misc/ScopeExit.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * Output assets of the core pipeline: overwrite policies for pack and unpack, output naming,
 * compression settings, and how long unsaved outputs stay in memory. Uses tiny transient inputs
 * and never saves to disk.
 *
 * Run headless with "Automation RunTests TextureChannelPacker.Core" (see TextureChannelPackerCoreTest.cpp).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerOverwriteTest, "TextureChannelPacker.Core.Overwrite",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerNamingTest, "TextureChannelPacker.Core.Naming",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerCompressionTest, "TextureChannelPacker.Core.Compression",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerLifetimeTest, "TextureChannelPacker.Core.Lifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

using namespace TextureChannelPackerTests;

bool FTextureChannelPackerOverwriteTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // Two inputs whose four channels all vary, so every unpack writes four outputs.
    TStrongObjectPtr<UTexture2D> First(MakeBGRA8Texture(TEXT("T_OverwriteTest_First"), [](int32 i)
    {
        return FColor((uint8)(i * 4), (uint8)(i * 5), (uint8)(i * 6), (uint8)(i * 7));
    }));
    TStrongObjectPtr<UTexture2D> Second(MakeBGRA8Texture(TEXT("T_OverwriteTest_Second"), [](int32 i)
    {
        return FColor((uint8)(200 - i), (uint8)(190 - i), (uint8)(180 - i), (uint8)(170 - i));
    }));
    TArray<FString> CreatedPaths;

    // ---------------------------------------------------------
    // Pack
    // ---------------------------------------------------------
    FChannelPackerPackRequest Request;
    Request.Red.Texture = First.Get();
    Request.OutputPath = TestOutputPath;
    Request.OutputName = TEXT("T_OverwriteTest_Packed");
    Request.bSave = false;
    const FString PackedPath = MakeOutputObjectPath(Request.OutputName);
    CreatedPaths.Add(PackedPath);
    TestEqual(TEXT("First pack succeeds"), StatusToString(Pack(Request).Status), FString(TEXT("Succeeded")));

    // Overwrite replaces the asset in place with the new pixels.
    Request.Red.Texture = Second.Get();
    Request.OverwritePolicy = EChannelPackerOverwritePolicy::Overwrite;
    const FChannelPackerResult OverwriteResult = Pack(Request);
    TestEqual(TEXT("Pack with Overwrite succeeds"), StatusToString(OverwriteResult.Status), FString(TEXT("Succeeded")));
    TestTrue(TEXT("Pack with Overwrite reports the replaced asset"), OverwriteResult.OutputAssets.Num() == 1 && OverwriteResult.OutputAssets[0] == PackedPath);
    TestTrue(TEXT("The overwritten asset holds the new pixels"), BytesMatch(ReadSourceBytes(FindOutput(PackedPath)), TestPixels * 4,
        [](int32 Byte) -> uint8
        {
            switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
            {
            case 2:  return (uint8)(200 - Byte / 4);
            case 3:  return 255;
            default: return 0;
            }
        }));

    // The existence check runs before the dry run, so a dry run predicts the policy's outcome.
    Request.bDryRun = true;
    Request.OverwritePolicy = EChannelPackerOverwritePolicy::Fail;
    TestEqual(TEXT("Dry run with Fail reports the existing asset"), Pack(Request).ErrorCode, FString(TEXT("ErrorAssetExists")));
    Request.OverwritePolicy = EChannelPackerOverwritePolicy::Skip;
    TestEqual(TEXT("Dry run with Skip reports Skipped"), StatusToString(Pack(Request).Status), FString(TEXT("Skipped")));
    Request.OverwritePolicy = EChannelPackerOverwritePolicy::Overwrite;
    TestEqual(TEXT("Dry run with Overwrite reports DryRun"), StatusToString(Pack(Request).Status), FString(TEXT("DryRun")));
    Request.bDryRun = false;

    // An existing object of another class is never replaced, whatever the policy.
    const FString CurveName = TEXT("T_OverwriteTest_NotATexture");
    const FString CurvePath = MakeOutputObjectPath(CurveName);
    UPackage* CurvePackage = CreatePackage(*MakePackageName(TestOutputPath, CurveName));
    NewObject<UCurveFloat>(CurvePackage, FName(*CurveName), RF_Public | RF_Standalone | RF_Transient);
    CreatedPaths.Add(CurvePath);
    {
        FChannelPackerPackRequest Mismatch = Request;
        Mismatch.OutputName = CurveName;
        Mismatch.OverwritePolicy = EChannelPackerOverwritePolicy::Fail;
        TestEqual(TEXT("Fail: an object of another class counts as existing"), Pack(Mismatch).ErrorCode, FString(TEXT("ErrorAssetExists")));
        Mismatch.OverwritePolicy = EChannelPackerOverwritePolicy::Overwrite;
        TestEqual(TEXT("Overwrite: an object of another class is not replaced"), Pack(Mismatch).ErrorCode, FString(TEXT("ErrorAssetTypeMismatch")));
        TestNotNull(TEXT("The object of another class is kept"), FindObject<UCurveFloat>(nullptr, *CurvePath));
    }

    // ---------------------------------------------------------
    // Unpack
    // ---------------------------------------------------------
    auto MakeUnpack = [](UTexture2D* Source, const TCHAR* BaseName, EChannelPackerOverwritePolicy Policy)
    {
        FChannelPackerUnpackRequest UnpackRequest;
        UnpackRequest.Source = Source;
        UnpackRequest.OutputPath = TestOutputPath;
        UnpackRequest.BaseName = BaseName;
        UnpackRequest.OverwritePolicy = Policy;
        UnpackRequest.bSave = false;
        return UnpackRequest;
    };
    const TCHAR* const ChannelLetters[4] = { TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A") };

    TArray<FString> UnpackedPaths;
    TArray<FString> PartialPaths;
    for (const TCHAR* Letter : ChannelLetters)
    {
        UnpackedPaths.Add(MakeOutputObjectPath(FString::Printf(TEXT("T_OverwriteTest_Unpacked_%s"), Letter)));
        PartialPaths.Add(MakeOutputObjectPath(FString::Printf(TEXT("T_OverwriteTest_Partial_%s"), Letter)));
    }
    CreatedPaths.Append(UnpackedPaths);
    CreatedPaths.Append(PartialPaths);

    const FChannelPackerResult FirstUnpack = Unpack(MakeUnpack(First.Get(), TEXT("T_OverwriteTest_Unpacked"), EChannelPackerOverwritePolicy::Fail));
    TestEqual(TEXT("First unpack succeeds"), StatusToString(FirstUnpack.Status), FString(TEXT("Succeeded")));
    TestTrue(TEXT("First unpack lists its four outputs in R, G, B, A order"), FirstUnpack.OutputAssets == UnpackedPaths);

    const FChannelPackerResult UnpackFail = Unpack(MakeUnpack(First.Get(), TEXT("T_OverwriteTest_Unpacked"), EChannelPackerOverwritePolicy::Fail));
    TestEqual(TEXT("Unpack with Fail reports the existing outputs"), UnpackFail.ErrorCode, FString(TEXT("ErrorAssetExists")));
    TestEqual(TEXT("A failed unpack reports no outputs"), UnpackFail.OutputAssets.Num(), 0);

    const FChannelPackerResult UnpackSkip = Unpack(MakeUnpack(First.Get(), TEXT("T_OverwriteTest_Unpacked"), EChannelPackerOverwritePolicy::Skip));
    TestEqual(TEXT("Unpack with Skip reports Skipped"), StatusToString(UnpackSkip.Status), FString(TEXT("Skipped")));
    TestTrue(TEXT("A skipped unpack lists the outputs it targets"), UnpackSkip.OutputAssets == UnpackedPaths);

    const FChannelPackerResult UnpackOverwrite = Unpack(MakeUnpack(Second.Get(), TEXT("T_OverwriteTest_Unpacked"), EChannelPackerOverwritePolicy::Overwrite));
    TestEqual(TEXT("Unpack with Overwrite succeeds"), StatusToString(UnpackOverwrite.Status), FString(TEXT("Succeeded")));
    for (int32 Channel = 0; Channel < 4; ++Channel)
    {
        TestTrue(FString::Printf(TEXT("Overwritten %s output holds the new channel"), ChannelLetters[Channel]),
            BytesMatch(ReadSourceBytes(FindOutput(UnpackedPaths[Channel])), TestPixels, [Channel](int32 i) { return (uint8)(200 - Channel * 10 - i); }));
    }

    // Skip applies to the request as a whole: if any output exists, none is written.
    FChannelPackerUnpackRequest RedOnly = MakeUnpack(First.Get(), TEXT("T_OverwriteTest_Partial"), EChannelPackerOverwritePolicy::Fail);
    RedOnly.bExportGreen = RedOnly.bExportBlue = RedOnly.bExportAlpha = false;
    TestEqual(TEXT("Unpacking only R succeeds"), StatusToString(Unpack(RedOnly).Status), FString(TEXT("Succeeded")));

    const FChannelPackerResult PartialSkip = Unpack(MakeUnpack(First.Get(), TEXT("T_OverwriteTest_Partial"), EChannelPackerOverwritePolicy::Skip));
    TestEqual(TEXT("Skip with one existing output skips the whole request"), StatusToString(PartialSkip.Status), FString(TEXT("Skipped")));
    TestNull(TEXT("A skipped request writes none of its outputs"), FindOutput(PartialPaths[1]));

    ReleaseOutputs(CreatedPaths);
    return true;
}

bool FTextureChannelPackerNamingTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // A source whose name ends with a preset suffix. Pack creates it, so its name is exact.
    // R and G vary; B (0) and A (255) are uniform.
    TStrongObjectPtr<UTexture2D> Input(MakeBGRA8Texture(TEXT("T_NamingTest_Input"), [](int32 i) { return FColor((uint8)(i * 9), (uint8)(i * 3), 0, 255); }));
    FChannelPackerPackRequest PackRequest;
    PackRequest.Red.Texture = Input.Get();
    PackRequest.Green.Texture = Input.Get();
    PackRequest.Green.SourceChannel = EChannelPackerChannel::Green;
    PackRequest.OutputPath = TestOutputPath;
    PackRequest.OutputName = TEXT("T_NamingTest_Rock_ORM");
    PackRequest.bSave = false;
    const FString SourcePath = MakeOutputObjectPath(PackRequest.OutputName);
    TestEqual(TEXT("Source pack succeeds"), StatusToString(Pack(PackRequest).Status), FString(TEXT("Succeeded")));

    UTexture2D* Source = FindOutput(SourcePath);
    if (!TestNotNull(TEXT("Source texture exists"), Source))
    {
        ReleaseOutputs({ SourcePath });
        return false;
    }

    auto MakeDryRun = [Source]()
    {
        FChannelPackerUnpackRequest Request;
        Request.Source = Source;
        Request.OutputPath = TestOutputPath;
        Request.bDryRun = true;
        return Request;
    };
    auto JoinPaths = [](std::initializer_list<const TCHAR*> AssetNames)
    {
        TArray<FString> Paths;
        for (const TCHAR* AssetName : AssetNames)
        {
            Paths.Add(MakeOutputObjectPath(AssetName));
        }
        return FString::Join(Paths, TEXT(","));
    };

    // An empty base name is derived from the source: the known packed suffix is stripped.
    {
        const FChannelPackerResult Result = Unpack(MakeDryRun());
        TestEqual(TEXT("Auto base name drops the preset suffix"), FString::Join(Result.OutputAssets, TEXT(",")),
            JoinPaths({ TEXT("T_NamingTest_Rock_R"), TEXT("T_NamingTest_Rock_G") }));
        TestTrue(TEXT("Unpack reports the source size"), Result.Width == TestSize && Result.Height == TestSize);
    }

    // Custom suffixes; an empty suffix falls back to the channel letter, and a trailing slash
    // on the output path is accepted.
    {
        FChannelPackerUnpackRequest Request = MakeDryRun();
        Request.OutputPath = FString(TestOutputPath) + TEXT("/");
        Request.SuffixRed = TEXT("_Mask");
        Request.SuffixGreen.Empty();
        TestEqual(TEXT("Custom and fallback suffixes"), FString::Join(Unpack(Request).OutputAssets, TEXT(",")),
            JoinPaths({ TEXT("T_NamingTest_Rock_Mask"), TEXT("T_NamingTest_Rock_G") }));
    }

    // Two requested channels may not share a name; a clash with an unrequested channel is fine.
    {
        FChannelPackerUnpackRequest Request = MakeDryRun();
        Request.SuffixRed = TEXT("_Same");
        Request.SuffixGreen = TEXT("_Same");
        TestEqual(TEXT("Duplicate output names are rejected"), Unpack(Request).ErrorCode, FString(TEXT("ErrorDuplicateOutputNames")));

        Request.bExportGreen = false;
        TestEqual(TEXT("A duplicate on an unrequested channel is ignored"), StatusToString(Unpack(Request).Status), FString(TEXT("DryRun")));
    }

    // Invalid names and missing sources.
    {
        FChannelPackerUnpackRequest Request = MakeDryRun();
        Request.SuffixRed = TEXT(" Bad");
        TestEqual(TEXT("A suffix that makes an invalid name is rejected"), Unpack(Request).ErrorCode, FString(TEXT("ErrorInvalidOutputName")));

        Request = MakeDryRun();
        Request.OutputPath = TEXT("NotAContentPath");
        TestEqual(TEXT("Unpack output path must be a content path"), Unpack(Request).ErrorCode, FString(TEXT("ErrorInvalidOutputPath")));

        Request = MakeDryRun();
        Request.Source = TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Game/TCPCoreTest/DoesNotExist/T_Missing.T_Missing")));
        TestEqual(TEXT("A missing unpack source"), Unpack(Request).ErrorCode, FString(TEXT("ErrorInputNotFound")));
    }

    // Naming helpers: more of the rules the editor tool and the headless API share.
    TestEqual(TEXT("Packed name trims the underscore the common prefix ends with"), MakePackedAssetName({ TEXT("T_Rock_A"), TEXT("T_Rock_B") }, TEXT("_ORM")), FString(TEXT("T_Rock_ORM")));
    TestEqual(TEXT("A common prefix under 3 characters falls back to the first name"), MakePackedAssetName({ TEXT("AO_Rock"), TEXT("Ab_Rock") }, TEXT("_MRA")), FString(TEXT("T_AO_Rock_MRA")));
    TestTrue(TEXT("No input names give no name"), MakePackedAssetName(TArray<FString>(), TEXT("_ORM")).IsEmpty());
    TestEqual(TEXT("Unpack base strips the longest matching suffix"), MakeUnpackBaseName(TEXT("T_Rock_Packed"), { TEXT("ed"), TEXT("_Packed") }), FString(TEXT("T_Rock")));
    TestEqual(TEXT("Unpack base keeps a name without a known suffix"), MakeUnpackBaseName(TEXT("T_Rock_Mask"), { TEXT("_ORM") }), FString(TEXT("T_Rock_Mask")));
    TestEqual(TEXT("Unpack base does not strip the whole name"), MakeUnpackBaseName(TEXT("ORM"), { TEXT("ORM") }), FString(TEXT("T_ORM")));
    TestEqual(TEXT("Unpack base trims trailing underscores"), MakeUnpackBaseName(TEXT("T_Rock__ORM"), { TEXT("_ORM") }), FString(TEXT("T_Rock")));
    TestTrue(TEXT("The longest matching slot suffix wins"),
        AssignNamesToPackSlots({ TEXT("T_Rock_A") }, { TEXT("_A"), TEXT("Rock_A"), TEXT(""), TEXT("") })
            == TArray<int32>({ INDEX_NONE, 0, INDEX_NONE, INDEX_NONE }));
    TestTrue(TEXT("Empty slot suffixes never match"),
        AssignNamesToPackSlots({ TEXT("T_X") }, { TEXT(""), TEXT("_X") })
            == TArray<int32>({ INDEX_NONE, 0, INDEX_NONE, INDEX_NONE }));

    ReleaseOutputs({ SourcePath });
    return true;
}

bool FTextureChannelPackerCompressionTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // The options, in UI order.
    const TArray<FCompressionOption> Options = GetCompressionOptions();
    if (TestEqual(TEXT("Three compression options"), Options.Num(), 3))
    {
        const TCHAR* const ExpectedNames[3] = { TEXT("Masks"), TEXT("Grayscale"), TEXT("Default") };
        const TextureCompressionSettings ExpectedSettings[3] = { TC_Masks, TC_Grayscale, TC_Default };
        for (int32 Index = 0; Index < 3; ++Index)
        {
            TestTrue(FString::Printf(TEXT("Option %d is %s"), Index, ExpectedNames[Index]), Options[Index].InternalName.Equals(ExpectedNames[Index], ESearchCase::CaseSensitive));
            TestEqual(FString::Printf(TEXT("%s maps to its compression setting"), ExpectedNames[Index]), (int32)Options[Index].CompressionSetting, (int32)ExpectedSettings[Index]);
        }
    }

    // Lookup ignores case and surrounding spaces; a failed lookup leaves the setting alone.
    TextureCompressionSettings Setting = TC_Default;
    TestTrue(TEXT("\"masks\" is found"), FindCompressionSetting(TEXT("masks"), Setting) && Setting == TC_Masks);
    TestTrue(TEXT("\" Grayscale \" is found"), FindCompressionSetting(TEXT(" Grayscale "), Setting) && Setting == TC_Grayscale);
    TestTrue(TEXT("\"DEFAULT\" is found"), FindCompressionSetting(TEXT("DEFAULT"), Setting) && Setting == TC_Default);
    Setting = TC_Masks;
    TestFalse(TEXT("\"BC7\" is not an option"), FindCompressionSetting(TEXT("BC7"), Setting));
    TestEqual(TEXT("A failed lookup leaves the setting unchanged"), (int32)Setting, (int32)TC_Masks);

    // Pack applies the option; the output stays linear (sRGB off) even with Default. The engine
    // turns sRGB off by itself for Masks only, so these two options check the packer's own setting.
    TStrongObjectPtr<UTexture2D> Input(MakeBGRA8Texture(TEXT("T_CompressionTest_Input"), [](int32 i) { return FColor((uint8)(i * 16), 0, 0, 255); }));
    struct FCompressionCase
    {
        const TCHAR* Option;
        const TCHAR* OutputName;
        TextureCompressionSettings Expected;
    };
    const FCompressionCase Cases[] =
    {
        { TEXT("grayscale"), TEXT("T_CompressionTest_Grayscale"), TC_Grayscale },
        { TEXT("Default"),   TEXT("T_CompressionTest_Default"),   TC_Default },
    };

    TArray<FString> CreatedPaths;
    for (const FCompressionCase& Case : Cases)
    {
        FChannelPackerPackRequest Request;
        Request.Red.Texture = Input.Get();
        Request.Compression = Case.Option;
        Request.OutputPath = TestOutputPath;
        Request.OutputName = Case.OutputName;
        Request.bSave = false;
        TestEqual(FString::Printf(TEXT("Pack with \"%s\" succeeds"), Case.Option), StatusToString(Pack(Request).Status), FString(TEXT("Succeeded")));

        const FString ObjectPath = MakeOutputObjectPath(Case.OutputName);
        CreatedPaths.Add(ObjectPath);
        UTexture2D* Output = FindOutput(ObjectPath);
        if (TestNotNull(FString::Printf(TEXT("%s exists"), Case.OutputName), Output))
        {
            TestEqual(FString::Printf(TEXT("%s uses the requested compression"), Case.OutputName), (int32)Output->CompressionSettings, (int32)Case.Expected);
            TestFalse(FString::Printf(TEXT("%s is linear"), Case.OutputName), (bool)Output->SRGB);
        }
    }

    ReleaseOutputs(CreatedPaths);
    return true;
}

bool FTextureChannelPackerLifetimeTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // Every channel varies, so the unpack writes four outputs.
    TStrongObjectPtr<UTexture2D> Input(MakeBGRA8Texture(TEXT("T_LifetimeTest_Input"), [](int32 i)
    {
        return FColor((uint8)(i * 4), (uint8)(i * 5), (uint8)(i * 6), (uint8)(i * 7));
    }));

    // The tool window does not save (bSave = false), and neither do these requests.
    FChannelPackerPackRequest PackRequest;
    PackRequest.Red.Texture = Input.Get();
    PackRequest.OutputPath = TestOutputPath;
    PackRequest.OutputName = TEXT("T_LifetimeTest_Packed");
    PackRequest.bSave = false;
    const FChannelPackerResult PackResult = Pack(PackRequest);

    FChannelPackerUnpackRequest UnpackRequest;
    UnpackRequest.Source = Input.Get();
    UnpackRequest.OutputPath = TestOutputPath;
    UnpackRequest.BaseName = TEXT("T_LifetimeTest_Unpacked");
    UnpackRequest.bSave = false;
    const FChannelPackerResult UnpackResult = Unpack(UnpackRequest);

    TArray<FString> OutputPaths = PackResult.OutputAssets;
    OutputPaths.Append(UnpackResult.OutputAssets);
    ON_SCOPE_EXIT
    {
        ReleaseOutputs(OutputPaths);
    };
    TestEqual(TEXT("Pack succeeds"), StatusToString(PackResult.Status), FString(TEXT("Succeeded")));
    TestEqual(TEXT("Unpack succeeds"), StatusToString(UnpackResult.Status), FString(TEXT("Succeeded")));
    if (!TestEqual(TEXT("Pack and unpack write five outputs"), OutputPaths.Num(), 5))
    {
        return false;
    }

    // An output in the root set would stay in memory for the rest of the session, even after the
    // asset is deleted.
    TArray<TWeakObjectPtr<UTexture2D>> Outputs;
    for (const FString& Path : OutputPaths)
    {
        UTexture2D* Output = FindOutput(Path);
        if (TestNotNull(FString::Printf(TEXT("%s exists"), *Path), Output))
        {
            TestFalse(FString::Printf(TEXT("%s is not in the root set"), *Path), Output->IsRooted());
        }
        Outputs.Add(Output);
    }

    // RF_Standalone keeps an unsaved asset through the editor's garbage collection (whose keep flag is RF_Standalone).
    FTextureCompilingManager::Get().FinishAllCompilation();
    CollectGarbage(RF_Standalone);
    for (int32 Index = 0; Index < Outputs.Num(); ++Index)
    {
        TestTrue(FString::Printf(TEXT("%s survives garbage collection"), *OutputPaths[Index]), Outputs[Index].IsValid());
    }

    // Deleting an asset in the Content Browser clears RF_Standalone and RF_Public and collects
    // garbage; that has to free the outputs.
    for (const TWeakObjectPtr<UTexture2D>& Output : Outputs)
    {
        if (Output.IsValid())
        {
            Output->ClearFlags(RF_Standalone | RF_Public);
        }
    }
    CollectGarbage(RF_Standalone);
    for (int32 Index = 0; Index < Outputs.Num(); ++Index)
    {
        TestFalse(FString::Printf(TEXT("%s is freed once deleted"), *OutputPaths[Index]), Outputs[Index].IsValid());
    }

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
