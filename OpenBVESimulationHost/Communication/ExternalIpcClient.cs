
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Pipes;
using System.Runtime.Serialization;
using System.Runtime.Serialization.Json;
using System.Text;
using OpenBVESimulationHost.Protocol;

namespace OpenBVEMigration.Communication
{
    
    [DataContract]
    public class IpcRequest
    {
        [DataMember(Name = "type")]
        public string Type { get; set; }

        [DataMember(Name = "command")]
        public string Command { get; set; }

        [DataMember(Name = "pressed")]
        public bool Pressed { get; set; }
        [DataMember(Name = "textureId")]
        public string TextureId { get; set; }

        [DataMember(Name = "includePixels")]
        public bool IncludePixels { get; set; }
    }

    [DataContract]
    public class IpcResponse
    {
        [DataMember(Name = "type")]
        public string Type { get; set; }

        [DataMember(Name = "status")]
        public string Status { get; set; }

        [DataMember(Name = "message")]
        public string Message { get; set; }

        [DataMember(Name = "speed")]
        public double Speed { get; set; }

        [DataMember(Name = "speedKmh")]
        public double SpeedKmh { get; set; }

        [DataMember(Name = "powerNotch")]
        public int PowerNotch { get; set; }

        [DataMember(Name = "brakeNotch")]
        public int BrakeNotch { get; set; }

        [DataMember(Name = "powerMaximum")]
        public int PowerMaximum { get; set; }

        [DataMember(Name = "brakeMaximum")]
        public int BrakeMaximum { get; set; }

        [DataMember(Name = "emergencyBrake")]
        public bool EmergencyBrake { get; set; }

        [DataMember(Name = "reverserPosition")]
        public int ReverserPosition { get; set; }

        [DataMember(Name = "trainLength")]
        public double TrainLength { get; set; }

        [DataMember(Name = "carCount")]
        public int CarCount { get; set; }

        [DataMember(Name = "trackPositionMeters")]
        public double TrackPositionMeters { get; set; }
        [DataMember(Name = "trackIndex")]
        public int TrackIndex { get; set; }

        [DataMember(Name = "worldX")]
        public double WorldX { get; set; }

        [DataMember(Name = "worldY")]
        public double WorldY { get; set; }

        [DataMember(Name = "worldZ")]
        public double WorldZ { get; set; }

        [DataMember(Name = "directionX")]
        public double DirectionX { get; set; }

        [DataMember(Name = "directionY")]
        public double DirectionY { get; set; }

        [DataMember(Name = "directionZ")]
        public double DirectionZ { get; set; }

        [DataMember(Name = "upX")]
        public double UpX { get; set; }

        [DataMember(Name = "upY")]
        public double UpY { get; set; }

        [DataMember(Name = "upZ")]
        public double UpZ { get; set; }

        [DataMember(Name = "cars")]
        public List<IpcCarState> Cars { get; set; }

        [DataMember(Name = "camera")]
        public IpcCameraState Camera { get; set; }

        [DataMember(Name = "staticObjects")]
        public StaticObjectSnapshot StaticObjects { get; set; }

        [DataMember(Name = "textureId")]
        public string TextureId { get; set; }

        [DataMember(Name = "width")]
        public int Width { get; set; }

        [DataMember(Name = "height")]
        public int Height { get; set; }

        [DataMember(Name = "pixelFormat")]
        public string PixelFormat { get; set; }

        [DataMember(Name = "pixels")]
        public string Pixels { get; set; }

        [DataMember(Name = "currentFrame")]
        public int CurrentFrame { get; set; }

        [DataMember(Name = "totalFrames")]
        public int TotalFrames { get; set; }

        [DataMember(Name = "frameInterval")]
        public double FrameInterval { get; set; }
        [DataMember(Name = "texturePath")]
        public string TexturePath { get; set; }

        [DataMember(Name = "trainObjects")]
        public StaticObjectSnapshot TrainObjects { get; set; }
    }

    [DataContract]
    public sealed class IpcCameraState
    {
        [DataMember(Name = "x")]
        public double X { get; set; }

        [DataMember(Name = "y")]
        public double Y { get; set; }

        [DataMember(Name = "z")]
        public double Z { get; set; }

        [DataMember(Name = "directionX")]
        public double DirectionX { get; set; }

