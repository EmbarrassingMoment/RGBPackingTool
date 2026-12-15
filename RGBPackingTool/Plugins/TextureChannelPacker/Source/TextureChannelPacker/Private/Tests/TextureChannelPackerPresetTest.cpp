// Copyright (c) 2026 EmbarrassingMoment.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TextureChannelPackerCore.h"
#include "TextureChannelPackerLibrary.h"
#include "TextureChannelPackerTestUtils.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Presets (built-in, user preset files, JSON, applying them to requests) and the function
 * library that exposes them to Blueprint and Python.
 *
 * The user-preset check writes one preset file to Saved/TextureChannelPacker/Presets and deletes
 * it again; it stops without writing if a file with that name already exists.
 *
 * Run headless with "Automation RunTests TextureChannelPacker" (see TextureChannelPackerCoreTest.cpp).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerPresetsTest, "TextureChannelPacker.Core.Presets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerLibraryTest, "TextureChannelPacker.Library",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

using namespace TextureChannelPackerTests;

namespace
{
    /** "_R,_G,_B,_A": the four unpack suffixes of a request, for one comparison. */
    FString JoinUnpackSuffixes(const FChannelPackerUnpackRequest& Request)
    {
        return FString::Printf(TEXT("%s,%s,%s,%s"), *Request.SuffixRed, *Request.SuffixGreen, *Request.SuffixBlue, *Request.SuffixAlpha);
    }

    /** A preset with every field set away from its default. */
    FChannelPackerPreset MakeNonDefaultPreset()
    {
        FChannelPackerPreset Preset;
        Preset.PresetName = TEXT("TCPAutomationTest_NonDefault");
        Preset.RedLabelEn = TEXT("Height");
        Preset.RedLabelJa = TEXT("高さ");
        Preset.GreenLabelEn = TEXT("Mask");
        Preset.GreenLabelJa = TEXT("マスク");
        Preset.BlueLabelEn = TEXT("Cavity");
        Preset.BlueLabelJa = TEXT("キャビティ");
        Preset.AlphaLabelEn = TEXT("Opacity");
        Preset.AlphaLabelJa = TEXT("不透明度");
        Preset.FileNameSuffix = TEXT("_TCPAutoTest");
        Preset.DefaultCompressionName = TEXT("Grayscale");
        Preset.bDefaultInvertR = false;
        Preset.bDefaultInvertG = true;
        Preset.bDefaultInvertB = false;
        Preset.bDefaultInvertA = true;
        Preset.DefaultSourceChannelR = ESourceChannel::Green;
        Preset.DefaultSourceChannelG = ESourceChannel::Red;
        Preset.DefaultSourceChannelB = ESourceChannel::Blue;
        Preset.DefaultSourceChannelA = ESourceChannel::Alpha;
        Preset.UnpackSuffixR = TEXT("_Height");
        Preset.UnpackSuffixG = TEXT("_Mask");
        Preset.UnpackSuffixB = TEXT("_Cavity");
        Preset.UnpackSuffixA = TEXT("_Opacity");
        return Preset;
    }
}

