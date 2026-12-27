#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Containers/Queue.h"
#include "HAL/ThreadSafeCounter.h"
#include "OpenBVEObjectImporter.generated.h"

class AOpenBVEIpcActor;
class UProceduralMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class FJsonObject;
struct FOpenBVESnapshotBuildCache;

/**
 * Builds static OpenBVE track objects from the snapshot supplied by AOpenBVEIpcActor.
 * This first importer creates one procedural component per exported instance.
 */
UCLASS()
class OBUE3_API AOpenBVEObjectImporter : public AActor
{
    GENERATED_BODY()

public:
    AOpenBVEObjectImporter();

    virtual void Tick(float DeltaTime) override;

    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "OpenBVE|Objects")
    TObjectPtr<AOpenBVEIpcActor> IpcActor = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Objects")
    double OpenBVEUnitsToCentimeters = 100.0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Objects")
    bool bInvertOpenBVEHorizontalAxis = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Objects")
    bool bReverseTriangleWinding = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Objects")
    bool bImportAutomatically = true;

    UFUNCTION(BlueprintCallable, Category = "OpenBVE|Objects")
    void ImportSnapshot();

    UFUNCTION(BlueprintCallable, Category = "OpenBVE|Objects")
    void ClearImportedObjects();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Objects")
    int32 ImportedInstanceCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Objects")
    int32 ImportedMeshCount = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> TexturedMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> AdditiveMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> TranslucentMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> MaskedDitherMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> UnlitMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> TranslucentUnlitMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    TObjectPtr<UMaterialInterface> MaskedUnlitMaterialTemplate = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    FName TextureParameterName = TEXT("OpenBVETexture");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE|Materials")
    FName NightTextureParameterName = TEXT("OpenBVENightTexture");

protected:
    virtual void BeginPlay() override;