        [DataMember(Name = "directionY")]
        public double DirectionY { get; set; }

        [DataMember(Name = "directionZ")]
        public double DirectionZ { get; set; }

        [DataMember(Name = "upX")]
        public double UpX { get; set; }

        [DataMember(Name = "upY")]
        public double UpY { get; set; }

        [DataMember(Name = "upZ")]
        public double UpZ { get; set; }

        [DataMember(Name = "sideX")]
        public double SideX { get; set; }

        [DataMember(Name = "sideY")]
        public double SideY { get; set; }

        [DataMember(Name = "sideZ")]
        public double SideZ { get; set; }

        [DataMember(Name = "verticalViewingAngle")]
        public double VerticalViewingAngle { get; set; }

        [DataMember(Name = "horizontalViewingAngle")]
        public double HorizontalViewingAngle { get; set; }

        [DataMember(Name = "isInterior")]
        public bool IsInterior { get; set; }
    }
    [DataContract]
    public sealed class IpcCarState
    {
        [DataMember(Name = "length")]
        public double Length { get; set; }

        [DataMember(Name = "width")]
        public double Width { get; set; }

        [DataMember(Name = "height")]
        public double Height { get; set; }

        [DataMember(Name = "index")]
        public int Index { get; set; }

        [DataMember(Name = "trackPosition")]
        public double TrackPosition { get; set; }

        [DataMember(Name = "worldX")]
        public double WorldX { get; set; }

        [DataMember(Name = "worldY")]
        public double WorldY { get; set; }

        [DataMember(Name = "worldZ")]
        public double WorldZ { get; set; }

        [DataMember(Name = "directionX")]
        public double DirectionX { get; set; }

        [DataMember(Name = "directionY")]
        public double DirectionY { get; set; }

        [DataMember(Name = "directionZ")]
        public double DirectionZ { get; set; }

        [DataMember(Name = "upX")]
        public double UpX { get; set; }

        [DataMember(Name = "upY")]
        public double UpY { get; set; }

        [DataMember(Name = "upZ")]
        public double UpZ { get; set; }

        [DataMember(Name = "sideX")]
        public double SideX { get; set; }

        [DataMember(Name = "sideY")]
        public double SideY { get; set; }

        [DataMember(Name = "sideZ")]
        public double SideZ { get; set; }
    }

    public class ExternalIpcClient : IDisposable
    {
        private const string PipeName = "OpenBVE.Simulation";

        private readonly object syncLock = new object();

        private NamedPipeClientStream pipe;
        private StreamReader reader;
        private StreamWriter writer;

        public bool IsConnected
        {
            get
            {
                return pipe != null && pipe.IsConnected;
            }
        }

        public void Connect(int timeoutMilliseconds = 3000)
        {
            lock (syncLock)
            {
                if (IsConnected)
                {
                    return;
                }

                DisconnectInternal();

                pipe = new NamedPipeClientStream(
                    ".",
                    PipeName,
                    PipeDirection.InOut);

                try
                {
                    pipe.Connect(timeoutMilliseconds);

                    reader = new StreamReader(
                        pipe, Encoding.UTF8, false, 1024, true);

                    writer = new StreamWriter(
                        pipe, new UTF8Encoding(false), 1024, true);

                    writer.AutoFlush = true;
                }
                catch
                {
                    DisconnectInternal();
                    throw;
                }
            }
        }

        public IpcResponse Ping()
        {
            return SendRequest(new IpcRequest
            {
                Type = "ping"
            });
        }

        public IpcResponse GetTrainState()
        {
            IpcResponse response = SendRequest(new IpcRequest
            {
                Type = "getTrainState"
            });

            if (response.Status != "ok")
            {
                throw new InvalidOperationException(
                    response.Message ?? "Train state unavailable.");
            }
            Console.WriteLine(
    "[IPC DEBUG] Cars received: " +
    (response.Cars == null ? "NULL" : response.Cars.Count.ToString())
);

            if (response.Cars != null)
            {
                foreach (var car in response.Cars)
                {
                    Console.WriteLine(
                        $"[IPC DEBUG] Car {car.Index}: " +
                        $"Length={car.Length}, " +
                        $"Width={car.Width}, " +
                        $"Height={car.Height}, " +
                        $"WorldZ={car.WorldZ}"
                    );
                }
            }
            return response;
        }

