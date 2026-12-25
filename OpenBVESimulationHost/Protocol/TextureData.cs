using System.Runtime.Serialization;

namespace OpenBVESimulationHost.Protocol
{
    [DataContract]
    public sealed class TextureData
    {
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
    }
}