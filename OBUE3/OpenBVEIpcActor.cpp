#include "OpenBVEIpcActor.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Containers/Queue.h"

#include <cstring>
#include <atomic>

static uint32 CalculateOpenBVEIpcHash(const FString& Value)
{
    FTCHARToUTF8 Utf8(*Value);
    uint32 Hash = 2166136261u;
    for (int32 Index = 0; Index < Utf8.Length(); ++Index)
    {
        Hash = (Hash ^ static_cast<uint8>(Utf8.Get()[Index])) * 16777619u;
    }
    return Hash;
}

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// ============================================================
// Background IPC worker
// ============================================================

class FOpenBVEIpcWorker : public FRunnable
{
public:

    explicit FOpenBVEIpcWorker(
        std::atomic<bool>* InSnapshotImportInProgress,
        std::atomic<int32>* InPendingSnapshotHandoffCount,
        std::atomic<int64>* InSessionGeneration)
        : SnapshotImportInProgress(InSnapshotImportInProgress)
        , PendingSnapshotHandoffCount(InPendingSnapshotHandoffCount)
        , SessionGeneration(InSessionGeneration)
    {
    }

    virtual uint32 Run() override
    {
#if PLATFORM_WINDOWS
        double LastSnapshotRequestTime = FPlatformTime::Seconds();
        double LastTextureTelemetryTime = FPlatformTime::Seconds();
        int64 TotalTextureRequestsSent = 0;
        int64 TotalTextureResponseCharacters = 0;
        bool bStaticSnapshotReceived = false;
        int64 LastSessionGeneration = INDEX_NONE;

        // Keep the worker and its queues alive across transient pipe failures.
        // Failed in-flight requests are returned to their queues before reconnecting.
        while (!bStopRequested)
        {
            if (!ConnectToServer())
            {
                if (!bStopRequested)
                {
                    FPlatformProcess::Sleep(0.5f);
                }
                continue;
            }

            const int64 NewSessionGeneration = SessionGeneration
                ? SessionGeneration->load(std::memory_order_acquire)
                : 0;
            if (NewSessionGeneration != LastSessionGeneration)
            {
                ResetSessionQueues();
                LastSessionGeneration = NewSessionGeneration;
                bStaticSnapshotReceived = false;
                LastSnapshotRequestTime = FPlatformTime::Seconds();
                UE_LOG(LogTemp, Warning,
                    TEXT("[OpenBVE IPC] OpenBVE session changed to %lld; requesting a fresh scenery snapshot."),
                    NewSessionGeneration);
            }

            if (!bStaticSnapshotReceived)
            {
                FString StaticSnapshotResponse;
                const double StaticSnapshotRequestStartSeconds = FPlatformTime::Seconds();
                if (SendRequest("{\"type\":\"getStaticObjectSnapshot\"}\n", StaticSnapshotResponse, 120.0))
                {
                    FString SessionPingResponse;
                    if (SendRequest("{\"type\":\"ping\"}\n", SessionPingResponse, 10.0))
                    {
                        TSharedPtr<FJsonObject> SessionPingObject;
                        const TSharedRef<TJsonReader<>> SessionPingReader =
                            TJsonReaderFactory<>::Create(SessionPingResponse);
                        double GenerationValue = 0.0;
                        if (FJsonSerializer::Deserialize(SessionPingReader, SessionPingObject) &&
                            SessionPingObject.IsValid() &&
                            SessionPingObject->TryGetNumberField(TEXT("sessionGeneration"), GenerationValue))
                        {
                            LastSessionGeneration = static_cast<int64>(GenerationValue);
                            if (SessionGeneration)
                            {
                                SessionGeneration->store(LastSessionGeneration, std::memory_order_release);
                            }
                        }
                    }

                    const double StaticSnapshotRequestMs =
                        (FPlatformTime::Seconds() - StaticSnapshotRequestStartSeconds) * 1000.0;
                    const int32 StaticSnapshotCharacters = StaticSnapshotResponse.Len();
                    FTCHARToUTF8 StaticSnapshotUtf8(*StaticSnapshotResponse);
                    UE_LOG(LogTemp, Display, TEXT("[OpenBVE IPC SNAPSHOT RX] SCENERY | UTF8Bytes=%d | Hash=%08X"), StaticSnapshotUtf8.Length(), CalculateOpenBVEIpcHash(StaticSnapshotResponse));
                    TSharedPtr<FString, ESPMode::ThreadSafe> StaticSnapshotData =
                        MakeShared<FString, ESPMode::ThreadSafe>(MoveTemp(StaticSnapshotResponse));
                    if (PendingSnapshotHandoffCount)
                    {
                        PendingSnapshotHandoffCount->fetch_add(1, std::memory_order_acq_rel);
                    }
                    StaticObjectSnapshotQueue.Enqueue(StaticSnapshotData);
                    if (SnapshotImportInProgress)
                    {
                        SnapshotImportInProgress->store(true, std::memory_order_release);
                    }
                    bStaticSnapshotReceived = true;
                    UE_LOG(LogTemp, Display,
                        TEXT("[OpenBVE IPC PERF] Static snapshot transfer: %.1f ms | %d characters"),
                        StaticSnapshotRequestMs, StaticSnapshotCharacters);
                }
                else
                {
                    if (!bStopRequested)
                    {
                        UE_LOG(LogTemp, Warning,
                            TEXT("[OpenBVE IPC] Static snapshot failed; reconnecting and retrying."));
                    }
                    CloseConnection();
                    continue;
                }
            }

            bool bReconnectRequested = false;

            double LastSessionCheckTime = FPlatformTime::Seconds();
            while (!bStopRequested && !bReconnectRequested)
            {
                const double SessionCheckNow = FPlatformTime::Seconds();
                if (SessionCheckNow - LastSessionCheckTime >= 1.0)
                {
                    FString SessionPingResponse;
                    if (!SendRequest("{\"type\":\"ping\"}\n", SessionPingResponse, 10.0))
                    {
                        bReconnectRequested = true;
                        break;
                    }

                    TSharedPtr<FJsonObject> SessionPingObject;
                    const TSharedRef<TJsonReader<>> SessionPingReader =
                        TJsonReaderFactory<>::Create(SessionPingResponse);
                    double GenerationValue = 0.0;
                    if (FJsonSerializer::Deserialize(SessionPingReader, SessionPingObject) &&
                        SessionPingObject.IsValid() &&
                        SessionPingObject->TryGetNumberField(TEXT("sessionGeneration"), GenerationValue))
                    {
                        const int64 PingGeneration = static_cast<int64>(GenerationValue);
                        if (SessionGeneration)
                        {
                            SessionGeneration->store(PingGeneration, std::memory_order_release);
                        }
                        if (PingGeneration != LastSessionGeneration)
                        {
                            UE_LOG(LogTemp, Warning,
                                TEXT("[OpenBVE IPC] Host reports a new OpenBVE session (%lld -> %lld); reconnecting transport to refresh scenery."),
                                LastSessionGeneration, PingGeneration);
                            bReconnectRequested = true;
                            break;
                        }
                    }
                    LastSessionCheckTime = SessionCheckNow;
                }

                FString Command;
                while (CommandQueue.Dequeue(Command))
                {
                    FTCHARToUTF8 Converted(*Command);
                    FString CommandResponse;
                    if (SendRequest(Converted.Get(), CommandResponse, 15.0))
                    {
                        UE_LOG(LogTemp, Display, TEXT("[OpenBVE IPC] Control response: %s"), *CommandResponse);
                    }
                    else
                    {
                        if (!bStopRequested)
                        {
                            UE_LOG(LogTemp, Error,
                                TEXT("[OpenBVE IPC] Control request failed; preserving command and reconnecting."));
                            CommandQueue.Enqueue(Command);
                            bReconnectRequested = true;
                        }
                        break;
                    }
                }

                if (bStopRequested || bReconnectRequested)
                {
                    break;
                }

                constexpr int32 MaxTextureRequestsPerCycle = 8;
                int32 TextureRequestsThisCycle = 0;
                int64 TextureResponseCharactersThisCycle = 0;
                const double TextureBatchStartSeconds = FPlatformTime::Seconds();
                TPair<FString, FString> TextureRequest;

                while (TextureRequestsThisCycle < MaxTextureRequestsPerCycle &&
                    TextureRequestQueue.Dequeue(TextureRequest))
                {
                    TextureRequestsQueuedCount.fetch_sub(1, std::memory_order_relaxed);
                    FTCHARToUTF8 Converted(*TextureRequest.Value);
                    FString TextureResponse;

                    // Start the response timeout only after this request has
                    // left the backlog and is about to be written to the pipe.
                    DispatchedTextureRequestQueue.Enqueue(TextureRequest.Key);

                    if (SendRequest(Converted.Get(), TextureResponse, 25.0))
                    {
                        TextureResponseQueue.Enqueue(TextureResponse);
                        TextureResponsesPendingCount.fetch_add(1, std::memory_order_relaxed);
                        TotalTextureResponsesReceived.fetch_add(1, std::memory_order_relaxed);
                        ++TextureRequestsThisCycle;
                        ++TotalTextureRequestsSent;
                        TextureResponseCharactersThisCycle += TextureResponse.Len();
                        TotalTextureResponseCharacters += TextureResponse.Len();
                    }
                    else
                    {
                        if (!bStopRequested)
                        {
                            UE_LOG(LogTemp, Error,
                                TEXT("[OpenBVE IPC] Texture request timed out or failed: %s. Importer retry tracking will requeue it."),
                                *TextureRequest.Value);
                            // The importer owns per-texture retry limits and will
                            // enqueue this ID again. Do not duplicate its in-flight
                            // request here; retain all other queued requests.
                            TotalTextureRequestFailures.fetch_add(1, std::memory_order_relaxed);
                            bReconnectRequested = true;
                        }
                        break;
                    }
                }

                const double TextureBatchMs =
                    (FPlatformTime::Seconds() - TextureBatchStartSeconds) * 1000.0;
                if (bStopRequested || bReconnectRequested)
                {
                    break;
                }

                const bool bTextureQueueHasPendingRequests =
                    TextureRequestsQueuedCount.load(std::memory_order_relaxed) > 0;
                // Do not queue another train snapshot while the previous
                // scenery/train snapshot is awaiting handoff or import. This
                // prevents redundant full snapshots from accumulating in the
                // worker queue while the importer is busy.
                const bool bSnapshotImportActive = SnapshotImportInProgress &&
                    SnapshotImportInProgress->load(std::memory_order_acquire);
                const bool bTrainSnapshotDeferred =
                    TextureRequestsThisCycle > 0 ||
                    bTextureQueueHasPendingRequests ||
                    bSnapshotImportActive;
                const double CurrentTime = FPlatformTime::Seconds();

                if (!bTrainSnapshotDeferred && CurrentTime - LastSnapshotRequestTime >= 1.0)
                {
                    // Reserve the snapshot handoff before the blocking request. This
                    // keeps getState paused even if the importer finishes scenery
                    // while the train snapshot is still being generated/transferred.
                    if (PendingSnapshotHandoffCount)
                    {
                        PendingSnapshotHandoffCount->fetch_add(1, std::memory_order_acq_rel);
                    }
                    if (SnapshotImportInProgress)
                    {
                        SnapshotImportInProgress->store(true, std::memory_order_release);
                    }

                    FString TrainSnapshotResponse;
                    if (SendRequest(
                        "{\"type\":\"getTrainObjectSnapshot\"}\n",
                        TrainSnapshotResponse,
                        120.0))
                    {
                        const int32 TrainSnapshotCharacters = TrainSnapshotResponse.Len();
                        FTCHARToUTF8 TrainSnapshotUtf8(*TrainSnapshotResponse);
                        UE_LOG(LogTemp, Display, TEXT("[OpenBVE IPC SNAPSHOT RX] TRAIN | UTF8Bytes=%d | Hash=%08X"), TrainSnapshotUtf8.Length(), CalculateOpenBVEIpcHash(TrainSnapshotResponse));
                        TSharedPtr<FString, ESPMode::ThreadSafe> TrainSnapshotData =
                            MakeShared<FString, ESPMode::ThreadSafe>(MoveTemp(TrainSnapshotResponse));
                        TrainObjectSnapshotQueue.Enqueue(TrainSnapshotData);
                        UE_LOG(LogTemp, Display,
                            TEXT("[OpenBVE IPC] Train-object snapshot received (%d characters)."),
                            TrainSnapshotCharacters);
                        LastSnapshotRequestTime = FPlatformTime::Seconds();
                    }
                    else
                    {
                        if (PendingSnapshotHandoffCount)
                        {
                            PendingSnapshotHandoffCount->fetch_sub(1, std::memory_order_acq_rel);
                        }
                        if (!bStopRequested)
                        {
                            UE_LOG(LogTemp, Warning,
                                TEXT("[OpenBVE IPC] Train snapshot request failed; reconnecting."));
                            bReconnectRequested = true;
                        }
                        break;
                    }
                }


                const bool bStatePollingPaused = SnapshotImportInProgress &&
                    SnapshotImportInProgress->load(std::memory_order_acquire);
                double StateRequestMs = 0.0;

                // Do not even write getState to the pipe while a scenery/train
                // snapshot is being imported. The importer will resume polling
                // after all active and pending snapshots have completed.
                if (!bStatePollingPaused)
                {
                    const double StateRequestStartSeconds = FPlatformTime::Seconds();
                    FString StateResponse;
                    if (!SendRequest("{\"type\":\"getState\"}\n", StateResponse, 15.0))
                    {
                        if (!bStopRequested)
                        {
                            UE_LOG(LogTemp, Error,
                                TEXT("[OpenBVE IPC] State request failed; reconnecting."));
                            bReconnectRequested = true;
                        }
                        break;
                    }

                    ResponseQueue.Enqueue(StateResponse);
                    StateRequestMs =
                        (FPlatformTime::Seconds() - StateRequestStartSeconds) * 1000.0;
                }

                const double TelemetryTime = FPlatformTime::Seconds();
                if (TelemetryTime - LastTextureTelemetryTime >= 2.0)
                {
                    const int32 QueuedTextureRequests =
                        TextureRequestsQueuedCount.load(std::memory_order_relaxed);
                    UE_LOG(LogTemp, Display,
                        TEXT("[OpenBVE IPC PERF] Texture queue: %d | Responses pending: %d | Queued total: %lld | Sent total: %lld | Responses total: %lld | Failed total: %lld | Response characters total: %lld | Last batch: %d requests / %.1f ms / %lld characters | State request: %.1f ms | State polling paused: %d | Train snapshot deferred: %d"),
                        QueuedTextureRequests,
                        TextureResponsesPendingCount.load(std::memory_order_relaxed),
                        TotalTextureRequestsQueued.load(std::memory_order_relaxed),
                        TotalTextureRequestsSent,
                        TotalTextureResponsesReceived.load(std::memory_order_relaxed),
                        TotalTextureRequestFailures.load(std::memory_order_relaxed),
                        TotalTextureResponseCharacters,
                        TextureRequestsThisCycle,
                        TextureBatchMs,
                        TextureResponseCharactersThisCycle,
                        StateRequestMs,
                        bStatePollingPaused ? 1 : 0,
                        bTrainSnapshotDeferred ? 1 : 0);
                    LastTextureTelemetryTime = TelemetryTime;
                }

                if (!bStopRequested && !bReconnectRequested)
                {
                    const float SleepSeconds =
                        TextureRequestsThisCycle == MaxTextureRequestsPerCycle ? 0.005f : 0.05f;
                    FPlatformProcess::Sleep(SleepSeconds);
                }
            }

            CloseConnection();
            if (bReconnectRequested && !bStopRequested)
            {
                UE_LOG(LogTemp, Warning,
                    TEXT("[OpenBVE IPC] Reconnecting after transport failure; queued requests are retained."));
                FPlatformProcess::Sleep(0.25f);
            }
        }
        CloseConnection();
#endif
        return 0;
    }

