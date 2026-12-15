// Copyright (c) 2026 EmbarrassingMoment.

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

/**
 * Helpers shared by the TextureChannelPacker automation tests. Inputs are tiny transient
 * textures, and outputs go to TestOutputPath in memory only (requests set bSave = false).
 */
namespace TextureChannelPackerTests
{
    constexpr int32 TestSize = 4;
    constexpr int32 TestPixels = TestSize * TestSize;
    inline constexpr const TCHAR* TestOutputPath = TEXT("/Game/TCPCoreTest");

    /** Creates a transient Width x Height texture in Format; Writer fills the locked mip 0. */
    inline UTexture2D* MakeTexture(const TCHAR* Name, ETextureSourceFormat Format, TFunctionRef<void(uint8*)> Writer, int32 Width = TestSize, int32 Height = TestSize)
    {
        UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), FName(Name)), RF_Transient);
        Texture->Source.Init(Width, Height, 1, 1, Format);

        uint8* Data = Texture->Source.LockMip(0);
        if (Data)
        {
            Writer(Data);
        }
        Texture->Source.UnlockMip(0);
        return Texture;
    }

    /** Creates a transient Width x Height BGRA8 texture; PixelFn gives the color of each pixel index. */
    inline UTexture2D* MakeBGRA8Texture(const TCHAR* Name, TFunctionRef<FColor(int32)> PixelFn, int32 Width = TestSize, int32 Height = TestSize)
    {
        const int32 NumPixels = Width * Height;
        return MakeTexture(Name, TSF_BGRA8, [&PixelFn, NumPixels](uint8* Data)
        {
            for (int32 Index = 0; Index < NumPixels; ++Index)
            {
                const FColor Color = PixelFn(Index);
                Data[Index * 4 + 0] = Color.B;
                Data[Index * 4 + 1] = Color.G;
                Data[Index * 4 + 2] = Color.R;
                Data[Index * 4 + 3] = Color.A;
            }
        }, Width, Height);
    }

    /** Object path of an asset named AssetName in TestOutputPath, e.g. "/Game/TCPCoreTest/T_X.T_X". */
    inline FString MakeOutputObjectPath(const FString& AssetName)
    {
        return FString::Printf(TEXT("%s/%s.%s"), TestOutputPath, *AssetName, *AssetName);
    }

    inline UTexture2D* FindOutput(const FString& ObjectPath)
    {
        return FindObject<UTexture2D>(nullptr, *ObjectPath);
    }

    /** Copies the mip-0 source bytes of Texture; empty if Texture is null or cannot be locked. */
    inline TArray<uint8> ReadSourceBytes(UTexture2D* Texture)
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

    /** True if Bytes holds Count bytes and byte i equals Expected(i). */
    inline bool BytesMatch(const TArray<uint8>& Bytes, int32 Count, TFunctionRef<uint8(int32)> Expected)
    {
        if (Bytes.Num() != Count)
        {
            return false;
        }
        for (int32 Index = 0; Index < Count; ++Index)
        {
            if (Bytes[Index] != Expected(Index))
            {
                return false;
            }
        }
        return true;
    }

    /** Releases objects (output assets, or any object a test created in a content package) so reruns start clean. */
    inline void ReleaseOutputs(const TArray<FString>& ObjectPaths)
    {
        FTextureCompilingManager::Get().FinishAllCompilation();
        for (const FString& ObjectPath : ObjectPaths)
        {
            UObject* Object = FindObject<UObject>(nullptr, *ObjectPath);
            if (!Object)
            {
                continue;
            }
            UPackage* Package = Object->GetPackage();
            Object->RemoveFromRoot();
            Object->ClearFlags(RF_Standalone | RF_Public);
            Object->MarkAsGarbage();
            Package->ClearFlags(RF_Standalone);
            Package->SetDirtyFlag(false);
            Package->MarkAsGarbage();
        }
        CollectGarbage(RF_NoFlags);
    }
}

#endif // WITH_DEV_AUTOMATION_TESTS
