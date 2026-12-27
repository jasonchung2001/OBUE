
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OpenBVETrainActor.generated.h"

class AOpenBVEIpcActor;
class USceneComponent;
class UStaticMeshComponent;
class UStaticMesh;

UCLASS()
class OBUE3_API AOpenBVETrainActor : public AActor
{
    GENERATED_BODY()

public:

    AOpenBVETrainActor();

    virtual void Tick(float DeltaTime) override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE")
    AOpenBVEIpcActor* IpcActor = nullptr;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenBVE")
    double LastTrackPositionMeters = 0.0;

private:

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> CarMeshes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> BogieMeshes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> WheelMeshes;

    UPROPERTY()
    TObjectPtr<UStaticMesh> TrainBodyMesh;

    UPROPERTY()
    TObjectPtr<UStaticMesh> BogieMesh;

    UPROPERTY()
    TObjectPtr<UStaticMesh> WheelMesh;
    // Accumulated wheel rotation, in radians.
    double WheelRotationRadians = 0.0;

    void CreateCarMeshes(int32 RequiredCount);

    void UpdateCarMeshes();

protected:

    virtual void BeginPlay() override;
};
