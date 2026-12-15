// Copyright (c) 2026 EmbarrassingMoment.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TextureChannelPackerCommandlet.h"
#include "TextureChannelPackerTestUtils.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"

/**
 * The TextureChannelPacker commandlet: argument and job-file errors, job parsing, the result
 * file, exit codes and -DryRun. Calls Main() directly with job files in the automation transient
 * folder. Every job either writes in memory only ("save": false) or is a dry run.
 *
 * Run headless with "Automation RunTests TextureChannelPacker" (see TextureChannelPackerCoreTest.cpp).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureChannelPackerCommandletTest, "TextureChannelPacker.Commandlet",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

using namespace TextureChannelPackerTests;

namespace
{
    /** Runs the commandlet. It is kept rooted, since Main() collects garbage between jobs. */
    int32 RunPackerCommandlet(const FString& Params)
    {
        TStrongObjectPtr<UTextureChannelPackerCommandlet> Commandlet(NewObject<UTextureChannelPackerCommandlet>());
        return Commandlet->Main(Params);
    }

    TSharedPtr<FJsonObject> ReadJsonObjectFile(const FString& Path)
    {
        FString Text;
        TSharedPtr<FJsonObject> Object;
        if (FFileHelper::LoadFileToString(Text, *Path))
        {
            TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
            FJsonSerializer::Deserialize(Reader, Object);
        }
        return Object;
    }

    FString JsonString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
    {
        FString Value;
        if (Object.IsValid())
        {
            Object->TryGetStringField(Field, Value);
        }
        return Value;
    }

    int32 JsonInt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
    {
        int32 Value = INDEX_NONE;
        if (Object.IsValid())
        {
            Object->TryGetNumberField(Field, Value);
        }
        return Value;
    }

    FString JsonJoinedStrings(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
    {
        TArray<FString> Values;
        if (Object.IsValid())
        {
            Object->TryGetStringArrayField(Field, Values);
        }
        return FString::Join(Values, TEXT(","));
    }
}

