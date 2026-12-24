using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Drawing;
using System.Drawing.Imaging;

namespace OpenBVEModelConverter
{
    internal class Vertex
    {
        public double X, Y, Z;
        public double U, V;
        public bool HasUV;
    }
    internal class MeshMaterial
    {
        public string Texture;

        // Material colour. Default is white.
        public int ColorR = 255;
        public int ColorG = 255;
        public int ColorB = 255;

        // Transparent key colour.
        public bool HasTransparentColor;
        public int TransparentR;
        public int TransparentG;
        public int TransparentB;
    }

    internal class Face
    {
        public List<int> Indices = new List<int>();
        public bool DoubleSided;
        public int MaterialIndex;
    }

    internal class MeshSection
    {
        public List<Vertex> Vertices = new List<Vertex>();
        public List<Face> Faces = new List<Face>();

        // OpenBVE starts each mesh builder with one default material.
        public List<MeshMaterial> Materials =
            new List<MeshMaterial>
            {
            new MeshMaterial()
            };

        public int CurrentMaterialIndex
        {
            get { return Materials.Count - 1; }
        }

        // Temporary compatibility with the existing exporter.
        public string Texture;
    }

    internal class Program
    {


        private static void ExportObj(
            List<MeshSection> meshes,
            string sourcePath,
            string outputDirectory)
        {
            Directory.CreateDirectory(outputDirectory);

            string textureDirectory =
                Path.Combine(outputDirectory, "Textures");

            Directory.CreateDirectory(textureDirectory);

            string modelName = Path.GetFileNameWithoutExtension(sourcePath);

            string objPath = Path.Combine(outputDirectory, modelName + ".obj");
            string mtlPath = Path.Combine(outputDirectory, modelName + ".mtl");

            string sourceDirectory =
                Path.GetDirectoryName(sourcePath);

            // Each MeshMaterial gets its own OBJ material.
            var materialNames = new Dictionary<MeshMaterial, string>();

            // Maps each material to its exported texture filename.
            var materialTextureNames =
                new Dictionary<MeshMaterial, string>();

            // Tracks copied textures and generated transparent variants.
            var textureFiles = new Dictionary<string, string>(
                StringComparer.OrdinalIgnoreCase);

            int materialCounter = 0;

            foreach (MeshSection mesh in meshes)
            {
                foreach (MeshMaterial material in mesh.Materials)
                {
                    if (materialNames.ContainsKey(material))
                        continue;

                    string materialName =
                        "Material_" + materialCounter++;

                    materialNames.Add(material, materialName);

                    if (string.IsNullOrWhiteSpace(material.Texture))
                        continue;

                    string texturePath = Path.GetFullPath(
                        Path.Combine(sourceDirectory, material.Texture));

                    if (!File.Exists(texturePath))
                    {
                        throw new FileNotFoundException(
                            "Texture not found: " + texturePath);
                    }

                    string textureKey = texturePath;

                    if (material.HasTransparentColor)
                    {
                        textureKey += string.Format(
                            "_key_{0:X2}{1:X2}{2:X2}",
                            material.TransparentR,
                            material.TransparentG,
                            material.TransparentB);
                    }

                    if (!textureFiles.TryGetValue(
                        textureKey, out string textureName))
                    {
                        if (material.HasTransparentColor)
                        {
                            textureName = Path.GetFileNameWithoutExtension(
                                texturePath)
                                + string.Format(
                                    "_key_{0:X2}{1:X2}{2:X2}.png",
                                    material.TransparentR,
                                    material.TransparentG,
                                    material.TransparentB);
                        }
                        else
                        {
                            textureName = Path.GetFileName(texturePath);
                        }

                        string destination = Path.Combine(
                            textureDirectory,
                            textureName);

                        if (material.HasTransparentColor)
                        {
                            CreateTransparentTexture(
                                texturePath,
                                destination,
                                material.TransparentR,
                                material.TransparentG,
                                material.TransparentB);
                        }
                        else if (!File.Exists(destination))
                        {
                            File.Copy(texturePath, destination);
                        }

                        textureFiles.Add(textureKey, textureName);
                    }

                    materialTextureNames.Add(material, textureName);
                }
            }

            using (var writer = new StreamWriter(
                objPath, false, new UTF8Encoding(false)))
            {
                writer.WriteLine("# OpenBVE Body.csv OBJ export");
                writer.WriteLine("mtllib Body.mtl");
                writer.WriteLine();

                // Write geometry vertices.
                foreach (MeshSection mesh in meshes)
                {
                    foreach (Vertex vertex in mesh.Vertices)
                    {
                        writer.WriteLine(string.Format(
                            CultureInfo.InvariantCulture,
                            "v {0} {1} {2}",
                            vertex.Z,
                            vertex.X,
                            vertex.Y));
                    }
                }

                writer.WriteLine();

                // Write UV coordinates.
                foreach (MeshSection mesh in meshes)
                {
                    foreach (Vertex vertex in mesh.Vertices)
                    {
                        if (vertex.HasUV)
                        {
                            writer.WriteLine(string.Format(
                                CultureInfo.InvariantCulture,
                                "vt {0} {1}",
                                vertex.U,
                                1.0 - vertex.V));
                        }
                        else
                        {
                            writer.WriteLine("vt 0 0");
                        }
                    }
                }

                writer.WriteLine();

                int offset = 0;

                for (int sectionIndex = 0;
                     sectionIndex < meshes.Count;
                     sectionIndex++)
                {
                    MeshSection mesh = meshes[sectionIndex];

                    writer.WriteLine(
                        "o MeshSection_" + sectionIndex);

                    int previousMaterialIndex = -1;

                    foreach (Face face in mesh.Faces)
                    {
                        if (face.Indices.Count < 3)
                            continue;

                        if (face.MaterialIndex < 0 ||
                            face.MaterialIndex >= mesh.Materials.Count)
                        {
                            throw new InvalidDataException(
                                "Invalid material index in mesh section " +
                                sectionIndex);
                        }

                        if (face.MaterialIndex != previousMaterialIndex)
                        {
                            MeshMaterial material =
                                mesh.Materials[face.MaterialIndex];

                            writer.WriteLine(
                                "usemtl " + materialNames[material]);

                            previousMaterialIndex = face.MaterialIndex;
                        }

                        // Triangulate polygons using a triangle fan.
                        for (int i = 1;
                             i < face.Indices.Count - 1;
                             i++)
                        {
                            int a = face.Indices[0] + offset + 1;
                            int b = face.Indices[i] + offset + 1;
                            int c = face.Indices[i + 1] + offset + 1;

                            writer.WriteLine(string.Format(
                                "f {0}/{0} {1}/{1} {2}/{2}",
                                a, b, c));

                            if (face.DoubleSided)
                            {
                                writer.WriteLine(string.Format(
                                    "f {0}/{0} {1}/{1} {2}/{2}",
                                    c, b, a));
                            }
                        }
                    }

                    offset += mesh.Vertices.Count;

                    writer.WriteLine();
                }
            }



            // Write material library.
            using (var writer = new StreamWriter(
                mtlPath, false, new UTF8Encoding(false)))
            {
                foreach (MeshSection mesh in meshes)
                {
                    foreach (MeshMaterial material in mesh.Materials)
                    {
                        string materialName =
                            materialNames[material];

                        writer.WriteLine("newmtl " + materialName);
                        writer.WriteLine("Ka 1.0 1.0 1.0");

                        writer.WriteLine(string.Format(
                            CultureInfo.InvariantCulture,
                            "Kd {0} {1} {2}",
                            material.ColorR / 255.0,
                            material.ColorG / 255.0,
                            material.ColorB / 255.0));

                        writer.WriteLine("Ks 0.0 0.0 0.0");
                        writer.WriteLine("d 1.0");

                        if (materialTextureNames.TryGetValue(
    material, out string textureName))
                        {
                            writer.WriteLine(
                                "map_Kd Textures/" + textureName);
                        }
                        writer.WriteLine();
                    }
                }
            }
            ExportMaterialManifest(
    meshes,
    outputDirectory,
    materialNames,
    materialTextureNames);

            Console.WriteLine("OBJ: " + objPath);
            Console.WriteLine("MTL: " + mtlPath);
            Console.WriteLine("Textures copied: " + textureFiles.Count);
            Console.WriteLine("Materials exported: " + materialNames.Count);
        }

