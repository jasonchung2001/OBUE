
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Pipes;
using System.Linq;
using System.Runtime.InteropServices;
using System.Runtime.Serialization;
using System.Runtime.Serialization.Json;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using LibRender2.Trains;
using OpenBveApi.Interface;
using OpenBveApi.Objects;
using OpenBveApi.Textures;
using TrainManager;
using TrainManager.Car;
using TrainManager.Trains;
using static OpenBve.TrainManager;
using static OpenBve.TrainManager.PlayerTrainState;

namespace OpenBve
{
	internal static class ExternalIpcServer
	{

		private static void LogPanelDebug(string message)
		{
			try
			{
				string path = Path.Combine(
					Path.GetTempPath(),
					"OpenBVE_PanelDebug.log");

				File.AppendAllText(
					path,
					DateTime.Now.ToString("HH:mm:ss.fff") +
					" " + message + Environment.NewLine);
			}
			catch
			{
				// Diagnostic logging must not interrupt the simulation.
			}
		}
		private static void LogTextureExport(string message)
		{
			try
			{
				string path = Path.Combine(
					Path.GetTempPath(),
					"OpenBVE_TextureExport.log");

				File.AppendAllText(
					path,
					DateTime.Now.ToString("HH:mm:ss.fff") +
					" " + message + Environment.NewLine);
			}
			catch
			{
				// Diagnostic logging must not interrupt the simulation.
			}
		}

		private static void LogSnapshotDiagnostics(string message)
		{
			try
			{
				string path = Path.Combine(
					Path.GetTempPath(),
					"OpenBVE_SnapshotDiagnostics.log");

				File.AppendAllText(
					path,
					DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") +
					" " + message + Environment.NewLine);
			}
			catch
			{
				// Diagnostic logging must not interrupt the simulation.
			}
		}

		private static readonly object StateLock = new object();

		private static bool hasLoggedPanelDiagnostics;
		private static TrainManager.PlayerTrainState latestTrainState;
		private static CameraWorldState latestCameraState;

		public static void RefreshTrainState()
		{
			TrainManager.PlayerTrainState state = null;

			if (Program.TrainManager != null)
			{
				state = Program.TrainManager.GetPlayerTrainState();
			}

			lock (StateLock)
			{
				latestTrainState = state;
			}
		}
		public static void RefreshCameraState()
		{
			if (Program.Renderer == null)
			{
				return;
			}

			var camera = Program.Renderer.Camera;

			CameraWorldState state = new CameraWorldState
			{
				X = camera.AbsolutePosition.X,
				Y = camera.AbsolutePosition.Y,
				Z = camera.AbsolutePosition.Z,

				DirectionX = camera.AbsoluteDirection.X,
				DirectionY = camera.AbsoluteDirection.Y,
				DirectionZ = camera.AbsoluteDirection.Z,

				UpX = camera.AbsoluteUp.X,
				UpY = camera.AbsoluteUp.Y,
				UpZ = camera.AbsoluteUp.Z,

				SideX = camera.AbsoluteSide.X,
				SideY = camera.AbsoluteSide.Y,
				SideZ = camera.AbsoluteSide.Z,

				VerticalViewingAngle = camera.VerticalViewingAngle,
				HorizontalViewingAngle = camera.HorizontalViewingAngle,

				IsInterior =
	camera.CurrentMode == OpenBveApi.Runtime.CameraViewMode.Interior ||
	camera.CurrentMode == OpenBveApi.Runtime.CameraViewMode.InteriorLookAhead
			};

			lock (StateLock)
			{
				latestCameraState = state;
			}
		}
		private static readonly object TextureLock = new object();

		private static readonly Dictionary<string, TextureExportData>
			ExportedTextures = new Dictionary<string, TextureExportData>();

		private static readonly Dictionary<string, string>
			TextureHashToId = new Dictionary<string, string>();

		private static readonly Dictionary<Texture, Dictionary<int, string>>
	TextureFrameIds = new Dictionary<Texture, Dictionary<int, string>>();

		private static int NextTextureId = 0;

		private static readonly Dictionary<StaticObject, int>
	MeshIds = new Dictionary<StaticObject, int>();

		private static int NextMeshId = 0;

		// Train instance IDs are assigned from their structural location in the
		// consist, not their current position in the exported active-object list.
		private static readonly object TrainInstanceIdLock = new object();
		private static readonly Dictionary<string, int> TrainInstanceIds = new Dictionary<string, int>();
		private static int NextTrainInstanceId = 1;

		private static int GetTrainInstanceId(int carIndex, CarSectionType sectionType, int groupIndex, int elementIndex)
		{
			string key = carIndex + ":" + (int)sectionType + ":" + groupIndex + ":" + elementIndex;
			lock (TrainInstanceIdLock)
			{
				if (!TrainInstanceIds.TryGetValue(key, out int instanceId))
				{
					instanceId = NextTrainInstanceId++;
					TrainInstanceIds.Add(key, instanceId);
				}
				return instanceId;
			}
		}

		private class TextureExportData
		{
			public Texture SourceTexture
			{
				get; set;
			}
			public string TextureId
			{
				get; set;
			}
			public int Width
			{
				get; set;
			}
			public int Height
			{
				get; set;
			}
			public string PixelFormat
			{
				get; set;
			}
			public string PixelsBase64
			{
				get; set;
			}

			public string TexturePath
			{
				get; set;
			}
			public int CurrentFrame
			{
				get; set;
			}
			public int TotalFrames
			{
				get; set;
			}
			public double FrameInterval
			{
				get; set;
			}
		}
		private const string PipeName = "OpenBVE.Simulation";

		private static Thread serverThread;
		private static volatile bool running;
		private static readonly object PipeLock = new object();
		private static NamedPipeServerStream currentPipe;


		[DataContract]
		private class IpcRequest
		{
			[DataMember(Name = "type")]
			public string Type
			{
				get; set;
			}

			[DataMember(Name = "command")]
			public string Command
			{
				get; set;
			}

			[DataMember(Name = "pressed")]
			public bool Pressed
			{
				get; set;
			}
			[DataMember(Name = "textureId")]
			public string TextureId
			{
				get; set;
			}
			[DataMember(Name = "includePixels")]
			public bool IncludePixels
			{
				get; set;
			}

		}
		[DataContract]
		private class CameraWorldState
		{
			[DataMember(Name = "x")]
			public double X
			{
				get; set;
			}

			[DataMember(Name = "y")]
			public double Y
			{
				get; set;
			}

			[DataMember(Name = "z")]
			public double Z
			{
				get; set;
			}

			[DataMember(Name = "directionX")]
			public double DirectionX
			{
				get; set;
			}

			[DataMember(Name = "directionY")]
			public double DirectionY
			{
				get; set;
			}

			[DataMember(Name = "directionZ")]
			public double DirectionZ
			{
				get; set;
			}