bool FTextureChannelPackerCommandletTest::RunTest(const FString& Parameters)
{
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TextureChannelPackerCommandletTest"));
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    IFileManager::Get().MakeDirectory(*Dir, true);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    };

    const FString ResultPath = Dir / TEXT("result.json");
    auto Quoted = [](const FString& Path) { return FString::Printf(TEXT("\"%s\""), *Path); };
    auto WriteJobFile = [&Dir](const TCHAR* FileName, const FString& Text)
    {
        const FString Path = Dir / FileName;
        FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        return Path;
    };
    auto Run = [&ResultPath](const FString& Params, int32& OutExitCode)
    {
        IFileManager::Get().Delete(*ResultPath);
        OutExitCode = RunPackerCommandlet(Params);
        return ReadJsonObjectFile(ResultPath);
    };

    // ---------------------------------------------------------
    // Runs that cannot start: exit code 1 and a result file with "error" and no results
    // ---------------------------------------------------------
    AddExpectedErrorPlain(TEXT("[ErrorUsage]"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedErrorPlain(TEXT("[ErrorJobFileNotFound]"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedErrorPlain(TEXT("[ErrorInvalidJobFile]"), EAutomationExpectedErrorFlags::Contains, 2);

    struct FRunErrorCase
    {
        const TCHAR* What;
        FString Params;
        const TCHAR* ExpectedCode;
    };
    const FRunErrorCase RunErrorCases[] =
    {
        { TEXT("No -Job"), FString::Printf(TEXT("-Result=%s"), *Quoted(ResultPath)), TEXT("ErrorUsage") },
        { TEXT("Missing job file"), FString::Printf(TEXT("-Job=%s -Result=%s"), *Quoted(Dir / TEXT("missing.json")), *Quoted(ResultPath)), TEXT("ErrorJobFileNotFound") },
        { TEXT("Job file that is not JSON"), FString::Printf(TEXT("-Job=%s -Result=%s"), *Quoted(WriteJobFile(TEXT("notjson.json"), TEXT("{ not json"))), *Quoted(ResultPath)), TEXT("ErrorInvalidJobFile") },
        { TEXT("Job file without a jobs array"), FString::Printf(TEXT("-Job=%s -Result=%s"), *Quoted(WriteJobFile(TEXT("nojobs.json"), TEXT("{ \"job\": [] }"))), *Quoted(ResultPath)), TEXT("ErrorInvalidJobFile") },
    };
    for (const FRunErrorCase& Case : RunErrorCases)
    {
        int32 ExitCode = INDEX_NONE;
        const TSharedPtr<FJsonObject> Root = Run(Case.Params, ExitCode);
        TestEqual(FString::Printf(TEXT("%s: exit code 1"), Case.What), ExitCode, 1);
        if (!TestTrue(FString::Printf(TEXT("%s: a result file is written"), Case.What), Root.IsValid()))
        {
            continue;
        }
        TestEqual(FString::Printf(TEXT("%s: result version"), Case.What), JsonInt(Root, TEXT("version")), 1);

        const TSharedPtr<FJsonObject>* Error = nullptr;
        TestTrue(FString::Printf(TEXT("%s: error code %s"), Case.What, Case.ExpectedCode),
            Root->TryGetObjectField(TEXT("error"), Error) && Error && JsonString(*Error, TEXT("code")).Equals(Case.ExpectedCode, ESearchCase::CaseSensitive));

        const TArray<TSharedPtr<FJsonValue>>* Results = nullptr;
        TestTrue(FString::Printf(TEXT("%s: no results"), Case.What), Root->TryGetArrayField(TEXT("results"), Results) && Results && Results->Num() == 0);
    }

    // ---------------------------------------------------------
    // A job file with valid and invalid jobs
    // ---------------------------------------------------------
    // R, G and A vary; B is uniform.
    TStrongObjectPtr<UTexture2D> Input(MakeBGRA8Texture(TEXT("T_CmdTest_Input"), [](int32 i)
    {
        return FColor((uint8)(i * 16), (uint8)(i * 2), 9, (uint8)(255 - i * 4));
    }));

    const FString PackedPath = MakeOutputObjectPath(TEXT("T_CmdTest_Packed"));
    const FString UnpackedRPath = MakeOutputObjectPath(TEXT("T_CmdTest_Unpacked_R"));
    const FString UnpackedGPath = MakeOutputObjectPath(TEXT("T_CmdTest_Unpacked_G"));
    const FString ForcedDryRunPath = MakeOutputObjectPath(TEXT("T_CmdTest_ForcedDryRun"));
    ON_SCOPE_EXIT
    {
        ReleaseOutputs({ PackedPath, UnpackedRPath, UnpackedGPath, ForcedDryRunPath });
    };

    // Jobs that should fail still carry "dryRun": true, so a regression cannot write to disk.
    FString Jobs = TEXT(R"json({ "jobs": [
        { "mode": "pack", "inputs": { "R": "{Input}", "G": { "texture": "{Input}", "channel": "a", "invert": true } },
          "outputPath": "/Game/TCPCoreTest", "outputName": "T_CmdTest_Packed", "save": false },
        { "mode": "unpack", "source": "/Game/TCPCoreTest/T_CmdTest_Packed", "channels": [ "R", "g" ],
          "outputPath": "/Game/TCPCoreTest", "baseName": "T_CmdTest_Unpacked", "save": false },
        { "mode": "unpack", "preset": "orm", "source": "Texture2D'/Game/TCPCoreTest/T_CmdTest_Packed.T_CmdTest_Packed'",
          "channels": "all", "outputPath": "/Game/TCPCoreTest", "suffixes": { "A": "_Opacity" }, "dryRun": true },
        { "mode": "pack", "preset": "MRA", "inputs": { "B": "{Input}" }, "outputPath": "/Game/TCPCoreTest", "dryRun": true },
        { "mode": "pack", "inputs": { "R": "{Input}" }, "outputPath": "/Game/TCPCoreTest", "outputName": "T_CmdTest_Packed",
          "overwrite": "skip", "save": false },
        { "mode": "pack", "inputs": { "R": "{Input}" }, "outputPath": "/Game/TCPCoreTest", "outputName": "T_CmdTest_Packed", "save": false },
        { "mode": "pack", "inputs": { "R": "{Input}" }, "outputname": "T_CmdTest_Typo", "dryRun": true },
        { "mode": "repack", "dryRun": true },
        42,
        { "mode": "pack", "preset": "TCPAutomationTest_NoSuchPreset", "inputs": { "R": "{Input}" }, "dryRun": true },
        { "mode": "unpack", "source": "/Game/TCPCoreTest/T_CmdTest_Packed", "channels": "some", "dryRun": true },
        { "mode": "pack", "inputs": { "R": { "texture": "{Input}", "channel": "X" } }, "dryRun": true },
        { "mode": "pack", "inputs": { "R": "{Input}" }, "overwrite": "always", "dryRun": true }
    ] })json");
    Jobs.ReplaceInline(TEXT("{Input}"), *Input->GetPathName(), ESearchCase::CaseSensitive);

    struct FExpectedJob
    {
        const TCHAR* What;
        const TCHAR* Mode;
        const TCHAR* Status;
        const TCHAR* ErrorCode;
    };
    const FExpectedJob ExpectedJobs[] =
    {
        { TEXT("pack with path and object inputs"),        TEXT("pack"),   TEXT("Succeeded"), TEXT("") },
        { TEXT("unpack of an earlier job's output"),       TEXT("unpack"), TEXT("Succeeded"), TEXT("") },
        { TEXT("unpack dry run with a preset"),            TEXT("unpack"), TEXT("DryRun"),    TEXT("") },
        { TEXT("pack dry run with a preset"),              TEXT("pack"),   TEXT("DryRun"),    TEXT("") },
        { TEXT("pack with overwrite skip"),                TEXT("pack"),   TEXT("Skipped"),   TEXT("") },
        { TEXT("pack onto an existing asset"),             TEXT("pack"),   TEXT("Failed"),    TEXT("ErrorAssetExists") },
        { TEXT("unknown field"),                           TEXT("pack"),   TEXT("Failed"),    TEXT("ErrorInvalidJob") },
        { TEXT("unknown mode"),                            TEXT("repack"), TEXT("Failed"),    TEXT("ErrorInvalidJob") },
        { TEXT("job that is not an object"),               TEXT(""),       TEXT("Failed"),    TEXT("ErrorInvalidJob") },
        { TEXT("unknown preset"),                          TEXT("pack"),   TEXT("Failed"),    TEXT("ErrorInvalidJob") },
        { TEXT("unknown channels mode"),                   TEXT("unpack"), TEXT("Failed"),    TEXT("ErrorInvalidJob") },
        { TEXT("unknown input channel"),                   TEXT("pack"),   TEXT("Failed"),    TEXT("ErrorInvalidJob") },
        { TEXT("unknown overwrite policy"),                TEXT("pack"),   TEXT("Failed"),    TEXT("ErrorInvalidJob") },
    };
    constexpr int32 NumJobs = UE_ARRAY_COUNT(ExpectedJobs);
    constexpr int32 NumFailedJobs = 8;

    int32 ExitCode = INDEX_NONE;
    const TSharedPtr<FJsonObject> Root = Run(FString::Printf(TEXT("-Job=%s -Result=%s"), *Quoted(WriteJobFile(TEXT("jobs.json"), Jobs)), *Quoted(ResultPath)), ExitCode);
    TestEqual(TEXT("A run with failed jobs exits with 2"), ExitCode, 2);

    const TArray<TSharedPtr<FJsonValue>>* Results = nullptr;
    if (!TestTrue(TEXT("The result file lists every job"), Root.IsValid() && Root->TryGetArrayField(TEXT("results"), Results) && Results && Results->Num() == NumJobs))
    {
        return false;
    }
    TestEqual(TEXT("Result version"), JsonInt(Root, TEXT("version")), 1);
    TestEqual(TEXT("Result total"), JsonInt(Root, TEXT("total")), NumJobs);
    TestEqual(TEXT("Result failed count"), JsonInt(Root, TEXT("failed")), NumFailedJobs);
    TestFalse(TEXT("A run that started has no top-level error"), Root->HasField(TEXT("error")));

    TArray<TSharedPtr<FJsonObject>> JobResults;
    for (int32 Index = 0; Index < NumJobs; ++Index)
    {
        const TSharedPtr<FJsonObject> Job = (*Results)[Index]->AsObject();
        JobResults.Add(Job);
        const FExpectedJob& Expected = ExpectedJobs[Index];
        TestEqual(FString::Printf(TEXT("Job %d (%s): index"), Index, Expected.What), JsonInt(Job, TEXT("index")), Index);
        TestTrue(FString::Printf(TEXT("Job %d (%s): mode"), Index, Expected.What), JsonString(Job, TEXT("mode")).Equals(Expected.Mode, ESearchCase::CaseSensitive));
        TestTrue(FString::Printf(TEXT("Job %d (%s): status %s"), Index, Expected.What, Expected.Status), JsonString(Job, TEXT("status")).Equals(Expected.Status, ESearchCase::CaseSensitive));
        TestTrue(FString::Printf(TEXT("Job %d (%s): error code \"%s\""), Index, Expected.What, Expected.ErrorCode), JsonString(Job, TEXT("errorCode")).Equals(Expected.ErrorCode, ESearchCase::CaseSensitive));
        TestTrue(FString::Printf(TEXT("Job %d (%s): skippedUniformChannels only on unpack results"), Index, Expected.What),
            Job.IsValid() && Job->HasField(TEXT("skippedUniformChannels")) == (JsonString(Job, TEXT("mode")) == TEXT("unpack")));
    }

    // Job 0: inputs given as a path and as an object (channel "a", inverted).
    TestEqual(TEXT("Job 0 outputs"), JsonJoinedStrings(JobResults[0], TEXT("outputs")), PackedPath);
    TestEqual(TEXT("Job 0 has no warnings"), JobResults[0]->GetArrayField(TEXT("warnings")).Num(), 0);
    TestTrue(TEXT("Job 0 reports its size"), JsonInt(JobResults[0], TEXT("width")) == TestSize && JsonInt(JobResults[0], TEXT("height")) == TestSize);
    TestTrue(TEXT("Job 0 packs the requested channels"), BytesMatch(ReadSourceBytes(FindOutput(PackedPath)), TestPixels * 4,
        [](int32 Byte) -> uint8
        {
            const int32 i = Byte / 4;
            switch (Byte % 4) // BGRA8 layout: [B, G, R, A]
            {
            case 1:  return (uint8)(i * 4);  // inverted alpha: 255 - (255 - 4i)
            case 2:  return (uint8)(i * 16);
            case 3:  return 255;
            default: return 0;
            }
        }));

    // Job 1: a package path as the source; a channel array exports exactly those channels. Main()
    // collects garbage after job 0, so this also checks that the run holds its unsaved outputs.
    TestEqual(TEXT("Job 1 outputs"), JsonJoinedStrings(JobResults[1], TEXT("outputs")), UnpackedRPath + TEXT(",") + UnpackedGPath);
    TestTrue(TEXT("Job 1 skips nothing"), JsonJoinedStrings(JobResults[1], TEXT("skippedUniformChannels")).IsEmpty());
    TestTrue(TEXT("Job 1 writes the red channel"), BytesMatch(ReadSourceBytes(FindOutput(UnpackedRPath)), TestPixels, [](int32 i) { return (uint8)(i * 16); }));

    // Job 2: an export-text path; the ORM suffixes with A overridden; "all" includes the uniform
    // channels; the base name drops the "_Packed" suffix of the Custom preset.
    TestEqual(TEXT("Job 2 outputs"), JsonJoinedStrings(JobResults[2], TEXT("outputs")), FString::Join(TArray<FString>
    {
        MakeOutputObjectPath(TEXT("T_CmdTest_AO")),
        MakeOutputObjectPath(TEXT("T_CmdTest_Roughness")),
        MakeOutputObjectPath(TEXT("T_CmdTest_Metallic")),
        MakeOutputObjectPath(TEXT("T_CmdTest_Opacity")),
    }, TEXT(",")));

    // Job 3: the preset's suffix names the output.
    TestTrue(TEXT("Job 3 output uses the MRA suffix"), JsonJoinedStrings(JobResults[3], TEXT("outputs")).EndsWith(TEXT("_MRA"), ESearchCase::CaseSensitive));

    // Job 4: a skipped job reports the asset it targets.
    TestEqual(TEXT("Job 4 outputs"), JsonJoinedStrings(JobResults[4], TEXT("outputs")), PackedPath);

    // Job 6: the message names the unknown field.
    TestTrue(TEXT("Job 6 message names the unknown field"), JsonString(JobResults[6], TEXT("message")).Contains(TEXT("outputname"), ESearchCase::CaseSensitive));

    // The run holds its unsaved outputs only until it ends; they are not left in the root set.
    for (const FString& Path : TArray<FString>{ PackedPath, UnpackedRPath, UnpackedGPath })
    {
        const UTexture2D* Output = FindOutput(Path);
        TestTrue(FString::Printf(TEXT("%s is still in memory after the run, not in the root set"), *Path), Output && !Output->IsRooted());
    }

    // ---------------------------------------------------------
    // -DryRun forces a dry run on every job
    // ---------------------------------------------------------
    FString ForcedJobs = TEXT(R"json({ "jobs": [
        { "mode": "pack", "inputs": { "R": "{Input}" }, "outputPath": "/Game/TCPCoreTest", "outputName": "T_CmdTest_ForcedDryRun", "save": false }
    ] })json");
    ForcedJobs.ReplaceInline(TEXT("{Input}"), *Input->GetPathName(), ESearchCase::CaseSensitive);

    const TSharedPtr<FJsonObject> ForcedRoot = Run(FString::Printf(TEXT("-Job=%s -Result=%s -DryRun"), *Quoted(WriteJobFile(TEXT("forced.json"), ForcedJobs)), *Quoted(ResultPath)), ExitCode);
    TestEqual(TEXT("-DryRun: a run without failures exits with 0"), ExitCode, 0);
    const TArray<TSharedPtr<FJsonValue>>* ForcedResults = nullptr;
    TestTrue(TEXT("-DryRun: the job reports DryRun"),
        ForcedRoot.IsValid() && ForcedRoot->TryGetArrayField(TEXT("results"), ForcedResults) && ForcedResults && ForcedResults->Num() == 1
        && JsonString((*ForcedResults)[0]->AsObject(), TEXT("status")) == TEXT("DryRun"));
    TestNull(TEXT("-DryRun: nothing is created"), FindOutput(ForcedDryRunPath));

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
