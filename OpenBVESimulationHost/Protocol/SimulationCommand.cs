using System.Runtime.Serialization;

namespace OpenBVESimulationHost.Protocol
{
    [DataContract]
    public sealed class SimulationCommand
    {
        [DataMember(Order = 1)] public string Type { get; set; }
        [DataMember(Order = 2)] public int PowerNotch { get; set; }
        [DataMember(Order = 3)] public int BrakeNotch { get; set; }
        [DataMember(Order = 4)] public int Reverser { get; set; }

        public static SimulationCommand SetHandles(int power, int brake, int reverser)
        {
            return new SimulationCommand { Type = "SetHandles", PowerNotch = power, BrakeNotch = brake, Reverser = reverser };
        }
    }
}