			[DataMember(Name = "upX")]
			public double UpX
			{
				get; set;
			}

			[DataMember(Name = "upY")]
			public double UpY
			{
				get; set;
			}

			[DataMember(Name = "upZ")]
			public double UpZ
			{
				get; set;
			}

			[DataMember(Name = "sideX")]
			public double SideX
			{
				get; set;
			}

			[DataMember(Name = "sideY")]
			public double SideY
			{
				get; set;
			}

			[DataMember(Name = "sideZ")]
			public double SideZ
			{
				get; set;
			}

			[DataMember(Name = "verticalViewingAngle")]
			public double VerticalViewingAngle
			{
				get; set;
			}

			[DataMember(Name = "horizontalViewingAngle")]
			public double HorizontalViewingAngle
			{
				get; set;
			}
			[DataMember(Name = "isInterior")]
			public bool IsInterior
			{
				get; set;
			}
		}

		[DataContract]
		private class StaticObjectSnapshot
		{
			[DataMember(Name = "type")]
		public string Type
		{
			get; set;
		}
			[DataMember(Name = "status")]
		public string Status
		{
			get; set;
		}
			[DataMember(Name = "meshDefinitions")]
		public List<StaticMeshData> MeshDefinitions
		{
			get; set;
		}
			[DataMember(Name = "instances")]
		public List<StaticObjectInstanceData> Instances
		{
			get; set;
		}
		}

		[DataContract]
		private class StaticMeshData
		{
			[DataMember(Name = "meshId")]
	public int MeshId
	{
		get; set;
	}
			[DataMember(Name = "vertices")]
	public List<double[]> Vertices
	{
		get; set;
	}
			[DataMember(Name = "faces")]
	public List<StaticFaceData> Faces
	{
		get; set;
	}
			[DataMember(Name = "materials")]
	public List<StaticMaterialData> Materials
	{
		get; set;
	}
		}

 [DataContract]
       private class StaticFaceData
       {
	 [DataMember(Name = "materialIndex")] public int MaterialIndex
{
	get; set;
}
 [DataMember(Name = "flags")] public int Flags
{
	get; set;
}
 [DataMember(Name = "vertices")] public List<StaticFaceVertexData> Vertices
{
	get; set;
}
       }

 [DataContract]
       private class StaticFaceVertexData
       {
 [DataMember(Name = "index")] public int Index
{
	get; set;
}
 [DataMember(Name = "normal")] public double[] Normal
{
	get; set;
}
       }

 [DataContract]
       private class StaticMaterialData
       {
	 [DataMember(Name = "color")] public int[] Color
{
	get; set;
}
			[DataMember(Name = "emissiveColor")] public int[] EmissiveColor
			{
				get; set;
			}
			[DataMember(Name = "transparentColor")]
			public int[] TransparentColor
			{
				get; set;
			}
			[DataMember(Name = "flags")] public int Flags
{
	get; set;
}
 [DataMember(Name = "blendMode")] public int BlendMode
{
	get; set;
}
 [DataMember(Name = "hasDaytimeTexture")] public bool HasDaytimeTexture
{
	get; set;
}
 [DataMember(Name = "hasNighttimeTexture")] public bool HasNighttimeTexture
{
	get; set;
}
 [DataMember(Name = "hasLightMapTexture")] public bool HasLightMapTexture
{
	get; set;
}
			[DataMember(Name = "daytimeTextureId")]
			public string DaytimeTextureId
			{
				get; set;
			}

			[DataMember(Name = "nighttimeTextureId")]
			public string NighttimeTextureId
			{
				get; set;
			}

			[DataMember(Name = "lightMapTextureId")]
			public string LightMapTextureId
			{
				get; set;
			}
		}

 [DataContract]
       private class StaticObjectInstanceData
       {
	 [DataMember(Name = "instanceId")] public int InstanceId
{
	get; set;
}
 [DataMember(Name = "meshId")] public int MeshId
{
	get; set;
}
 [DataMember(Name = "worldPosition")] public double[] WorldPosition
{
	get; set;
}
 [DataMember(Name = "modelMatrix")] public double[] ModelMatrix
{
	get; set;
}
 [DataMember(Name = "startingDistance")] public double StartingDistance
{
	get; set;
}
 [DataMember(Name = "endingDistance")] public double EndingDistance
{
	get; set;
}
 [DataMember(Name = "daytimeNighttimeBlend")] public int DaytimeNighttimeBlend
{
	get; set;
}
 [DataMember(Name = "disableShadowCasting")] public bool DisableShadowCasting
{
	get; set;
}
			[DataMember(Name = "isInterior")]
			public bool IsInterior
			{
				get; set;
			}

		}

		[DataContract]
		private class IpcResponse
		{

			[DataMember(Name = "type")]
			public string Type
			{
				get; set;
			}

			[DataMember(Name = "status")]
			public string Status
			{
				get; set;
			}

			[DataMember(Name = "message")]
			public string Message
			{
				get; set;
			}

			[DataMember(Name = "speed")]
			public double Speed
			{
				get; set;
			}

			[DataMember(Name = "powerNotch")]
			public int PowerNotch
			{
				get; set;
			}

			[DataMember(Name = "brakeNotch")]
			public int BrakeNotch
			{
				get; set;
			}

			[DataMember(Name = "powerMaximum")]
			public int PowerMaximum
			{
				get; set;
			}

			[DataMember(Name = "brakeMaximum")]
			public int BrakeMaximum
			{
				get; set;
			}

			[DataMember(Name = "emergencyBrake")]
			public bool EmergencyBrake
			{
				get; set;
			}

			[DataMember(Name = "carCount")]
			public int CarCount
			{
				get; set;
			}

			[DataMember(Name = "reverserPosition")]
			public int ReverserPosition
			{
				get; set;
			}

			[DataMember(Name = "trainLength")]
			public double TrainLength
			{
				get; set;
			}

			[DataMember(Name = "speedKmh")]
			public double SpeedKmh
			{
				get; set;
			}

			[DataMember(Name = "trackPositionMeters")]
			public double trackPositionMeters
			{
				get; set;
			}
			[DataMember(Name = "trackIndex")]
			public int TrackIndex
			{
				get; set;
			}

			[DataMember(Name = "worldX")]
			public double WorldX
			{
				get; set;
			}

			[DataMember(Name = "worldY")]
			public double WorldY
			{
				get; set;
			}

			[DataMember(Name = "worldZ")]
			public double WorldZ
			{
				get; set;
			}

			[DataMember(Name = "directionX")]
			public double DirectionX
			{
				get; set;
			}

			[DataMember(Name = "directionY")]
			public double DirectionY
			{
				get; set;
			}

			[DataMember(Name = "directionZ")]
			public double DirectionZ
			{
				get; set;
			}

			[DataMember(Name = "upX")]
			public double UpX
			{
				get; set;
			}