        private static void ExportMaterialManifest(
    List<MeshSection> meshes,
    string outputDirectory,
    Dictionary<MeshMaterial, string> materialNames,
    Dictionary<MeshMaterial, string> materialTextureNames)
        {
            string manifestPath = Path.Combine(
                outputDirectory,
                "MaterialManifest.csv");

            using (var writer = new StreamWriter(
                manifestPath, false, new UTF8Encoding(false)))
            {
                writer.WriteLine(
                    "MaterialName,Texture,BlendMode,TransparentR,TransparentG,TransparentB,ColorR,ColorG,ColorB");

                foreach (MeshSection mesh in meshes)
                {
                    foreach (MeshMaterial material in mesh.Materials)
                    {
                        string textureName = "";

                        materialTextureNames.TryGetValue(
                            material, out textureName);

                        string blendMode =
                            material.HasTransparentColor
                                ? "Masked"
                                : "Opaque";

                        string transparentR =
                            material.HasTransparentColor
                                ? material.TransparentR.ToString()
                                : "";

                        string transparentG =
                            material.HasTransparentColor
                                ? material.TransparentG.ToString()
                                : "";

                        string transparentB =
                            material.HasTransparentColor
                                ? material.TransparentB.ToString()
                                : "";

                        writer.WriteLine(string.Join(",",
                            materialNames[material],
                            textureName ?? "",
                            blendMode,
                            transparentR,
                            transparentG,
                            transparentB,
                            material.ColorR,
                            material.ColorG,
                            material.ColorB));
                    }
                }
            }

            Console.WriteLine(
                "Material manifest: " + manifestPath);
        }

