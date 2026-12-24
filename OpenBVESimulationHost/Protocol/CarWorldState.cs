using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Threading.Tasks;

namespace OpenBVESimulationHost.Protocol
{
    public sealed class CarWorldState
    {
        public double Length { get; set; }
        public double Height { get; set; }
        public double Width { get; set; }
        public int Index { get; set; }
        public double TrackPosition { get; set; }

        public double WorldX { get; set; }
        public double WorldY { get; set; }
        public double WorldZ { get; set; }

        public double DirectionX { get; set; }
        public double DirectionY { get; set; }
        public double DirectionZ { get; set; }

        public double UpX { get; set; }
        public double UpY { get; set; }
        public double UpZ { get; set; }

        public double SideX { get; set; }
        public double SideY { get; set; }
        public double SideZ { get; set; }
    }
}