			[DataMember(Name = "upY")]
			public double UpY
			{
				get; set;
			}

			[DataMember(Name = "upZ")]
			public double UpZ
			{
				get; set;
			}

			[DataMember(Name = "cars")]
			public List<CarWorldState> Cars
			{
				get; set;
			}
			[DataMember(Name = "camera")]
			public CameraWorldState Camera
			{
				get; set;
			}
			[DataMember(Name = "staticObjects")]
			public StaticObjectSnapshot StaticObjects
			{
				get; set;
			}

			[DataMember(Name = "trainObjects")]
			public StaticObjectSnapshot TrainObjects
			{
				get; set;
			}
			[DataMember(Name = "textureId")]
			public string TextureId
			{
				get; set;
			}

			[DataMember(Name = "width")]
			public int Width
			{
				get; set;
			}

			[DataMember(Name = "height")]
			public int Height
			{
				get; set;
			}

			[DataMember(Name = "pixelFormat")]
			public string PixelFormat
			{
				get; set;
			}

			[DataMember(Name = "pixels")]
			public string Pixels
			{
				get; set;
			}

			[DataMember(Name = "texturePath")]
			public string TexturePath
			{
				get; set;
			}

			[DataMember(Name = "currentFrame")]
			public int CurrentFrame
			{
				get; set;
			}

			[DataMember(Name = "totalFrames")]
			public int TotalFrames
			{
				get; set;
			}

			[DataMember(Name = "frameInterval")]
			public double FrameInterval
			{
				get; set;
			}
		
		}

		public static void Start()
		{
			if (running)
			{
				return;
			}

			running = true;

			serverThread = new Thread(ServerLoop);
			serverThread.IsBackground = true;
			serverThread.Name = "OpenBVE IPC Server";
			serverThread.Start();
		}

		public static void Stop()
		{
			running = false;

			lock (PipeLock)
			{
				if (currentPipe != null)
				{
					currentPipe.Dispose();
					currentPipe = null;
				}
			}

			if (serverThread != null && serverThread.IsAlive)
			{
				serverThread.Join(1000);
			}
		}

		private static void ServerLoop()
		{
			while (running)
			{
				NamedPipeServerStream pipe = null;

				try
				{
					pipe = new NamedPipeServerStream(
						PipeName,
						PipeDirection.InOut,
						1,
						PipeTransmissionMode.Byte,
						PipeOptions.None);

					lock (PipeLock)
					{
						currentPipe = pipe;
					}

					pipe.WaitForConnection();

					if (!running)
					{
						break;
					}

					using (StreamReader reader =
						new StreamReader(pipe, Encoding.UTF8, false, 1024, true))
					using (StreamWriter writer =
						new StreamWriter(pipe, new UTF8Encoding(false), 1024, true))
					{
						writer.AutoFlush = true;

						string line;

						while (running && pipe.IsConnected &&
							   (line = reader.ReadLine()) != null)
						{
							System.Diagnostics.Stopwatch deserializeTimer =
	System.Diagnostics.Stopwatch.StartNew();

							IpcRequest request = Deserialize<IpcRequest>(line);

							double deserializeMs = deserializeTimer.Elapsed.TotalMilliseconds;

							bool measureSnapshot =
								request != null &&
								(request.Type == "getStaticObjectSnapshot" ||
								 request.Type == "getTrainObjectSnapshot");

							System.Diagnostics.Stopwatch handleTimer =
								System.Diagnostics.Stopwatch.StartNew();

							IpcResponse response = HandleRequest(request);

							double handleMs = handleTimer.Elapsed.TotalMilliseconds;

							System.Diagnostics.Stopwatch serializeTimer =
								System.Diagnostics.Stopwatch.StartNew();

							string responseJson = Serialize(response);

							if (request != null &&
	request.Type == "getTrainObjectSnapshot")
							{
								int fieldPosition =
									responseJson.IndexOf(
										"\"isInterior\"",
										StringComparison.Ordinal);

								int truePosition =
									responseJson.IndexOf(
										"\"isInterior\":true",
										StringComparison.Ordinal);

								string diagnostic =
									DateTime.Now.ToString("HH:mm:ss.fff") +
									" | JSON length: " + responseJson.Length +
									" | isInterior field position: " + fieldPosition +
									" | true field position: " + truePosition;

								if (truePosition >= 0)
								{
									int start = Math.Max(0, truePosition - 200);
									int length = Math.Min(
										500,
										responseJson.Length - start);

									diagnostic += Environment.NewLine +
										"Interior TRUE instance:" +
										Environment.NewLine +
										responseJson.Substring(start, length);
								}
								System.IO.File.AppendAllText(
									System.IO.Path.Combine(
										System.IO.Path.GetTempPath(),
										"OpenBVE_Interior_Debug.txt"),
									diagnostic + Environment.NewLine);
							}


							double serializeMs = serializeTimer.Elapsed.TotalMilliseconds;

							System.Diagnostics.Stopwatch writeTimer =
								System.Diagnostics.Stopwatch.StartNew();


							// Existing serialization code above this point
							// responseJson has already been generated.

							int instancePosition = responseJson.IndexOf(
								"\"instanceId\":209",
								StringComparison.Ordinal);

							if (instancePosition >= 0)
							{
								int start = Math.Max(0, instancePosition - 100);
								int length = Math.Min(500, responseJson.Length - start);

								System.IO.File.AppendAllText(
									System.IO.Path.Combine(
										System.IO.Path.GetTempPath(),
										"OpenBVE_Interior_Debug.txt"),
									"INSTANCE 209:" + Environment.NewLine +
									responseJson.Substring(start, length) +
									Environment.NewLine);
							}

							

							byte[] responseBytes = Encoding.UTF8.GetBytes(responseJson);
							uint hash = 2166136261;

							foreach (byte b in responseBytes)
							{
								hash = (hash ^ b) * 16777619;
							}

							System.IO.File.AppendAllText(
								System.IO.Path.Combine(
									System.IO.Path.GetTempPath(),
									"OpenBVE_Interior_Debug.txt"),
								$"{DateTime.Now:HH:mm:ss.fff} | " +
								$"[IPC HASH] Length={responseBytes.Length} Hash={hash:X8}" +
								Environment.NewLine);

							// Existing response transmission
							writer.WriteLine(responseJson);
							

							double writeMs = writeTimer.Elapsed.TotalMilliseconds;

							if (measureSnapshot)
							{
								Console.WriteLine(
									"[IPC PERF] {0} | Deserialize: {1:F1} ms | " +
									"Handle/Build: {2:F1} ms | Serialize: {3:F1} ms | " +
									"Pipe write: {4:F1} ms | JSON: {5} characters",
									request.Type,
									deserializeMs,
									handleMs,
									serializeMs,
									writeMs,
									responseJson.Length);
							}
						}
					}
				}
				catch (IOException)
				{
					// A client disconnected or the server is shutting down.
				}
				catch (ObjectDisposedException)
				{
					// Expected when Stop() interrupts a pending connection.
				}
				catch (Exception ex)
				{
					System.Diagnostics.Debug.WriteLine(
						"OpenBVE IPC error: " + ex);
				}
				finally
				{
					lock (PipeLock)
					{
						if (ReferenceEquals(currentPipe, pipe))
						{
							currentPipe = null;
						}
					}

					if (pipe != null)
					{
						pipe.Dispose();
					}
				}
			}
		}