        private static void CreateTransparentTexture(
    string sourcePath,
    string destinationPath,
    int transparentR,
    int transparentG,
    int transparentB)
        {
            using (var source = new Bitmap(sourcePath))
            using (var output = new Bitmap(
                source.Width,
                source.Height,
                PixelFormat.Format32bppArgb))
            {
                for (int y = 0; y < source.Height; y++)
                {
                    for (int x = 0; x < source.Width; x++)
                    {
                        Color pixel = source.GetPixel(x, y);

                        if (pixel.R == transparentR &&
                            pixel.G == transparentG &&
                            pixel.B == transparentB)
                        {
                            output.SetPixel(
                                x, y,
                                Color.FromArgb(
                                    0,
                                    pixel.R,
                                    pixel.G,
                                    pixel.B));
                        }
                        else
                        {
                            output.SetPixel(x, y, pixel);
                        }
                    }
                }

                output.Save(
                    destinationPath,
                    ImageFormat.Png);
            }
        }

        private static void CreateCylinder(
            MeshSection mesh,
            int numFaces,
            double upperRadius,
            double lowerRadius,
            double height)
        {
            if (numFaces < 2)
                throw new ArgumentOutOfRangeException(nameof(numFaces));

            int start = mesh.Vertices.Count;

            upperRadius = Math.Abs(upperRadius);
            lowerRadius = Math.Abs(lowerRadius);

            double halfHeight = height * 0.5;

            // Generate upper and lower ring vertices.
            for (int i = 0; i < numFaces; i++)
            {
                double angle = 2.0 * Math.PI * i / numFaces;
                double dx = Math.Cos(angle);
                double dz = Math.Sin(angle);

                mesh.Vertices.Add(new Vertex
                {
                    X = dx * upperRadius,
                    Y = halfHeight,
                    Z = dz * upperRadius
                });

                mesh.Vertices.Add(new Vertex
                {
                    X = dx * lowerRadius,
                    Y = -halfHeight,
                    Z = dz * lowerRadius
                });
            }

            // Curved surface: two triangles per segment.
            for (int i = 0; i < numFaces; i++)
            {
                int next = (i + 1) % numFaces;

                int upperCurrent = start + 2 * i;
                int lowerCurrent = upperCurrent + 1;
                int upperNext = start + 2 * next;
                int lowerNext = upperNext + 1;

                mesh.Faces.Add(new Face
                {
                    MaterialIndex = mesh.CurrentMaterialIndex,
                    Indices = new List<int>
            {
                upperNext, lowerNext, lowerCurrent
            }
                });

                mesh.Faces.Add(new Face
                {
                    MaterialIndex = mesh.CurrentMaterialIndex,
                    Indices = new List<int>
            {
                upperNext, lowerCurrent, upperCurrent
            }
                });
            }

            // Lower cap: triangle fan.
            if (lowerRadius > 0.0)
            {
                for (int i = 1; i < numFaces - 1; i++)
                {
                    mesh.Faces.Add(new Face
                    {
                        MaterialIndex = mesh.CurrentMaterialIndex,
                        Indices = new List<int>
                {
                    start + 1,
                    start + 2 * (i + 1) + 1,
                    start + 2 * i + 1
                }
                    });
                }
            }

            // Upper cap: triangle fan.
            if (upperRadius > 0.0)
            {
                for (int i = 1; i < numFaces - 1; i++)
                {
                    mesh.Faces.Add(new Face
                    {
                        MaterialIndex = mesh.CurrentMaterialIndex,
                        Indices = new List<int>
                {
                    start,
                    start + 2 * i,
                    start + 2 * (i + 1)
                }
                    });
                }
            }
        }