    virtual void Stop() override
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[OpenBVE IPC DEBUG] Worker Stop() called."));

        bStopRequested = true;
    }

    void QueueGetTexture(
        const FString& TextureId,
        bool bIncludePixels)
    {
        if (TextureId.IsEmpty())
        {
            return;
        }

        FString Request = FString::Printf(
            TEXT("{\"type\":\"getTexture\",\"textureId\":\"%s\",\"includePixels\":%s}\n"),
            *TextureId,
            bIncludePixels ? TEXT("true") : TEXT("false")
        );
        

        TextureRequestsQueuedCount.fetch_add(1, std::memory_order_relaxed);
        TotalTextureRequestsQueued.fetch_add(1, std::memory_order_relaxed);
        TextureRequestQueue.Enqueue(TPair<FString, FString>(TextureId, MoveTemp(Request)));
    }
    void QueueSetHandles(
        int32 Power,
        int32 Brake,
        int32 Reverser
    )
    {
        FString Command = FString::Printf(
            TEXT(
                "{\"type\":\"setHandles\","
                "\"powerNotch\":%d,"
                "\"brakeNotch\":%d,"
                "\"reverser\":%d}\n"
            ),
            Power,
            Brake,
            Reverser
        );

        CommandQueue.Enqueue(Command);
    }

    bool DequeueResponse(FString& OutResponse)
    {
        return ResponseQueue.Dequeue(OutResponse);
    }

    bool DequeueStaticObjectSnapshot(TSharedPtr<FString, ESPMode::ThreadSafe>& OutResponse)
    {
        return StaticObjectSnapshotQueue.Dequeue(OutResponse);
    }

    bool DequeueTrainObjectSnapshot(TSharedPtr<FString, ESPMode::ThreadSafe>& OutResponse)
    {
        return TrainObjectSnapshotQueue.Dequeue(OutResponse);
    }
    bool DequeueTextureResponse(FString& OutResponse)
    {
        if (!TextureResponseQueue.Dequeue(OutResponse))
        {
            return false;
        }

        TextureResponsesPendingCount.fetch_sub(1, std::memory_order_relaxed);
        return true;
    }

    bool DequeueTextureRequestDispatched(FString& OutTextureId)
    {
        return DispatchedTextureRequestQueue.Dequeue(OutTextureId);
    }

