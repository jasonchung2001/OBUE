#include "OpenBVEObjectImporter.h"

#include "OpenBVEIpcActor.h"
#include "ProceduralMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Components/SceneComponent.h"
#include "Misc/Base64.h"
#include "Engine/Texture2D.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "Async/Async.h"

namespace
{
    struct FOpenBVESectionBuildData
    {
        TArray<FVector> Vertices;
        TArray<int32> Triangles;
        TArray<FVector> Normals;
        TArray<FVector2D> UVs;
        TArray<FProcMeshTangent> Tangents;
        TArray<FColor> Colors;
    };

    static bool ReadNumberArray(
        const TSharedPtr<FJsonObject>& Object,
        const FString& Field,
        TArray<double>& OutValues)
    {
        const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
        if (!Object.IsValid() || !Object->TryGetArrayField(Field, Values) || !Values)
        {
            return false;
        }

        OutValues.Reset();
        for (const TSharedPtr<FJsonValue>& Value : *Values)
        {
            if (!Value.IsValid() || Value->Type != EJson::Number)
            {
                return false;
            }
            OutValues.Add(Value->AsNumber());
        }
        return true;
    }

    static bool ReadNumberArrayValue(
        const TSharedPtr<FJsonValue>& JsonValue,
        TArray<double>& OutValues)
    {
        if (!JsonValue.IsValid() || JsonValue->Type != EJson::Array)
        {
            return false;
        }

        OutValues.Reset();
        for (const TSharedPtr<FJsonValue>& Value : JsonValue->AsArray())
        {
            if (!Value.IsValid() || Value->Type != EJson::Number)
            {
                return false;
            }
            OutValues.Add(Value->AsNumber());
        }
        return true;
    }

    static TSharedPtr<FJsonObject> GetObjectField(
        const TSharedPtr<FJsonObject>& Object,
        const TCHAR* Field)
    {
        const TSharedPtr<FJsonObject>* Found = nullptr;
        if (Object.IsValid() && Object->TryGetObjectField(Field, Found) && Found && Found->IsValid())
        {
            return *Found;
        }
        return nullptr;
    }

    static const TArray<TSharedPtr<FJsonValue>>* GetArrayField(
        const TSharedPtr<FJsonObject>& Object,
        const TCHAR* Field)
    {
        const TArray<TSharedPtr<FJsonValue>>* Found = nullptr;
        if (Object.IsValid())
        {
            Object->TryGetArrayField(Field, Found);
        }
        return Found;
    }

    static FLinearColor ReadMaterialColor(const TSharedPtr<FJsonObject>& Material)
    {
        TArray<double> RGBA;
        if (!ReadNumberArray(Material, TEXT("color"), RGBA) || RGBA.Num() < 3)
        {
            return FLinearColor::White;
        }

        const double R = RGBA[0] / 255.0;
        const double G = RGBA[1] / 255.0;
        const double B = RGBA[2] / 255.0;
        const double A = RGBA.Num() > 3 ? RGBA[3] / 255.0 : 1.0;
        return FLinearColor(R, G, B, A);
    }

    static void AddFaceCorner(
        int32 SourceIndex,
        const TArray<TArray<double>>& SourceVertices,
        const FVector& SourceNormal,
        double UnitScale,
        bool bInvertHorizontalAxis,
        TArray<FVector>& OutVertices,
        TArray<FVector>& OutNormals,
        TArray<FVector2D>& OutUVs,
        TArray<FProcMeshTangent>& OutTangents,
        TArray<FColor>& OutColors)
    {
        if (!SourceVertices.IsValidIndex(SourceIndex) || SourceVertices[SourceIndex].Num() < 3)
        {
            return;
        }

        const TArray<double>& V = SourceVertices[SourceIndex];

        // OpenBVE lateral +X is mapped to Unreal -Y. This changes handedness,
        // so triangle winding is reversed separately when bReverseTriangleWinding is enabled.
        const double UnrealY = bInvertHorizontalAxis ? -V[0] : V[0];
        OutVertices.Add(FVector(V[2], UnrealY, V[1]) * UnitScale);

        const double NormalY = bInvertHorizontalAxis ? -SourceNormal.X : SourceNormal.X;
        FVector N(SourceNormal.Z, NormalY, SourceNormal.Y);
        N.Normalize();
        OutNormals.Add(N);

        OutUVs.Add(FVector2D(
            V.Num() > 3 ? V[3] : 0.0,
            V.Num() > 4 ? V[4] : 0.0));

        OutTangents.Add(FProcMeshTangent(1.0f, 0.0f, 0.0f));
        OutColors.Add(FColor::White);
    }

    static bool LoadImageFileAsRGBA(
        IImageWrapperModule& ImageWrapperModule,
        const FString& FilePath,
        TArray<uint8>& OutPixels,
        int32& OutWidth,
        int32& OutHeight,
        double& OutFileReadMs,
        double& OutImageDecodeMs,
        int64& OutCompressedBytes)
    {
        TArray<uint8> CompressedData;

        const double FileReadStartSeconds = FPlatformTime::Seconds();
        const bool bFileLoaded =
            FFileHelper::LoadFileToArray(CompressedData, *FilePath);
        OutFileReadMs =
            (FPlatformTime::Seconds() - FileReadStartSeconds) * 1000.0;

        if (!bFileLoaded)
        {
            return false;
        }

        OutCompressedBytes = CompressedData.Num();
        const double ImageDecodeStartSeconds = FPlatformTime::Seconds();

        const EImageFormat ImageFormat =
            ImageWrapperModule.DetectImageFormat(
                CompressedData.GetData(),
                CompressedData.Num());

        if (ImageFormat == EImageFormat::Invalid)
        {
            OutImageDecodeMs =
                (FPlatformTime::Seconds() - ImageDecodeStartSeconds) * 1000.0;
            return false;
        }

        TSharedPtr<IImageWrapper> ImageWrapper =
            ImageWrapperModule.CreateImageWrapper(ImageFormat);

        if (!ImageWrapper.IsValid() ||
            !ImageWrapper->SetCompressed(
                CompressedData.GetData(),
                CompressedData.Num()))
        {
            OutImageDecodeMs =
                (FPlatformTime::Seconds() - ImageDecodeStartSeconds) * 1000.0;
            return false;
        }

        OutWidth = ImageWrapper->GetWidth();
        OutHeight = ImageWrapper->GetHeight();

        if (ImageFormat == EImageFormat::BMP)
        {
            if (!ImageWrapper->GetRaw(
                ERGBFormat::BGRA,
                8,
                OutPixels))
            {
                OutImageDecodeMs =
                    (FPlatformTime::Seconds() - ImageDecodeStartSeconds) * 1000.0;
                return false;
            }

            // Convert BGRA to RGBA for Unreal texture creation.
            for (int32 PixelIndex = 0;
                PixelIndex + 3 < OutPixels.Num();
                PixelIndex += 4)
            {
                Swap(
                    OutPixels[PixelIndex],
                    OutPixels[PixelIndex + 2]);
            }

            OutImageDecodeMs =
                (FPlatformTime::Seconds() - ImageDecodeStartSeconds) * 1000.0;
            return true;
        }

        const bool bDecoded = ImageWrapper->GetRaw(
            ERGBFormat::RGBA,
            8,
            OutPixels);
        OutImageDecodeMs =
            (FPlatformTime::Seconds() - ImageDecodeStartSeconds) * 1000.0;
        return bDecoded;
    }

}

struct FOpenBVESnapshotBuildCache
{
    TMap<int32, TMap<int32, FOpenBVESectionBuildData>> Sections;
    TMap<FIntPoint, TObjectPtr<UMaterialInstanceDynamic>> Materials;
};

AOpenBVEObjectImporter::AOpenBVEObjectImporter()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    CompletedTextureDecodeQueue = MakeShared<FOpenBVETextureDecodeQueue, ESPMode::ThreadSafe>();
    CompletedTextureResultsPending =
        MakeShared<FThreadSafeCounter, ESPMode::ThreadSafe>();

    USceneComponent* SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);
}

void AOpenBVEObjectImporter::BeginPlay()
{
    Super::BeginPlay();

    
}

void AOpenBVEObjectImporter::Tick(float DeltaTime)
{
   
    const double ImporterTickStartSeconds = FPlatformTime::Seconds();
    Super::Tick(DeltaTime);

    if (IsValid(IpcActor) && IpcActor->SessionGeneration > 0 &&
        LastObservedIpcSessionGeneration != IpcActor->SessionGeneration)
    {
        const int64 PreviousSession = LastObservedIpcSessionGeneration;
        LastObservedIpcSessionGeneration = IpcActor->SessionGeneration;
        UE_LOG(LogTemp, Warning,
            TEXT("[OpenBVE Objects] IPC session changed (%lld -> %lld); clearing imported state."),
            PreviousSession, LastObservedIpcSessionGeneration);

        // A fresh-session snapshot may already have been handed off this frame.
        // Clear importer-owned state only; the IPC actor owns its new snapshot buffers.
        ClearImportedObjects();
    }

    // Low-frequency heartbeat to distinguish an inactive importer from a
    // snapshot-dispatch problem. Keep this outside all import/IPC gates.
    static double LastImporterHeartbeatSeconds = 0.0;
    const double ImporterNowSeconds = FPlatformTime::Seconds();
    if (ImporterNowSeconds - LastImporterHeartbeatSeconds >= 5.0)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE Importer Heartbeat] Tick active | AutoImport=%s | IPCValid=%s | StaticReceived=%s | StaticRevision=%d | TrainReceived=%s | TrainRevision=%d | SnapshotActive=%s | ActiveIsTrain=%s"),
            bImportAutomatically ? TEXT("true") : TEXT("false"),
            IsValid(IpcActor) ? TEXT("true") : TEXT("false"),
            IsValid(IpcActor) && IpcActor->StaticObjectSnapshotReceived ? TEXT("true") : TEXT("false"),
            IsValid(IpcActor) ? IpcActor->StaticObjectSnapshotRevision : INDEX_NONE,
            IsValid(IpcActor) && IpcActor->TrainObjectSnapshotReceived ? TEXT("true") : TEXT("false"),
            IsValid(IpcActor) ? IpcActor->TrainObjectSnapshotRevision : INDEX_NONE,
            bSnapshotProcessingActive ? TEXT("true") : TEXT("false"),
            bActiveSnapshotIsTrain ? TEXT("true") : TEXT("false"));
        LastImporterHeartbeatSeconds = ImporterNowSeconds;
    }

    // Hide train exterior objects in interior camera modes.
    // Show interior train objects only in interior camera modes,
// and exterior train objects only in exterior camera modes.
    if (IsValid(IpcActor) && IpcActor->CameraStateValid)
    {
        const bool bIsInteriorCamera =
            IpcActor->CameraState.bIsInterior;

        

        for (UProceduralMeshComponent* Component : ImportedTrainComponents)
        {
            if (!IsValid(Component))
            {
                continue;
            }

            const bool bIsInteriorComponent =
                ImportedTrainInteriorComponents.Contains(Component);

            const bool bShouldBeVisible =
                bIsInteriorCamera
                ? bIsInteriorComponent
                : !bIsInteriorComponent;

            Component->SetVisibility(bShouldBeVisible, true);
        }
    }
    // Process texture responses received by the IPC worker.