bool FTextureChannelPackerPresetsTest::RunTest(const FString& Parameters)
{
    using namespace TextureChannelPackerCore;

    // ---------------------------------------------------------
    // Built-in presets, in UI order
    // ---------------------------------------------------------
    struct FExpectedPreset
    {
        const TCHAR* Name;
        const TCHAR* FileNameSuffix;
        const TCHAR* UnpackSuffixes;
    };
    const FExpectedPreset ExpectedPresets[] =
    {
        { TEXT("Custom"), TEXT("_Packed"), TEXT("_R,_G,_B,_A") },
        { TEXT("ORM"),    TEXT("_ORM"),    TEXT("_AO,_Roughness,_Metallic,_A") },
        { TEXT("MRA"),    TEXT("_MRA"),    TEXT("_Metallic,_Roughness,_AO,_A") },
    };

    const TArray<FChannelPackerPreset> BuiltIn = GetBuiltInPresets();
    if (TestEqual(TEXT("Three built-in presets"), BuiltIn.Num(), 3))
    {
        for (int32 Index = 0; Index < 3; ++Index)
        {
            const FChannelPackerPreset& Preset = BuiltIn[Index];
            const FExpectedPreset& Expected = ExpectedPresets[Index];
            TestTrue(FString::Printf(TEXT("Built-in preset %d is %s"), Index, Expected.Name), Preset.PresetName.Equals(Expected.Name, ESearchCase::CaseSensitive));
            TestTrue(FString::Printf(TEXT("%s is marked built-in"), Expected.Name), Preset.bIsBuiltIn);
            TestTrue(FString::Printf(TEXT("%s file name suffix"), Expected.Name), Preset.FileNameSuffix.Equals(Expected.FileNameSuffix, ESearchCase::CaseSensitive));
            TestEqual(FString::Printf(TEXT("%s compression"), Expected.Name), Preset.DefaultCompressionName, FString(TEXT("Masks")));

            FChannelPackerUnpackRequest UnpackRequest;
            ApplyPresetToUnpackRequest(Preset, UnpackRequest);
            TestTrue(FString::Printf(TEXT("%s unpack suffixes"), Expected.Name), JoinUnpackSuffixes(UnpackRequest).Equals(Expected.UnpackSuffixes, ESearchCase::CaseSensitive));
        }
    }

    // Built-ins come first, so a lookup prefers them over a user preset with the same name.
    const TArray<FChannelPackerPreset> All = GetAllPresets();
    TestTrue(TEXT("All presets start with the built-ins"),
        All.Num() >= 3 && All[0].PresetName == TEXT("Custom") && All[1].PresetName == TEXT("ORM") && All[2].PresetName == TEXT("MRA"));

    // Lookup ignores case and surrounding spaces, and returns the preset's own name.
    FChannelPackerPreset Found;
    TestTrue(TEXT("\" orm \" finds ORM"), FindPreset(TEXT(" orm "), Found) && Found.PresetName.Equals(TEXT("ORM"), ESearchCase::CaseSensitive));
    TestFalse(TEXT("An unknown name finds nothing"), FindPreset(TEXT("TCPAutomationTest_NoSuchPreset"), Found));

    // Known packed suffixes: every preset's suffix once, longest first.
    {
        const TArray<FString> Suffixes = GetKnownPackedSuffixes();
        TestTrue(TEXT("The built-in suffixes are known"),
            Suffixes.Contains(TEXT("_Packed")) && Suffixes.Contains(TEXT("_ORM")) && Suffixes.Contains(TEXT("_MRA")));

        bool bLongestFirst = true;
        TSet<FString> Seen;
        bool bUnique = true;
        for (int32 Index = 0; Index < Suffixes.Num(); ++Index)
        {
            bLongestFirst &= Index == 0 || Suffixes[Index - 1].Len() >= Suffixes[Index].Len();
            bool bAlreadySeen = false;
            Seen.Add(Suffixes[Index], &bAlreadySeen);
            bUnique &= !bAlreadySeen;
            TestFalse(TEXT("No known suffix is empty"), Suffixes[Index].IsEmpty());
        }
        TestTrue(TEXT("Known suffixes are sorted longest first"), bLongestFirst);
        TestTrue(TEXT("Each known suffix is listed once"), bUnique);
    }

    // ---------------------------------------------------------
    // Applying a preset to requests
    // ---------------------------------------------------------
    const FChannelPackerPreset Custom = MakeNonDefaultPreset();
    {
        FChannelPackerPackRequest Request;
        Request.Blue.bInvert = true; // The preset's value (false) replaces it.
        ApplyPresetToPackRequest(Custom, Request);
        TestEqual(TEXT("Preset suffix is applied"), Request.FileNameSuffix, Custom.FileNameSuffix);
        TestEqual(TEXT("Preset compression is applied"), Request.Compression, Custom.DefaultCompressionName);
        TestTrue(TEXT("Preset source channels are applied"),
            Request.Red.SourceChannel == ESourceChannel::Green && Request.Green.SourceChannel == ESourceChannel::Red
            && Request.Blue.SourceChannel == ESourceChannel::Blue && Request.Alpha.SourceChannel == ESourceChannel::Alpha);
        TestTrue(TEXT("Preset invert flags are applied"),
            !Request.Red.bInvert && Request.Green.bInvert && !Request.Blue.bInvert && Request.Alpha.bInvert);

        FChannelPackerPreset NoCompression = Custom;
        NoCompression.DefaultCompressionName.Empty();
        ApplyPresetToPackRequest(NoCompression, Request);
        TestEqual(TEXT("A preset without a compression name falls back to Masks"), Request.Compression, FString(TEXT("Masks")));
    }
    {
        FChannelPackerUnpackRequest Request;
        ApplyPresetToUnpackRequest(Custom, Request);
        TestEqual(TEXT("Preset unpack suffixes are applied"), JoinUnpackSuffixes(Request), FString(TEXT("_Height,_Mask,_Cavity,_Opacity")));
    }

    // ---------------------------------------------------------
    // JSON (the user preset file format)
    // ---------------------------------------------------------
    {
        FChannelPackerPreset Source = Custom;
        Source.bIsBuiltIn = true;
        const FChannelPackerPreset Loaded = FChannelPackerPreset::FromJson(Source.ToJson());

        TestFalse(TEXT("A preset loaded from JSON is never built-in"), Loaded.bIsBuiltIn);
        TestEqual(TEXT("JSON keeps the name"), Loaded.PresetName, Source.PresetName);
        TestTrue(TEXT("JSON keeps the labels"),
            Loaded.RedLabelEn == Source.RedLabelEn && Loaded.RedLabelJa == Source.RedLabelJa
            && Loaded.GreenLabelEn == Source.GreenLabelEn && Loaded.GreenLabelJa == Source.GreenLabelJa
            && Loaded.BlueLabelEn == Source.BlueLabelEn && Loaded.BlueLabelJa == Source.BlueLabelJa
            && Loaded.AlphaLabelEn == Source.AlphaLabelEn && Loaded.AlphaLabelJa == Source.AlphaLabelJa);
        TestEqual(TEXT("JSON keeps the file name suffix"), Loaded.FileNameSuffix, Source.FileNameSuffix);
        TestEqual(TEXT("JSON keeps the compression"), Loaded.DefaultCompressionName, Source.DefaultCompressionName);
        TestTrue(TEXT("JSON keeps the invert flags"),
            Loaded.bDefaultInvertR == Source.bDefaultInvertR && Loaded.bDefaultInvertG == Source.bDefaultInvertG
            && Loaded.bDefaultInvertB == Source.bDefaultInvertB && Loaded.bDefaultInvertA == Source.bDefaultInvertA);
        TestTrue(TEXT("JSON keeps the source channels"),
            Loaded.DefaultSourceChannelR == Source.DefaultSourceChannelR && Loaded.DefaultSourceChannelG == Source.DefaultSourceChannelG
            && Loaded.DefaultSourceChannelB == Source.DefaultSourceChannelB && Loaded.DefaultSourceChannelA == Source.DefaultSourceChannelA);
        TestTrue(TEXT("JSON keeps the unpack suffixes"),
            Loaded.UnpackSuffixR == Source.UnpackSuffixR && Loaded.UnpackSuffixG == Source.UnpackSuffixG
            && Loaded.UnpackSuffixB == Source.UnpackSuffixB && Loaded.UnpackSuffixA == Source.UnpackSuffixA);
    }
    {
        // Preset files written before v1.6.0 lack the source channels, and before v1.8.0 the
        // unpack suffixes: those fields load with their defaults.
        TSharedPtr<FJsonObject> Json = Custom.ToJson();
        const TCHAR* const OptionalFields[] =
        {
            TEXT("DefaultSourceChannelR"), TEXT("DefaultSourceChannelG"), TEXT("DefaultSourceChannelB"), TEXT("DefaultSourceChannelA"),
            TEXT("UnpackSuffixR"), TEXT("UnpackSuffixG"), TEXT("UnpackSuffixB"), TEXT("UnpackSuffixA"),
        };
        for (const TCHAR* Field : OptionalFields)
        {
            Json->RemoveField(Field);
        }

        const FChannelPackerPreset Loaded = FChannelPackerPreset::FromJson(Json);
        TestTrue(TEXT("Missing source channels default to Red"),
            Loaded.DefaultSourceChannelR == ESourceChannel::Red && Loaded.DefaultSourceChannelG == ESourceChannel::Red
            && Loaded.DefaultSourceChannelB == ESourceChannel::Red && Loaded.DefaultSourceChannelA == ESourceChannel::Red);
        TestTrue(TEXT("Missing unpack suffixes default to _R/_G/_B/_A"),
            Loaded.UnpackSuffixR == TEXT("_R") && Loaded.UnpackSuffixG == TEXT("_G")
            && Loaded.UnpackSuffixB == TEXT("_B") && Loaded.UnpackSuffixA == TEXT("_A"));
        TestEqual(TEXT("The other fields still load"), Loaded.FileNameSuffix, Custom.FileNameSuffix);
    }

    // ---------------------------------------------------------
    // User preset files
    // ---------------------------------------------------------
    // The name holds a '/', which the file name replaces while the preset keeps its name.
    FChannelPackerPreset User = Custom;
    User.PresetName = TEXT("TCPAutomationTest/User");
    const FString FilePath = FPaths::ProjectSavedDir() / TEXT("TextureChannelPacker") / TEXT("Presets") / TEXT("TCPAutomationTest_User.json");
    if (IFileManager::Get().FileExists(*FilePath))
    {
        AddError(FString::Printf(TEXT("%s already exists. Remove it and run the test again."), *FilePath));
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*FilePath);
    };

    TestTrue(TEXT("SaveUserPreset succeeds"), SaveUserPreset(User));
    TestTrue(TEXT("The file name replaces characters that file names cannot hold"), IFileManager::Get().FileExists(*FilePath));
    TestTrue(TEXT("LoadUserPresets returns the preset under its own name"),
        LoadUserPresets().ContainsByPredicate([](const FChannelPackerPreset& Preset) { return Preset.PresetName.Equals(TEXT("TCPAutomationTest/User"), ESearchCase::CaseSensitive); }));

    FChannelPackerPreset FoundUser;
    TestTrue(TEXT("FindPreset finds the user preset (case-insensitive)"),
        FindPreset(TEXT("tcpautomationtest/user"), FoundUser) && FoundUser.FileNameSuffix == User.FileNameSuffix && !FoundUser.bIsBuiltIn);
    TestTrue(TEXT("Its suffix becomes a known packed suffix"), GetKnownPackedSuffixes().Contains(User.FileNameSuffix));

    // Saving again under the same name replaces the file.
    User.FileNameSuffix = TEXT("_TCPAutoTest2");
    TestTrue(TEXT("Saving again succeeds"), SaveUserPreset(User));
    TestTrue(TEXT("Saving again replaces the preset"), FindPreset(User.PresetName, FoundUser) && FoundUser.FileNameSuffix == TEXT("_TCPAutoTest2"));

    TestTrue(TEXT("DeleteUserPreset removes the file"), DeleteUserPreset(User.PresetName));
    TestFalse(TEXT("The file is gone"), IFileManager::Get().FileExists(*FilePath));
    TestFalse(TEXT("A deleted preset is no longer found"), FindPreset(User.PresetName, FoundUser));

    return true;
}

