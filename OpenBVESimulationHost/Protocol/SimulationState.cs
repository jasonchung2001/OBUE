using System.Collections.Generic;
using System.Runtime.Serialization;

namespace OpenBVESimulationHost.Protocol
{
    [DataContract]
    public sealed class CameraState
    {
        [DataMember(Order = 1)]
        public double X { get; set; }

        [DataMember(Order = 2)]
        public double Y { get; set; }

        [DataMember(Order = 3)]
        public double Z { get; set; }

        [DataMember(Order = 4)]
        public double DirectionX { get; set; }

        [DataMember(Order = 5)]
        public double DirectionY { get; set; }

        [DataMember(Order = 6)]
        public double DirectionZ { get; set; }

        [DataMember(Order = 7)]
        public double UpX { get; set; }

        [DataMember(Order = 8)]
        public double UpY { get; set; }

        [DataMember(Order = 9)]
        public double UpZ { get; set; }

        [DataMember(Order = 10)]
        public double SideX { get; set; }

        [DataMember(Order = 11)]
        public double SideY { get; set; }

        [DataMember(Order = 12)]
        public double SideZ { get; set; }

        [DataMember(Order = 13)]
        public double VerticalViewingAngle { get; set; }

        [DataMember(Order = 14)]
        public double HorizontalViewingAngle { get; set; }

        [DataMember(Order = 15)]
        public bool IsInterior { get; set; }
    }
    [DataContract]
    public sealed class SimulationState
    {
        [DataMember(Order = 1)] public long Sequence { get; set; }
        [DataMember(Order = 2)] public bool SimulationLoaded { get; set; }
        [DataMember(Order = 3)] public double SpeedMetersPerSecond { get; set; }
        [DataMember(Order = 4)] public double TrackPositionMeters { get; set; }
        [DataMember(Order = 5)] public int PowerNotch { get; set; }
        [DataMember(Order = 6)] public int BrakeNotch { get; set; }
        [DataMember(Order = 7)] public int Reverser { get; set; }
        [DataMember(Order = 8)] public string Status { get; set; }
        [DataMember(Order = 9)]
        public int TrackIndex { get; set; }

        [DataMember(Order = 10)]
        public double WorldX { get; set; }

        [DataMember(Order = 11)]
        public double WorldY { get; set; }

        [DataMember(Order = 12)]
        public double WorldZ { get; set; }

        [DataMember(Order = 13)]
        public double DirectionX { get; set; }

        [DataMember(Order = 14)]
        public double DirectionY { get; set; }

        [DataMember(Order = 15)]
        public double DirectionZ { get; set; }

        [DataMember(Order = 16)]
        public double UpX { get; set; }

        [DataMember(Order = 17)]
        public double UpY { get; set; }

        [DataMember(Order = 18)]
        public double UpZ { get; set; }

        [DataMember(Order = 19)]
        public List<CarWorldState> Cars { get; set; }

        [DataMember(Order = 20)]
        public double Length { get; set; }

        [DataMember(Order = 21)]
        public double Width { get; set; }

        [DataMember(Order = 22)]
        public double Height { get; set; }
        [DataMember(Order = 23)]
        public CameraState Camera { get; set; }
    }
}
