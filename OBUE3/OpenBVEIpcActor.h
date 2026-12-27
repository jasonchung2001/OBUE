#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OpenBVEIpcActor.generated.h"

#include <atomic>

class FRunnableThread;
class FOpenBVEIpcWorker;

USTRUCT(BlueprintType)
struct FOpenBVECarState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    int32 Index = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double TrackPosition = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double WorldX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double WorldY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double WorldZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double DirectionX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double DirectionY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double DirectionZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double UpX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double UpY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double UpZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double SideX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double SideY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    double SideZ = 0.0;
};

USTRUCT(BlueprintType)
struct FOpenBVECameraState
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double X = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double Y = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double Z = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double DirectionX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double DirectionY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double DirectionZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double UpX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double UpY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double UpZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double SideX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double SideY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double SideZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double VerticalViewingAngle = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    double HorizontalViewingAngle = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    bool bIsInterior = false;
};

UCLASS()
class OBUE3_API AOpenBVEIpcActor : public AActor
{
    GENERATED_BODY()

public:

    AOpenBVEIpcActor();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    bool SimulationLoaded = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    float SpeedMetersPerSecond = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    float TrackPositionMeters = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    int32 PowerNotch = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    int32 BrakeNotch = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    int32 Reverser = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    int32 Sequence = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    FString SimulationStatus;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    int32 TrackIndex = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double WorldX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double WorldY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double WorldZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double DirectionX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double DirectionY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double DirectionZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double UpX = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double UpY = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Position")
    double UpZ = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Cars")
    TArray<FOpenBVECarState> Cars;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    FOpenBVECameraState CameraState;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Camera")
    bool CameraStateValid = false;

    // Shared immutable snapshot buffers avoid copying very large JSON strings between
    // the IPC worker, actor, importer, and background parser.
    TSharedPtr<FString, ESPMode::ThreadSafe> StaticObjectSnapshotJson;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Connection")
    int64 SessionGeneration = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Objects")
    bool StaticObjectSnapshotReceived = false;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Objects")
    int32 StaticObjectSnapshotRevision = 0;

    TSharedPtr<FString, ESPMode::ThreadSafe> TrainObjectSnapshotJson;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Objects")
    bool TrainObjectSnapshotReceived = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE|Objects")
    int32 TrainObjectSnapshotRevision = 0;
    // Send desired handle positions to OpenBVE.

    UFUNCTION(BlueprintCallable, Category = "OpenBVE|Controls")
    void SetTrainHandles(
        int32 NewPowerNotch,
        int32 NewBrakeNotch,
        int32 NewReverser
    );

    UFUNCTION(BlueprintCallable, Category = "OpenBVE|Textures")
    void RequestTexture(
        const FString& TextureId,
        bool bIncludePixels = false);

    bool DequeueTextureResponse(FString& OutResponse);
    bool DequeueTextureRequestDispatched(FString& OutTextureId);

    // Hold car-state publication until the importer has completed all pending snapshots.
    void SetSnapshotImportInProgress(bool bInProgress)
    {
        const bool bEffectiveInProgress = bInProgress ||
            PendingSnapshotHandoffCount.load(std::memory_order_acquire) > 0;
        const bool bWasInProgress = bSnapshotImportInProgress.exchange(
            bEffectiveInProgress, std::memory_order_acq_rel);
        if (bWasInProgress != bInProgress)
        {
            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE IPC] Car-state updates %s while snapshots are being imported."),
                bEffectiveInProgress ? TEXT("paused") : TEXT("resumed"));
        }
    }

protected:

    virtual void BeginPlay() override;

    virtual void Tick(float DeltaTime) override;

    virtual void EndPlay(
        const EEndPlayReason::Type EndPlayReason
    ) override;

private:

    std::atomic<bool> bSnapshotImportInProgress{ false };
    std::atomic<int64> WorkerSessionGeneration{ 0 };
    std::atomic<int32> PendingSnapshotHandoffCount{ 0 };

    FOpenBVEIpcWorker* Worker = nullptr;

    FRunnableThread* WorkerThread = nullptr;

    void StartWorker();

    void StopWorker();

    bool ParseStateResponse(const FString& ResponseText);


};