		private static IpcResponse HandleRequest(IpcRequest request)
		{
			if (request == null || string.IsNullOrEmpty(request.Type))
			{
				return new IpcResponse
				{
					Type = "error",
					Status = "error",
					Message = "Invalid request"
				};
			}


			if (request.Type == "ping")
			{
				LogSnapshotDiagnostics("[IPC REGISTRY] PING before reset | Meshes=" + MeshIds.Count + " | NextMeshId=" + NextMeshId);
				ResetMeshRegistry();
				ResetTextureRegistry();
				LogSnapshotDiagnostics("[IPC REGISTRY] PING after reset | Meshes=" + MeshIds.Count + " | NextMeshId=" + NextMeshId);
				return new IpcResponse
				{
					Type = "pong",
					Status = "ok",
					Message = "OpenBVE IPC server is running"
				};
			}

			if (request.Type == "getTrainState")
			{
				TrainManager.PlayerTrainState state;
				CameraWorldState cameraState;

				lock (StateLock)
				{
					state = latestTrainState;
					cameraState = latestCameraState;
				}

				if (state == null)
				{
					return new IpcResponse
					{
						Type = "trainState",
						Status = "unavailable",
						Message = "No player train is currently available"
					};
				}

				return new IpcResponse
				{
					Type = "trainState",
					Status = "ok",
					Speed = state.Speed,
					PowerNotch = state.PowerNotch,
					BrakeNotch = state.BrakeNotch,
					PowerMaximum = state.PowerMaximum,
					BrakeMaximum = state.BrakeMaximum,
					EmergencyBrake = state.EmergencyBrake,
					CarCount = state.CarCount,
					ReverserPosition = state.ReverserPosition,
					SpeedKmh = state.SpeedKmh,
					TrainLength = state.TrainLength,
					trackPositionMeters = state.TrackPositionMeters,
					TrackIndex = state.TrackIndex,
					WorldX = state.WorldX,
					WorldY = state.WorldY,
					WorldZ = state.WorldZ,
					DirectionX = state.DirectionX,
					DirectionY = state.DirectionY,
					DirectionZ = state.DirectionZ,
					UpX = state.UpX,
					UpY = state.UpY,
					UpZ = state.UpZ,
					Cars = state.Cars ?? new List<CarWorldState>(),
					Camera = cameraState,
				};
			}

			if (request.Type == "getStaticObjectSnapshot")
			{
				StaticObjectSnapshot snapshot = null;
				bool rendererAvailable = Program.Renderer != null;

				if (rendererAvailable)
				{
					// Keep the renderer's object lists and visibility map stable while
					// the IPC thread copies mesh, material, texture and transform data.
					// JSON serialization and pipe transmission happen after this lock
					// has been released.
					lock (Program.Renderer.VisibilityUpdateLock)
					{
						LogSnapshotDiagnostics("[IPC REGISTRY] SCENERY request before build | Meshes=" + MeshIds.Count + " | NextMeshId=" + NextMeshId);
						snapshot = BuildObjectSnapshot(Program.Renderer.StaticObjectStates, true);
						LogSnapshotDiagnostics("[IPC REGISTRY] SCENERY request after build | Meshes=" + MeshIds.Count + " | NextMeshId=" + NextMeshId +
							" | Definitions=" + (snapshot == null || snapshot.MeshDefinitions == null ? -1 : snapshot.MeshDefinitions.Count) +
							" | Instances=" + (snapshot == null || snapshot.Instances == null ? -1 : snapshot.Instances.Count));
					}
				}

				return new IpcResponse
				{
					Type = "staticObjectSnapshot",
					Status = rendererAvailable ? "ok" : "unavailable",
					StaticObjects = snapshot
				};
			}

			if (request.Type == "getTrainObjectSnapshot")
			{
				HashSet<ObjectState> interiorObjects;
				Dictionary<ObjectState, int> stableInstanceIds;

				List<ObjectState> objects =
					GetActiveTrainObjects(out interiorObjects, out stableInstanceIds);

				int interiorCount = 0;

				foreach (ObjectState state in objects)
				{
					if (interiorObjects.Contains(state))
					{
						interiorCount++;
					}
				}

				System.IO.File.AppendAllText(
					System.IO.Path.Combine(
						System.IO.Path.GetTempPath(),
						"OpenBVE_Interior_Debug.txt"),
					DateTime.Now.ToString("HH:mm:ss.fff") +
					" | Objects: " + objects.Count +
					" | Interior set: " + interiorObjects.Count +
					" | Matching interior objects: " + interiorCount +
					Environment.NewLine);

				StaticObjectSnapshot snapshot =
					BuildObjectSnapshot(objects, false, interiorObjects, stableInstanceIds);

				int exportedInteriorCount = snapshot.Instances.Count(
					instance => instance.IsInterior);

				System.IO.File.AppendAllText(
					System.IO.Path.Combine(
						System.IO.Path.GetTempPath(),
						"OpenBVE_Interior_Debug.txt"),
					DateTime.Now.ToString("HH:mm:ss.fff") +
					" | Exported interior instances: " + exportedInteriorCount +
					Environment.NewLine);

				return new IpcResponse
				{
					Type = "trainObjectSnapshot",
					Status = "ok",
					TrainObjects = snapshot
				};
			}

			if (request.Type == "getTexture")
			{
				TextureExportData texture = GetExportedTexture(request.TextureId);

				if (texture == null)
				{
					return new IpcResponse
					{
						Type = "texture",
						Status = "unavailable",
						Message = "Texture ID not found: " +
							(request.TextureId ?? "<null>"),
						TextureId = request.TextureId
					};
				}
				// Generate pixel data only when Unreal explicitly requests
				// a fallback for a file-backed texture.
				if (request.IncludePixels &&
					string.IsNullOrEmpty(texture.PixelsBase64) &&
					texture.SourceTexture != null)
				{
					string pixelTextureId =
						RegisterTexture(texture.SourceTexture, true);

					TextureExportData pixelTexture =
						GetExportedTexture(pixelTextureId);

					if (pixelTexture != null &&
						!string.IsNullOrEmpty(pixelTexture.PixelsBase64))
					{
						texture.PixelsBase64 = pixelTexture.PixelsBase64;
					}
				}

				return new IpcResponse
				{
					Type = "texture",
					Status = "ok",
					TextureId = texture.TextureId,
					Width = texture.Width,
					Height = texture.Height,
					PixelFormat = texture.PixelFormat,
					Pixels =
						request.IncludePixels ||
						string.IsNullOrEmpty(texture.TexturePath)
							? texture.PixelsBase64
							: null,
					TexturePath = texture.TexturePath,
					CurrentFrame = texture.CurrentFrame,
					TotalFrames = texture.TotalFrames,
					FrameInterval = texture.FrameInterval
				};
			}

			if (request.Type == "control")
			{
				Translations.Command command;

				if (!TryParseControlCommand(request.Command, out command))
				{
					return new IpcResponse
					{
						Type = "error",
						Status = "error",
						Message = "Unsupported control command: [" +
							(request.Command ?? "<null>") + "]"
					};
				}

				ExternalControlQueue.Enqueue(command, request.Pressed);

				return new IpcResponse
				{
					Type = "control",
					Status = "queued",
					Message = request.Command +
						(request.Pressed ? " pressed" : " released")
				};
			}

			return new IpcResponse
			{
				Type = "error",
				Status = "error",
				Message = "Unknown request type"
			};
		}

