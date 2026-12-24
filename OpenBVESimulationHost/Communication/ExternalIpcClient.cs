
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

            return response.StaticObjects;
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

                writer.WriteLine(json);

                string responseJson = reader.ReadLine();

                if (responseJson == null)
                {
                    DisconnectInternal();

                    throw new IOException(
                        "OpenBVE disconnected unexpectedly.");
                }

                // Print the complete raw JSON received from OpenBVE.
                Console.WriteLine("[IPC RAW RESPONSE]");
                Console.WriteLine(responseJson);

                return Deserialize<IpcResponse>(responseJson);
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