        public StaticObjectSnapshot GetStaticObjectSnapshot()
        {
            IpcResponse response = SendRequest(new IpcRequest
            {
                Type = "getStaticObjectSnapshot"
            });

            if (response.Status != "ok")
            {
                throw new InvalidOperationException(
                    response.Message ?? "Static object snapshot unavailable.");
            }

            if (response.StaticObjects == null)
            {
                throw new InvalidOperationException(
                    "OpenBVE returned an empty static object snapshot.");
            }

            if (response.StaticObjects.Status != "ok")
            {
                throw new InvalidOperationException(
                    "Static object snapshot status: " +
                    (response.StaticObjects.Status ?? "unknown"));
            }
            StaticObjectSnapshot snapshot = response.StaticObjects;

            Console.WriteLine(
                "[MATERIAL DEBUG] Mesh definitions: " +
                (snapshot.MeshDefinitions == null
                    ? "NULL"
                    : snapshot.MeshDefinitions.Count.ToString()));

            if (snapshot.MeshDefinitions != null)
            {
                for (int i = 0;
                     i < Math.Min(5, snapshot.MeshDefinitions.Count);
                     i++)
                {
                    StaticMeshDefinition mesh = snapshot.MeshDefinitions[i];

                    Console.WriteLine(
                        "[MATERIAL DEBUG] Mesh " + mesh.MeshId +
                        " | Materials: " +
                        (mesh.Materials == null
                            ? "NULL"
                            : mesh.Materials.Count.ToString()));

                    if (mesh.Materials == null)
                        continue;

                    for (int j = 0;
                         j < Math.Min(5, mesh.Materials.Count);
                         j++)
                    {
                        StaticMeshMaterial material = mesh.Materials[j];

                        Console.WriteLine(
                            "[MATERIAL DEBUG] Mesh " + mesh.MeshId +
                            " Material " + j +
                            " | HasDay: " + material.HasDaytimeTexture +
                            " | Day: " + (material.DaytimeTextureId ?? "NULL") +
                            " | HasNight: " + material.HasNighttimeTexture +
                            " | Night: " + (material.NighttimeTextureId ?? "NULL") +
                            " | HasLightMap: " + material.HasLightMapTexture +
                            " | LightMap: " + (material.LightMapTextureId ?? "NULL"));
                    }
                }
            }

            return snapshot;
            return response.StaticObjects;
        }

        public StaticObjectSnapshot GetTrainObjectSnapshot()
        {
            IpcResponse response = SendRequest(new IpcRequest
            {
                Type = "getTrainObjectSnapshot"
            });

            if (response.Status != "ok")
            {
                throw new InvalidOperationException(
                    response.Message ?? "Train object snapshot unavailable.");
            }

            if (response.TrainObjects == null)
            {
                throw new InvalidOperationException(
                    "OpenBVE returned an empty train object snapshot.");
            }

            if (response.TrainObjects.Status != "ok")
            {
                throw new InvalidOperationException(
                    "Train object snapshot status: " +
                    (response.TrainObjects.Status ?? "unknown"));
            }

            return response.TrainObjects;
        }


        public TextureData GetTexture(
    string textureId,
    bool includePixels = false)
        {
            if (string.IsNullOrWhiteSpace(textureId))
            {
                throw new ArgumentException(
                    "Texture ID cannot be empty.",
                    nameof(textureId));
            }

            IpcResponse response = SendRequest(new IpcRequest
            {
                Type = "getTexture",
                TextureId = textureId,
                IncludePixels = includePixels
            });

            if (response.Status != "ok")
            {
                throw new InvalidOperationException(
                    response.Message ?? "Texture unavailable.");
            }

            return new TextureData
            {
                TextureId = response.TextureId,
                Width = response.Width,
                Height = response.Height,
                PixelFormat = response.PixelFormat,
                Pixels = response.Pixels,
                TexturePath = response.TexturePath,
                CurrentFrame = response.CurrentFrame,
                TotalFrames = response.TotalFrames,
                FrameInterval = response.FrameInterval
            };
        }
        public IpcResponse SendControl(
            string command,
            bool pressed)
        {
            if (string.IsNullOrWhiteSpace(command))
            {
                throw new ArgumentException(
                    "Command cannot be empty.", nameof(command));
            }

            return SendRequest(new IpcRequest
            {
                Type = "control",
                Command = command,
                Pressed = pressed
            });
        }