		private static readonly string TextureCacheDirectory =
	Path.Combine(
		Path.GetTempPath(),
		"OpenBVE_UnrealTextures",
		Guid.NewGuid().ToString("N"));

		private static bool SaveRgbaTextureAsPng(
			byte[] rgba,
			int width,
			int height,
			string path)
		{
			if (rgba == null ||
				width <= 0 ||
				height <= 0 ||
				rgba.Length != checked(width * height * 4))
			{
				return false;
			}

			try
			{
				Directory.CreateDirectory(
					Path.GetDirectoryName(path));

				using (Bitmap bitmap = new Bitmap(
					width,
					height,
					System.Drawing.Imaging.PixelFormat.Format32bppArgb))
				{
					Rectangle bounds =
						new Rectangle(0, 0, width, height);

					BitmapData bitmapData = bitmap.LockBits(
						bounds,
						ImageLockMode.WriteOnly,
						System.Drawing.Imaging.PixelFormat.Format32bppArgb);

					try
					{
						byte[] bgraRow = new byte[width * 4];

						for (int y = 0; y < height; y++)
						{
							int rowOffset = y * width * 4;

							for (int x = 0; x < width; x++)
							{
								int offset = x * 4;
								int sourceOffset = rowOffset + offset;

								// Convert RGBA to BGRA for System.Drawing.
								bgraRow[offset] = rgba[sourceOffset + 2];
								bgraRow[offset + 1] = rgba[sourceOffset + 1];
								bgraRow[offset + 2] = rgba[sourceOffset];
								bgraRow[offset + 3] = rgba[sourceOffset + 3];
							}

							IntPtr destination = IntPtr.Add(
								bitmapData.Scan0,
								y * bitmapData.Stride);

							Marshal.Copy(
								bgraRow,
								0,
								destination,
								bgraRow.Length);
						}
					}
					finally
					{
						bitmap.UnlockBits(bitmapData);
					}

					bitmap.Save(path, ImageFormat.Png);
				}

				return true;
			}
			catch (Exception ex)
			{
				LogTextureExport(
					"PNG export failed: " + ex.Message);

				try
				{
					if (File.Exists(path))
					{
						File.Delete(path);
					}
				}
				catch
				{
				}

				return false;
			}
		}