// This runs on the Unreal game thread.

    int32 TextureResponsesProcessed = 0;
    const double TextureProcessingStartSeconds = FPlatformTime::Seconds();

    if (IsValid(IpcActor))
    {
        // The IPC worker publishes a dispatch notification when it removes
        // a texture request from its queue and is about to send it. Only now
        // does the importer begin the response timeout.
        FString DispatchedTextureId;
        int32 DispatchedTextureRequests = 0;
        constexpr int32 MaxDispatchedTextureNotificationsPerFrame = 64;
        while (DispatchedTextureRequests < MaxDispatchedTextureNotificationsPerFrame &&
            IpcActor->DequeueTextureRequestDispatched(DispatchedTextureId))
        {
            QueuedTextureRequestIds.Remove(DispatchedTextureId);
            TextureRequestLastSentSeconds.Add(
                DispatchedTextureId,
                FPlatformTime::Seconds());
            ++DispatchedTextureRequests;
        }

        FString TextureResponse;

        // Bound response ingestion as well as decode dispatch. This prevents a
        // large IPC burst from monopolizing one game-thread frame.
        constexpr int32 MaxTextureResponsesReceivedPerFrame = 8;
        int32 TextureResponsesReceivedThisFrame = 0;
        while (TextureResponsesReceivedThisFrame < MaxTextureResponsesReceivedPerFrame &&
            IpcActor->DequeueTextureResponse(TextureResponse))
        {
            PendingTextureResponseQueue.Enqueue(MoveTemp(TextureResponse));
            ++TextureResponsesReceivedThisFrame;
        }

        // Bound background work so a burst of responses cannot flood the thread pool.
        constexpr int32 MaxConcurrentTextureDecodeJobs = 4;
        while (ActiveTextureDecodeJobs < MaxConcurrentTextureDecodeJobs &&
            PendingTextureResponseQueue.Dequeue(TextureResponse))
        {
            const double SingleTextureStartSeconds = FPlatformTime::Seconds();
            const bool bTextureProcessed = ParseTextureResponse(TextureResponse);
            const double SingleTextureMs =
                (FPlatformTime::Seconds() - SingleTextureStartSeconds) * 1000.0;
            ++TextureResponsesProcessed;

            if (SingleTextureMs >= 2.0)
            {
                UE_LOG(
                    LogTemp,
                    Display,
                    TEXT("[OpenBVE PERF] TEXTURE | Response: %.1f ms | Characters: %d | Parsed: %d"),
                    SingleTextureMs,
                    TextureResponse.Len(),
                    bTextureProcessed ? 1 : 0);
            }
        }
    }

    // Consume completed CPU decode jobs on the game thread. Limit texture creation
    // to one per frame for now; a configurable time/byte upload budget follows later.
    int32 TextureUploadsProcessed = 0;
    constexpr int32 MaxTextureUploadsPerFrame = 1;

    if (CompletedTextureDecodeQueue.IsValid())
    {
        TSharedPtr<FOpenBVETextureDecodeResult, ESPMode::ThreadSafe> Completed;
        while (TextureUploadsProcessed < MaxTextureUploadsPerFrame &&
            CompletedTextureDecodeQueue->Dequeue(Completed))
        {
            if (!Completed.IsValid())
            {
                continue;
            }

            --ActiveTextureDecodeJobs;
            if (CompletedTextureResultsPending.IsValid())
            {
                CompletedTextureResultsPending->Decrement();
            }
            const FString& TextureId = Completed->Key;
            FOpenBVETexturePixels& Prepared = Completed->Value;
            PendingTextureDecodeIds.Remove(TextureId);

            ++TextureDecodeCompletionsTotal;
            ++TextureDecodeCompletionsSinceTelemetry;
            TextureDecodeMsSinceTelemetry += Prepared.DecodeMs;
            TextureDecodeMsMax = FMath::Max(TextureDecodeMsMax, Prepared.DecodeMs);

            if (Prepared.bNeedsFallback)
            {
                if (!FallbackTextureRequestedIds.Contains(TextureId))
                {
                    FallbackTextureRequestedIds.Add(TextureId);
                    RequestTextureWithRecovery(TextureId, true);
                    UE_LOG(
                        LogTemp,
                        Warning,
                        TEXT("[OpenBVE Textures] Direct loading failed; requested Base64 fallback: %s"),
                        *TextureId);
                }
                continue;
            }

            if (Prepared.bDecodeFailed)
            {
                UE_LOG(
                    LogTemp,
                    Error,
                    TEXT("[OpenBVE Textures] Image decode failed; snapshot may retry the request: %s"),
                    *TextureId);
                continue;
            }

            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE Texture Alpha] %s | Opaque: %d | Transparent: %d | Semi-transparent: %d"),
                *TextureId,
                Prepared.OpaquePixelCount,
                Prepared.TransparentPixelCount,
                Prepared.SemiTransparentPixelCount);

            DecodedTextures.Add(TextureId, MoveTemp(Prepared));
            if (const FOpenBVETexturePixels* StoredPixels = DecodedTextures.Find(TextureId))
            {
                const bool bTextureAlreadyCreated = CreatedTextures.Contains(TextureId);
                const double TextureCreateStartSeconds = FPlatformTime::Seconds();
                UTexture2D* CreatedTexture =
                    CreateTextureFromPixels(TextureId, *StoredPixels);
                const double TextureCreateMs =
                    (FPlatformTime::Seconds() - TextureCreateStartSeconds) * 1000.0;

                if (IsValid(CreatedTexture) && !bTextureAlreadyCreated)
                {
                    ++TexturesCreatedTotal;
                    ++TexturesCreatedSinceTelemetry;
                    const int64 TextureBytes = StoredPixels->RGBA.Num();
                    TextureBytesCreatedSinceTelemetry += TextureBytes;
                    TextureCreateMsSinceTelemetry += TextureCreateMs;
                    TextureCreateMsMax = FMath::Max(TextureCreateMsMax, TextureCreateMs);
                }
            }

            ++TextureUploadsProcessed;
        }
    }

    const double TextureProcessingMs =
        (FPlatformTime::Seconds() - TextureProcessingStartSeconds) * 1000.0;

    // Report pipeline throughput and distinguish CPU decode backlog from
   // decoded textures that have not yet become Unreal UTexture2D resources.
    const double TextureTelemetryNow = FPlatformTime::Seconds();
    if (LastTexturePipelineTelemetryTime <= 0.0)
    {
        LastTexturePipelineTelemetryTime = TextureTelemetryNow;
    }
    else if (TextureTelemetryNow - LastTexturePipelineTelemetryTime >= 2.0)
    {
        const double IntervalSeconds =
            TextureTelemetryNow - LastTexturePipelineTelemetryTime;
        int32 SnapshotTexturesMissingDecode = 0;
        int32 SnapshotTexturesAwaitingCreate = 0;

        if (bPreparedTextureWaitCacheValid)
        {
            for (const FString& RequiredTextureId : PreparedRequiredTextureIds)
            {
                if (!DecodedTextures.Contains(RequiredTextureId))
                {
                    ++SnapshotTexturesMissingDecode;
                }
                else if (!CreatedTextures.Contains(RequiredTextureId))
                {
                    ++SnapshotTexturesAwaitingCreate;
                }
            }
        }

        const double DecodeAverageMs =
            TextureDecodeCompletionsSinceTelemetry > 0
            ? TextureDecodeMsSinceTelemetry / TextureDecodeCompletionsSinceTelemetry
            : 0.0;
        const double CreateAverageMs =
            TexturesCreatedSinceTelemetry > 0
            ? TextureCreateMsSinceTelemetry / TexturesCreatedSinceTelemetry
            : 0.0;
        const double CreatedPerSecond =
            TexturesCreatedSinceTelemetry / IntervalSeconds;
        const double MiBPerSecond =
            (static_cast<double>(TextureBytesCreatedSinceTelemetry) /
                (1024.0 * 1024.0)) / IntervalSeconds;

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE PERF] TEXTURE PIPELINE | Decode active: %d | Decoded results waiting: %d | Pending decode IDs: %d | Decode completed total: %lld (+%d) | Decode avg/max: %.2f/%.2f ms | Unreal textures created: %lld (+%d, %.1f/s) | Upload data: %.2f MiB/s | Create avg/max: %.2f/%.2f ms | Snapshot missing decode: %d | Snapshot decoded awaiting create: %d"),
            ActiveTextureDecodeJobs,
            CompletedTextureResultsPending.IsValid()
            ? CompletedTextureResultsPending->GetValue()
            : 0,
            PendingTextureDecodeIds.Num(),
            TextureDecodeCompletionsTotal,
            TextureDecodeCompletionsSinceTelemetry,
            DecodeAverageMs,
            TextureDecodeMsMax,
            TexturesCreatedTotal,
            TexturesCreatedSinceTelemetry,
            CreatedPerSecond,
            MiBPerSecond,
            CreateAverageMs,
            TextureCreateMsMax,
            SnapshotTexturesMissingDecode,
            SnapshotTexturesAwaitingCreate);

        LastTexturePipelineTelemetryTime = TextureTelemetryNow;
        TextureDecodeCompletionsSinceTelemetry = 0;
        TexturesCreatedSinceTelemetry = 0;
        TextureBytesCreatedSinceTelemetry = 0;
        TextureDecodeMsSinceTelemetry = 0.0;
        TextureCreateMsSinceTelemetry = 0.0;
    }

    if (TextureResponsesProcessed > 0 && TextureProcessingMs >= 1.0)
    {
        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE PERF] TEXTURES | Responses: %d | Total: %.1f ms"),
            TextureResponsesProcessed,
            TextureProcessingMs);
    }

    if (bImportAutomatically && IsValid(IpcActor))
    {
        // Start a new snapshot only when no other snapshot is being processed.
        if (!bSnapshotProcessingActive)
        {
            const double SnapshotActivationStartSeconds = FPlatformTime::Seconds();
            // Give scenery snapshots priority.
            if (IpcActor->StaticObjectSnapshotReceived &&
                IpcActor->StaticObjectSnapshotRevision != LastProcessedSnapshotRevision &&
                IpcActor->StaticObjectSnapshotJson.IsValid() && !IpcActor->StaticObjectSnapshotJson->IsEmpty())
            {
                bSnapshotProcessingActive = true;
                bActiveSnapshotIsTrain = false;
                ActiveSnapshotRevision = IpcActor->StaticObjectSnapshotRevision;
                ActiveSnapshotJson = MoveTemp(IpcActor->StaticObjectSnapshotJson);

                UE_LOG(
                    LogTemp,
                    Display,
                    TEXT("[OpenBVE Objects] Started scenery snapshot revision %d."),
                    ActiveSnapshotRevision);
            }
            if (bSnapshotProcessingActive)
            {
                UE_LOG(
                    LogTemp,
                    Display,
                    TEXT("[OpenBVE PERF] SNAPSHOT ACTIVATE | %s | Revision: %d | JSON: %d characters | Move: %.3f ms"),
                    bActiveSnapshotIsTrain ? TEXT("TRAIN") : TEXT("SCENERY"),
                    ActiveSnapshotRevision,
                    (ActiveSnapshotJson.IsValid() ? ActiveSnapshotJson->Len() : 0), 
                    (FPlatformTime::Seconds() - SnapshotActivationStartSeconds) * 1000.0);
            }
            // Otherwise, process a pending train snapshot.
            else if (IpcActor->TrainObjectSnapshotReceived &&
                IpcActor->TrainObjectSnapshotRevision != LastProcessedTrainSnapshotRevision &&
                IpcActor->TrainObjectSnapshotJson.IsValid() && !IpcActor->TrainObjectSnapshotJson->IsEmpty())
            {
                bSnapshotProcessingActive = true;
                bActiveSnapshotIsTrain = true;
                ActiveSnapshotRevision = IpcActor->TrainObjectSnapshotRevision;
                ActiveSnapshotJson = MoveTemp(IpcActor->TrainObjectSnapshotJson);

                UE_LOG(
                    LogTemp,
                    Warning,
                    TEXT("[OpenBVE Train Snapshot Activated] Revision=%d | JSONValid=%s | JSONLength=%d"),
                    ActiveSnapshotRevision,
                    ActiveSnapshotJson.IsValid() ? TEXT("true") : TEXT("false"),
                    ActiveSnapshotJson.IsValid() ? ActiveSnapshotJson->Len() : 0);
            }
        }

        // Continue processing the active snapshot.
        if (bSnapshotProcessingActive)
        {
            ImportSnapshotFromJson(
                ActiveSnapshotJson,
                bActiveSnapshotIsTrain,
                ActiveSnapshotRevision);

            // Check whether this exact snapshot revision has finished importing.
            const int32 LastProcessedRevision = bActiveSnapshotIsTrain
                ? LastProcessedTrainSnapshotRevision
                : LastProcessedSnapshotRevision;

            if (LastProcessedRevision == ActiveSnapshotRevision)
            {
                UE_LOG(
                    LogTemp,
                    Display,
                    TEXT("[OpenBVE Objects] Finished %s snapshot revision %d."),
                    bActiveSnapshotIsTrain ? TEXT("train") : TEXT("scenery"),
                    ActiveSnapshotRevision);

                bSnapshotProcessingActive = false;
                bActiveSnapshotIsTrain = false;
                ActiveSnapshotRevision = INDEX_NONE;
                ActiveSnapshotJson.Reset();
            }
        }
    }

    // Keep state publication paused not only for the active snapshot, but also
    // when another handed-off revision is waiting behind it.
    if (IsValid(IpcActor))
    {
        const bool bScenerySnapshotPending =
            IpcActor->StaticObjectSnapshotReceived &&
            IpcActor->StaticObjectSnapshotRevision != LastProcessedSnapshotRevision &&
            IpcActor->StaticObjectSnapshotJson.IsValid() &&
            !IpcActor->StaticObjectSnapshotJson->IsEmpty();

        const bool bTrainSnapshotPending =
            IpcActor->TrainObjectSnapshotReceived &&
            IpcActor->TrainObjectSnapshotRevision != LastProcessedTrainSnapshotRevision &&
            IpcActor->TrainObjectSnapshotJson.IsValid() &&
            !IpcActor->TrainObjectSnapshotJson->IsEmpty();

        IpcActor->SetSnapshotImportInProgress(
            bSnapshotProcessingActive ||
            bScenerySnapshotPending ||
            bTrainSnapshotPending);
    }

    const double ImporterTickMs =
        (FPlatformTime::Seconds() - ImporterTickStartSeconds) * 1000.0;
    if (ImporterTickMs >= 10.0)
    {
        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE PERF] IMPORTER TICK | Total: %.1f ms | Texture responses: %d | DeltaTime: %.1f ms"),
            ImporterTickMs,
            TextureResponsesProcessed,
            DeltaTime * 1000.0);
    }
}

FVector AOpenBVEObjectImporter::ConvertOpenBVEPosition(const FVector& Value) const
{
    const double UnrealY = bInvertOpenBVEHorizontalAxis ? -Value.X : Value.X;
    return FVector(Value.Z, UnrealY, Value.Y) * OpenBVEUnitsToCentimeters;
}

FVector AOpenBVEObjectImporter::ConvertOpenBVENormal(const FVector& Value) const
{
    const double UnrealY = bInvertOpenBVEHorizontalAxis ? -Value.X : Value.X;
    FVector Result(Value.Z, UnrealY, Value.Y);
    Result.Normalize();
    return Result;
}

void AOpenBVEObjectImporter::ClearImportedObjects()
{
    // Advance the importer epoch so any in-flight JSON parse completion is ignored.
    ++ImporterSessionGeneration;
    bSnapshotJsonParseInProgress = false;
    bPendingJsonParseIsTrain = false;
    PendingJsonParseRevision = INDEX_NONE;

    // Destroy components before clearing the collections that own their references.
    for (UProceduralMeshComponent* Component : ImportedComponents)
    {
        if (IsValid(Component))
        {
            Component->DestroyComponent();
        }
    }
    for (UProceduralMeshComponent* Component : ImportedTrainComponents)
    {
        if (IsValid(Component))
        {
            Component->DestroyComponent();
        }
    }

    ImportedComponents.Reset();
    ImportedComponentsByInstanceId.Reset();
    ImportedTrainComponents.Reset();
    ImportedTrainInteriorComponents.Reset();
    ImportedTrainComponentsByInstanceId.Reset();
    ImportedTrainMeshIdsByInstanceId.Reset();

    CachedSceneryRoot.Reset();
    CachedTrainRoot.Reset();
    CachedMeshDefinitions.Reset();
    CachedSceneryRevision = INDEX_NONE;
    CachedTrainRevision = INDEX_NONE;
    CachedSnapshotJsonLength = 0;

    bSnapshotProcessingActive = false;
    bActiveSnapshotIsTrain = false;
    ActiveSnapshotRevision = INDEX_NONE;
    ActiveSnapshotJson.Reset();
    bHasImportedSnapshot = false;
    ActiveSnapshotBuildRevision = INDEX_NONE;
    ActiveSnapshotInstanceCursor = 0;
    ActiveSnapshotBuildInstanceIds.Reset();
    ActiveSnapshotBuildCache.Reset();
    bPreparedTextureWaitCacheValid = false;
    bPreparedTextureWaitIsTrain = false;
    PreparedTextureWaitRevision = INDEX_NONE;
    PreparedRequiredTextureIds.Reset();

    // Old decode jobs retain the old queue/counter; their results cannot enter
    // the replacement queue created for the new session.
    PendingTextureResponseQueue.Empty();
    CompletedTextureDecodeQueue =
        MakeShared<FOpenBVETextureDecodeQueue, ESPMode::ThreadSafe>();
    CompletedTextureResultsPending =
        MakeShared<FThreadSafeCounter, ESPMode::ThreadSafe>();
    ActiveTextureDecodeJobs = 0;
    PendingTextureDecodeIds.Reset();
    FallbackTextureRequestedIds.Reset();

    DecodedTextures.Reset();
    CreatedTextures.Reset();
    PendingTextureMaterials.Reset();
    PendingNightTextureMaterials.Reset();
    PendingNightTextureFallbackMaterials.Reset();

    TextureRequestLastSentSeconds.Reset();
    QueuedTextureRequestIds.Reset();
    TextureRequestAttempts.Reset();
    TextureRequestsRequirePixels.Reset();
    FailedTextureIds.Reset();

    ImportedInstanceCount = 0;
    ImportedMeshCount = 0;
    LastProcessedSnapshotRevision = INDEX_NONE;
    LastProcessedTrainSnapshotRevision = INDEX_NONE;
}

void AOpenBVEObjectImporter::ImportSnapshot()
{
    if (!IsValid(IpcActor))
    {
        UE_LOG(LogTemp, Warning, TEXT("[OpenBVE Objects] IPC actor is unavailable."));
        return;
    }

    ImportSnapshotFromJson(
        IpcActor->StaticObjectSnapshotJson,
        false,
        IpcActor->StaticObjectSnapshotRevision);
}

void AOpenBVEObjectImporter::ImportTrainSnapshot()
{
    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[OpenBVE Train Snapshot Import] Called | IPCValid=%s | JSONValid=%s | JSONLength=%d | Revision=%d"),
        IsValid(IpcActor) ? TEXT("true") : TEXT("false"),
        (IsValid(IpcActor) && IpcActor->TrainObjectSnapshotJson.IsValid()) ? TEXT("true") : TEXT("false"),
        (IsValid(IpcActor) && IpcActor->TrainObjectSnapshotJson.IsValid()) ? IpcActor->TrainObjectSnapshotJson->Len() : 0,
        IsValid(IpcActor) ? IpcActor->TrainObjectSnapshotRevision : INDEX_NONE);

    if (!IsValid(IpcActor) || !IpcActor->TrainObjectSnapshotJson.IsValid() || IpcActor->TrainObjectSnapshotJson->IsEmpty())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[OpenBVE Train Objects] No train snapshot JSON is available."));
        return;
    }

    ImportSnapshotFromJson(
        IpcActor->TrainObjectSnapshotJson,
        true,
        IpcActor->TrainObjectSnapshotRevision);
}