        private static void Translate(
            MeshSection mesh,
            double x,
            double y,
            double z)
        {
            foreach (Vertex v in mesh.Vertices)
            {
                v.X += x;
                v.Y += y;
                v.Z += z;
            }
        }

        private static void Rotate(
            MeshSection mesh,
            double axisX,
            double axisY,
            double axisZ,
            double angleDegrees)
        {
            double length = Math.Sqrt(
                axisX * axisX +
                axisY * axisY +
                axisZ * axisZ);

            if (length < 1e-12)
            {
                axisX = 1;
                axisY = 0;
                axisZ = 0;
            }
            else
            {
                axisX /= length;
                axisY /= length;
                axisZ /= length;
            }

            double angle = angleDegrees * Math.PI / 180.0;
            double c = Math.Cos(angle);
            double s = Math.Sin(angle);
            double t = 1.0 - c;

            foreach (Vertex v in mesh.Vertices)
            {
                double x = v.X;
                double y = v.Y;
                double z = v.Z;

                v.X = (t * axisX * axisX + c) * x
                    + (t * axisX * axisY - s * axisZ) * y
                    + (t * axisX * axisZ + s * axisY) * z;

                v.Y = (t * axisX * axisY + s * axisZ) * x
                    + (t * axisY * axisY + c) * y
                    + (t * axisY * axisZ - s * axisX) * z;

                v.Z = (t * axisX * axisZ - s * axisY) * x
                    + (t * axisY * axisZ + s * axisX) * y
                    + (t * axisZ * axisZ + c) * z;
            }
        }

        private static void Main(string[] args)
        {
            string bodyPath =
                @"C:\Users\jason\OneDrive\Desktop\Train\MTR DRL Train\Data\Basic Model\Body.csv";

            if (!File.Exists(bodyPath))
            {
                Console.WriteLine("Body.csv not found:");
                Console.WriteLine(bodyPath);
                return;
            }



            List<MeshSection> meshes = ParseBody(bodyPath);

            int totalVertices = meshes.Sum(m => m.Vertices.Count);
            int totalFaces = meshes.Sum(m => m.Faces.Count);
            int totalUVs = meshes.Sum(
    m => m.Vertices.Count(v => v.HasUV));

            Console.WriteLine("OpenBVE Body.csv parsing results");
            Console.WriteLine("--------------------------------");
            Console.WriteLine("Mesh sections: " + meshes.Count);
            Console.WriteLine("Vertices:      " + totalVertices);
            Console.WriteLine("Faces:         " + totalFaces);
            Console.WriteLine("Vertices with UV: " + totalUVs);

            if (totalVertices > 0)
            {
                double minX = meshes.SelectMany(m => m.Vertices).Min(v => v.X);
                double maxX = meshes.SelectMany(m => m.Vertices).Max(v => v.X);
                double minY = meshes.SelectMany(m => m.Vertices).Min(v => v.Y);
                double maxY = meshes.SelectMany(m => m.Vertices).Max(v => v.Y);
                double minZ = meshes.SelectMany(m => m.Vertices).Min(v => v.Z);
                double maxZ = meshes.SelectMany(m => m.Vertices).Max(v => v.Z);

                Console.WriteLine();
                Console.WriteLine("Geometry bounds (metres)");
                Console.WriteLine("X: " + minX + " to " + maxX);
                Console.WriteLine("Y: " + minY + " to " + maxY);
                Console.WriteLine("Z: " + minZ + " to " + maxZ);
            }
            string outputDirectory =
    @"C:\Users\jason\Downloads\OpenBVEMigration_M1\ExportedTrain";

            ExportObj(meshes, bodyPath, outputDirectory);

            // Export bogie model
            string bogiePath =
                @"C:\Users\jason\OneDrive\Desktop\Train\MTR DRL Train\Data\Bogie\Bogie.csv";

            string bogieOutputDirectory =
                Path.Combine(outputDirectory, "Bogie");

            var bogieMeshes = ParseBody(bogiePath);
            ExportObj(bogieMeshes, bogiePath, bogieOutputDirectory);


            // Export wheel model
            string wheelPath =
                @"C:\Users\jason\OneDrive\Desktop\Train\MTR DRL Train\Data\Bogie\Wheel.csv";

            string wheelOutputDirectory =
                Path.Combine(outputDirectory, "Wheel");

            var wheelMeshes = ParseBody(wheelPath);
            ExportObj(wheelMeshes, wheelPath, wheelOutputDirectory);

            Console.WriteLine();
            Console.WriteLine("OBJ export completed:");
            Console.WriteLine(outputDirectory);
        }