		private static string RegisterTexture(
	Texture texture,
	bool forcePixelExport = false)
		{
			
			if (texture == null)
			{
				return null;
			}

			int frame = Math.Max(0, texture.CurrentFrame);

			if (!forcePixelExport)
			{
				lock (TextureLock)
				{
					Dictionary<int, string> frameIds;

					if (TextureFrameIds.TryGetValue(texture, out frameIds))
					{
						string cachedId;

						if (frameIds.TryGetValue(frame, out cachedId))
						{
							return cachedId;
						}
					}
				}
			}

			if (texture.Origin is PathOrigin pathOrigin)
			{
				TextureParameters parameters = pathOrigin.Parameters;

				
			}
			else
			{
				
			}

			try
			{
				

				int width = (int)texture.Size.X;
				int height = (int)texture.Size.Y;

				
				if (width <= 0 || height <= 0)
				{
					return null;
				}

				

				string texturePath = null;


				PathOrigin directpathOrigin = texture.Origin as PathOrigin;

				if (directpathOrigin != null)
				{
					TextureParameters parameters = directpathOrigin.Parameters;

					if (parameters == null ||
						(parameters.ClipRegion == null &&
						 parameters.TransparentColor == null &&
						 parameters.TransparencyTexture == null &&
						 !parameters.FirstColorTransparent))
					{
						texturePath = directpathOrigin.Path;
					}
				}
				// Fast path: export the original file reference without
				// decoding or converting its pixels in OpenBVE.
				if (!forcePixelExport && !string.IsNullOrEmpty(texturePath))
				{
					lock (TextureLock)
					{
						string textureId = "texture_" + NextTextureId++;

						var data = new TextureExportData
						{
							TextureId = textureId,
							Width = width,
							Height = height,
							PixelFormat = "RGBA8",
							TexturePath = texturePath,
							PixelsBase64 = null,
							SourceTexture = texture,
							CurrentFrame = frame,
							TotalFrames = Math.Max(1, texture.TotalFrames),
							FrameInterval = texture.FrameInterval,
						};

						ExportedTextures.Add(textureId, data);

						Dictionary<int, string> frameIds;

						if (!TextureFrameIds.TryGetValue(texture, out frameIds))
						{
							frameIds = new Dictionary<int, string>();
							TextureFrameIds.Add(texture, frameIds);
						}

						frameIds[frame] = textureId;

						return textureId;
					}
				}


				int pixelCount = checked(width * height);
				int rgbaLength = checked(pixelCount * 4);

				byte[] rgba = new byte[rgbaLength];

				byte[] sourceBytes = texture.Bytes;

				if (sourceBytes == null)
				{
					throw new Exception("Texture.Bytes returned null.");
				}

				int sourceBytesPerPixel = texture.PixelFormat.BytesPerPixel();

				if (sourceBytes.Length < pixelCount * sourceBytesPerPixel)
				{
					throw new Exception(
						"Texture byte array is too short. Expected at least " +
						(pixelCount * sourceBytesPerPixel) +
						" bytes, got " + sourceBytes.Length);
				}

				for (int i = 0; i < pixelCount; i++)
				{
					int offset = i * 4;
					int sourceOffset = i * sourceBytesPerPixel;

					byte r = 0;
					byte g = 0;
					byte b = 0;
					byte a = 255;

					switch (texture.PixelFormat)
					{
						case OpenBveApi.Textures.PixelFormat.Grayscale:
							r = g = b = sourceBytes[sourceOffset];
							break;

						case OpenBveApi.Textures.PixelFormat.GrayscaleAlpha:
							r = g = b = sourceBytes[sourceOffset];
							a = sourceBytes[sourceOffset + 1];
							break;

						case OpenBveApi.Textures.PixelFormat.RGB:
							r = sourceBytes[sourceOffset];
							g = sourceBytes[sourceOffset + 1];
							b = sourceBytes[sourceOffset + 2];
							break;

						case OpenBveApi.Textures.PixelFormat.RGBAlpha:
							r = sourceBytes[sourceOffset];
							g = sourceBytes[sourceOffset + 1];
							b = sourceBytes[sourceOffset + 2];
							a = sourceBytes[sourceOffset + 3];
							break;

						case OpenBveApi.Textures.PixelFormat.Paletted:
							{
								int paletteIndex = sourceBytes[i] & 0xFF;

								if (texture.Palette32 != null &&
									paletteIndex < texture.Palette32.Length)
								{
									var color = texture.Palette32[paletteIndex];

									r = color.R;
									g = color.G;
									b = color.B;
									a = color.A;
								}
								else if (texture.Palette != null &&
										 paletteIndex < texture.Palette.Length)
								{
									var color = texture.Palette[paletteIndex];

									r = color.R;
									g = color.G;
									b = color.B;
								}

								break;
							}

						default:
							throw new Exception(
								"Unsupported texture pixel format: " +
								texture.PixelFormat);
					}

					rgba[offset] = r;
					rgba[offset + 1] = g;
					rgba[offset + 2] = b;
					rgba[offset + 3] = a;
				}

				byte[] hashInput = new byte[rgba.Length + 8];

				Buffer.BlockCopy(
					BitConverter.GetBytes(width),
					0,
					hashInput,
					0,
					4);

				Buffer.BlockCopy(
					BitConverter.GetBytes(height),
					0,
					hashInput,
					4,
					4);

				Buffer.BlockCopy(
					rgba,
					0,
					hashInput,
					8,
					rgba.Length);

				byte[] hashBytes;

				using (SHA256 sha = SHA256.Create())
				{
					hashBytes = sha.ComputeHash(hashInput);
				}

				string hash = Convert.ToBase64String(hashBytes);

				lock (TextureLock)
				{
					string existingId;

					if (TextureHashToId.TryGetValue(hash, out existingId))
					{
						// If Unreal explicitly requests pixel data, populate the
						// existing record even when this texture was already exported as PNG.
						if (forcePixelExport)
						{
							TextureExportData existingTexture;

							if (ExportedTextures.TryGetValue(
								existingId,
								out existingTexture))
							{
								existingTexture.PixelsBase64 =
									Convert.ToBase64String(rgba);
							}
						}

						Dictionary<int, string> frameIds;

						if (!TextureFrameIds.TryGetValue(texture, out frameIds))
						{
							frameIds = new Dictionary<int, string>();
							TextureFrameIds.Add(texture, frameIds);
						}

						frameIds[frame] = existingId;
						return existingId;
					}

					string textureId =
						"texture_" + NextTextureId++;

					string exportedTexturePath = texturePath;
					string pixelsBase64 = null;

					if (forcePixelExport)
					{
						// Preserve the existing Base64 fallback when explicitly requested.
						pixelsBase64 = Convert.ToBase64String(rgba);
					}
					else
					{
						string hashFileName =
							BitConverter.ToString(hashBytes).Replace("-", "");

						exportedTexturePath = Path.Combine(
							TextureCacheDirectory,
							hashFileName + ".png");

						if (!File.Exists(exportedTexturePath))
						{
							if (!SaveRgbaTextureAsPng(
								rgba,
								width,
								height,
								exportedTexturePath))
							{
								// Retain the original transfer method if PNG export fails.
								exportedTexturePath = texturePath;
								pixelsBase64 = Convert.ToBase64String(rgba);
							}
						}
					}

					var data = new TextureExportData
					{
						TextureId = textureId,
						Width = width,
						Height = height,
						PixelFormat = "RGBA8",
						TexturePath = exportedTexturePath,
						PixelsBase64 = pixelsBase64,

						CurrentFrame = frame,
						TotalFrames = Math.Max(1, texture.TotalFrames),
						FrameInterval = texture.FrameInterval,
						SourceTexture = texture,
					};

					ExportedTextures.Add(textureId, data);
					TextureHashToId.Add(hash, textureId);

					Dictionary<int, string> registeredFrameIds;

					if (!TextureFrameIds.TryGetValue(texture, out registeredFrameIds))
					{
						registeredFrameIds = new Dictionary<int, string>();
						TextureFrameIds.Add(texture, registeredFrameIds);
					}

					registeredFrameIds[frame] = textureId;

					return textureId;
				}
			}
			catch (Exception ex)
			{
				

				return null;
			}
		}

		private static List<ObjectState> GetActiveTrainObjects(
			out HashSet<ObjectState> interiorObjects,
			out Dictionary<ObjectState, int> stableInstanceIds)
		{
			var result = new List<ObjectState>();
			interiorObjects = new HashSet<ObjectState>();
			stableInstanceIds = new Dictionary<ObjectState, int>();

			var train = TrainManagerBase.PlayerTrain;

			if (train == null || train.Cars == null)
			{
				return result;
			}

			int carIndex = 0;

			foreach (var car in train.Cars)
			{
				if (car == null)
				{
					carIndex++;
					continue;
				}

				AddCarSectionObjects(
					result,
					interiorObjects,
					car,
					carIndex,
					CarSectionType.Exterior,
					false,
					stableInstanceIds);

				int objectsBeforeInterior = result.Count;

				AddCarSectionObjects(
					result,
					interiorObjects,
					car,
					carIndex,
					CarSectionType.Interior,
					true,
					stableInstanceIds);

				// Diagnose the driver's interior section once per application run.
				if (!hasLoggedPanelDiagnostics &&
					carIndex == train.DriverCar)
				{
					hasLoggedPanelDiagnostics = true;

					int groupCount = 0;
					int totalElements = 0;
					int validStateElements = 0;
					int validObjectElements = 0;
					int validMeshElements = 0;
					int fullyValidElements = 0;

					CarSection interiorSection;

					if (car.CarSections != null &&
						car.CarSections.TryGetValue(
							CarSectionType.Interior,
							out interiorSection) &&
						interiorSection != null &&
						interiorSection.Groups != null)
					{
						groupCount = interiorSection.Groups.Length;

						foreach (var group in interiorSection.Groups)
						{
							if (group == null || group.Elements == null)
							{
								continue;
							}

							foreach (var element in group.Elements)
							{
								if (element == null)
								{
									continue;
								}

								totalElements++;

								bool validState = element.CurrentState >= 0;
								bool validObject = element.internalObject != null;
								bool validMesh =
									validObject &&
									element.internalObject.Prototype != null &&
									element.internalObject.Prototype.Mesh != null;

								if (validState)
								{
									validStateElements++;
								}

								if (validObject)
								{
									validObjectElements++;
								}

								if (validMesh)
								{
									validMeshElements++;
								}

								if (validState && validMesh)
								{
									fullyValidElements++;
								}
							}
						}

						LogPanelDebug(string.Format(
	"Driver car: {0} | " +
	"Interior groups: {1} | Total elements: {2} | " +
	"Valid states: {3} | Valid objects: {4} | " +
	"Valid meshes: {5} | Fully valid: {6} | " +
	"Exported from active groups: {7}",
	carIndex,
	groupCount,
	totalElements,
	validStateElements,
	validObjectElements,
	validMeshElements,
	fullyValidElements,
	result.Count - objectsBeforeInterior));
					}
					else
					{
						LogPanelDebug(string.Format(
	"Driver car {0} has no Interior section.",
	carIndex));
					}
				}

				carIndex++;
			}

			return result;
		}

