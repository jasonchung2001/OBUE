
using System;
using OpenBVESimulationHost.Protocol;
using OpenBVEMigration.Communication;
using System.Collections.Generic;

namespace OpenBVESimulationHost.Simulation
{
    public sealed class OpenBveSimulationAdapter :
        ISimulationAdapter, IDisposable
    {
        private readonly object sync = new object();
        private readonly ExternalIpcClient client;

        public CameraState Camera { get; private set; }

        private long sequence;
        private long sessionGeneration;
        private bool disposed;

        public long SessionGeneration
        {
            get { return sessionGeneration; }
        }

        public OpenBveSimulationAdapter()
        {
            client = new ExternalIpcClient();
        }

        private void EnsureConnected()
        {
            Console.WriteLine(
                "[CONNECTION DEBUG] IsConnected before check: " +
                client.IsConnected);

            if (!client.IsConnected)
            {
                Console.WriteLine(
                    "[CONNECTION DEBUG] Attempting connection...");

                client.Connect(5000);
                sessionGeneration++;

                Console.WriteLine(
                    "[CONNECTION DEBUG] Connect() returned. IsConnected: " +
                    client.IsConnected);
            }

            Console.WriteLine("[CONNECTION DEBUG] EnsureConnected completed.");
        }

        public void Apply(SimulationCommand command)
        {
            if (command == null)
                return;

            if (command.Type != "SetHandles")
                return;

            lock (sync)
            {
                EnsureConnected();

                IpcResponse state = client.GetTrainState();

                int targetPower = Clamp(
                    command.PowerNotch, 0, state.PowerMaximum);

                int targetBrake = Clamp(
                    command.BrakeNotch, 0, state.BrakeMaximum);

                int targetReverser = Clamp(
                    command.Reverser, -1, 1);

                ChangeNotch(
                    "PowerIncrease",
                    "PowerDecrease",
                    state.PowerNotch,
                    targetPower);

                ChangeNotch(
                    "BrakeIncrease",
                    "BrakeDecrease",
                    state.BrakeNotch,
                    targetBrake);

                ChangeNotch(
                    "ReverserForward",
                    "ReverserBackward",
                    state.ReverserPosition,
                    targetReverser);
            }
        }


        public StaticObjectSnapshot ReadStaticObjectSnapshot()
        {
            Console.WriteLine("[SNAPSHOT DEBUG] ReadStaticObjectSnapshot called.");

            lock (sync)
            {
                EnsureConnected();

                Console.WriteLine("[SNAPSHOT DEBUG] Connected to OpenBVE.");

                StaticObjectSnapshot snapshot =
                    client.GetStaticObjectSnapshot();

                Console.WriteLine(
                    "[SNAPSHOT DEBUG] Snapshot received. " +
                    "Status: " +
                    (snapshot == null ? "NULL" : snapshot.Status));

                return snapshot;
            }
        }
        public StaticObjectSnapshot ReadTrainObjectSnapshot()
        {
            Console.WriteLine("[TRAIN SNAPSHOT DEBUG] Method called.");

            lock (sync)
            {
                Console.WriteLine("[TRAIN SNAPSHOT DEBUG] Acquired sync lock.");

                EnsureConnected();

                Console.WriteLine("[TRAIN SNAPSHOT DEBUG] Connected to OpenBVE.");

                StaticObjectSnapshot snapshot =
                    client.GetTrainObjectSnapshot();

                Console.WriteLine(
                    "[TRAIN SNAPSHOT DEBUG] Snapshot received. " +
                    "Status: " +
                    (snapshot == null ? "NULL" : snapshot.Status));

                return snapshot;
            }
        }

        public TextureData ReadTexture(
    string textureId,
    bool includePixels = false)
        {
            lock (sync)
            {
                EnsureConnected();
                return client.GetTexture(textureId, includePixels);
            }
        }

        public SimulationState ReadState(long nextSequence)
        {

            lock (sync)
            {
                EnsureConnected();

                IpcResponse response = client.GetTrainState();
                Console.WriteLine(
    "[CAMERA DEBUG] " +
    (response.Camera == null
        ? "Camera data is NULL"
        : "Position=(" +
          response.Camera.X + ", " +
          response.Camera.Y + ", " +
          response.Camera.Z + ")"));
                Camera = response.Camera == null ? null : new CameraState
                {
                    X = response.Camera.X,
                    Y = response.Camera.Y,
                    Z = response.Camera.Z,

                    DirectionX = response.Camera.DirectionX,
                    DirectionY = response.Camera.DirectionY,
                    DirectionZ = response.Camera.DirectionZ,

                    UpX = response.Camera.UpX,
                    UpY = response.Camera.UpY,
                    UpZ = response.Camera.UpZ,

                    SideX = response.Camera.SideX,
                    SideY = response.Camera.SideY,
                    SideZ = response.Camera.SideZ,

                    VerticalViewingAngle = response.Camera.VerticalViewingAngle,
                    HorizontalViewingAngle = response.Camera.HorizontalViewingAngle,
                    IsInterior = response.Camera.IsInterior,
                };
                sequence = nextSequence;

                // Convert the incoming IPC car data.
                var carStates = new List<CarWorldState>();

                if (response.Cars != null)
                {
                    foreach (var car in response.Cars)
                    {
                        carStates.Add(new CarWorldState
                        {
                            Index = car.Index,
                            TrackPosition = car.TrackPosition,

                            WorldX = car.WorldX,
                            WorldY = car.WorldY,
                            WorldZ = car.WorldZ,

                            DirectionX = car.DirectionX,
                            DirectionY = car.DirectionY,
                            DirectionZ = car.DirectionZ,

                            UpX = car.UpX,
                            UpY = car.UpY,
                            UpZ = car.UpZ,

                            SideX = car.SideX,
                            SideY = car.SideY,
                            SideZ = car.SideZ,

                            Length = car.Length,
                            Width = car.Width,
                            Height = car.Height,
                        });
                    }
                }

                return new SimulationState
                {
                    Camera = Camera,
                    Sequence = sequence,
                    SimulationLoaded = true,

                    SpeedMetersPerSecond = response.Speed,
                    TrackPositionMeters = response.TrackPositionMeters,

                    PowerNotch = response.PowerNotch,
                    BrakeNotch = response.BrakeNotch,
                    Reverser = response.ReverserPosition,

                    Status = "Connected to OpenBVE.",
                    TrackIndex = response.TrackIndex,

                    WorldX = response.WorldX,
                    WorldY = response.WorldY,
                    WorldZ = response.WorldZ,

                    DirectionX = response.DirectionX,
                    DirectionY = response.DirectionY,
                    DirectionZ = response.DirectionZ,

                    UpX = response.UpX,
                    UpY = response.UpY,
                    UpZ = response.UpZ,

                    Cars = carStates,
                };
            }
        }


        private void ChangeNotch(
            string increaseCommand,
            string decreaseCommand,
            int current,
            int target)
        {
            while (current < target)
            {
                SendPulse(increaseCommand);
                current++;
            }

            while (current > target)
            {
                SendPulse(decreaseCommand);
                current--;
            }
        }


        private void SendPulse(string command)
        {
            IpcResponse press = client.SendControl(command, true);

            Console.WriteLine(
                "Command press: " + command +
                " | Status: " + press.Status +
                " | Message: " + press.Message);

            if (press.Status != "queued")
            {
                throw new InvalidOperationException(
                    "OpenBVE rejected command press: " + command +
                    " | Status: " + press.Status +
                    " | Message: " + press.Message);
            }

            IpcResponse release = client.SendControl(command, false);

            Console.WriteLine(
                "Command release: " + command +
                " | Status: " + release.Status +
                " | Message: " + release.Message);

            if (release.Status != "queued")
            {
                throw new InvalidOperationException(
                    "OpenBVE rejected command release: " + command +
                    " | Status: " + release.Status +
                    " | Message: " + release.Message);
            }
        }


        private static int Clamp(int value, int minimum, int maximum)
        {
            return Math.Max(minimum, Math.Min(maximum, value));
        }

        public void Dispose()
        {
            lock (sync)
            {
                if (disposed)
                    return;

                client.Dispose();
                disposed = true;
            }
        }
    }
}
