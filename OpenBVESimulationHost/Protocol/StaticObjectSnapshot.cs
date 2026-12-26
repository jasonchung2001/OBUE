using System.Collections.Generic;
using System.Runtime.Serialization;

namespace OpenBVESimulationHost.Protocol
{
    [DataContract]
    public sealed class StaticObjectSnapshot
    {
        [DataMember(Name = "type")] public string Type { get; set; }
        [DataMember(Name = "status")] public string Status { get; set; }
        [DataMember(Name = "meshDefinitions")] public List<StaticMeshDefinition> MeshDefinitions { get; set; }
        [DataMember(Name = "instances")] public List<StaticObjectInstance> Instances { get; set; }
        [DataMember(Name = "lightingAmount")]
        public float LightingAmount { get; set; }
    }

    [DataContract]
    public sealed class StaticMeshDefinition
    {
        [DataMember(Name = "meshId")] public int MeshId { get; set; }
        // Each vertex is [x, y, z, u, v].
        [DataMember(Name = "vertices")] public List<double[]> Vertices { get; set; }
        [DataMember(Name = "faces")] public List<StaticMeshFace> Faces { get; set; }
        [DataMember(Name = "materials")] public List<StaticMeshMaterial> Materials { get; set; }
    }

    [DataContract]
    public sealed class StaticMeshFace
    {
        [DataMember(Name = "materialIndex")] public int MaterialIndex { get; set; }
        [DataMember(Name = "flags")] public int Flags { get; set; }
        [DataMember(Name = "vertices")] public List<StaticMeshFaceVertex> Vertices { get; set; }
    }

    [DataContract]
    public sealed class StaticMeshFaceVertex
    {
        [DataMember(Name = "index")] public int Index { get; set; }
        [DataMember(Name = "normal")] public double[] Normal { get; set; }
    }

    [DataContract]
    public sealed class StaticMeshMaterial
    {
        [DataMember(Name = "color")]
        public int[] Color { get; set; }

        [DataMember(Name = "emissiveColor")]
        public int[] EmissiveColor { get; set; }
        [DataMember(Name = "transparentColor")]
        public int[] TransparentColor { get; set; }

        [DataMember(Name = "flags")]
        public int Flags { get; set; }

        [DataMember(Name = "blendMode")]
        public int BlendMode { get; set; }

        [DataMember(Name = "hasDaytimeTexture")]
        public bool HasDaytimeTexture { get; set; }

        [DataMember(Name = "hasNighttimeTexture")]
        public bool HasNighttimeTexture { get; set; }

        [DataMember(Name = "hasLightMapTexture")]
        public bool HasLightMapTexture { get; set; }

        [DataMember(Name = "daytimeTextureId")]
        public string DaytimeTextureId { get; set; }

        [DataMember(Name = "nighttimeTextureId")]
        public string NighttimeTextureId { get; set; }

        [DataMember(Name = "lightMapTextureId")]
        public string LightMapTextureId { get; set; }
    }


    [DataContract]
    public sealed class StaticObjectInstance
    {
        [DataMember(Name = "instanceId")] public int InstanceId { get; set; }
        [DataMember(Name = "meshId")] public int MeshId { get; set; }
        [DataMember(Name = "worldPosition")] public double[] WorldPosition { get; set; }
        // 16 row-major values, passed through unchanged from OpenBVE.
        [DataMember(Name = "modelMatrix")] public double[] ModelMatrix { get; set; }
        [DataMember(Name = "startingDistance")] public double StartingDistance { get; set; }
        [DataMember(Name = "endingDistance")] public double EndingDistance { get; set; }
        [DataMember(Name = "daytimeNighttimeBlend")] public int DaytimeNighttimeBlend { get; set; }
        [DataMember(Name = "disableShadowCasting")]
        public bool DisableShadowCasting { get; set; }

        [DataMember(Name = "isInterior")]
        public bool IsInterior { get; set; }
    }
}