private:

#if PLATFORM_WINDOWS
    bool ConnectToServer()
    {
        const wchar_t* PipeName = L"\\\\.\\pipe\\OpenBVE.Unreal";
        HANDLE Handle = INVALID_HANDLE_VALUE;

        while (!bStopRequested)
        {
            Handle = CreateFileW(
                PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                OPEN_EXISTING, 0, nullptr);

            if (Handle != INVALID_HANDLE_VALUE)
            {
                break;
            }

            WaitNamedPipeW(PipeName, 1000);
            FPlatformProcess::Sleep(0.1f);
        }

        if (bStopRequested || Handle == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        PipeHandle = Handle;
        UE_LOG(LogTemp, Display, TEXT("[OpenBVE IPC] Worker connected."));

        FString PingResponse;
        if (!SendRequest("{\"type\":\"ping\"}\n", PingResponse, 10.0))
        {
            if (!bStopRequested)
            {
                UE_LOG(LogTemp, Error,
                    TEXT("[OpenBVE IPC] Ping failed; connection will be retried."));
            }
            CloseConnection();
            return false;
        }

        TSharedPtr<FJsonObject> PingObject;
        const TSharedRef<TJsonReader<>> PingReader =
            TJsonReaderFactory<>::Create(PingResponse);
        int64 NewSessionGeneration = 0;
        if (FJsonSerializer::Deserialize(PingReader, PingObject) && PingObject.IsValid())
        {
            double GenerationValue = 0.0;
            if (PingObject->TryGetNumberField(TEXT("sessionGeneration"), GenerationValue))
            {
                NewSessionGeneration = static_cast<int64>(GenerationValue);
            }
        }
        if (SessionGeneration)
        {
            SessionGeneration->store(NewSessionGeneration, std::memory_order_release);
        }
        UE_LOG(LogTemp, Display,
            TEXT("[OpenBVE IPC] Ping successful. Host session generation: %lld"),
            NewSessionGeneration);
        return true;
    }
#endif

    FThreadSafeBool bStopRequested = false;

    std::atomic<bool>* SnapshotImportInProgress = nullptr;
    std::atomic<int32>* PendingSnapshotHandoffCount = nullptr;
    std::atomic<int64>* SessionGeneration = nullptr;

    void ResetSessionQueues()
    {
        // This worker is the sole consumer of TextureRequestQueue. The actor
        // thread owns the other queues and drains them when it observes the
        // generation change.
        TPair<FString, FString> TextureRequest;
        while (TextureRequestQueue.Dequeue(TextureRequest))
        {
            TextureRequestsQueuedCount.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    TQueue<FString, EQueueMode::Mpsc> CommandQueue;

    TQueue<FString, EQueueMode::Mpsc> ResponseQueue;

    TQueue<TSharedPtr<FString, ESPMode::ThreadSafe>, EQueueMode::Mpsc> StaticObjectSnapshotQueue;
    TQueue<TSharedPtr<FString, ESPMode::ThreadSafe>, EQueueMode::Mpsc> TrainObjectSnapshotQueue;

    TQueue<TPair<FString, FString>, EQueueMode::Mpsc> TextureRequestQueue;
    TQueue<FString, EQueueMode::Mpsc> DispatchedTextureRequestQueue;
    std::atomic<int32> TextureRequestsQueuedCount{ 0 };
    std::atomic<int64> TotalTextureRequestsQueued{ 0 };
    std::atomic<int64> TotalTextureResponsesReceived{ 0 };
    std::atomic<int64> TotalTextureRequestFailures{ 0 };

    TQueue<FString, EQueueMode::Mpsc> TextureResponseQueue;
    std::atomic<int32> TextureResponsesPendingCount{ 0 };

#if PLATFORM_WINDOWS

    HANDLE PipeHandle = INVALID_HANDLE_VALUE;

    bool SendRequest(
        const char* Request,
        FString& OutResponse,
        double ResponseTimeoutSeconds = 30.0
    )
    {
        if (PipeHandle == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        const double RequestStartSeconds = FPlatformTime::Seconds();
        const FString RequestDescription = UTF8_TO_TCHAR(Request);
        const double RequestBytesStartSeconds = FPlatformTime::Seconds();
        const DWORD TotalBytes = static_cast<DWORD>(strlen(Request));
        double WriteMs = 0.0;
        DWORD TotalWritten = 0;

        while (TotalWritten < TotalBytes && !bStopRequested)
        {
            DWORD BytesWritten = 0;

            BOOL Result = WriteFile(
                PipeHandle,
                Request + TotalWritten,
                TotalBytes - TotalWritten,
                &BytesWritten,
                nullptr
            );

            if (!Result || BytesWritten == 0)
            {
                UE_LOG(LogTemp, Error,
                    TEXT("[OpenBVE IPC DEBUG] WriteFile failed. Error: %lu"),
                    GetLastError());
                return false;
            }

            TotalWritten += BytesWritten;
        }

        WriteMs = (FPlatformTime::Seconds() - RequestBytesStartSeconds) * 1000.0;

        if (bStopRequested)
        {
            return false;
        }

        TArray<char> Response;
        // Snapshot responses are large; a larger initial reserve avoids repeated
        // reallocations while receiving multi-megabyte JSON payloads.
        Response.Reserve(4 * 1024 * 1024);

        // Snapshot responses can be large, but an incomplete response must not
        // block the sole IPC worker indefinitely.
        constexpr int32 MaxResponseBytes = 64 * 1024 * 1024;
        const double ResponseStartSeconds = FPlatformTime::Seconds();
        bool bReceivedNewline = false;
        bool bTimedOut = false;
        bool bPipeError = false;
        int64 TotalBytesRead = 0;
        int32 ReadCalls = 0;
        int32 EmptyPollCount = 0;
        double NoDataWaitMs = 0.0;
        double MaxGapBetweenReadsMs = 0.0;
        double LastReadEndSeconds = ResponseStartSeconds;

        while (!bStopRequested && Response.Num() < MaxResponseBytes)
        {
            if (FPlatformTime::Seconds() - ResponseStartSeconds >= ResponseTimeoutSeconds)
            {
                bTimedOut = true;
                break;
            }

            DWORD AvailableBytes = 0;

            BOOL PeekResult = PeekNamedPipe(
                PipeHandle,
                nullptr,
                0,
                nullptr,
                &AvailableBytes,
                nullptr
            );

            if (!PeekResult)
            {
                const DWORD ErrorCode = GetLastError();
                if (!bStopRequested)
                {
                    UE_LOG(LogTemp, Error,
                        TEXT("[OpenBVE IPC] PeekNamedPipe failed. Error: %lu | Received bytes: %d"),
                        ErrorCode, Response.Num());
                }
                bPipeError = true;
                break;
            }

            if (AvailableBytes == 0)
            {
                if (FPlatformTime::Seconds() - ResponseStartSeconds >= ResponseTimeoutSeconds)
                {
                    bTimedOut = true;
                    break;
                }
                ++EmptyPollCount;
                const double NoDataWaitStartSeconds = FPlatformTime::Seconds();
                FPlatformProcess::Sleep(0.001f);
                NoDataWaitMs += (FPlatformTime::Seconds() - NoDataWaitStartSeconds) * 1000.0;
                continue;
            }

            char Buffer[64 * 1024];

            const DWORD RemainingBytes =
                static_cast<DWORD>(MaxResponseBytes - Response.Num());

            const DWORD BytesToRead =
                FMath::Min(
                    AvailableBytes,
                    FMath::Min(
                        static_cast<DWORD>(sizeof(Buffer)),
                        RemainingBytes
                    )
                );

            DWORD BytesRead = 0;

            BOOL ReadResult = ReadFile(
                PipeHandle,
                Buffer,
                BytesToRead,
                &BytesRead,
                nullptr
            );

            if (!ReadResult || BytesRead == 0)
            {
                const DWORD ErrorCode = GetLastError();
                if (!bStopRequested)
                {
                    UE_LOG(LogTemp, Error,
                        TEXT("[OpenBVE IPC] ReadFile failed. Error: %lu | Received bytes: %d"),
                        ErrorCode, Response.Num());
                }
                bPipeError = true;
                break;
            }

            const double ReadCompletedSeconds = FPlatformTime::Seconds();
            if (ReadCalls > 0)
            {
                MaxGapBetweenReadsMs = FMath::Max(
                    MaxGapBetweenReadsMs,
                    (ReadCompletedSeconds - LastReadEndSeconds) * 1000.0);
            }
            LastReadEndSeconds = ReadCompletedSeconds;
            ++ReadCalls;
            TotalBytesRead += BytesRead;

            int32 NewlineIndex = INDEX_NONE;

            for (DWORD i = 0; i < BytesRead; i++)
            {
                if (Buffer[i] == '\n')
                {
                    NewlineIndex = static_cast<int32>(i);
                    break;
                }
            }

            const int32 BytesToAppend =
                NewlineIndex == INDEX_NONE
                ? static_cast<int32>(BytesRead)
                : NewlineIndex;

            Response.Append(Buffer, BytesToAppend);

            if (NewlineIndex != INDEX_NONE)
            {
                bReceivedNewline = true;
                break;
            }
        }
        if (bStopRequested)
        {
            // Intentional shutdown is not a transport failure.
            return false;
        }

        if (!bReceivedNewline)
        {
            if (bTimedOut)
            {
                UE_LOG(LogTemp, Error,
                    TEXT("[OpenBVE IPC] Response timeout after %.1f seconds. Bytes received: %d | Request: %s"),
                    ResponseTimeoutSeconds, Response.Num(), UTF8_TO_TCHAR(Request));
            }
            else if (!bPipeError)
            {
                UE_LOG(LogTemp, Error,
                    TEXT("[OpenBVE IPC] Response exceeded %d-byte limit without newline."),
                    MaxResponseBytes);
            }
            return false;
        }


        int32 ResponseBytes = Response.Num();
        if (ResponseBytes > 0 && Response[ResponseBytes - 1] == '\r')
        {
            --ResponseBytes;
        }

        Response.Add('\0');
        const double ConversionStartSeconds = FPlatformTime::Seconds();
        OutResponse = UTF8_TO_TCHAR(Response.GetData());
        const double ConversionMs =
            (FPlatformTime::Seconds() - ConversionStartSeconds) * 1000.0;
        const double TotalMs =
            (FPlatformTime::Seconds() - RequestStartSeconds) * 1000.0;
        const double TransferMs =
            (FPlatformTime::Seconds() - ResponseStartSeconds) * 1000.0;
        const double ResponseMiB =
            static_cast<double>(ResponseBytes) / (1024.0 * 1024.0);
        const double TransferMiBPerSecond =
            TransferMs > 0.0 ? ResponseMiB / (TransferMs / 1000.0) : 0.0;

        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE IPC PERF] Request: %s | Bytes: %d | Size: %.2f MiB | Write: %.2f ms | Receive: %.2f ms | Convert: %.2f ms | Total: %.2f ms | Receive rate: %.2f MiB/s | Read calls: %d | Avg read: %.1f bytes | Empty polls: %d | No-data wait: %.1f ms | Max read gap: %.1f ms"),
            *RequestDescription.Replace(TEXT("\n"), TEXT("")),
            ResponseBytes,
            ResponseMiB,
            WriteMs,
            TransferMs,
            ConversionMs,
            TotalMs,
            TransferMiBPerSecond,
            ReadCalls,
            ReadCalls > 0 ? static_cast<double>(TotalBytesRead) / ReadCalls : 0.0,
            EmptyPollCount,
            NoDataWaitMs,
            MaxGapBetweenReadsMs
        );

        return true;
    }

    void CloseConnection()
    {
        if (PipeHandle != INVALID_HANDLE_VALUE)
        {
            CloseHandle(PipeHandle);

            PipeHandle = INVALID_HANDLE_VALUE;

            UE_LOG(
                LogTemp,
                Display,
                TEXT("[OpenBVE IPC] Connection closed.")
            );
        }
    }

#endif
};

// ============================================================
// Unreal Actor
// ============================================================

AOpenBVEIpcActor::AOpenBVEIpcActor()
{
    PrimaryActorTick.bCanEverTick = true;
}

void AOpenBVEIpcActor::BeginPlay()
{
    Super::BeginPlay();

    StartWorker();
}

void AOpenBVEIpcActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (Worker == nullptr)
    {
        return;
    }

    const int64 NewSessionGeneration = WorkerSessionGeneration.load(std::memory_order_acquire);
    if (NewSessionGeneration > 0 && SessionGeneration != NewSessionGeneration)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[OpenBVE IPC] Applying session change %lld -> %lld before snapshot handoff."),
            SessionGeneration, NewSessionGeneration);
        SessionGeneration = NewSessionGeneration;

        // The actor thread is the sole consumer of these queues. Discard all
        // responses from the previous OpenBVE session before publishing new data.
        TSharedPtr<FString, ESPMode::ThreadSafe> StaleSnapshot;
        while (Worker->DequeueStaticObjectSnapshot(StaleSnapshot))
        {
            PendingSnapshotHandoffCount.fetch_sub(1, std::memory_order_acq_rel);
        }
        while (Worker->DequeueTrainObjectSnapshot(StaleSnapshot))
        {
            PendingSnapshotHandoffCount.fetch_sub(1, std::memory_order_acq_rel);
        }

        FString StaleResponse;
        while (Worker->DequeueResponse(StaleResponse)) {}
        while (Worker->DequeueTextureResponse(StaleResponse)) {}
        while (Worker->DequeueTextureRequestDispatched(StaleResponse)) {}

        StaticObjectSnapshotJson.Reset();
        TrainObjectSnapshotJson.Reset();
        StaticObjectSnapshotReceived = false;
        TrainObjectSnapshotReceived = false;
        StaticObjectSnapshotRevision = 0;
        TrainObjectSnapshotRevision = 0;
    }

    const double SnapshotHandoffStartSeconds = FPlatformTime::Seconds();
    int32 SnapshotHandoffs = 0;
    int32 SnapshotCharactersHandedOff = 0;

    // Hand snapshots to the importer before considering state updates. This
    // closes the one-tick window in which a new snapshot could arrive while
    // the newest car state was still being parsed.
    TSharedPtr<FString, ESPMode::ThreadSafe> SnapshotResponse;
    while (Worker->DequeueStaticObjectSnapshot(SnapshotResponse))
    {
        SnapshotCharactersHandedOff += SnapshotResponse.IsValid() ? SnapshotResponse->Len() : 0;
        PendingSnapshotHandoffCount.fetch_sub(1, std::memory_order_acq_rel);
        StaticObjectSnapshotJson = MoveTemp(SnapshotResponse);
        StaticObjectSnapshotReceived = StaticObjectSnapshotJson.IsValid();
        ++StaticObjectSnapshotRevision;
        ++SnapshotHandoffs;
    }

    TSharedPtr<FString, ESPMode::ThreadSafe> TrainSnapshotResponse;
    while (Worker->DequeueTrainObjectSnapshot(TrainSnapshotResponse))
    {
        SnapshotCharactersHandedOff += TrainSnapshotResponse.IsValid() ? TrainSnapshotResponse->Len() : 0;
        PendingSnapshotHandoffCount.fetch_sub(1, std::memory_order_acq_rel);
        TrainObjectSnapshotJson = MoveTemp(TrainSnapshotResponse);
        TrainObjectSnapshotReceived = TrainObjectSnapshotJson.IsValid();
        ++TrainObjectSnapshotRevision;
        ++SnapshotHandoffs;
    }

    if (SnapshotHandoffs > 0)
    {
        SetSnapshotImportInProgress(true);
    }

    const double SnapshotHandoffMs =
        (FPlatformTime::Seconds() - SnapshotHandoffStartSeconds) * 1000.0;
    if (SnapshotHandoffs > 0)
    {
        UE_LOG(
            LogTemp,
            Display,
            TEXT("[OpenBVE IPC PERF] Game-thread snapshot handoff: %.3f ms | Snapshots: %d | Characters: %d | State updates held"),
            SnapshotHandoffMs,
            SnapshotHandoffs,
            SnapshotCharactersHandedOff
        );
    }

    // State responses are periodic snapshots of the same live state. Always
    // drain and coalesce them so the queue stays bounded, but do not publish
    // a new car state while scenery/train snapshot import is in progress.
    FString Response;
    FString LatestStateResponse;
    int32 SupersededStateResponses = 0;

    while (Worker->DequeueResponse(Response))
    {
        LatestStateResponse = MoveTemp(Response);
        ++SupersededStateResponses;
    }

    if (!LatestStateResponse.IsEmpty())
    {
        if (!bSnapshotImportInProgress.load(std::memory_order_acquire))
        {
            ParseStateResponse(LatestStateResponse);

            if (SupersededStateResponses > 1)
            {
                UE_LOG(
                    LogTemp,
                    Verbose,
                    TEXT("[OpenBVE IPC] Coalesced %d queued state responses; parsed latest only."),
                    SupersededStateResponses);
            }
        }
        else
        {
            UE_LOG(
                LogTemp,
                VeryVerbose,
                TEXT("[OpenBVE IPC] Discarded %d queued state response(s); snapshot import has priority."),
                SupersededStateResponses);
        }
    }
}

void AOpenBVEIpcActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason
)
{
    UE_LOG(LogTemp, Warning,
        TEXT("[OpenBVE IPC DEBUG] Actor EndPlay called. Reason: %d"),
        static_cast<int32>(EndPlayReason));

    StopWorker();

    Super::EndPlay(EndPlayReason);
}

// ============================================================
// Control interface
// ============================================================

void AOpenBVEIpcActor::SetTrainHandles(
    int32 NewPowerNotch,
    int32 NewBrakeNotch,
    int32 NewReverser
)
{
    if (Worker == nullptr)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE IPC] Cannot send controls: worker unavailable.")
        );

        return;
    }

    Worker->QueueSetHandles(
        NewPowerNotch,
        NewBrakeNotch,
        NewReverser
    );

    UE_LOG(
        LogTemp,
        Display,
        TEXT(
            "[OpenBVE IPC] Queued handles: "
            "Power=%d Brake=%d Reverser=%d"
        ),
        NewPowerNotch,
        NewBrakeNotch,
        NewReverser
    );
}


void AOpenBVEIpcActor::RequestTexture(
    const FString& TextureId,
    bool bIncludePixels)
{
    if (Worker == nullptr)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE IPC] Cannot request texture: worker unavailable.")
        );

        return;
    }

    Worker->QueueGetTexture(TextureId, bIncludePixels);
}