		private static void AddCarSectionObjects(
			List<ObjectState> result,
			HashSet<ObjectState> interiorObjects,
			CarBase car,
			int carIndex,
			CarSectionType sectionType,
			bool isInterior,
			Dictionary<ObjectState, int> stableInstanceIds)
		{
			if (!car.CarSections.TryGetValue(
				sectionType,
				out CarSection section) ||
				section == null ||
				section.Groups == null ||
				section.Groups.Length == 0)
			{
				return;
			}

			// Group 0 is always active.
			AddGroupObjects(
				result,
				interiorObjects,
				section.Groups[0],
				isInterior,
				carIndex,
				sectionType,
				0,
				stableInstanceIds);

			// Only the currently selected additional group is active.
			int additionalGroup = section.CurrentAdditionalGroup + 1;

			if (additionalGroup >= 0 &&
				additionalGroup < section.Groups.Length &&
				additionalGroup != 0)
			{
				AddGroupObjects(
					result,
					interiorObjects,
					section.Groups[additionalGroup],
					isInterior,
					carIndex,
					sectionType,
					additionalGroup,
					stableInstanceIds);
			}
		}

		private static void AddGroupObjects(
			List<ObjectState> result,
			HashSet<ObjectState> interiorObjects,
			ElementsGroup group,
			bool isInterior,
			int carIndex,
			CarSectionType sectionType,
			int groupIndex,
			Dictionary<ObjectState, int> stableInstanceIds)
		{
			if (group == null || group.Elements == null)
			{
				return;
			}

			for (int elementIndex = 0; elementIndex < group.Elements.Length; elementIndex++)
			{
				var element = group.Elements[elementIndex];
				if (element == null || element.CurrentState < 0)
				{
					continue;
				}

				ObjectState state = element.internalObject;

				if (state != null &&
					state.Prototype != null &&
					state.Prototype.Mesh != null)
				{
					result.Add(state);
					stableInstanceIds[state] = GetTrainInstanceId(
						carIndex, sectionType, groupIndex, elementIndex);

					if (isInterior)
					{
						interiorObjects.Add(state);
					}
				}
			}
		}
		private static StaticObjectSnapshot BuildObjectSnapshot(
		IEnumerable<ObjectState> states,
		bool onlyVisible,
		HashSet<ObjectState> interiorObjects = null,
		Dictionary<ObjectState, int> stableInstanceIds = null)
		{
			var result = new StaticObjectSnapshot
           {
				Type = "staticObjectSnapshot",
				Status = "ok",
				MeshDefinitions = new List<StaticMeshData>(),
				Instances = new List<StaticObjectInstanceData>()
			};

			

			int instanceId = 0;
			int invalidMatrixCount = 0;
			int matrixCount = 0;
			int materialCount = 0;
			int texturedMaterialCount = 0;
			int alphaDisabledMaterialCount = 0;
			int meshLookupDiagnostics = 0;

			LogSnapshotDiagnostics("[IPC REGISTRY] BUILD START | Type=" + result.Type +
				" | RegistryMeshes=" + MeshIds.Count + " | NextMeshId=" + NextMeshId);

			foreach (ObjectState state in states)
			{
				int currentInstanceId = instanceId++;
				if (state != null && stableInstanceIds != null &&
					stableInstanceIds.TryGetValue(state, out int stableInstanceId))
				{
					currentInstanceId = stableInstanceId;
				}

				if (state == null)
				{
					continue;
				}

				if (onlyVisible &&
					!Program.Renderer.VisibleObjects.Objects.ContainsKey(state))
				{
					continue;
				}

				StaticObject prototype = state.Prototype;
int meshId;

				bool meshFound = MeshIds.TryGetValue(prototype, out meshId);
				if (meshLookupDiagnostics < 5)
				{
					LogSnapshotDiagnostics("[IPC REGISTRY] " + result.Type +
						" instance=" + currentInstanceId +
						" | MeshLookup=" + (meshFound ? "HIT" : "MISS") +
						" | MeshId=" + (meshFound ? meshId : NextMeshId) +
						" | RegistryMeshes=" + MeshIds.Count);
					meshLookupDiagnostics++;
				}
				if (!meshFound)
				{
					meshId = NextMeshId++;
					MeshIds.Add(prototype, meshId);
					var mesh = prototype.Mesh;
	var meshData = new StaticMeshData
	                   {
		MeshId = meshId,
Vertices = new List<double[]>(),
Faces = new List<StaticFaceData>(),
Materials = new List<StaticMaterialData>()
                   }
	;
	
	                  foreach (var vertex in mesh.Vertices)
		                   {
		meshData.Vertices.Add(new[] {
                           vertex.Coordinates.X, vertex.Coordinates.Y, vertex.Coordinates.Z,
                           (double)vertex.TextureCoordinates.X, (double)vertex.TextureCoordinates.Y
                       });
		                   }
	
	                   foreach (var face in mesh.Faces)
		                   {
		var faceData = new StaticFaceData
		                       {
			MaterialIndex = face.Material,
Flags = (int)face.Flags,
Vertices = new List<StaticFaceVertexData>()
                       }
		;
		                       foreach (var faceVertex in face.Vertices)
			                       {
			faceData.Vertices.Add(new StaticFaceVertexData
			                           {
				Index = faceVertex.Index,
Normal = new[] { faceVertex.Normal.X, faceVertex.Normal.Y, faceVertex.Normal.Z }
                           });
			                       }
		meshData.Faces.Add(faceData);
		                   }

					foreach (var material in mesh.Materials)
					{
						meshData.Materials.Add(new StaticMaterialData
						{
							Color = new[] {
			(int)material.Color.R,
			(int)material.Color.G,
			(int)material.Color.B,
			(int)material.Color.A,
			
		},

							EmissiveColor = new[]
{
	(int)material.EmissiveColor.R,
	(int)material.EmissiveColor.G,
	(int)material.EmissiveColor.B,
	(int)material.EmissiveColor.A
},
							TransparentColor = new[]
{
	(int)material.TransparentColor.R,
	(int)material.TransparentColor.G,
	(int)material.TransparentColor.B
},
							Flags = (int)material.Flags,
							BlendMode = (int)material.BlendMode,

							HasDaytimeTexture = material.DaytimeTexture != null,
							HasNighttimeTexture = material.NighttimeTexture != null,
							HasLightMapTexture = material.LightMapTexture != null,

							DaytimeTextureId = RegisterTexture(material.DaytimeTexture),
							NighttimeTextureId = null,
							LightMapTextureId = null
						});
						materialCount++;
						if (material.DaytimeTexture != null || material.NighttimeTexture != null || material.LightMapTexture != null) texturedMaterialCount++;
						if (((int)material.Flags & 16) != 0) alphaDisabledMaterialCount++;
					}
				
	result.MeshDefinitions.Add(meshData);
	               }

var matrix = state.ModelMatrix;
				matrixCount++;
				if (double.IsNaN(matrix.Row0.X) || double.IsInfinity(matrix.Row0.X) ||
					double.IsNaN(matrix.Row0.Y) || double.IsInfinity(matrix.Row0.Y) ||
					double.IsNaN(matrix.Row0.Z) || double.IsInfinity(matrix.Row0.Z) ||
					double.IsNaN(matrix.Row1.X) || double.IsInfinity(matrix.Row1.X) ||
					double.IsNaN(matrix.Row1.Y) || double.IsInfinity(matrix.Row1.Y) ||
					double.IsNaN(matrix.Row1.Z) || double.IsInfinity(matrix.Row1.Z) ||
					double.IsNaN(matrix.Row2.X) || double.IsInfinity(matrix.Row2.X) ||
					double.IsNaN(matrix.Row2.Y) || double.IsInfinity(matrix.Row2.Y) ||
					double.IsNaN(matrix.Row2.Z) || double.IsInfinity(matrix.Row2.Z) ||
					double.IsNaN(matrix.Row3.X) || double.IsInfinity(matrix.Row3.X) ||
					double.IsNaN(matrix.Row3.Y) || double.IsInfinity(matrix.Row3.Y) ||
					double.IsNaN(matrix.Row3.Z) || double.IsInfinity(matrix.Row3.Z)) invalidMatrixCount++;
				
				result.Instances.Add(new StaticObjectInstanceData
               {
	InstanceId = currentInstanceId,
	MeshId = meshId,
WorldPosition = new[] { state.WorldPosition.X, state.WorldPosition.Y, state.WorldPosition.Z },
ModelMatrix = new[] {
                       matrix.Row0.X, matrix.Row0.Y, matrix.Row0.Z, matrix.Row0.W,
                       matrix.Row1.X, matrix.Row1.Y, matrix.Row1.Z, matrix.Row1.W,
                       matrix.Row2.X, matrix.Row2.Y, matrix.Row2.Z, matrix.Row2.W,
                       matrix.Row3.X, matrix.Row3.Y, matrix.Row3.Z, matrix.Row3.W
                   },
StartingDistance = state.StartingDistance,
EndingDistance = state.EndingDistance,
DaytimeNighttimeBlend = state.DaytimeNighttimeBlend,
DisableShadowCasting = state.DisableShadowCasting,
IsInterior =
	interiorObjects != null &&
	interiorObjects.Contains(state),
				});
           }

           LogSnapshotDiagnostics("[IPC SNAPSHOT BUILD] " + result.Type + " | Meshes=" + result.MeshDefinitions.Count + " | Instances=" + result.Instances.Count + " | Matrices=" + matrixCount + " | NonFiniteMatrices=" + invalidMatrixCount + " | Materials=" + materialCount + " | TexturedMaterials=" + texturedMaterialCount + " | DisableTextureAlpha=" + alphaDisabledMaterialCount);
           LogSnapshotDiagnostics("[IPC REGISTRY] BUILD END | Type=" + result.Type +
               " | RegistryMeshes=" + MeshIds.Count + " | NextMeshId=" + NextMeshId);
           return result;
       }