void AOpenBVEObjectImporter::ImportSnapshotFromJson(
    TSharedPtr<FString, ESPMode::ThreadSafe>& SnapshotJson,
    bool bTrainSnapshot,
    int32 SnapshotRevision)
{
    if (bTrainSnapshot)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE Train Snapshot Import] Entered | JSONValid=%s | JSONLength=%d | Revision=%d"),
            SnapshotJson.IsValid() ? TEXT("true") : TEXT("false"),
            SnapshotJson.IsValid() ? SnapshotJson->Len() : 0,
            SnapshotRevision);
    }

    auto& TargetComponents = bTrainSnapshot
        ? ImportedTrainComponents
        : ImportedComponents;

    auto& TargetComponentsByInstanceId = bTrainSnapshot
        ? ImportedTrainComponentsByInstanceId
        : ImportedComponentsByInstanceId;
    

    // Select the cache belonging to this snapshot type.
    TSharedPtr<FJsonObject>& CachedRoot =
        bTrainSnapshot ? CachedTrainRoot : CachedSceneryRoot;

    int32& CachedRevision =
        bTrainSnapshot ? CachedTrainRevision : CachedSceneryRevision;

    const int32 CurrentRevision = SnapshotRevision;
    if (bTrainSnapshot && SnapshotJson.IsValid())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[OBUE CACHE CHECK] JSON length=%d | Current revision=%d | Cached revision=%d | Cache valid=%d"),
            SnapshotJson->Len(),
            SnapshotRevision,
            CachedRevision,
            CachedRoot.IsValid() ? 1 : 0);
    }
    // Parse each new snapshot revision off the game thread. The JSON tree is
    // handed back to the game thread before any importer state or UObjects are touched.
    if (!CachedRoot.IsValid() || CachedRevision != CurrentRevision)
    {
        if (bSnapshotJsonParseInProgress)
        {
            // The importer processes one active snapshot at a time. Avoid launching
            // duplicate work while this revision is being deserialized.
            return;
        }

        if (!SnapshotJson.IsValid() || SnapshotJson->IsEmpty())
        {
            UE_LOG(LogTemp, Warning,
                TEXT("[OpenBVE Objects] Snapshot JSON buffer is unavailable for revision %d."),
                CurrentRevision);
            return;
        }

        bSnapshotJsonParseInProgress = true;
        bPendingJsonParseIsTrain = bTrainSnapshot;
        PendingJsonParseRevision = CurrentRevision;

        const TWeakObjectPtr<AOpenBVEObjectImporter> WeakThis(this);
        const uint64 ParseSessionGeneration = ImporterSessionGeneration;
        const int32 JsonLength = SnapshotJson->Len();
        CachedSnapshotJsonLength = JsonLength;

        // Transfer shared ownership of the large JSON buffer into the worker task.
        TSharedPtr<FString, ESPMode::ThreadSafe> JsonToParse = MoveTemp(SnapshotJson);

        Async(EAsyncExecution::ThreadPool,
            [WeakThis,
            JsonToParse = MoveTemp(JsonToParse),
            bTrainSnapshot,
            CurrentRevision,
            ParseSessionGeneration,
            JsonLength]()
            {
                const double JsonParseStartSeconds = FPlatformTime::Seconds();
                TSharedPtr<FJsonObject> ParsedRoot;

                const TSharedRef<TJsonReader<>> Reader =
                    TJsonReaderFactory<>::Create(*JsonToParse);

                const bool bParseSucceeded =
                    FJsonSerializer::Deserialize(Reader, ParsedRoot) &&
                    ParsedRoot.IsValid();

                const double JsonParseMs =
                    (FPlatformTime::Seconds() - JsonParseStartSeconds) * 1000.0;

                AsyncTask(ENamedThreads::GameThread,
                    [WeakThis,
                     ParsedRoot = MoveTemp(ParsedRoot),
                     bParseSucceeded,
                     bTrainSnapshot,
                     CurrentRevision,
                     ParseSessionGeneration,
                     JsonParseMs,
                    JsonLength]() mutable
                    {
                        if (!WeakThis.IsValid())
                        {
                            return;
                        }

                        AOpenBVEObjectImporter* Importer = WeakThis.Get();

                        // Ignore a completion from an earlier IPC session.
                        if (Importer->ImporterSessionGeneration != ParseSessionGeneration)
                        {
                            return;
                        }

                        // Ignore a completion that no longer matches the active parse.
                        if (!Importer->bSnapshotJsonParseInProgress ||
                            Importer->bPendingJsonParseIsTrain != bTrainSnapshot ||
                            Importer->PendingJsonParseRevision != CurrentRevision)
                        {
                            return;
                        }

                        Importer->bSnapshotJsonParseInProgress = false;
                        Importer->bPendingJsonParseIsTrain = false;
                        Importer->PendingJsonParseRevision = INDEX_NONE;

                        if (!bParseSucceeded || !ParsedRoot.IsValid())
                        {
                            UE_LOG(
                                LogTemp,
                                Error,
                                TEXT("[OpenBVE Objects] %s snapshot JSON could not be parsed (revision %d)."),
                                bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
                                CurrentRevision);

                            // Mark the bad revision as consumed so it is not retried every frame.
                            if (bTrainSnapshot)
                            {
                                Importer->LastProcessedTrainSnapshotRevision = CurrentRevision;
                            }
                            else
                            {
                                Importer->LastProcessedSnapshotRevision = CurrentRevision;
                            }
                            return;
                        }

                        if (bTrainSnapshot)
                        {
                            Importer->CachedTrainRoot = MoveTemp(ParsedRoot);
                            Importer->CachedTrainRevision = CurrentRevision;
                        }
                        else
                        {
                            Importer->CachedSceneryRoot = MoveTemp(ParsedRoot);
                            Importer->CachedSceneryRevision = CurrentRevision;
                        }

                        const double JsonMiB =
                            static_cast<double>(JsonLength) * sizeof(TCHAR) /
                            (1024.0 * 1024.0);
                        const double ParseMiBPerSecond =
                            JsonParseMs > 0.0 ? JsonMiB / (JsonParseMs / 1000.0) : 0.0;

                        UE_LOG(
                            LogTemp,
                            Display,
                            TEXT("[OpenBVE PERF] %s | Background JSON parse: %.1f ms | JSON: %d characters / %.2f MiB | Parse throughput: %.2f MiB/s"),
                            bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
                            JsonParseMs,
                            JsonLength,
                            JsonMiB,
                            ParseMiBPerSecond);
                    });
            });

        return;
    }

    // Reuse the cached parsed JSON after its background parse has completed.
    TSharedPtr<FJsonObject> Root = CachedRoot;
    const double SnapshotPreparationStartSeconds = FPlatformTime::Seconds();

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[OpenBVE Objects] Preparing %s snapshot revision %d. Original JSON length: %d"),
        bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
        CurrentRevision,
        CachedSnapshotJsonLength);
        
        

   

    const TCHAR* SnapshotField =
        bTrainSnapshot ? TEXT("trainObjects") : TEXT("staticObjects");

    TSharedPtr<FJsonObject> Snapshot =
        GetObjectField(Root, SnapshotField);

    if (!Snapshot.IsValid())
    {
        Snapshot = Root;
    }

    const TArray<TSharedPtr<FJsonValue>>* MeshArray =
        GetArrayField(Snapshot, TEXT("meshDefinitions"));
    if (!MeshArray)
    {
        MeshArray = GetArrayField(Snapshot, TEXT("meshes"));
    }

    const TArray<TSharedPtr<FJsonValue>>* InstanceArray =
        GetArrayField(Snapshot, TEXT("instances"));

    if (!MeshArray || !InstanceArray)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[OpenBVE Objects] Snapshot is missing meshDefinitions/meshes or instances."));
        return;
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[OpenBVE Interior Trace] TrainSnapshot=%d | Root trainObjects=%d | Snapshot instances=%d | Instance count=%d"),
        bTrainSnapshot ? 1 : 0,
        Root.IsValid() && Root->HasField(TEXT("trainObjects")) ? 1 : 0,
        Snapshot.IsValid() && Snapshot->HasField(TEXT("instances")) ? 1 : 0,
        InstanceArray ? InstanceArray->Num() : -1
    );

    if (bTrainSnapshot && InstanceArray && InstanceArray->Num() > 0)
    {
        int32 FieldsPresent = 0;
        int32 BooleanReadsSuccessful = 0;
        int32 InteriorTrueCount = 0;

        int32 FirstInteriorIndex = INDEX_NONE;
        int32 FirstInteriorInstanceId = INDEX_NONE;
        int32 FirstInteriorMeshId = INDEX_NONE;

        for (int32 Index = 0; Index < InstanceArray->Num(); ++Index)
        {
            if (!(*InstanceArray)[Index].IsValid())
            {
                continue;
            }

            const TSharedPtr<FJsonObject> Instance =
                (*InstanceArray)[Index]->AsObject();

            if (bTrainSnapshot && Index == 209 && Instance.IsValid())
            {
                FString FieldNames;

                for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Instance->Values)
                {
                    if (!FieldNames.IsEmpty())
                    {
                        FieldNames += TEXT(", ");
                    }

                    FieldNames += Pair.Key;
                }

                FString InteriorValue;
                FString UpperInteriorValue;

                const bool bLowerFound =
                    Instance->TryGetStringField(TEXT("isInterior"), InteriorValue);

                const bool bUpperFound =
                    Instance->TryGetStringField(TEXT("IsInterior"), UpperInteriorValue);

                UE_LOG(
                    LogTemp,
                    Warning,
                    TEXT("[OpenBVE Interior Fields] Index=209 | Keys=[%s] | lower found=%d value=%s | upper found=%d value=%s"),
                    *FieldNames,
                    bLowerFound ? 1 : 0,
                    *InteriorValue,
                    bUpperFound ? 1 : 0,
                    *UpperInteriorValue
                );
            }

            if (!Instance.IsValid())
            {
                continue;
            }

            if (Instance->HasField(TEXT("isInterior")))
            {
                ++FieldsPresent;
            }

            bool bIsInterior = false;

            if (Instance->TryGetBoolField(
                TEXT("isInterior"),
                bIsInterior))
            {
                ++BooleanReadsSuccessful;

                if (bIsInterior)
                {
                    ++InteriorTrueCount;

                    if (FirstInteriorIndex == INDEX_NONE)
                    {
                        FirstInteriorIndex = Index;

                        double InstanceId = -1;
                        double MeshId = -1;

                        Instance->TryGetNumberField(
                            TEXT("instanceId"),
                            InstanceId);

                        Instance->TryGetNumberField(
                            TEXT("meshId"),
                            MeshId);

                        FirstInteriorInstanceId =
                            static_cast<int32>(InstanceId);

                        FirstInteriorMeshId =
                            static_cast<int32>(MeshId);
                    }
                }
            }
        }

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE Interior Trace] Train instances=%d | Fields present=%d | Boolean reads=%d | Interior true=%d | First interior index=%d | InstanceId=%d | MeshId=%d"),
            InstanceArray->Num(),
            FieldsPresent,
            BooleanReadsSuccessful,
            InteriorTrueCount,
            FirstInteriorIndex,
            FirstInteriorInstanceId,
            FirstInteriorMeshId
        );
    }
    // Validate received snapshot matrices and summarize material texture metadata.
    int32 InvalidMatrixCount = 0;
    int32 MaterialCount = 0;
    int32 TexturedMaterialCount = 0;
    int32 AlphaDisabledMaterialCount = 0;
    for (const TSharedPtr<FJsonValue>& MeshValue : *MeshArray)
    {
        if (!MeshValue.IsValid() || MeshValue->Type != EJson::Object) continue;
        const TSharedPtr<FJsonObject> Mesh = MeshValue->AsObject();
        const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
        if (!Mesh.IsValid() || !Mesh->TryGetArrayField(TEXT("materials"), Materials) || !Materials) continue;
        for (const TSharedPtr<FJsonValue>& MaterialValue : *Materials)
        {
            if (!MaterialValue.IsValid() || MaterialValue->Type != EJson::Object) continue;
            const TSharedPtr<FJsonObject> Material = MaterialValue->AsObject();
            if (!Material.IsValid()) continue;
            ++MaterialCount;
            FString DayTexture, NightTexture, LightMapTexture;
            Material->TryGetStringField(TEXT("daytimeTextureId"), DayTexture);
            Material->TryGetStringField(TEXT("nighttimeTextureId"), NightTexture);
            Material->TryGetStringField(TEXT("lightMapTextureId"), LightMapTexture);
            if (!DayTexture.IsEmpty() || !NightTexture.IsEmpty() || !LightMapTexture.IsEmpty()) ++TexturedMaterialCount;
            double Flags = 0.0;
            Material->TryGetNumberField(TEXT("flags"), Flags);
            if ((static_cast<int32>(Flags) & 16) != 0) ++AlphaDisabledMaterialCount;
        }
    }
    for (int32 Index = 0; Index < InstanceArray->Num(); ++Index)
    {
        if (!(*InstanceArray)[Index].IsValid() || (*InstanceArray)[Index]->Type != EJson::Object) continue;
        const TSharedPtr<FJsonObject> Instance = (*InstanceArray)[Index]->AsObject();
        if (!Instance.IsValid()) continue;
        const TArray<TSharedPtr<FJsonValue>>* Matrix = nullptr;
        bool bValidMatrix = Instance->TryGetArrayField(TEXT("modelMatrix"), Matrix) && Matrix && Matrix->Num() >= 16;
        if (bValidMatrix)
        {
            for (int32 ValueIndex = 0; ValueIndex < 16; ++ValueIndex)
            {
                if (!(*Matrix)[ValueIndex].IsValid() || (*Matrix)[ValueIndex]->Type != EJson::Number ||
                    !FMath::IsFinite((*Matrix)[ValueIndex]->AsNumber()))
                {
                    bValidMatrix = false;
                    break;
                }
            }
        }
        if (!bValidMatrix)
        {
            ++InvalidMatrixCount;
            double InstanceId = -1.0, MeshId = -1.0;
            Instance->TryGetNumberField(TEXT("instanceId"), InstanceId);
            Instance->TryGetNumberField(TEXT("meshId"), MeshId);
            UE_LOG(LogTemp, Warning,
                TEXT("[OpenBVE SNAPSHOT INVALID MATRIX] %s | Instance=%d | Mesh=%d | MatrixField=%s"),
                bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
                static_cast<int32>(InstanceId), static_cast<int32>(MeshId),
                Matrix ? TEXT("present") : TEXT("missing"));
        }
    }
    UE_LOG(LogTemp, Display,
        TEXT("[OpenBVE SNAPSHOT CONTENT] %s | Revision=%d | Meshes=%d | Instances=%d | InvalidMatrices=%d | Materials=%d | TexturedMaterials=%d | DisableTextureAlpha=%d"),
        bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"), CurrentRevision,
        MeshArray->Num(), InstanceArray->Num(), InvalidMatrixCount,
        MaterialCount, TexturedMaterialCount, AlphaDisabledMaterialCount);

    TMap<int32, TSharedPtr<FJsonObject>> MeshesById =
        CachedMeshDefinitions;

    for (const TSharedPtr<FJsonValue>& MeshValue : *MeshArray)
    {
        if (!MeshValue.IsValid() || MeshValue->Type != EJson::Object)
        {
            continue;
        }

        TSharedPtr<FJsonObject> Mesh = MeshValue->AsObject();
        double MeshIdNumber = INDEX_NONE;

        if (Mesh.IsValid() &&
            Mesh->TryGetNumberField(TEXT("meshId"), MeshIdNumber))
        {
            const int32 MeshId = static_cast<int32>(MeshIdNumber);

            CachedMeshDefinitions.Add(MeshId, Mesh);
            MeshesById.Add(MeshId, Mesh);
        }
    }

    // Identify the meshes referenced by this snapshot. Their textures are
    // required for correct material selection (especially texture alpha).
    // Other mesh textures are still requested in advance, but must not hold
    // up importing the current snapshot.
    TSet<int32> SnapshotMeshIds;

    for (const TSharedPtr<FJsonValue>& InstanceValue : *InstanceArray)
    {
        if (!InstanceValue.IsValid() || InstanceValue->Type != EJson::Object)
        {
            continue;
        }

        const TSharedPtr<FJsonObject> Instance = InstanceValue->AsObject();
        double MeshIdNumber = INDEX_NONE;

        if (Instance.IsValid() &&
            Instance->TryGetNumberField(TEXT("meshId"), MeshIdNumber))
        {
            SnapshotMeshIds.Add(static_cast<int32>(MeshIdNumber));
        }
    }

    TSet<FString> RequiredTextureIds;

    auto CollectMeshTextureIds =
        [](const TSharedPtr<FJsonObject>& Mesh, TSet<FString>& OutTextureIds)
    {
        if (!Mesh.IsValid())
        {
            return;
        }

        const TArray<TSharedPtr<FJsonValue>>* Materials =
            GetArrayField(Mesh, TEXT("materials"));

        if (!Materials)
        {
            return;
        }

        const TCHAR* TextureFields[] =
        {
            TEXT("daytimeTextureId"),
            TEXT("nighttimeTextureId"),
            TEXT("lightMapTextureId")
        };

        for (const TSharedPtr<FJsonValue>& MaterialValue : *Materials)
        {
            if (!MaterialValue.IsValid() ||
                MaterialValue->Type != EJson::Object)
            {
                continue;
            }

            const TSharedPtr<FJsonObject> Material = MaterialValue->AsObject();

            for (const TCHAR* Field : TextureFields)
            {
                FString TextureId;

                if (Material->TryGetStringField(Field, TextureId) &&
                    !TextureId.IsEmpty())
                {
                    OutTextureIds.Add(TextureId);
                }
            }
        }
    };

    // Collect textures for the meshes actually referenced by this snapshot.
    for (int32 MeshId : SnapshotMeshIds)
    {
        if (const TSharedPtr<FJsonObject>* Mesh = MeshesById.Find(MeshId))
        {
            CollectMeshTextureIds(*Mesh, RequiredTextureIds);
        }
    }

    // Log material texture IDs during snapshot preparation, rather than during
    // component creation. Existing train components skip material creation on
    // later snapshots, but their source material definitions are still available here.
    if (bTrainSnapshot)
    {
        for (int32 MeshId : SnapshotMeshIds)
        {
            const TSharedPtr<FJsonObject>* Mesh = MeshesById.Find(MeshId);
            if (!Mesh || !Mesh->IsValid())
            {
                continue;
            }

            const TArray<TSharedPtr<FJsonValue>>* Materials =
                GetArrayField(*Mesh, TEXT("materials"));

            if (!Materials)
            {
                continue;
            }

            for (int32 MaterialIndex = 0;
                MaterialIndex < Materials->Num();
                ++MaterialIndex)
            {
                const TSharedPtr<FJsonValue>& MaterialValue = (*Materials)[MaterialIndex];
                if (!MaterialValue.IsValid() ||
                    MaterialValue->Type != EJson::Object)
                {
                    continue;
                }

                const TSharedPtr<FJsonObject> MaterialObject =
                    MaterialValue->AsObject();

                FString DaytimeTextureId;
                FString NighttimeTextureId;

                MaterialObject->TryGetStringField(
                    TEXT("daytimeTextureId"),
                    DaytimeTextureId);

                MaterialObject->TryGetStringField(
                    TEXT("nighttimeTextureId"),
                    NighttimeTextureId);

                
            }
        }
    }

    // While waiting for this revision's textures, avoid rebuilding mesh maps,
    // rescanning instances, and repeating diagnostic traversals every frame.
    if (bPreparedTextureWaitCacheValid &&
        bPreparedTextureWaitIsTrain == bTrainSnapshot &&
        PreparedTextureWaitRevision == CurrentRevision)
    {
        int32 MissingCachedTextureCount = 0;
        for (const FString& TextureId : PreparedRequiredTextureIds)
        {
            if (DecodedTextures.Contains(TextureId) ||
                FailedTextureIds.Contains(TextureId))
            {
                continue;
            }

            RequestTextureWithRecovery(TextureId);
            ++MissingCachedTextureCount;
        }

        if (MissingCachedTextureCount > 0)
        {
            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE Textures] Waiting for %d cached current-snapshot textures."),
                MissingCachedTextureCount);
            return;
        }

        // All required textures are ready. Fall through to the normal import path.
        bPreparedTextureWaitCacheValid = false;
        PreparedRequiredTextureIds.Reset();
    }
    else if (bPreparedTextureWaitCacheValid)
    {
        // A different snapshot revision became active before the previous
        // wait completed. Discard the old revision's required-texture set.
        bPreparedTextureWaitCacheValid = false;
        PreparedRequiredTextureIds.Reset();
    }

    if (IsValid(IpcActor))
    {
        // Request current-snapshot textures first so their materials can be
        // selected and the visible geometry can be imported promptly.
        for (const FString& TextureId : RequiredTextureIds)
        {
            if (!DecodedTextures.Contains(TextureId) &&
                !FailedTextureIds.Contains(TextureId))
            {
                RequestTextureWithRecovery(TextureId);
            }
        }

        // Do not preload textures from unrelated cached mesh definitions.
        // The importer waits for every texture referenced by this snapshot before
        // marking it complete, so the next snapshot cannot begin while this
        // snapshot's texture imports are still in flight.
    }

    // Wait only for textures referenced by this snapshot. Textures belonging
    // to distant/future objects continue loading in the background.
    int32 MissingRequiredTextureCount = 0;

    for (const FString& TextureId : RequiredTextureIds)
    {
        if (!DecodedTextures.Contains(TextureId) &&
            !FailedTextureIds.Contains(TextureId))
        {
            if (MissingRequiredTextureCount < 10)
            {
                UE_LOG(
                    LogTemp,
                    Warning,
                    TEXT("[OpenBVE Textures] Still waiting for required texture: %s"),
                    *TextureId);
            }

            ++MissingRequiredTextureCount;
        }
    }

    const double SnapshotPreparationMs =
        (FPlatformTime::Seconds() - SnapshotPreparationStartSeconds) * 1000.0;

    if (SnapshotPreparationMs >= 1.0)
    {
        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE PERF] %s | Snapshot preparation: %.1f ms | Instances: %d | Mesh definitions: %d | Required textures: %d | Missing textures: %d"),
            bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
            SnapshotPreparationMs,
            InstanceArray ? InstanceArray->Num() : 0,
            MeshArray ? MeshArray->Num() : 0,
            RequiredTextureIds.Num(),
            MissingRequiredTextureCount);
    }

    if (MissingRequiredTextureCount > 0)
    {
        // Cache the required set for this exact snapshot. The next Tick can
        // check readiness without repeating the expensive discovery scans.
        bPreparedTextureWaitCacheValid = true;
        bPreparedTextureWaitIsTrain = bTrainSnapshot;
        PreparedTextureWaitRevision = CurrentRevision;
        PreparedRequiredTextureIds = MoveTemp(RequiredTextureIds);

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE Textures] Waiting for %d current-snapshot textures; cached the required set."),
            MissingRequiredTextureCount);

        return;
    }

    const double SnapshotBuildStartSeconds = FPlatformTime::Seconds();

    int32 InteriorInstancesInSnapshot = 0;
    int32 ExistingInteriorInstances = 0;
    int32 NewlyCreatedInteriorComponents = 0;
    int32 DayNightBlendInstanceCount = 0;
    double MinDayNightBlend = 255.0;
    double MaxDayNightBlend = 0.0;
    int32 DayNightBlendDebugCount = 0;

    // These caches survive tick yields so mesh geometry and MIDs are not
    // rebuilt when a snapshot resumes on the next frame.
    if (!ActiveSnapshotBuildCache.IsValid())
    {
        ActiveSnapshotBuildCache = MakeShared<FOpenBVESnapshotBuildCache>();
    }
    int32 InteriorFieldPresentCount = 0;
    int32 InteriorBoolReadCount = 0;
    int32 InteriorTrueCount = 0;

    int32 DebugMissingMesh = 0;
    int32 DebugMissingPosition = 0;
    int32 DebugInvalidInstance = 0;
    int32 DebugExistingComponent = 0;
    int32 DebugCreatedComponent = 0;

    // Break the initial snapshot build cost into measurable game-thread stages.
    double MeshGeometryConversionSeconds = 0.0;
    double ComponentCreationSeconds = 0.0;
    double MeshSectionCreationSeconds = 0.0;
    double MaterialSetupSeconds = 0.0;
    int32 NewProceduralComponents = 0;
    int32 CreatedMeshSections = 0;
    int32 MaterialSectionsProcessed = 0;

    // Initialize persistent build state once for this snapshot revision.
    // The complete target ID set is retained until final cleanup.
    if (ActiveSnapshotBuildRevision != CurrentRevision ||
        bActiveSnapshotBuildIsTrain != bTrainSnapshot)
    {
        ActiveSnapshotBuildRevision = CurrentRevision;
        bActiveSnapshotBuildIsTrain = bTrainSnapshot;
        ActiveSnapshotInstanceCursor = 0;
        ActiveSnapshotBuildInstanceIds.Reset();
        ActiveSnapshotBuildCache = MakeShared<FOpenBVESnapshotBuildCache>();

        for (const TSharedPtr<FJsonValue>& InstanceValue : *InstanceArray)
        {
            if (!InstanceValue.IsValid() || InstanceValue->Type != EJson::Object)
            {
                continue;
            }

            const TSharedPtr<FJsonObject> Instance = InstanceValue->AsObject();
            double InstanceIdNumber = INDEX_NONE;
            if (Instance.IsValid() &&
                Instance->TryGetNumberField(TEXT("instanceId"), InstanceIdNumber))
            {
                ActiveSnapshotBuildInstanceIds.Add(static_cast<int32>(InstanceIdNumber));
            }
        }
    }

    // Bind cache references only after any revision change has replaced the
    // shared cache object. Binding them earlier would leave dangling references.
    auto& SnapshotSectionCache = ActiveSnapshotBuildCache->Sections;
    auto& SnapshotMaterialCache = ActiveSnapshotBuildCache->Materials;

    TSet<int32>& SnapshotInstanceIds = ActiveSnapshotBuildInstanceIds;

    // Resume at the first unprocessed instance on each tick. Check the budget
    // between instances so both creation and existing-component updates yield.
    constexpr int32 MaxNewComponentsPerTick = 6;
    constexpr double MaxSnapshotBuildMsPerTick = 6.0;

    while (ActiveSnapshotInstanceCursor < InstanceArray->Num())
    {
        const double BuildElapsedBeforeInstanceMs =
            (FPlatformTime::Seconds() - SnapshotBuildStartSeconds) * 1000.0;
        if (NewProceduralComponents >= MaxNewComponentsPerTick ||
            BuildElapsedBeforeInstanceMs >= MaxSnapshotBuildMsPerTick)
        {
            ImportedInstanceCount = TargetComponentsByInstanceId.Num();
            ImportedMeshCount = MeshesById.Num();

            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE PERF] %s BUILD TICK STAGES | Geometry: %.2f ms | Component create/register: %.2f ms (%d) | Mesh sections: %.2f ms (%d) | Material processing: %.2f ms (%d sections)"),
                bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
                MeshGeometryConversionSeconds * 1000.0,
                ComponentCreationSeconds * 1000.0,
                NewProceduralComponents,
                MeshSectionCreationSeconds * 1000.0,
                CreatedMeshSections,
                MaterialSetupSeconds * 1000.0,
                MaterialSectionsProcessed);

            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE PERF] %s BUILD YIELDED | Next instance: %d/%d | New components this tick: %d | Registered instances: %d | Elapsed: %.2f ms"),
                bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
                ActiveSnapshotInstanceCursor,
                InstanceArray->Num(),
                NewProceduralComponents,
                ImportedInstanceCount,
                BuildElapsedBeforeInstanceMs);
            return;
        }

        const TSharedPtr<FJsonValue>& InstanceValue =
            (*InstanceArray)[ActiveSnapshotInstanceCursor++];
        if (!InstanceValue.IsValid() || InstanceValue->Type != EJson::Object)
        {
            continue;
        }

        TSharedPtr<FJsonObject> Instance = InstanceValue->AsObject();

        double MeshIdNumber = INDEX_NONE;
        double InstanceIdNumber = INDEX_NONE;

        bool bIsInterior = false;
        bool bInteriorFieldRead = false;

        if (bTrainSnapshot && Instance.IsValid())
        {
            if (Instance->HasField(TEXT("isInterior")))
            {
                ++InteriorFieldPresentCount;
            }

            bInteriorFieldRead = Instance->TryGetBoolField(
                TEXT("isInterior"),
                bIsInterior);

            if (bInteriorFieldRead)
            {
                ++InteriorBoolReadCount;
            }

            if (bIsInterior)
            {
                ++InteriorTrueCount;
            }
        }

        if (!Instance.IsValid() ||
            !Instance->TryGetNumberField(TEXT("meshId"), MeshIdNumber) ||
            !Instance->TryGetNumberField(TEXT("instanceId"), InstanceIdNumber))
        {
            continue;
        }

        double DaytimeNighttimeBlend = 0.0;

        if (Instance->TryGetNumberField(
            TEXT("daytimeNighttimeBlend"),
            DaytimeNighttimeBlend))
        {
            MinDayNightBlend = FMath::Min(
                MinDayNightBlend,
                DaytimeNighttimeBlend);

            MaxDayNightBlend = FMath::Max(
                MaxDayNightBlend,
                DaytimeNighttimeBlend);

            ++DayNightBlendInstanceCount;
        }

        if (Instance->TryGetNumberField(
            TEXT("daytimeNighttimeBlend"),
            DaytimeNighttimeBlend))
        {
            if (DayNightBlendDebugCount < 5)
            {
                UE_LOG(
                    LogTemp,
                    Warning,
                    TEXT("[OpenBVE DayNight Debug] Instance=%d | Blend=%f"),
                    static_cast<int32>(InstanceIdNumber),
                    DaytimeNighttimeBlend
                );

                ++DayNightBlendDebugCount;
            }
        }

        const int32 InstanceId =
            static_cast<int32>(InstanceIdNumber);

        SnapshotInstanceIds.Add(InstanceId);

        // A stable train element may switch prototypes when an animated
        // additional group changes. Never keep the old mesh under the new ID.
        if (bTrainSnapshot)
        {
            const int32 IncomingMeshId = static_cast<int32>(MeshIdNumber);
            const int32* ExistingMeshId =
                ImportedTrainMeshIdsByInstanceId.Find(InstanceId);
            if (ExistingMeshId && *ExistingMeshId != IncomingMeshId)
            {
                const int32 PreviousMeshId = *ExistingMeshId;
                if (TObjectPtr<UProceduralMeshComponent>* ExistingComponent =
                    TargetComponentsByInstanceId.Find(InstanceId))
                {
                    UProceduralMeshComponent* Component = ExistingComponent->Get();
                    if (IsValid(Component))
                    {
                        TargetComponents.Remove(Component);
                        ImportedTrainInteriorComponents.Remove(Component);
                        Component->DestroyComponent();
                    }
                }

                TargetComponentsByInstanceId.Remove(InstanceId);
                ImportedTrainMeshIdsByInstanceId.Remove(InstanceId);
                UE_LOG(
                    LogTemp,
                    Warning,
                    TEXT("[OpenBVE Train Objects] Rebuilding instance %d because mesh changed (%d -> %d)."),
                    InstanceId,
                    PreviousMeshId,
                    IncomingMeshId);
            }
        }
        double DaytimeNighttimeBlendValue = 0.0;

        Instance->TryGetNumberField(
            TEXT("daytimeNighttimeBlend"),
            DaytimeNighttimeBlendValue);

        const float NightBlend = bTrainSnapshot
            ? FMath::Clamp(
                static_cast<float>(DaytimeNighttimeBlendValue) / 255.0f,
                0.0f,
                1.0f)
            : 0.0f;


        if (bTrainSnapshot && bIsInterior)
        {
            ++InteriorInstancesInSnapshot;
        }

        if (TObjectPtr<UProceduralMeshComponent>* ExistingComponent =
            TargetComponentsByInstanceId.Find(InstanceId))
        {
            if (IsValid(ExistingComponent->Get()))
            {
                UProceduralMeshComponent* Component = ExistingComponent->Get();
                if (bTrainSnapshot)
                {
                    for (int32 MaterialIndex = 0;
                        MaterialIndex < Component->GetNumMaterials();
                        ++MaterialIndex)
                    {
                        UMaterialInstanceDynamic* ComponentMID =
                            Cast<UMaterialInstanceDynamic>(
                                Component->GetMaterial(MaterialIndex));

                        if (ComponentMID)
                        {
                            ComponentMID->SetScalarParameterValue(
                                TEXT("OpenBVENightBlend"),
                                NightBlend);
                        }
                    }
                }
                // Update the existing component's position from the latest snapshot.
                // This is important because train objects move between snapshots.
                
                
                {
                    TArray<double> PositionValues;
                    TArray<double> ModelMatrixValues;

                    const bool bHasModelMatrix =
                        ReadNumberArray(
                            Instance,
                            TEXT("modelMatrix"),
                            ModelMatrixValues) &&
                        ModelMatrixValues.Num() >= 16;

                    FVector OpenBVEPosition = FVector::ZeroVector;
                    bool bHasPosition = false;

                    // Train object placement is encoded in the model-matrix
                    // translation. Scenery placement comes from worldPosition.
                    if (bTrainSnapshot && bHasModelMatrix)
                    {
                        OpenBVEPosition = FVector(
                            ModelMatrixValues[12],
                            ModelMatrixValues[13],
                            -ModelMatrixValues[14]);
                        bHasPosition = true;
                    }
                    else if (ReadNumberArray(
                        Instance,
                        TEXT("worldPosition"),
                        PositionValues) &&
                        PositionValues.Num() >= 3)
                    {
                        OpenBVEPosition = FVector(
                            PositionValues[0],
                            PositionValues[1],
                            PositionValues[2]);
                        bHasPosition = true;
                    }
                    else if (bHasModelMatrix)
                    {
                        // Compatibility fallback for snapshots without worldPosition.
                        OpenBVEPosition = FVector(
                            ModelMatrixValues[12],
                            ModelMatrixValues[13],
                            -ModelMatrixValues[14]);
                        bHasPosition = true;
                    }

                    if (bHasPosition)
                    {
                        Component->SetWorldLocation(
                            GetActorTransform().TransformPosition(
                                ConvertOpenBVEPosition(OpenBVEPosition)));
                    }

                    // Update the existing component's rotation.
                    if (bHasModelMatrix)
                    {
                    FMatrix SourceMatrix = FMatrix::Identity;

                    for (int32 Row = 0; Row < 4; ++Row)
                    {
                        for (int32 Column = 0; Column < 4; ++Column)
                        {
                            SourceMatrix.M[Row][Column] =
                                ModelMatrixValues[Row * 4 + Column];
                        }
                    }

                    // Position is handled separately through worldPosition.
                    SourceMatrix.M[3][0] = 0.0;
                    SourceMatrix.M[3][1] = 0.0;
                    SourceMatrix.M[3][2] = 0.0;

                    // OpenBVE (X,Y,Z) -> Unreal (Z,-X,Y).
                    const FMatrix AxisConversion(
                        FPlane(0, -1, 0, 0),
                        FPlane(0, 0, 1, 0),
                        FPlane(1, 0, 0, 0),
                        FPlane(0, 0, 0, 1));

                    const FMatrix ConvertedMatrix =
                        AxisConversion.GetTransposed() *
                        SourceMatrix *
                        AxisConversion;

                    FRotator ObjectRotator =
                        FTransform(ConvertedMatrix).Rotator();

                    // Correct the reversed pitch direction.
                    ObjectRotator.Pitch *= -1.0;

                    const FQuat ObjectRotation =
                        ObjectRotator.Quaternion();

                    Component->SetWorldRotation(
                        GetActorQuat() * ObjectRotation);
                }
                }

                // Keep the existing interior/exterior classification.
                if (bTrainSnapshot)
                {
                    if (bIsInterior)
                    {
                        ImportedTrainInteriorComponents.AddUnique(Component);
                        ++ExistingInteriorInstances;
                    }
                    else
                    {
                        ImportedTrainInteriorComponents.Remove(Component);
                    }
                }
            }
            ++DebugExistingComponent;
            continue;
        }

        const TSharedPtr<FJsonObject>* MeshPtr = MeshesById.Find(static_cast<int32>(MeshIdNumber));
        if (!MeshPtr || !MeshPtr->IsValid())
        {
            ++DebugMissingMesh;
            continue;
        }
        const TSharedPtr<FJsonObject> Mesh = *MeshPtr;

        TArray<double> PositionValues;
        if (!ReadNumberArray(Instance, TEXT("worldPosition"), PositionValues) ||
            PositionValues.Num() < 3)
        {
            ++DebugMissingPosition;
            continue;
        }

        const int32 CurrentMeshId =
            static_cast<int32>(MeshIdNumber);

        TMap<int32, FOpenBVESectionBuildData>* CachedSections =
            SnapshotSectionCache.Find(CurrentMeshId);

        if (!CachedSections)
        {
            const double GeometryConversionStartSeconds = FPlatformTime::Seconds();
            TArray<TArray<double>> SourceVertices;

            const TArray<TSharedPtr<FJsonValue>>* VertexArray =
                GetArrayField(Mesh, TEXT("vertices"));

            if (!VertexArray)
            {
                continue;
            }

            for (const TSharedPtr<FJsonValue>& VertexValue : *VertexArray)
            {
                TArray<double> Vertex;

                if (!ReadNumberArrayValue(VertexValue, Vertex))
                {
                    Vertex.Reset();
                }

                SourceVertices.Add(MoveTemp(Vertex));
            }

            const TArray<TSharedPtr<FJsonValue>>* FaceArray =
                GetArrayField(Mesh, TEXT("faces"));

            if (!FaceArray)
            {
                continue;
            }

            TMap<int32, FOpenBVESectionBuildData> Sections;

            for (const TSharedPtr<FJsonValue>& FaceValue : *FaceArray)
            {
                if (!FaceValue.IsValid() || FaceValue->Type != EJson::Object)
                {
                    continue;
                }

                TSharedPtr<FJsonObject> Face = FaceValue->AsObject();
                double MaterialIndexNumber = 0.0;
                Face->TryGetNumberField(TEXT("materialIndex"), MaterialIndexNumber);
                const int32 MaterialIndex = static_cast<int32>(MaterialIndexNumber);

                const TArray<TSharedPtr<FJsonValue>>* FaceVertices =
                    GetArrayField(Face, TEXT("vertices"));
                if (!FaceVertices || FaceVertices->Num() < 3)
                {
                    continue;
                }

                FOpenBVESectionBuildData& Section = Sections.FindOrAdd(MaterialIndex);

                struct FCorner
                {
                    int32 Index = INDEX_NONE;
                    FVector Normal = FVector::UpVector;
                };
                TArray<FCorner> Corners;

                for (const TSharedPtr<FJsonValue>& CornerValue : *FaceVertices)
                {
                    if (!CornerValue.IsValid() || CornerValue->Type != EJson::Object)
                    {
                        continue;
                    }

                    TSharedPtr<FJsonObject> CornerObject = CornerValue->AsObject();
                    double IndexNumber = INDEX_NONE;
                    CornerObject->TryGetNumberField(TEXT("index"), IndexNumber);

                    const TArray<TSharedPtr<FJsonValue>>* NormalArray =
                        GetArrayField(CornerObject, TEXT("normal"));

                    FVector Normal = FVector::UpVector;
                    if (NormalArray && NormalArray->Num() >= 3 &&
                        (*NormalArray)[0].IsValid() &&
                        (*NormalArray)[1].IsValid() &&
                        (*NormalArray)[2].IsValid())
                    {
                        Normal = FVector(
                            (*NormalArray)[0]->AsNumber(),
                            (*NormalArray)[1]->AsNumber(),
                            (*NormalArray)[2]->AsNumber());
                    }

                    Corners.Add({ static_cast<int32>(IndexNumber), Normal });
                }

                // OpenBVE's exported face-corner stream can contain an already-
                // triangulated list. In that representation each consecutive group
                // of three corners is an independent triangle (the supplied sample
                // has 21 corners with the normal changing at each group of three).
                // Feeding that stream to a triangle fan incorrectly connects distant
                // triangles and produces large wedge-shaped surfaces.
                //
                // Keep ordinary triangles and quads as polygons (a quad is split
                // into two triangles). For larger streams divisible by three, retain
                // the explicit triangle grouping. This also preserves per-corner
                // normals and UVs because each output corner gets its own vertex.
                auto AppendTriangle = [&](const FCorner& A, const FCorner& B, const FCorner& C)
                    {
                        FCorner TriangleCorners[3];
                        if (bReverseTriangleWinding)
                        {
                            TriangleCorners[0] = A;
                            TriangleCorners[1] = C;
                            TriangleCorners[2] = B;
                        }
                        else
                        {
                            TriangleCorners[0] = A;
                            TriangleCorners[1] = B;
                            TriangleCorners[2] = C;
                        }
                        for (const FCorner& Corner : TriangleCorners)
                        {
                            if (!SourceVertices.IsValidIndex(Corner.Index) ||
                                SourceVertices[Corner.Index].Num() < 3)
                            {
                                return; // Reject the whole triangle; never leave partial indices.
                            }
                        }

                        const int32 FirstIndex = Section.Vertices.Num();
                        for (const FCorner& Corner : TriangleCorners)
                        {
                            AddFaceCorner(
                                Corner.Index,
                                SourceVertices,
                                Corner.Normal,
                                OpenBVEUnitsToCentimeters,
                                bInvertOpenBVEHorizontalAxis,
                                Section.Vertices,
                                Section.Normals,
                                Section.UVs,
                                Section.Tangents,
                                Section.Colors);
                        }

                        if (Section.Vertices.Num() == FirstIndex + 3)
                        {
                            Section.Triangles.Add(FirstIndex);
                            Section.Triangles.Add(FirstIndex + 1);
                            Section.Triangles.Add(FirstIndex + 2);
                        }
                    };

                if (Corners.Num() > 4 && (Corners.Num() % 3) == 0)
                {
                    // Explicit triangle-list representation: (0,1,2), (3,4,5), ...
                    for (int32 CornerIndex = 0; CornerIndex + 2 < Corners.Num(); CornerIndex += 3)
                    {
                        AppendTriangle(
                            Corners[CornerIndex],
                            Corners[CornerIndex + 1],
                            Corners[CornerIndex + 2]);
                    }
                }
                else
                {
                    // Normal OpenBVE polygon face: triangle or quad (and any
                    // non-triangle-list polygon) triangulated as a fan.
                    for (int32 Triangle = 1; Triangle + 1 < Corners.Num(); ++Triangle)
                    {
                        AppendTriangle(
                            Corners[0],
                            Corners[Triangle],
                            Corners[Triangle + 1]);
                    }
                }
            }
            CachedSections = &SnapshotSectionCache.Add(
                CurrentMeshId,
                MoveTemp(Sections));

            MeshGeometryConversionSeconds +=
                FPlatformTime::Seconds() - GeometryConversionStartSeconds;
        }

        TMap<int32, FOpenBVESectionBuildData>& Sections = *CachedSections;

        const double ComponentCreationStartSeconds = FPlatformTime::Seconds();
        UProceduralMeshComponent* ProcMesh = NewObject<UProceduralMeshComponent>(
            this,
            UProceduralMeshComponent::StaticClass(),
            NAME_None,
            RF_Transactional);

        if (!ProcMesh)
        {
            continue;
        }

        ProcMesh->SetupAttachment(RootComponent);
        ProcMesh->SetMobility(EComponentMobility::Movable);
        ProcMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ProcMesh->bUseAsyncCooking = false;
        ProcMesh->RegisterComponent();
        ComponentCreationSeconds +=
            FPlatformTime::Seconds() - ComponentCreationStartSeconds;
        ++NewProceduralComponents;

        TArray<int32> SortedMaterialIndices;
        Sections.GetKeys(SortedMaterialIndices);
        SortedMaterialIndices.Sort();

        for (int32 MaterialIndex : SortedMaterialIndices)
        {
            FOpenBVESectionBuildData& Section = Sections.FindChecked(MaterialIndex);
            if (Section.Triangles.Num() < 3)
            {
                continue;
            }

            const double MeshSectionStartSeconds = FPlatformTime::Seconds();
            ProcMesh->CreateMeshSection(
                MaterialIndex,
                Section.Vertices,
                Section.Triangles,
                Section.Normals,
                Section.UVs,
                Section.Colors,
                Section.Tangents,
                false);
            MeshSectionCreationSeconds +=
                FPlatformTime::Seconds() - MeshSectionStartSeconds;
            ++CreatedMeshSections;

            const double MaterialSetupStartSeconds = FPlatformTime::Seconds();
            const TArray<TSharedPtr<FJsonValue>>* Materials =
                GetArrayField(Mesh, TEXT("materials"));
            if (Materials && Materials->IsValidIndex(MaterialIndex) &&
                (*Materials)[MaterialIndex].IsValid() &&
                (*Materials)[MaterialIndex]->Type == EJson::Object)
            {
                const FLinearColor Color =
                    ReadMaterialColor((*Materials)[MaterialIndex]->AsObject());

                TSharedPtr<FJsonObject> MaterialObject =
                    (*Materials)[MaterialIndex]->AsObject();

                double BlendModeValue = 0.0;
                double FlagsValue = 0.0;

                MaterialObject->TryGetNumberField(
                    TEXT("blendMode"),
                    BlendModeValue);

                MaterialObject->TryGetNumberField(
                    TEXT("flags"),
                    FlagsValue);

                FString DaytimeTextureId;

                MaterialObject->TryGetStringField(
                    TEXT("daytimeTextureId"),
                    DaytimeTextureId);

                FString NighttimeTextureId;

                MaterialObject->TryGetStringField(
                    TEXT("nighttimeTextureId"),
                    NighttimeTextureId);

                const bool bIsAdditive =
                    static_cast<int32>(BlendModeValue) == 1;

                // OpenBVE's emissive flag is preferred, but some exported
                // materials carry a non-black emissiveColor with Flags == 0.
                TArray<double> EmissiveValues;
                const bool bHasEmissiveColor =
                    ReadNumberArray(
                        MaterialObject,
                        TEXT("emissiveColor"),
                        EmissiveValues);

                const bool bHasNonBlackEmissiveColor =
                    bHasEmissiveColor &&
                    EmissiveValues.Num() >= 3 &&
                    (EmissiveValues[0] > 0.0 ||
                     EmissiveValues[1] > 0.0 ||
                     EmissiveValues[2] > 0.0);

                const bool bHasEmissiveFlag =
                    (static_cast<int32>(FlagsValue) & 1) != 0;
                const bool bIsEmissive =
                    bHasEmissiveFlag || bHasNonBlackEmissiveColor;

                UE_LOG(
                    LogTemp,
                    Display,
                    TEXT("[OpenBVE Emissive Detection] Mesh %d | Material %d | Flag: %s | NonBlackColor: %s | IsEmissive: %s"),
                    static_cast<int32>(MeshIdNumber),
                    MaterialIndex,
                    bHasEmissiveFlag ? TEXT("true") : TEXT("false"),
                    bHasNonBlackEmissiveColor ? TEXT("true") : TEXT("false"),
                    bIsEmissive ? TEXT("true") : TEXT("false"));

                const bool bHasMaterialAlpha =
                    Color.A < 0.999f;

                const bool bHasDaytimeTexture =
                    !DaytimeTextureId.IsEmpty();

                // OpenBVE MaterialFlags::DisableTextureAlpha = 16
                const bool bDisableTextureAlpha =
                    (static_cast<int32>(FlagsValue) & 16) != 0;

                const FOpenBVETexturePixels* TexturePixels =
                    bHasDaytimeTexture
                    ? DecodedTextures.Find(DaytimeTextureId)
                    : nullptr;

                const bool bUseTextureAlpha =
                    bHasDaytimeTexture &&
                    !bDisableTextureAlpha &&
                    TexturePixels &&
                    TexturePixels->bHasTransparency;

                UMaterialInterface* ParentMaterial = nullptr;

                if (bIsAdditive && IsValid(AdditiveMaterialTemplate))
                {
                    // Additive materials retain their dedicated blend-mode template.
                    ParentMaterial = AdditiveMaterialTemplate.Get();
                }
                else if (bTrainSnapshot &&
                    !DaytimeTextureId.IsEmpty() &&
                    !NighttimeTextureId.IsEmpty() &&
                    DaytimeTextureId == NighttimeTextureId)
                {
                    // When day and night use the same texture, retain the
                    // original unlit appearance. Different day/night textures
                    // use the lit branch below so received shadows affect the blend.
                    if (bHasMaterialAlpha &&
                        IsValid(TranslucentUnlitMaterialTemplate))
                    {
                        ParentMaterial = TranslucentUnlitMaterialTemplate.Get();
                    }
                    else if (bUseTextureAlpha &&
                        IsValid(MaskedUnlitMaterialTemplate))
                    {
                        ParentMaterial = MaskedUnlitMaterialTemplate.Get();
                    }
                    else if (IsValid(UnlitMaterialTemplate))
                    {
                        ParentMaterial = UnlitMaterialTemplate.Get();
                    }
                    else if (bUseTextureAlpha &&
                        IsValid(MaskedDitherMaterialTemplate))
                    {
                        ParentMaterial = MaskedDitherMaterialTemplate.Get();
                    }
                    else if ((bHasMaterialAlpha || bUseTextureAlpha) &&
                        IsValid(TranslucentMaterialTemplate))
                    {
                        ParentMaterial = TranslucentMaterialTemplate.Get();
                    }
                    else if (IsValid(TexturedMaterialTemplate))
                    {
                        ParentMaterial = TexturedMaterialTemplate.Get();
                    }
                }
                else if (bTrainSnapshot)
                {
                    // Train faces without a nighttime texture remain lit and
                    // Train faces with different day/night textures, and faces
                    // without a nighttime texture, remain lit and receive shadows.
                    if (bUseTextureAlpha &&
                        IsValid(MaskedDitherMaterialTemplate))
                    {
                        ParentMaterial = MaskedDitherMaterialTemplate.Get();
                    }
                    else if ((bHasMaterialAlpha || bUseTextureAlpha) &&
                        IsValid(TranslucentMaterialTemplate))
                    {
                        ParentMaterial = TranslucentMaterialTemplate.Get();
                    }
                    else if (IsValid(TexturedMaterialTemplate))
                    {
                        ParentMaterial = TexturedMaterialTemplate.Get();
                    }
                }
                else if (
                    bIsEmissive &&
                    bUseTextureAlpha &&
                    IsValid(MaskedUnlitMaterialTemplate))
                {
                    // Emissive scenery faces with texture alpha need unlit shading
                    // and the masked/dithered alpha test.
                    ParentMaterial = MaskedUnlitMaterialTemplate.Get();
                }
                else if (
                    bIsEmissive &&
                    !bHasMaterialAlpha &&
                    !bUseTextureAlpha &&
                    IsValid(UnlitMaterialTemplate))
                {
                    // Opaque emissive scenery bypasses scene lighting.
                    ParentMaterial = UnlitMaterialTemplate.Get();
                }
                else if (
                    bUseTextureAlpha &&
                    IsValid(MaskedDitherMaterialTemplate))
                {
                    ParentMaterial = MaskedDitherMaterialTemplate.Get();
                }
                else if (
                    (bHasMaterialAlpha || bUseTextureAlpha) &&
                    IsValid(TranslucentMaterialTemplate))
                {
                    ParentMaterial = TranslucentMaterialTemplate.Get();
                }
                else if (IsValid(TexturedMaterialTemplate))
                {
                    ParentMaterial = TexturedMaterialTemplate.Get();
                }

                if (!IsValid(ParentMaterial))
                {
                    ParentMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
                }

                const TCHAR* SelectedMaterialTemplate =
                    ParentMaterial == MaskedUnlitMaterialTemplate.Get() ? TEXT("MaskedUnlit") :
                    ParentMaterial == UnlitMaterialTemplate.Get() ? TEXT("Unlit") :
                    ParentMaterial == MaskedDitherMaterialTemplate.Get() ? TEXT("MaskedDither") :
                    ParentMaterial == TranslucentMaterialTemplate.Get() ? TEXT("Translucent") :
                    ParentMaterial == AdditiveMaterialTemplate.Get() ? TEXT("Additive") :
                    ParentMaterial == TexturedMaterialTemplate.Get() ? TEXT("Textured") :
                    TEXT("Default");

                UE_LOG(
                    LogTemp,
                    Display,
                    TEXT("[OpenBVE Material Selection] Mesh %d | Material %d | Train: %s | NightTexture: %s | Emissive: %s | TextureAlpha: %s | MaterialAlpha: %s | Template: %s"),
                    static_cast<int32>(MeshIdNumber),
                    MaterialIndex,
                    bTrainSnapshot ? TEXT("true") : TEXT("false"),
                    NighttimeTextureId.IsEmpty() ? TEXT("false") : TEXT("true"),
                    bIsEmissive ? TEXT("true") : TEXT("false"),
                    bUseTextureAlpha ? TEXT("true") : TEXT("false"),
                    bHasMaterialAlpha ? TEXT("true") : TEXT("false"),
                    SelectedMaterialTemplate);

                if (bIsEmissive && bUseTextureAlpha &&
                    !IsValid(MaskedUnlitMaterialTemplate))
                {
                    UE_LOG(
                        LogTemp,
                        Warning,
                        TEXT("[OpenBVE Materials] Emissive alpha material Mesh %d Material %d has no MaskedUnlitMaterialTemplate assigned; falling back to the regular masked template."),
                        static_cast<int32>(MeshIdNumber),
                        MaterialIndex);
                }

                const FIntPoint MaterialKey(CurrentMeshId, MaterialIndex);

                TObjectPtr<UMaterialInstanceDynamic>* CachedMID =
                    SnapshotMaterialCache.Find(MaterialKey);

                UMaterialInstanceDynamic* MID =
                    CachedMID ? CachedMID->Get() : nullptr;

                const bool bNeedsMaterialSetup = (MID == nullptr);

                if (bNeedsMaterialSetup)
                {
                    MID = UMaterialInstanceDynamic::Create(ParentMaterial, this);
                }

                if (MID && bNeedsMaterialSetup)
                
                {
                    MID->SetVectorParameterValue(TEXT("BaseColor"), Color);
                    MID->SetVectorParameterValue(TEXT("Color"), Color);
                    MID->SetScalarParameterValue(
                        TEXT("Opacity"),
                        Color.A);

                    MID->SetScalarParameterValue(
                        TEXT("UseTextureAlpha"),
                        bUseTextureAlpha ? 1.0f : 0.0f);


                    if (bHasEmissiveColor && EmissiveValues.Num() >= 4)
                    {
                        UE_LOG(
                            LogTemp,
                            Display,
                            TEXT("[OpenBVE Emissive] Mesh %d | Material %d | RGBA: %d, %d, %d, %d"),
                            static_cast<int32>(MeshIdNumber),
                            MaterialIndex,
                            static_cast<int32>(EmissiveValues[0]),
                            static_cast<int32>(EmissiveValues[1]),
                            static_cast<int32>(EmissiveValues[2]),
                            static_cast<int32>(EmissiveValues[3])
                        );
                    }
                   


                    FLinearColor EmissiveColor = FLinearColor::Black;

                    if (bIsEmissive &&
                        bHasEmissiveColor &&
                        EmissiveValues.Num() >= 3)
                    {
                        EmissiveColor = FLinearColor(
                            EmissiveValues[0] / 255.0,
                            EmissiveValues[1] / 255.0,
                            EmissiveValues[2] / 255.0,
                            1.0
                        );
                    }

                    MID->SetVectorParameterValue(
                        TEXT("EmissiveColor"),
                        EmissiveColor);
                    UE_LOG(
                        LogTemp,
                        Display,
                        TEXT(
                            "[OpenBVE Material Properties] "
                            "Mesh %d | Material %d | "
                            "Alpha: %.3f | Flags: %d | BlendMode: %d"
                        ),
                        static_cast<int32>(MeshIdNumber),
                        MaterialIndex,
                        Color.A,
                        static_cast<int32>(FlagsValue),
                        static_cast<int32>(BlendModeValue)
                    );
                    if (MaterialObject->TryGetStringField(
                        TEXT("daytimeTextureId"),
                        DaytimeTextureId))
                    {
                        if (!DaytimeTextureId.IsEmpty())
                        {
                            TObjectPtr<UTexture2D>* ExistingTexture =
                                CreatedTextures.Find(DaytimeTextureId);

                            if (ExistingTexture && IsValid(ExistingTexture->Get()))
                            {
                                MID->SetTextureParameterValue(
                                    TextureParameterName,
                                    ExistingTexture->Get());
                            }
                            else
                            {
                                PendingTextureMaterials.FindOrAdd(
                                    DaytimeTextureId).Add(MID);
                            }
                        }

                        // A train face without a nighttime texture must use
                        // its daytime texture for both sides of the night blend.
                        if (bTrainSnapshot &&
                            !DaytimeTextureId.IsEmpty())
                        {
                            TObjectPtr<UTexture2D>* DayTexture =
                                CreatedTextures.Find(DaytimeTextureId);

                            if (DayTexture && IsValid(DayTexture->Get()))
                            {
                                MID->SetTextureParameterValue(
                                    NightTextureParameterName,
                                    DayTexture->Get());
                                UE_LOG(
                                    LogTemp,
                                    Display,
                                    TEXT("[OpenBVE Materials] Applied daytime texture %s as nighttime fallback immediately."),
                                    *DaytimeTextureId);
                            }
                            else
                            {
                                PendingNightTextureFallbackMaterials.FindOrAdd(
                                    DaytimeTextureId).AddUnique(MID);
                            }
                        }
                    }
                    if (!NighttimeTextureId.IsEmpty() &&
                        !FailedTextureIds.Contains(NighttimeTextureId))
                    {
                        TObjectPtr<UTexture2D>* ExistingNightTexture =
                            CreatedTextures.Find(NighttimeTextureId);

                        if (ExistingNightTexture &&
                            IsValid(ExistingNightTexture->Get()))
                        {
                            MID->SetTextureParameterValue(
                                NightTextureParameterName,
                                ExistingNightTexture->Get());
                        }
                        else
                        {
                            PendingNightTextureMaterials.FindOrAdd(
                                NighttimeTextureId).Add(MID);
                        }
                    }

                    SnapshotMaterialCache.Add(MaterialKey, MID);
                }
                if (MID)
                {
                    if (bTrainSnapshot)
                    {
                        // A dynamic material instance cannot be the parent of
                        // another dynamic material instance. Create the per-component
                        // instance from the original base material instead.
                        UMaterialInstanceDynamic* ComponentMID =
                            UMaterialInstanceDynamic::Create(ParentMaterial, ProcMesh);

                        if (ComponentMID)
                        {
                            // Copy the material parameters configured on the cached MID.
                            ComponentMID->SetVectorParameterValue(TEXT("BaseColor"), Color);
                            ComponentMID->SetVectorParameterValue(TEXT("Color"), Color);
                            ComponentMID->SetScalarParameterValue(TEXT("Opacity"), Color.A);
                            ComponentMID->SetScalarParameterValue(
                                TEXT("UseTextureAlpha"),
                                bUseTextureAlpha ? 1.0f : 0.0f);
                            ComponentMID->SetScalarParameterValue(
                                TEXT("OpenBVENightBlend"),
                                NightBlend);

                            // Preserve the OpenBVE emissive material flag and color.
                            TArray<double> ComponentEmissiveValues;
                            const bool bHasComponentEmissiveColor =
                                ReadNumberArray(
                                    MaterialObject,
                                    TEXT("emissiveColor"),
                                    ComponentEmissiveValues);

                            const bool bComponentHasNonBlackEmissiveColor =
                                bHasComponentEmissiveColor &&
                                ComponentEmissiveValues.Num() >= 3 &&
                                (ComponentEmissiveValues[0] > 0.0 ||
                                 ComponentEmissiveValues[1] > 0.0 ||
                                 ComponentEmissiveValues[2] > 0.0);

                            const bool bComponentIsEmissive =
                                (static_cast<int32>(FlagsValue) & 1) != 0 ||
                                bComponentHasNonBlackEmissiveColor;

                            UE_LOG(
                                LogTemp,
                                Display,
                                TEXT("[OpenBVE Emissive Detection] Component Mesh %d | Material %d | Flag: %s | NonBlackColor: %s | IsEmissive: %s"),
                                static_cast<int32>(CurrentMeshId),
                                MaterialIndex,
                                ((static_cast<int32>(FlagsValue) & 1) != 0) ? TEXT("true") : TEXT("false"),
                                bComponentHasNonBlackEmissiveColor ? TEXT("true") : TEXT("false"),
                                bComponentIsEmissive ? TEXT("true") : TEXT("false"));

                            FLinearColor ComponentEmissiveColor = FLinearColor::Black;
                            if (bComponentIsEmissive &&
                                bHasComponentEmissiveColor &&
                                ComponentEmissiveValues.Num() >= 3)
                            {
                                ComponentEmissiveColor = FLinearColor(
                                    ComponentEmissiveValues[0] / 255.0,
                                    ComponentEmissiveValues[1] / 255.0,
                                    ComponentEmissiveValues[2] / 255.0,
                                    1.0);
                            }

                            ComponentMID->SetVectorParameterValue(
                                TEXT("EmissiveColor"),
                                ComponentEmissiveColor);

                            // Apply textures that are already available, or register
                            // this component MID for the asynchronous texture arrival.
                            if (!DaytimeTextureId.IsEmpty())
                            {
                                if (TObjectPtr<UTexture2D>* ExistingTexture =
                                    CreatedTextures.Find(DaytimeTextureId))
                                {
                                    if (IsValid(ExistingTexture->Get()))
                                    {
                                        ComponentMID->SetTextureParameterValue(
                                            TextureParameterName,
                                            ExistingTexture->Get());
                                    }
                                }
                                else
                                {
                                    PendingTextureMaterials.FindOrAdd(
                                        DaytimeTextureId).AddUnique(ComponentMID);
                                }

                                // If there is no night texture, mirror the daytime
                                // texture into the night slot, including deferred loads.
                                if (bTrainSnapshot)
                                {
                                    TObjectPtr<UTexture2D>* DayTexture =
                                        CreatedTextures.Find(DaytimeTextureId);

                                    if (DayTexture && IsValid(DayTexture->Get()))
                                    {
                                        ComponentMID->SetTextureParameterValue(
                                            NightTextureParameterName,
                                            DayTexture->Get());
                                        UE_LOG(
                                            LogTemp,
                                            Display,
                                            TEXT("[OpenBVE Materials] Applied daytime texture %s as nighttime fallback immediately."),
                                            *DaytimeTextureId);
                                    }
                                    else
                                    {
                                        PendingNightTextureFallbackMaterials.FindOrAdd(
                                            DaytimeTextureId).AddUnique(ComponentMID);
                                    }
                                }
                            }



                            if (!NighttimeTextureId.IsEmpty() &&
                                !FailedTextureIds.Contains(NighttimeTextureId))
                            {
                                if (TObjectPtr<UTexture2D>* ExistingNightTexture =
                                    CreatedTextures.Find(NighttimeTextureId))
                                {
                                    if (IsValid(ExistingNightTexture->Get()))
                                    {
                                        ComponentMID->SetTextureParameterValue(
                                            NightTextureParameterName,
                                            ExistingNightTexture->Get());
                                    }
                                }
                                else
                                {
                                    PendingNightTextureMaterials.FindOrAdd(
                                        NighttimeTextureId).AddUnique(ComponentMID);
                                }
                            }

                            ProcMesh->SetMaterial(
                                MaterialIndex,
                                ComponentMID);
                        }
                        else
                        {
                            ProcMesh->SetMaterial(MaterialIndex, MID);
                        }
                    }
                    else
                    {
                        ProcMesh->SetMaterial(MaterialIndex, MID);
                    }
                }
            }

            MaterialSetupSeconds +=
                FPlatformTime::Seconds() - MaterialSetupStartSeconds;
            ++MaterialSectionsProcessed;
        }
        TArray<double> ModelMatrixValues;

        if (ReadNumberArray(
            Instance,
            TEXT("modelMatrix"),
            ModelMatrixValues) &&
            ModelMatrixValues.Num() >= 16)
        {
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("[OpenBVE Orientation Debug] Instance %d | "
                    "Row0: %.3f %.3f %.3f %.3f | "
                    "Row1: %.3f %.3f %.3f %.3f | "
                    "Row2: %.3f %.3f %.3f %.3f | "
                    "Row3: %.3f %.3f %.3f %.3f"),
                static_cast<int32>(MeshIdNumber),
                ModelMatrixValues[0],
                ModelMatrixValues[1],
                ModelMatrixValues[2],
                ModelMatrixValues[3],
                ModelMatrixValues[4],
                ModelMatrixValues[5],
                ModelMatrixValues[6],
                ModelMatrixValues[7],
                ModelMatrixValues[8],
                ModelMatrixValues[9],
                ModelMatrixValues[10],
                ModelMatrixValues[11],
                ModelMatrixValues[12],
                ModelMatrixValues[13],
                ModelMatrixValues[14],
                ModelMatrixValues[15]
            );

            UE_LOG(
                LogTemp,
                Warning,
                TEXT("[OpenBVE Position Debug] Instance=%d Mesh=%d | "
                    "WorldPosition=(%.3f, %.3f, %.3f) | "
                    "MatrixTranslation=(%.3f, %.3f, %.3f)"),
                static_cast<int32>(InstanceIdNumber),
                static_cast<int32>(MeshIdNumber),
                PositionValues[0],
                PositionValues[1],
                PositionValues[2],
                ModelMatrixValues[12],
                ModelMatrixValues[13],
                ModelMatrixValues[14]
            );
        }
        // Keep creation and update paths on the same placement convention:
        // train objects use model-matrix translation; scenery uses worldPosition.
        FVector OpenBVEPosition = FVector::ZeroVector;
        bool bHasPosition = false;
        const bool bHasModelMatrix = ModelMatrixValues.Num() >= 16;

        if (bTrainSnapshot && bHasModelMatrix)
        {
            OpenBVEPosition = FVector(
                ModelMatrixValues[12],
                ModelMatrixValues[13],
                -ModelMatrixValues[14]);
            bHasPosition = true;
        }
        else if (ReadNumberArray(
            Instance,
            TEXT("worldPosition"),
            PositionValues) &&
            PositionValues.Num() >= 3)
        {
            OpenBVEPosition = FVector(
                PositionValues[0],
                PositionValues[1],
                PositionValues[2]);
            bHasPosition = true;
        }
        else if (bHasModelMatrix)
        {
            // Compatibility fallback for snapshots without worldPosition.
            OpenBVEPosition = FVector(
                ModelMatrixValues[12],
                ModelMatrixValues[13],
                -ModelMatrixValues[14]);
            bHasPosition = true;
        }

        if (bHasPosition)
        {
            ProcMesh->SetWorldLocation(
                GetActorTransform().TransformPosition(
                    ConvertOpenBVEPosition(OpenBVEPosition)));
        }

        // Read the OpenBVE model matrix.
        //TArray<double> ModelMatrixValues;

        if (ReadNumberArray(
            Instance,
            TEXT("modelMatrix"),
            ModelMatrixValues) &&
            ModelMatrixValues.Num() >= 16)
        {
            FMatrix SourceMatrix = FMatrix::Identity;

            for (int32 Row = 0; Row < 4; ++Row)
            {
                for (int32 Column = 0; Column < 4; ++Column)
                {
                    SourceMatrix.M[Row][Column] =
                        ModelMatrixValues[Row * 4 + Column];
                }
            }

            // We already place the object using worldPosition.
            // Remove matrix translation to avoid applying it twice.
            SourceMatrix.M[3][0] = 0.0;
            SourceMatrix.M[3][1] = 0.0;
            SourceMatrix.M[3][2] = 0.0;

            // OpenBVE (X,Y,Z) -> Unreal (Z,-X,Y).
            const FMatrix AxisConversion(
                FPlane(0, -1, 0, 0),
                FPlane(0, 0, 1, 0),
                FPlane(1, 0, 0, 0),
                FPlane(0, 0, 0, 1));

            // Convert the matrix basis into Unreal coordinates.
            const FMatrix ConvertedMatrix =
                AxisConversion.GetTransposed() *
                SourceMatrix *
                AxisConversion;

            FRotator ObjectRotator =
                FTransform(ConvertedMatrix).Rotator();

            // Correct the reversed pitch direction.
            ObjectRotator.Pitch *= -1.0;

            const FQuat ObjectRotation = ObjectRotator.Quaternion();

            ProcMesh->SetWorldRotation(
                GetActorQuat() * ObjectRotation);
        }
        else
        {
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("[OpenBVE Orientation] Missing or invalid modelMatrix."));

            ProcMesh->SetWorldRotation(GetActorRotation());
        }

        TargetComponents.Add(ProcMesh);

        if (bTrainSnapshot && bIsInterior)
        {
            ImportedTrainInteriorComponents.Add(ProcMesh);
            ++NewlyCreatedInteriorComponents;
        }

        TargetComponentsByInstanceId.Add(
            static_cast<int32>(InstanceIdNumber),
            ProcMesh);
        if (bTrainSnapshot)
        {
            ImportedTrainMeshIdsByInstanceId.Add(
                static_cast<int32>(InstanceIdNumber),
                static_cast<int32>(MeshIdNumber));
        }

        ++DebugCreatedComponent;
        ++ImportedInstanceCount;

    }

    TArray<int32> RemovedInstanceIds;
    if (bTrainSnapshot)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE Interior JSON] Fields present: %d | "
                "Boolean reads successful: %d | True values: %d"),
            InteriorFieldPresentCount,
            InteriorBoolReadCount,
            InteriorTrueCount);
    }
    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[OpenBVE DayNight Range] %s | Instances=%d | Min=%.1f | Max=%.1f"),
        bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
        DayNightBlendInstanceCount,
        MinDayNightBlend,
        MaxDayNightBlend
    );
    for (const TPair<int32, TObjectPtr<UProceduralMeshComponent>>& Pair
        : TargetComponentsByInstanceId)
    {
        if (!SnapshotInstanceIds.Contains(Pair.Key))
        {
            RemovedInstanceIds.Add(Pair.Key);
        }
    }

    for (int32 InstanceId : RemovedInstanceIds)
    {
        TObjectPtr<UProceduralMeshComponent>* Component =
            TargetComponentsByInstanceId.Find(InstanceId);

        if (Component && IsValid(Component->Get()))
        {
            Component->Get()->DestroyComponent();
            if (bTrainSnapshot)
            {
                ImportedTrainInteriorComponents.Remove(Component->Get());
            }
        }

        TargetComponentsByInstanceId.Remove(InstanceId);
        if (bTrainSnapshot)
        {
            ImportedTrainMeshIdsByInstanceId.Remove(InstanceId);
        }
    }

    ImportedInstanceCount = TargetComponentsByInstanceId.Num();
    if (bTrainSnapshot)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT(
                "[OpenBVE Interior Debug] "
                "Snapshot interior instances: %d | "
                "Already existing: %d | "
                "Newly registered: %d | "
                "Interior components currently registered: %d"
            ),
            InteriorInstancesInSnapshot,
            ExistingInteriorInstances,
            NewlyCreatedInteriorComponents,
            ImportedTrainInteriorComponents.Num()
        );
    }

    ImportedMeshCount = MeshesById.Num();
    bHasImportedSnapshot = true;

    if (bTrainSnapshot)
    {
        LastProcessedTrainSnapshotRevision = SnapshotRevision;
    }
    else
    {
        LastProcessedSnapshotRevision = SnapshotRevision;
    }

    if (bTrainSnapshot)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE Train Import Trace] Instances=%d | MeshDefinitions=%d | MissingMesh=%d | MissingPosition=%d | Existing=%d | Created=%d | TrainComponents=%d"),
            InstanceArray ? InstanceArray->Num() : -1,
            MeshesById.Num(),
            DebugMissingMesh,
            DebugMissingPosition,
            DebugExistingComponent,
            DebugCreatedComponent,
            ImportedTrainComponents.Num()
        );
    }

    UE_LOG(LogTemp, Display,
        TEXT("[OpenBVE Objects] Imported %d instances from %d mesh definitions."),
        ImportedInstanceCount,
        ImportedMeshCount);

    const double SnapshotBuildMs =
        (FPlatformTime::Seconds() - SnapshotBuildStartSeconds) * 1000.0;

    UE_LOG(
        LogTemp,
        Display,
        TEXT("[OpenBVE PERF] %s FINAL BUILD TICK: %.1f ms | Registered instances: %d | Meshes: %d"),
        bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
        SnapshotBuildMs,
        ImportedInstanceCount,
        ImportedMeshCount);

    UE_LOG(
        LogTemp,
        Display,
        TEXT("[OpenBVE PERF] %s FINAL BUILD TICK STAGES | Geometry conversion: %.2f ms | Component create/register: %.2f ms (%d) | Mesh sections: %.2f ms (%d) | Material processing: %.2f ms (%d sections)"),
        bTrainSnapshot ? TEXT("TRAIN") : TEXT("SCENERY"),
        MeshGeometryConversionSeconds * 1000.0,
        ComponentCreationSeconds * 1000.0,
        NewProceduralComponents,
        MeshSectionCreationSeconds * 1000.0,
        CreatedMeshSections,
        MaterialSetupSeconds * 1000.0,
        MaterialSectionsProcessed);
    // Release the parsed JSON after the snapshot has been imported.
    CachedRoot.Reset();
    CachedRevision = INDEX_NONE;
    ActiveSnapshotBuildRevision = INDEX_NONE;
    ActiveSnapshotInstanceCursor = 0;
    ActiveSnapshotBuildInstanceIds.Reset();
    ActiveSnapshotBuildCache.Reset();
   
    }
    void AOpenBVEObjectImporter::RequestTextureWithRecovery(
        const FString& TextureId,
        bool bIncludePixels)
    {
        if (TextureId.IsEmpty() ||
            FailedTextureIds.Contains(TextureId) ||
            PendingTextureDecodeIds.Contains(TextureId) ||
            DecodedTextures.Contains(TextureId) ||
            !IsValid(IpcActor))
        {
            return;
        }

        if (bIncludePixels)
        {
            TextureRequestsRequirePixels.Add(TextureId);
        }
        const bool bRequestPixels =
            bIncludePixels || TextureRequestsRequirePixels.Contains(TextureId);

        // A queued request has no response deadline yet. The IPC worker
        // reports the actual dispatch point immediately before writing it.
        if (QueuedTextureRequestIds.Contains(TextureId))
        {
            return;
        }

        const double NowSeconds = FPlatformTime::Seconds();
        if (const double* LastSent = TextureRequestLastSentSeconds.Find(TextureId))
        {
            const double ElapsedSeconds = NowSeconds - *LastSent;
            if (ElapsedSeconds < TextureRequestTimeoutSeconds)
            {
                return;
            }

            TextureRequestLastSentSeconds.Remove(TextureId);
            UE_LOG(
                LogTemp,
                Warning,
                TEXT("[OpenBVE Textures] Response timed out %.1f seconds after dispatch; retrying: %s"),
                ElapsedSeconds,
                *TextureId);
        }

        int32& Attempts = TextureRequestAttempts.FindOrAdd(TextureId);
        if (Attempts >= MaxTextureRequestAttempts)
        {
            FailedTextureIds.Add(TextureId);
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Giving up after %d request attempts; snapshot will continue without this texture: %s"),
                Attempts,
                *TextureId);
            return;
        }

        ++Attempts;
        QueuedTextureRequestIds.Add(TextureId);
        IpcActor->RequestTexture(TextureId, bRequestPixels);

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE Textures] Request attempt %d/%d | IncludePixels=%d | %s"),
            Attempts,
            MaxTextureRequestAttempts,
            bRequestPixels ? 1 : 0,
            *TextureId);
    }

    bool AOpenBVEObjectImporter::ParseTextureResponse(
        const FString& ResponseText)
    {
        TSharedPtr<FJsonObject> Root;

        const TSharedRef<TJsonReader<>> Reader =
            TJsonReaderFactory<>::Create(ResponseText);

        if (!FJsonSerializer::Deserialize(Reader, Root) ||
            !Root.IsValid())
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Invalid response JSON.")
            );

            return false;
        }

        FString ResponseType;
        FString ResponseStatus;

        Root->TryGetStringField(TEXT("type"), ResponseType);
        Root->TryGetStringField(TEXT("status"), ResponseStatus);

        if (ResponseType != TEXT("texture") ||
            ResponseStatus != TEXT("ok"))
        {
            FString Message;
            Root->TryGetStringField(TEXT("message"), Message);

            UE_LOG(
                LogTemp,
                Warning,
                TEXT("[OpenBVE Textures] Texture request unsuccessful: %s"),
                *Message
            );

            return false;
        }

        // The host wraps texture data inside the "texture" property.
        TSharedPtr<FJsonObject> Texture =
            GetObjectField(Root, TEXT("texture"));

        if (!Texture.IsValid())
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Response has no texture object.")
            );

            return false;
        }

        FString TextureId;
        FString TexturePath;
        FString PixelFormat;
        FString PixelsBase64;

        double WidthNumber = 0.0;
        double HeightNumber = 0.0;
        double CurrentFrameNumber = 0.0;
        double TotalFramesNumber = 1.0;
        double FrameIntervalNumber = 0.0;

        if (!Texture->TryGetStringField(TEXT("textureId"), TextureId))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Response is missing textureId.")
            );
            return false;
        }

        // Receiving a response ends the in-flight wait, even if the remaining
        // payload is malformed. The snapshot retry path can then issue another request.
        TextureRequestLastSentSeconds.Remove(TextureId);
        QueuedTextureRequestIds.Remove(TextureId);

        if (!Texture->TryGetNumberField(TEXT("width"), WidthNumber) ||
            !Texture->TryGetNumberField(TEXT("height"), HeightNumber) ||
            !Texture->TryGetStringField(TEXT("pixelFormat"), PixelFormat))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Missing required texture fields for %s."),
                *TextureId
            );
            return false;
        }

        Texture->TryGetNumberField(TEXT("currentFrame"), CurrentFrameNumber);
        Texture->TryGetNumberField(TEXT("totalFrames"), TotalFramesNumber);
        Texture->TryGetNumberField(TEXT("frameInterval"), FrameIntervalNumber);
        // TexturePath is optional; processed or generated textures may not have one.
        Texture->TryGetStringField(TEXT("texturePath"), TexturePath);
        // Base64 pixels are optional for direct file-backed textures.
        Texture->TryGetStringField(TEXT("pixels"), PixelsBase64);


        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE Texture Path] %s | %s"),
            *TextureId,
            TexturePath.IsEmpty() ? TEXT("<no direct path>") : *TexturePath
        );

     

        if (TextureId.IsEmpty() ||
            WidthNumber <= 0.0 ||
            HeightNumber <= 0.0 ||
            WidthNumber > MAX_int32 ||
            HeightNumber > MAX_int32)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Invalid texture dimensions or ID.")
            );

            return false;
        }

        if (PixelFormat != TEXT("RGBA8") &&
            PixelFormat != TEXT("RGBA32"))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Unsupported pixel format: %s"),
                *PixelFormat
            );

            return false;
        }

        const int32 Width = static_cast<int32>(WidthNumber);
        const int32 Height = static_cast<int32>(HeightNumber);

        const int64 ExpectedBytes =
            static_cast<int64>(Width) *
            static_cast<int64>(Height) * 4;

        if (ExpectedBytes <= 0 ||
            ExpectedBytes > MAX_int32)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Texture dimensions exceed supported size.")
            );

            return false;
        }

        // Ignore duplicate responses while this texture is being decoded or is already ready.
        if (DecodedTextures.Contains(TextureId) ||
            CreatedTextures.Contains(TextureId) ||
            PendingTextureDecodeIds.Contains(TextureId))
        {
            return true;
        }

        PendingTextureDecodeIds.Add(TextureId);

        FOpenBVETexturePixels TextureMetadata;
        TextureMetadata.Width = Width;
        TextureMetadata.Height = Height;
        TextureMetadata.TexturePath = TexturePath;
        TextureMetadata.CurrentFrame = static_cast<int32>(CurrentFrameNumber);
        TextureMetadata.TotalFrames = FMath::Max(1, static_cast<int32>(TotalFramesNumber));
        TextureMetadata.FrameInterval = FrameIntervalNumber;

        // Load the module on the game thread. The module remains loaded while the
        // worker uses its image-wrapper factory; no UObject is accessed by the worker.
        IImageWrapperModule* ImageWrapperModule =
            &FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));

        TSharedPtr<FOpenBVETextureDecodeQueue, ESPMode::ThreadSafe> ResultQueue =
            CompletedTextureDecodeQueue;

        TSharedPtr<FThreadSafeCounter, ESPMode::ThreadSafe> CompletedResultsCounter =
            CompletedTextureResultsPending;

        ++ActiveTextureDecodeJobs;

        Async(EAsyncExecution::ThreadPool,
            [TextureId,
             TexturePath,
             PixelsBase64,
             ExpectedBytes,
             TextureMetadata = MoveTemp(TextureMetadata),
             ImageWrapperModule,
             ResultQueue,
            CompletedResultsCounter]() mutable
            {
                const double DecodeStartSeconds = FPlatformTime::Seconds();
                FOpenBVETexturePixels Prepared = MoveTemp(TextureMetadata);
                TArray<uint8> DecodedPixels;
                bool bLoadedDirectly = false;

                if (!TexturePath.IsEmpty())
                {
                    int32 DirectWidth = 0;
                    int32 DirectHeight = 0;
                    TArray<uint8> DirectPixels;

                    bLoadedDirectly = LoadImageFileAsRGBA(
                        *ImageWrapperModule,
                        TexturePath,
                        DirectPixels,
                        DirectWidth,
                        DirectHeight,
                        Prepared.FileReadMs,
                        Prepared.ImageDecodeMs,
                        Prepared.SourceFileBytes);

                    if (bLoadedDirectly &&
                        DirectWidth == Prepared.Width &&
                        DirectHeight == Prepared.Height &&
                        DirectPixels.Num() == ExpectedBytes)
                    {
                        DecodedPixels = MoveTemp(DirectPixels);
                    }
                    else
                    {
                        bLoadedDirectly = false;
                    }
                }

                if (!bLoadedDirectly)
                {
                    if (PixelsBase64.IsEmpty())
                    {
                        Prepared.bNeedsFallback = true;
                    }
                    else
                    {
                        const double Base64DecodeStartSeconds = FPlatformTime::Seconds();
                        const bool bBase64Decoded =
                            FBase64::Decode(PixelsBase64, DecodedPixels);
                        Prepared.Base64DecodeMs =
                            (FPlatformTime::Seconds() - Base64DecodeStartSeconds) * 1000.0;

                        if (!bBase64Decoded || DecodedPixels.Num() != ExpectedBytes)
                        {
                            Prepared.bDecodeFailed = true;
                        }
                    }
                }

                if (!Prepared.bNeedsFallback && !Prepared.bDecodeFailed)
                {
                    const double AlphaScanStartSeconds = FPlatformTime::Seconds();
                    for (int32 PixelIndex = 0;
                        PixelIndex + 3 < DecodedPixels.Num();
                        PixelIndex += 4)
                    {
                        const uint8 Alpha = DecodedPixels[PixelIndex + 3];

                        if (Alpha == 0)
                        {
                            ++Prepared.TransparentPixelCount;
                        }
                        else if (Alpha < 255)
                        {
                            ++Prepared.SemiTransparentPixelCount;
                        }
                        else
                        {
                            ++Prepared.OpaquePixelCount;
                        }
                    }

                    Prepared.bHasTransparency =
                        Prepared.TransparentPixelCount > 0 ||
                        Prepared.SemiTransparentPixelCount > 0;
                    Prepared.RGBA = MoveTemp(DecodedPixels);
                    Prepared.AlphaScanMs =
                        (FPlatformTime::Seconds() - AlphaScanStartSeconds) * 1000.0;
                }
                Prepared.DecodeMs =
                    (FPlatformTime::Seconds() - DecodeStartSeconds) * 1000.0;

                if (Prepared.DecodeMs >= 50.0)
                {
                    UE_LOG(
                        LogTemp,
                        Warning,
                        TEXT("[OpenBVE PERF] TEXTURE_DECODE_DETAIL | %s | Path: %s | Dimensions: %dx%d | File: %.2f MiB | File read: %.2f ms | Image decode: %.2f ms | Base64 decode: %.2f ms | Alpha scan: %.2f ms | Total: %.2f ms"),
                        *TextureId,
                        *Prepared.TexturePath,
                        Prepared.Width,
                        Prepared.Height,
                        static_cast<double>(Prepared.SourceFileBytes) / (1024.0 * 1024.0),
                        Prepared.FileReadMs,
                        Prepared.ImageDecodeMs,
                        Prepared.Base64DecodeMs,
                        Prepared.AlphaScanMs,
                        Prepared.DecodeMs);
                }

                TSharedPtr<FOpenBVETextureDecodeResult, ESPMode::ThreadSafe> Result =
                    MakeShared<FOpenBVETextureDecodeResult, ESPMode::ThreadSafe>(
                        TextureId,
                        MoveTemp(Prepared));
                CompletedResultsCounter->Increment();
                ResultQueue->Enqueue(Result);
            });

        return true;
    }

    UTexture2D* AOpenBVEObjectImporter::CreateTextureFromPixels(
        const FString& TextureId,
        const FOpenBVETexturePixels& Pixels)
    {
        if (TextureId.IsEmpty() ||
            Pixels.Width <= 0 ||
            Pixels.Height <= 0)
        {
            return nullptr;
        }

        const int64 ExpectedBytes =
            static_cast<int64>(Pixels.Width) *
            static_cast<int64>(Pixels.Height) * 4;

        if (ExpectedBytes <= 0 ||
            ExpectedBytes > MAX_int32 ||
            Pixels.RGBA.Num() != static_cast<int32>(ExpectedBytes))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Invalid pixel data: %s"),
                *TextureId
            );

            return nullptr;
        }

        // Reuse an existing Unreal texture if available.
        if (TObjectPtr<UTexture2D>* Existing =
            CreatedTextures.Find(TextureId))
        {
            if (IsValid(Existing->Get()))
            {
                return Existing->Get();
            }
        }

        const double TextureCreateStartSeconds = FPlatformTime::Seconds();

        const double TextureAllocateStartSeconds = FPlatformTime::Seconds();
        UTexture2D* NewTexture = UTexture2D::CreateTransient(
            Pixels.Width,
            Pixels.Height,
            PF_R8G8B8A8
        );
        const double TextureAllocateMs =
            (FPlatformTime::Seconds() - TextureAllocateStartSeconds) * 1000.0;

        if (!NewTexture)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Failed to create UTexture2D: %s"),
                *TextureId
            );

            return nullptr;
        }

        const double TexturePixelSetupStartSeconds = FPlatformTime::Seconds();

        NewTexture->SRGB = true;
        NewTexture->MipGenSettings = TMGS_NoMipmaps;
        NewTexture->NeverStream = true;

        // Copy the RGBA pixel data into the texture's first mip level.
        FTexturePlatformData* PlatformData = NewTexture->GetPlatformData();

        if (!PlatformData || PlatformData->Mips.Num() == 0)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Texture has no platform mip data: %s"),
                *TextureId
            );

            return nullptr;
        }

        FTexture2DMipMap& Mip = PlatformData->Mips[0];

        void* TextureMemory = Mip.BulkData.Lock(LOCK_READ_WRITE);

        if (!TextureMemory)
        {
            Mip.BulkData.Unlock();

            UE_LOG(
                LogTemp,
                Error,
                TEXT("[OpenBVE Textures] Could not lock texture memory: %s"),
                *TextureId
            );

            return nullptr;
        }

        FMemory::Memcpy(
            TextureMemory,
            Pixels.RGBA.GetData(),
            static_cast<SIZE_T>(ExpectedBytes)
        );

        Mip.BulkData.Unlock();

        const double TexturePixelSetupMs =
            (FPlatformTime::Seconds() - TexturePixelSetupStartSeconds) * 1000.0;

        // Submit the pixel data for GPU upload.
        const double TextureUpdateStartSeconds = FPlatformTime::Seconds();
        NewTexture->UpdateResource();
        const double TextureUpdateSubmitMs =
            (FPlatformTime::Seconds() - TextureUpdateStartSeconds) * 1000.0;

        CreatedTextures.Add(TextureId, NewTexture);

        const TArray<UMaterialInstanceDynamic*>* DayMaterials =
            PendingTextureMaterials.Find(TextureId);
        const TArray<UMaterialInstanceDynamic*>* NightMaterials =
            PendingNightTextureMaterials.Find(TextureId);
        const int32 DayMaterialCount = DayMaterials ? DayMaterials->Num() : 0;
        const int32 NightMaterialCount = NightMaterials ? NightMaterials->Num() : 0;

        const double MaterialBindingStartSeconds = FPlatformTime::Seconds();
        ApplyTextureToPendingMaterials(TextureId, NewTexture);
        ApplyNightTextureToPendingMaterials(TextureId, NewTexture);
        const double MaterialBindingMs =
            (FPlatformTime::Seconds() - MaterialBindingStartSeconds) * 1000.0;


        const double TextureCreateTotalMs =
            (FPlatformTime::Seconds() - TextureCreateStartSeconds) * 1000.0;

        if (TextureCreateTotalMs >= 2.0)
        {
            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE PERF] TEXTURE_CREATE_DETAIL | %s | %dx%d | %.2f MiB | Allocate: %.2f ms | Pixel setup/copy: %.2f ms | UpdateResource: %.2f ms | Material binding: %.2f ms (%d day, %d night) | Total: %.2f ms"),
                *TextureId,
                Pixels.Width,
                Pixels.Height,
                static_cast<double>(ExpectedBytes) / (1024.0 * 1024.0),
                TextureAllocateMs,
                TexturePixelSetupMs,
                TextureUpdateSubmitMs,
                MaterialBindingMs,
                DayMaterialCount,
                NightMaterialCount,
                TextureCreateTotalMs);
        }

        // Pending materials were already bound above, inside the measured
        // material-binding stage. Do not repeat the potentially large MID loop.

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE Textures] Created Unreal texture %s (%dx%d)."),
            *TextureId,
            Pixels.Width,
            Pixels.Height
        );

        return NewTexture;
    }
    
    void AOpenBVEObjectImporter::ApplyTextureToPendingMaterials(
        const FString& TextureId,
        UTexture2D* Texture)
    {
        if (!IsValid(Texture))
        {
            return;
        }

        TArray<UMaterialInstanceDynamic*>* Materials =
            PendingTextureMaterials.Find(TextureId);

        if (Materials)
        {
            for (UMaterialInstanceDynamic* MID : *Materials)
            {
                if (IsValid(MID))
                {
                    MID->SetTextureParameterValue(
                        TextureParameterName,
                        Texture);
                }
            }

            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE Materials] Applied texture %s to %d materials."),
                *TextureId,
                Materials->Num()
            );

            PendingTextureMaterials.Remove(TextureId);
        }

        // Process the fallback queue independently: a material may be waiting
        // for the nighttime fallback even if it is not in the daytime queue.
        TArray<UMaterialInstanceDynamic*>* NightFallbackMaterials =
            PendingNightTextureFallbackMaterials.Find(TextureId);

        if (NightFallbackMaterials)
        {
            int32 AppliedFallbackCount = 0;

            for (UMaterialInstanceDynamic* MID : *NightFallbackMaterials)
            {
                if (IsValid(MID))
                {
                    MID->SetTextureParameterValue(
                        NightTextureParameterName,
                        Texture);
                    ++AppliedFallbackCount;
                }
            }

            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE Materials] Applied daytime fallback as nighttime texture %s to %d materials."),
                *TextureId,
                AppliedFallbackCount);

            PendingNightTextureFallbackMaterials.Remove(TextureId);
        }
    }

    void AOpenBVEObjectImporter::ApplyNightTextureToPendingMaterials(
        const FString& TextureId,
        UTexture2D* Texture)
    {
        if (!IsValid(Texture))
        {
            return;
        }

        TArray<UMaterialInstanceDynamic*>* Materials =
            PendingNightTextureMaterials.Find(TextureId);

        if (!Materials)
        {
            return;
        }

        for (UMaterialInstanceDynamic* MID : *Materials)
        {
            if (IsValid(MID))
            {
                MID->SetTextureParameterValue(
                    NightTextureParameterName,
                    Texture);
            }
        }

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE Materials] Applied nighttime texture %s to %d materials."),
            *TextureId,
            Materials->Num()
        );

        PendingNightTextureMaterials.Remove(TextureId);
    }