bool AOpenBVEIpcActor::DequeueTextureResponse(FString& OutResponse)
{
    if (Worker == nullptr)
    {
        return false;
    }

    return Worker->DequeueTextureResponse(OutResponse);
}

bool AOpenBVEIpcActor::DequeueTextureRequestDispatched(FString& OutTextureId)
{
    if (Worker == nullptr)
    {
        return false;
    }

    return Worker->DequeueTextureRequestDispatched(OutTextureId);
}
// ============================================================
// Worker management
// ============================================================

void AOpenBVEIpcActor::StartWorker()
{
    if (Worker != nullptr)
    {
        return;
    }

    Worker = new FOpenBVEIpcWorker(
        &bSnapshotImportInProgress,
        &PendingSnapshotHandoffCount,
        &WorkerSessionGeneration);

    WorkerThread = FRunnableThread::Create(
        Worker,
        TEXT("OpenBVE_IPC_Worker"),
        0,
        TPri_Normal
    );

    if (WorkerThread == nullptr)
    {
        delete Worker;
        Worker = nullptr;

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[OpenBVE IPC] Failed to create worker thread.")
        );
    }
}

void AOpenBVEIpcActor::StopWorker()
{
    if (Worker != nullptr)
    {
        Worker->Stop();
    }

    if (WorkerThread != nullptr)
    {
        WorkerThread->WaitForCompletion();

        delete WorkerThread;
        WorkerThread = nullptr;
    }

    if (Worker != nullptr)
    {
        delete Worker;
        Worker = nullptr;
    }

    UE_LOG(
        LogTemp,
        Display,
        TEXT("[OpenBVE IPC] Worker stopped.")
    );
}

