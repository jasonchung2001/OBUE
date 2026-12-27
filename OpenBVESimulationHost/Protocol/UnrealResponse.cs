
using System.Runtime.Serialization;

namespace OpenBVESimulationHost.Protocol
{
    [DataContract]
    public sealed class UnrealResponse
    {
        [DataMember(Name = "type")]
        public string Type { get; set; }

        [DataMember(Name = "status")]
        public string Status { get; set; }

        [DataMember(Name = "message")]
        public string Message { get; set; }

        [DataMember(Name = "sessionGeneration")]
        public long SessionGeneration { get; set; }

        [DataMember(Name = "state")]
        public SimulationState State { get; set; }

        [DataMember(Name = "staticObjects")]
        public StaticObjectSnapshot StaticObjects { get; set; }

        [DataMember(Name = "trainObjects")]
        public StaticObjectSnapshot TrainObjects { get; set; }

        [DataMember(Name = "texture")]
        public TextureData Texture { get; set; }
    }
}
