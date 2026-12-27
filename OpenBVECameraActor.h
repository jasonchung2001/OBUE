
#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraActor.h"
#include "OpenBVECameraActor.generated.h"

class AOpenBVEIpcActor;

UCLASS()
class OBUE3_API AOpenBVECameraActor : public ACameraActor
{
    GENERATED_BODY()

public:

    AOpenBVECameraActor();

    virtual void Tick(float DeltaTime) override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenBVE")
    TObjectPtr<AOpenBVEIpcActor> IpcActor = nullptr;

protected:

    virtual void BeginPlay() override;
};