        private IpcResponse SendRequest(IpcRequest request)
        {
            lock (syncLock)
            {
                if (!IsConnected)
                {
                    throw new InvalidOperationException(
                        "Not connected to OpenBVE.");
                }

                string json = Serialize(request);

                Console.WriteLine(
                    "[IPC DEBUG] Sending request: " + json);

                writer.WriteLine(json);

                Console.WriteLine(
                    "[IPC DEBUG] Request sent. Waiting for OpenBVE response...");

                string responseJson = reader.ReadLine();
                Console.WriteLine(
    "[IPC DEBUG] Response length: " +
    (responseJson == null ? -1 : responseJson.Length));
                Console.WriteLine(
                    "[IPC DEBUG] ReadLine returned: " +
                    (responseJson == null ? "NULL" : "RESPONSE RECEIVED"));
                Console.WriteLine(
    "[IPC DEBUG] Response preview: " +
    responseJson.Substring(
        0, Math.Min(1000, responseJson.Length)));

                Console.WriteLine(
                    "[IPC DEBUG] About to deserialize response.");

                IpcResponse testResponse = Deserialize<IpcResponse>(responseJson);

                Console.WriteLine("[IPC DEBUG] Deserialization completed.");
                Console.WriteLine("[IPC DEBUG] Type: " + testResponse.Type);
                Console.WriteLine("[IPC DEBUG] Status: " + testResponse.Status);
                Console.WriteLine(
                    "[IPC DEBUG] StaticObjects: " +
                    (testResponse.StaticObjects == null ? "NULL" : "NOT NULL"));
                if (responseJson == null)
                {
                    DisconnectInternal();

                    throw new IOException(
                        "OpenBVE disconnected unexpectedly.");
                }

                // Print the complete raw JSON received from OpenBVE.
                Console.WriteLine("[IPC RAW RESPONSE]");
                Console.WriteLine(responseJson);

                try
                {
                    IpcResponse response =
                        Deserialize<IpcResponse>(responseJson);

                    Console.WriteLine("[IPC DEBUG] Static lightingAmount: " +
    (response.StaticObjects == null
        ? "N/A"
        : response.StaticObjects.LightingAmount.ToString("F3")));

                    Console.WriteLine("[IPC DEBUG] Train lightingAmount: " +
                        (response.TrainObjects == null
                            ? "N/A"
                            : response.TrainObjects.LightingAmount.ToString("F3")));
                    Console.WriteLine(
                        "[IPC DEBUG] Deserialization successful.");

                    Console.WriteLine(
                        "[IPC DEBUG] Type: " + response.Type);

                    Console.WriteLine(
                        "[IPC DEBUG] Status: " + response.Status);

                    Console.WriteLine(
                        "[IPC DEBUG] StaticObjects: " +
                        (response.StaticObjects == null
                            ? "NULL"
                            : "NOT NULL"));

                    return response;
                }
                catch (Exception ex)
                {
                    Console.WriteLine(
                        "[IPC DEBUG] Deserialization failed: " + ex);

                    throw;
                }
            }
        }

        private static string Serialize<T>(T value)
        {
            DataContractJsonSerializer serializer =
                new DataContractJsonSerializer(typeof(T));

            using (MemoryStream stream = new MemoryStream())
            {
                serializer.WriteObject(stream, value);

                return Encoding.UTF8.GetString(
                    stream.ToArray());
            }
        }

        private static T Deserialize<T>(string json)
        {
            DataContractJsonSerializer serializer =
                new DataContractJsonSerializer(typeof(T));

            using (MemoryStream stream = new MemoryStream(
                Encoding.UTF8.GetBytes(json)))
            {
                return (T)serializer.ReadObject(stream);
            }
        }

        private void DisconnectInternal()
        {
            if (reader != null)
            {
                reader.Dispose();
                reader = null;
            }

            if (writer != null)
            {
                writer.Dispose();
                writer = null;
            }

            if (pipe != null)
            {
                pipe.Dispose();
                pipe = null;
            }
        }

        public void Disconnect()
        {
            lock (syncLock)
            {
                DisconnectInternal();
            }
        }

        public void Dispose()
        {
            Disconnect();
        }
    }
}