        private static List<MeshSection> ParseBody(string path)
        {
            var meshes = new List<MeshSection>();
            MeshSection current = null;

            int lineNumber = 0;

            foreach (string rawLine in File.ReadLines(path))
            {
                lineNumber++;

                string line = rawLine;

                int commentIndex = line.IndexOf(';');

                if (commentIndex >= 0)
                {
                    line = line.Substring(0, commentIndex);
                }

                if (string.IsNullOrWhiteSpace(line))
                {
                    continue;
                }

                string[] parts = line.Split(',');

                string command = parts[0].Trim();

                

                if (command.Equals(
                    "CreateMeshBuilder",
                    StringComparison.OrdinalIgnoreCase))
                {
                    current = new MeshSection();
                    meshes.Add(current);
                    continue;
                }

                if (current == null)
                {
                    continue;
                }

                if (command.Equals(
                    "AddVertex",
                    StringComparison.OrdinalIgnoreCase))
                {
                    if (parts.Length < 4)
                    {
                        continue;
                    }

                    try
                    {
                        current.Vertices.Add(new Vertex
                        {
                            X = ParseNumber(parts[1]),
                            Y = ParseNumber(parts[2]),
                            Z = ParseNumber(parts[3])
                        });
                    }
                    catch (FormatException ex)
                    {
                        throw new FormatException(
                            "Error in Body.csv at line " +
                            lineNumber + ": " + rawLine,
                            ex);
                    }
                }
                else if (command.Equals(
                    "AddFace",
                    StringComparison.OrdinalIgnoreCase))
                {
                    current.Faces.Add(
    ParseFace(parts, false, current.CurrentMaterialIndex));
                }
                else if (command.Equals(
                    "AddFace2",
                    StringComparison.OrdinalIgnoreCase))
                {
                    current.Faces.Add(
    ParseFace(parts, true, current.CurrentMaterialIndex));
                }

                else if (command.Equals(
                    "Cylinder",
                    StringComparison.OrdinalIgnoreCase))
                {
                    if (parts.Length < 5)
                    {
                        throw new FormatException(
                            "Invalid Cylinder command at line " +
                            lineNumber + ": " + rawLine);
                    }

                    try
                    {
                        int numFaces = (int)ParseNumber(parts[1]);

                        double upperRadius = ParseNumber(parts[2]);
                        double lowerRadius = ParseNumber(parts[3]);
                        double height = ParseNumber(parts[4]);

                        CreateCylinder(
                            current,
                            numFaces,
                            upperRadius,
                            lowerRadius,
                            height);
                    }
                    catch (Exception ex)
                    {
                        throw new FormatException(
                            "Error parsing Cylinder at line " +
                            lineNumber + ": " + rawLine,
                            ex);
                    }
                }

                else if (command.Equals(
    "LoadTexture",
    StringComparison.OrdinalIgnoreCase))
                {
                    if (parts.Length > 1)
                    {
                        string texture = parts[1].Trim();

                        current.Texture = texture;

                        // OpenBVE applies LoadTexture to all materials
                        // currently belonging to this mesh builder.
                        foreach (MeshMaterial material in current.Materials)
                        {
                            material.Texture = texture;
                        }
                    }
                }
                else if (command.Equals(
    "SetColor",
    StringComparison.OrdinalIgnoreCase))
                {
                    if (parts.Length < 4)
                    {
                        throw new FormatException(
                            "Invalid SetColor command at line " +
                            lineNumber + ": " + rawLine);
                    }

                    MeshMaterial material =
                        current.Materials[current.CurrentMaterialIndex];

                    material.ColorR = ParseColorComponent(parts[1]);
                    material.ColorG = ParseColorComponent(parts[2]);
                    material.ColorB = ParseColorComponent(parts[3]);

                    // OpenBVE starts a new material after SetColor.
                    current.Materials.Add(new MeshMaterial());
                }
                else if (command.Equals(
    "SetDecalTransparentColor",
    StringComparison.OrdinalIgnoreCase))
                {
                    if (parts.Length < 4)
                    {
                        throw new FormatException(
                            "Invalid SetDecalTransparentColor command at line " +
                            lineNumber + ": " + rawLine);
                    }

                    int r = ParseColorComponent(parts[1]);
                    int g = ParseColorComponent(parts[2]);
                    int b = ParseColorComponent(parts[3]);

                    // OpenBVE applies this to all existing materials.
                    foreach (MeshMaterial material in current.Materials)
                    {
                        material.HasTransparentColor = true;
                        material.TransparentR = r;
                        material.TransparentG = g;
                        material.TransparentB = b;
                    }
                }
                else if (command.Equals(
                    "Translate",
                    StringComparison.OrdinalIgnoreCase))
                {
                    Translate(
                        current,
                        ParseNumber(parts[1]),
                        ParseNumber(parts[2]),
                        ParseNumber(parts[3]));
                }
                else if (command.Equals(
                    "Rotate",
                    StringComparison.OrdinalIgnoreCase))
                {
                    Rotate(
                        current,
                        ParseNumber(parts[1]),
                        ParseNumber(parts[2]),
                        ParseNumber(parts[3]),
                        ParseNumber(parts[4]));
                }

                else if (command.Equals(
    "SetTextureCoordinates",
    StringComparison.OrdinalIgnoreCase))
                {
                    if (parts.Length < 4)
                        continue;

                    int vertexIndex;

                    if (!int.TryParse(
                        parts[1].Trim(),
                        NumberStyles.Integer,
                        CultureInfo.InvariantCulture,
                        out vertexIndex))
                    {
                        throw new FormatException(
                            "Invalid texture coordinate vertex index at line " +
                            lineNumber + ": " + rawLine);
                    }

                    if (vertexIndex < 0 ||
                        vertexIndex >= current.Vertices.Count)
                    {
                        throw new FormatException(
                            "Texture coordinate vertex index out of range at line " +
                            lineNumber + ": " + rawLine);
                    }

                    Vertex vertex = current.Vertices[vertexIndex];

                    vertex.U = ParseNumber(parts[2]);
                    vertex.V = ParseNumber(parts[3]);
                    vertex.HasUV = true;
                }
            }

            return meshes;
        }


        private static Face ParseFace(
    string[] parts,
    bool doubleSided,
    int materialIndex)
        {
            var face = new Face
            {
                DoubleSided = doubleSided,
                MaterialIndex = materialIndex
            };

            for (int i = 1; i < parts.Length; i++)
            {
                int index;

                if (int.TryParse(
                    parts[i].Trim(),
                    NumberStyles.Integer,
                    CultureInfo.InvariantCulture,
                    out index))
                {
                    face.Indices.Add(index);
                }
            }

            return face;
        }

        private static int ParseColorComponent(string value)
        {
            double number = ParseNumber(value);

            int result = (int)number;

            if (result < 0 || result > 255 || result != number)
            {
                throw new FormatException(
                    "Invalid colour component: " + value);
            }

            return result;
        }

        private static double ParseNumber(string value)
        {
            value = value.Trim();

            // Remove whitespace between a negative sign and its number.
            value = value.Replace("- ", "-");

            double result;

            if (!double.TryParse(
                value,
                NumberStyles.Float,
                CultureInfo.InvariantCulture,
                out result))
            {
                throw new FormatException(
                    "Invalid numeric value: [" + value + "]");
            }

            return result;
        }


    }
}