// ============================================================
// JSON parsing
// ============================================================

bool AOpenBVEIpcActor::ParseStateResponse(
    const FString& ResponseText
)
{
    TSharedPtr<FJsonObject> RootObject;

    TSharedRef<TJsonReader<>> Reader =
        TJsonReaderFactory<>::Create(ResponseText);

    if (!FJsonSerializer::Deserialize(Reader, RootObject)
        || !RootObject.IsValid())
    {
        return false;
    }

    FString ResponseType;
    FString ResponseStatus;

    RootObject->TryGetStringField(
        TEXT("type"),
        ResponseType
    );

    RootObject->TryGetStringField(
        TEXT("status"),
        ResponseStatus
    );

    if (ResponseType != TEXT("state")
        || ResponseStatus != TEXT("ok"))
    {
        return false;
    }

    // Retrieve the state object.
    const TSharedPtr<FJsonObject>* StateObject = nullptr;

    if (!RootObject->TryGetObjectField(
        TEXT("state"),
        StateObject)
        || !StateObject
        || !StateObject->IsValid())
    {
        return false;
    }

    const TSharedPtr<FJsonObject>& State = *StateObject;

    // ============================================================
    // Parse OpenBVE camera state
    // ============================================================

    CameraStateValid = false;

    const TSharedPtr<FJsonObject>* CameraObject = nullptr;

    if (State->TryGetObjectField(
        TEXT("camera"),
        CameraObject)
        && CameraObject
        && CameraObject->IsValid())
    {
        const TSharedPtr<FJsonObject>& Camera = *CameraObject;

        Camera->TryGetNumberField(TEXT("x"), CameraState.X);
        Camera->TryGetNumberField(TEXT("y"), CameraState.Y);
        Camera->TryGetNumberField(TEXT("z"), CameraState.Z);

        Camera->TryGetNumberField(TEXT("directionX"), CameraState.DirectionX);
        Camera->TryGetNumberField(TEXT("directionY"), CameraState.DirectionY);
        Camera->TryGetNumberField(TEXT("directionZ"), CameraState.DirectionZ);

        Camera->TryGetNumberField(TEXT("upX"), CameraState.UpX);
        Camera->TryGetNumberField(TEXT("upY"), CameraState.UpY);
        Camera->TryGetNumberField(TEXT("upZ"), CameraState.UpZ);

        Camera->TryGetNumberField(TEXT("sideX"), CameraState.SideX);
        Camera->TryGetNumberField(TEXT("sideY"), CameraState.SideY);
        Camera->TryGetNumberField(TEXT("sideZ"), CameraState.SideZ);

        Camera->TryGetNumberField(
            TEXT("verticalViewingAngle"),
            CameraState.VerticalViewingAngle);

        Camera->TryGetNumberField(
            TEXT("horizontalViewingAngle"),
            CameraState.HorizontalViewingAngle);

        Camera->TryGetBoolField(
            TEXT("isInterior"),
            CameraState.bIsInterior);

        CameraStateValid = true;
    }
    else
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[OpenBVE Camera] Camera data missing."));

    }

    // ============================================================
    // Continue parsing existing simulation state
    // ============================================================

    State->TryGetBoolField(
        TEXT("SimulationLoaded"),
        SimulationLoaded
    );

    double NumberValue = 0.0;

    if (State->TryGetNumberField(
        TEXT("SpeedMetersPerSecond"),
        NumberValue))
    {
        SpeedMetersPerSecond = static_cast<float>(NumberValue);
    }

    if (State->TryGetNumberField(
        TEXT("TrackPositionMeters"),
        NumberValue))
    {
        TrackPositionMeters = static_cast<float>(NumberValue);
    }
    State->TryGetNumberField(TEXT("TrackIndex"), TrackIndex);

    State->TryGetNumberField(TEXT("WorldX"), WorldX);
    State->TryGetNumberField(TEXT("WorldY"), WorldY);
    State->TryGetNumberField(TEXT("WorldZ"), WorldZ);

    State->TryGetNumberField(TEXT("DirectionX"), DirectionX);
    State->TryGetNumberField(TEXT("DirectionY"), DirectionY);
    State->TryGetNumberField(TEXT("DirectionZ"), DirectionZ);
    
    State->TryGetNumberField(TEXT("UpX"), UpX);
    State->TryGetNumberField(TEXT("UpY"), UpY);
    State->TryGetNumberField(TEXT("UpZ"), UpZ);

    UE_LOG(LogTemp, Log,
        TEXT("[OpenBVE IPC] World Position: X=%.3f Y=%.3f Z=%.3f | Track=%d"),
        WorldX, WorldY, WorldZ, TrackIndex);

    UE_LOG(LogTemp, Log,
        TEXT("[OpenBVE IPC] Direction: X=%.3f Y=%.3f Z=%.3f"),
        DirectionX, DirectionY, DirectionZ);

    if (State->TryGetNumberField(
        TEXT("PowerNotch"),
        NumberValue))
    {
        PowerNotch = static_cast<int32>(NumberValue);
    }

    if (State->TryGetNumberField(
        TEXT("BrakeNotch"),
        NumberValue))
    {
        BrakeNotch = static_cast<int32>(NumberValue);
    }

    if (State->TryGetNumberField(
        TEXT("Reverser"),
        NumberValue))
    {
        Reverser = static_cast<int32>(NumberValue);
    }

    if (State->TryGetNumberField(
        TEXT("Sequence"),
        NumberValue))
    {
        Sequence = static_cast<int32>(NumberValue);
    }



    State->TryGetStringField(
        TEXT("Status"),
        SimulationStatus
    );

    // Parse individual car states
    Cars.Reset();

    const TArray<TSharedPtr<FJsonValue>>* CarArray = nullptr;

    if (State->TryGetArrayField(TEXT("Cars"), CarArray) && CarArray)
    {
        for (const TSharedPtr<FJsonValue>& CarValue : *CarArray)
        {
            if (!CarValue.IsValid())
            {
                continue;
            }

            TSharedPtr<FJsonObject> CarObject = CarValue->AsObject();

            if (!CarObject.IsValid())
            {
                continue;
            }

            FOpenBVECarState CarState;
            double Value = 0.0;

            if (CarObject->TryGetNumberField(TEXT("Index"), Value))
                CarState.Index = static_cast<int32>(Value);

            CarObject->TryGetNumberField(TEXT("TrackPosition"), CarState.TrackPosition);

            CarObject->TryGetNumberField(TEXT("WorldX"), CarState.WorldX);
            CarObject->TryGetNumberField(TEXT("WorldY"), CarState.WorldY);
            CarObject->TryGetNumberField(TEXT("WorldZ"), CarState.WorldZ);

            CarObject->TryGetNumberField(TEXT("DirectionX"), CarState.DirectionX);
            CarObject->TryGetNumberField(TEXT("DirectionY"), CarState.DirectionY);
            CarObject->TryGetNumberField(TEXT("DirectionZ"), CarState.DirectionZ);

            CarObject->TryGetNumberField(TEXT("UpX"), CarState.UpX);
            CarObject->TryGetNumberField(TEXT("UpY"), CarState.UpY);
            CarObject->TryGetNumberField(TEXT("UpZ"), CarState.UpZ);

            CarObject->TryGetNumberField(TEXT("SideX"), CarState.SideX);
            CarObject->TryGetNumberField(TEXT("SideY"), CarState.SideY);
            CarObject->TryGetNumberField(TEXT("SideZ"), CarState.SideZ);

            Cars.Add(CarState);
        }
    }

    UE_LOG(
        LogTemp,
        Log,
        TEXT("[OpenBVE] Parsed %d car states"),
        Cars.Num()
    );

    return true;
}