private:
    bool bHasImportedSnapshot = false;
    int32 LastProcessedSnapshotRevision = INDEX_NONE;
    int32 LastProcessedTrainSnapshotRevision = INDEX_NONE;
    // Sequential snapshot processing.
    bool bSnapshotProcessingActive = false;
    bool bActiveSnapshotIsTrain = false;
    int32 ActiveSnapshotRevision = INDEX_NONE;
    TSharedPtr<FString, ESPMode::ThreadSafe> ActiveSnapshotJson;

    // Snapshot JSON is deserialized on a worker thread. Only the game-thread
    // completion callback updates the parsed-root caches below.
    bool bSnapshotJsonParseInProgress = false;
    uint64 ImporterSessionGeneration = 0;
    int64 LastObservedIpcSessionGeneration = INDEX_NONE;
    bool bPendingJsonParseIsTrain = false;
    int32 PendingJsonParseRevision = INDEX_NONE;
    int32 CachedSnapshotJsonLength = 0;

    // Cached parsed snapshots, retained while textures are loading.
    TSharedPtr<FJsonObject> CachedSceneryRoot;
    TSharedPtr<FJsonObject> CachedTrainRoot;
    TMap<int32, TSharedPtr<FJsonObject>> CachedMeshDefinitions;

    // Reuse required-texture discovery while a snapshot waits for texture decoding.
    bool bPreparedTextureWaitCacheValid = false;
    bool bPreparedTextureWaitIsTrain = false;
    int32 PreparedTextureWaitRevision = INDEX_NONE;
    TSet<FString> PreparedRequiredTextureIds;

    // Persistent cursor and target IDs let large snapshots resume exactly
    // where the previous game-thread tick stopped.
    int32 ActiveSnapshotBuildRevision = INDEX_NONE;
    bool bActiveSnapshotBuildIsTrain = false;
    int32 ActiveSnapshotInstanceCursor = 0;
    TSet<int32> ActiveSnapshotBuildInstanceIds;
    TSharedPtr<FOpenBVESnapshotBuildCache> ActiveSnapshotBuildCache;

    int32 CachedSceneryRevision = INDEX_NONE;
    int32 CachedTrainRevision = INDEX_NONE;

    

    void ImportTrainSnapshot();

    void ImportSnapshotFromJson(
        TSharedPtr<FString, ESPMode::ThreadSafe>& SnapshotJson,
        bool bTrainSnapshot,
        int32 SnapshotRevision);

    struct FOpenBVETexturePixels
    {
        int32 Width = 0;
        int32 Height = 0;
        FString TexturePath;

        TArray<uint8> RGBA;
        bool bHasTransparency = false;

        int32 CurrentFrame = 0;
        int32 TotalFrames = 1;
        double FrameInterval = 0.0;
        int32 TransparentPixelCount = 0;
        int32 SemiTransparentPixelCount = 0;
        int32 OpaquePixelCount = 0;
        double DecodeMs = 0.0;
        double FileReadMs = 0.0;
        double ImageDecodeMs = 0.0;
        double Base64DecodeMs = 0.0;
        double AlphaScanMs = 0.0;
        int64 SourceFileBytes = 0;
        bool bNeedsFallback = false;
        bool bDecodeFailed = false;
    };

    using FOpenBVETextureDecodeResult = TPair<FString, FOpenBVETexturePixels>;
    using FOpenBVETextureDecodeQueue = TQueue<
        TSharedPtr<FOpenBVETextureDecodeResult, ESPMode::ThreadSafe>, EQueueMode::Mpsc>;

    // Response backlog and decode state are owned by the game thread.
    TQueue<FString, EQueueMode::Spsc> PendingTextureResponseQueue;
    TSharedPtr<FOpenBVETextureDecodeQueue, ESPMode::ThreadSafe> CompletedTextureDecodeQueue;
    TSet<FString> PendingTextureDecodeIds;
    TSet<FString> FallbackTextureRequestedIds;
    int32 ActiveTextureDecodeJobs = 0;
    TSharedPtr<FThreadSafeCounter, ESPMode::ThreadSafe> CompletedTextureResultsPending;

    // Rolling texture pipeline telemetry (game-thread owned).
    double LastTexturePipelineTelemetryTime = 0.0;
    int64 TextureDecodeCompletionsTotal = 0;
    int64 TexturesCreatedTotal = 0;
    double TextureDecodeMsMax = 0.0;
    double TextureCreateMsMax = 0.0;
    int32 TextureDecodeCompletionsSinceTelemetry = 0;
    int32 TexturesCreatedSinceTelemetry = 0;
    int64 TextureBytesCreatedSinceTelemetry = 0;
    double TextureDecodeMsSinceTelemetry = 0.0;
    double TextureCreateMsSinceTelemetry = 0.0;

    TMap<FString, FOpenBVETexturePixels> DecodedTextures;

    // Unreal textures created from the decoded OpenBVE RGBA data.
    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UTexture2D>> CreatedTextures;

    UTexture2D* CreateTextureFromPixels(
        const FString& TextureId,
        const FOpenBVETexturePixels& Pixels);

    // Texture request lifecycle: requests are retried if no response arrives,
    // and permanently failed IDs are allowed to import without their texture.
    TMap<FString, double> TextureRequestLastSentSeconds;
    TSet<FString> QueuedTextureRequestIds;
    TMap<FString, int32> TextureRequestAttempts;
    TSet<FString> TextureRequestsRequirePixels;
    TSet<FString> FailedTextureIds;
    static constexpr double TextureRequestTimeoutSeconds = 30.0;
    static constexpr int32 MaxTextureRequestAttempts = 3;

    void RequestTextureWithRecovery(
        const FString& TextureId,
        bool bIncludePixels = false);

    bool ParseTextureResponse(const FString& ResponseText);

    // Scenery objects
    UPROPERTY(Transient)
    TArray<TObjectPtr<UProceduralMeshComponent>> ImportedComponents;

    TMap<int32, TObjectPtr<UProceduralMeshComponent>> ImportedComponentsByInstanceId;

    
    // Train objects
    UPROPERTY(Transient)
    TArray<TObjectPtr<UProceduralMeshComponent>> ImportedTrainComponents;

    // Train interior objects
    UPROPERTY(Transient)
    TArray<TObjectPtr<UProceduralMeshComponent>> ImportedTrainInteriorComponents;

    TMap<int32, TObjectPtr<UProceduralMeshComponent>> ImportedTrainComponentsByInstanceId;
    // Tracks the mesh assigned to each stable train instance ID. Animated group
    // changes can replace an element's prototype without changing its identity.
    TMap<int32, int32> ImportedTrainMeshIdsByInstanceId;

    FVector ConvertOpenBVEPosition(const FVector& Value) const;
    FVector ConvertOpenBVENormal(const FVector& Value) const;
    TMap<FString, TArray<UMaterialInstanceDynamic*>> PendingTextureMaterials;
    TMap<FString, TArray<UMaterialInstanceDynamic*>> PendingNightTextureMaterials;
    TMap<FString, TArray<UMaterialInstanceDynamic*>> PendingNightTextureFallbackMaterials;

    void ApplyTextureToPendingMaterials(
        const FString& TextureId,
        UTexture2D* Texture);

    void ApplyNightTextureToPendingMaterials(
        const FString& TextureId,
        UTexture2D* Texture);
};