		private static void ResetTextureRegistry()
		{
			lock (TextureLock)
			{
				ExportedTextures.Clear();
				TextureHashToId.Clear();
				NextTextureId = 0;
				TextureFrameIds.Clear();
			}
		}
		private static void ResetMeshRegistry()
		{
			MeshIds.Clear();
			NextMeshId = 0;
		}

		private static T Deserialize<T>(string json)
		{
			DataContractJsonSerializer serializer =
				new DataContractJsonSerializer(typeof(T));

			using (MemoryStream stream =
				new MemoryStream(Encoding.UTF8.GetBytes(json)))
			{
				return (T)serializer.ReadObject(stream);
			}
		}

		private static string Serialize<T>(T value)
		{
			DataContractJsonSerializer serializer =
				new DataContractJsonSerializer(typeof(T));

			using (MemoryStream stream = new MemoryStream())
			{
				serializer.WriteObject(stream, value);
				return Encoding.UTF8.GetString(stream.ToArray());
			}
		}

		private static TextureExportData GetExportedTexture(string textureId)
		{
			if (string.IsNullOrEmpty(textureId))
			{
				return null;
			}

			lock (TextureLock)
			{
				TextureExportData texture;

				if (ExportedTextures.TryGetValue(
					textureId,
					out texture))
				{
					return texture;
				}
			}

			return null;
		}



		private static bool TryParseControlCommand(
			string name,
			out Translations.Command command)
		{
			Console.WriteLine(
				"[IPC] Received control command: [" + name + "]");

			switch (name)
			{
				case "PowerIncrease":
					command = Translations.Command.PowerIncrease;
					return true;

				case "PowerDecrease":
					command = Translations.Command.PowerDecrease;
					return true;

				case "BrakeIncrease":
					command = Translations.Command.BrakeIncrease;
					return true;

				case "BrakeDecrease":
					command = Translations.Command.BrakeDecrease;
					return true;

				case "BrakeEmergency":
					command = Translations.Command.BrakeEmergency;
					return true;

				case "ReverserForward":
					command = Translations.Command.ReverserForward;
					return true;

				case "ReverserBackward":
					command = Translations.Command.ReverserBackward;
					return true;

				case "SinglePower":
					command = Translations.Command.SinglePower;
					return true;

				case "SingleNeutral":
					command = Translations.Command.SingleNeutral;
					return true;

				case "SingleBrake":
					command = Translations.Command.SingleBrake;
					return true;

				case "SingleEmergency":
					command = Translations.Command.SingleEmergency;
					return true;

				default:
					command = Translations.Command.None;

					Console.WriteLine(
						"[IPC] Unsupported command reached parser: [" +
						name + "]");

					return false;
			}
		}

		


	}
}
