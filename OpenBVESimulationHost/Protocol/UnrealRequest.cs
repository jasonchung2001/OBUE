
using System.Runtime.Serialization;

namespace OpenBVESimulationHost.Protocol
{
    [DataContract]
    public sealed class UnrealRequest
    {
        [DataMember(Name = "type")]
        public string Type { get; set; }

        [DataMember(Name = "powerNotch")]
        public int PowerNotch { get; set; }

        [DataMember(Name = "brakeNotch")]
        public int BrakeNotch { get; set; }

        [DataMember(Name = "reverser")]
        public int Reverser { get; set; }

        [DataMember(Name = "textureId")]
        public string TextureId { get; set; }

        [DataMember(Name = "includePixels")]
        public bool IncludePixels { get; set; }
    }
}
