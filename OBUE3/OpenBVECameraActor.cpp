
#include "OpenBVECameraActor.h"

#include "OpenBVEIpcActor.h"

#include "Camera/CameraComponent.h"
#include "Math/RotationMatrix.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

AOpenBVECameraActor::AOpenBVECameraActor()
{
    PrimaryActorTick.bCanEverTick = true;
}

void AOpenBVECameraActor::BeginPlay()
{
    Super::BeginPlay();

    if (!IpcActor)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[OpenBVE Camera] IPC Actor reference is missing.")
        );

        return;
    }

    APlayerController* PlayerController =
        GetWorld()->GetFirstPlayerController();

    if (PlayerController)
    {
        PlayerController->SetViewTarget(this);

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE Camera] Activated as player view.")
        );
    }
}

void AOpenBVECameraActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (!IpcActor || !IpcActor->CameraStateValid)
    {
        return;
    }

    const FOpenBVECameraState& Camera =
        IpcActor->CameraState;

    // Convert OpenBVE position to Unreal coordinates (centimetres).
    const FVector UnrealPosition(
        Camera.Z * 100.0,
        Camera.X * 100.0,
        Camera.Y * 100.0
    );

    // Convert OpenBVE forward direction.
    FVector UnrealForward(
        Camera.DirectionZ,
        Camera.DirectionX,
        Camera.DirectionY
    );

    // Convert OpenBVE up direction.
    FVector UnrealUp(
        Camera.UpZ,
        Camera.UpX,
        Camera.UpY
    );

    if (UnrealForward.IsNearlyZero() ||
        UnrealUp.IsNearlyZero())
    {
        return;
    }

    UnrealForward.Normalize();
    UnrealUp.Normalize();

    // Reconstruct camera orientation.
    const FRotator UnrealRotation =
        FRotationMatrix::MakeFromXZ(
            UnrealForward,
            UnrealUp
        ).Rotator();

    SetActorLocationAndRotation(
        UnrealPosition,
        UnrealRotation
    );

    // OpenBVE exports horizontal FOV in radians.
    const double HorizontalFOVDegrees =
        FMath::RadiansToDegrees(
            Camera.HorizontalViewingAngle
        );

    if (HorizontalFOVDegrees > 0.0 &&
        HorizontalFOVDegrees < 180.0)
    {
        GetCameraComponent()->SetFieldOfView(
            static_cast<float>(HorizontalFOVDegrees)
        );
    }
}