bool FTextureChannelPackerLibraryTest::RunTest(const FString& Parameters)
{
    // Preset helpers start from a default request, then apply the preset.
    {
        FChannelPackerPackRequest Request;
        Request.OutputName = TEXT("T_Leftover");
        TestTrue(TEXT("MakePackRequestFromPreset finds \"mra\""), UTextureChannelPackerLibrary::MakePackRequestFromPreset(TEXT("mra"), Request));
        TestEqual(TEXT("MakePackRequestFromPreset applies the preset"), Request.FileNameSuffix, FString(TEXT("_MRA")));
        TestTrue(TEXT("MakePackRequestFromPreset resets the other fields"), Request.OutputName.IsEmpty());

        Request.OutputName = TEXT("T_Leftover");
        Request.Compression = TEXT("Default");
        TestFalse(TEXT("MakePackRequestFromPreset returns false for an unknown preset"),
            UTextureChannelPackerLibrary::MakePackRequestFromPreset(TEXT("TCPAutomationTest_NoSuchPreset"), Request));
        const FChannelPackerPackRequest Defaults;
        TestTrue(TEXT("An unknown preset leaves a default request"),
            Request.OutputName == Defaults.OutputName && Request.Compression == Defaults.Compression
            && Request.FileNameSuffix == Defaults.FileNameSuffix && Request.OutputPath == Defaults.OutputPath);
    }
    {
        FChannelPackerUnpackRequest Request;
        Request.BaseName = TEXT("T_Leftover");
        TestTrue(TEXT("MakeUnpackRequestFromPreset finds \"ORM\""), UTextureChannelPackerLibrary::MakeUnpackRequestFromPreset(TEXT("ORM"), Request));
        TestEqual(TEXT("MakeUnpackRequestFromPreset applies the suffixes"), JoinUnpackSuffixes(Request), FString(TEXT("_AO,_Roughness,_Metallic,_A")));
        TestTrue(TEXT("MakeUnpackRequestFromPreset resets the other fields"), Request.BaseName.IsEmpty());

        TestFalse(TEXT("MakeUnpackRequestFromPreset returns false for an unknown preset"),
            UTextureChannelPackerLibrary::MakeUnpackRequestFromPreset(TEXT("TCPAutomationTest_NoSuchPreset"), Request));
        TestEqual(TEXT("An unknown preset leaves the default suffixes"), JoinUnpackSuffixes(Request), FString(TEXT("_R,_G,_B,_A")));
    }

    const TArray<FString> Names = UTextureChannelPackerLibrary::GetPresetNames();
    TestTrue(TEXT("GetPresetNames lists the built-ins first"),
        Names.Num() >= 3 && Names[0] == TEXT("Custom") && Names[1] == TEXT("ORM") && Names[2] == TEXT("MRA"));

    // PackTextures / UnpackTexture run the core pipeline (dry runs: nothing is created; bSave is
    // off as well, so a broken dry run cannot write to disk).
    TStrongObjectPtr<UTexture2D> Input(MakeBGRA8Texture(TEXT("T_LibraryTest_Input"), [](int32 i) { return FColor((uint8)(i * 16), 0, 0, 255); }));

    FChannelPackerPackRequest PackRequest;
    PackRequest.Red.Texture = Input.Get();
    PackRequest.OutputPath = TestOutputPath;
    PackRequest.OutputName = TEXT("T_LibraryTest_Packed");
    PackRequest.bSave = false;
    PackRequest.bDryRun = true;
    const FChannelPackerResult PackResult = UTextureChannelPackerLibrary::PackTextures(PackRequest);
    TestEqual(TEXT("PackTextures runs a dry run"), TextureChannelPackerCore::StatusToString(PackResult.Status), FString(TEXT("DryRun")));
    TestTrue(TEXT("PackTextures reports the target"), PackResult.OutputAssets.Num() == 1 && PackResult.OutputAssets[0] == MakeOutputObjectPath(TEXT("T_LibraryTest_Packed")));
    TestNull(TEXT("PackTextures dry run creates nothing"), FindOutput(MakeOutputObjectPath(TEXT("T_LibraryTest_Packed"))));

    FChannelPackerUnpackRequest UnpackRequest;
    UnpackRequest.Source = Input.Get();
    UnpackRequest.OutputPath = TestOutputPath;
    UnpackRequest.BaseName = TEXT("T_LibraryTest_Unpacked");
    UnpackRequest.bSave = false;
    UnpackRequest.bDryRun = true;
    const FChannelPackerResult UnpackResult = UTextureChannelPackerLibrary::UnpackTexture(UnpackRequest);
    TestEqual(TEXT("UnpackTexture runs a dry run"), TextureChannelPackerCore::StatusToString(UnpackResult.Status), FString(TEXT("DryRun")));
    TestEqual(TEXT("UnpackTexture skips the uniform channels"), FString::Join(UnpackResult.SkippedUniformChannels, TEXT(",")), FString(TEXT("G,B,A")));

    TestEqual(TEXT("UnpackTexture reports errors in the result"), UTextureChannelPackerLibrary::UnpackTexture(FChannelPackerUnpackRequest()).ErrorCode, FString(TEXT("ErrorNoUnpackSource")));

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
