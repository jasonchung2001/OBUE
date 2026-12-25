using System;
using System.Collections.Generic;
using System.Runtime.Serialization;
using LibRender2;
using OpenBveApi;
using OpenBveApi.FileSystem;
using OpenBveApi.Hosts;
using OpenBveApi.Trains;
using TrainManager;
using TrainManager.Trains;
using static OpenBve.TrainManager.PlayerTrainState;



namespace OpenBve
{
	/// <summary>The TrainManager is the root class containing functions to load and manage trains within the simulation world.</summary>
	public class TrainManager : TrainManagerBase
	{
		/// <inheritdoc/>
		public TrainManager(HostInterface host, BaseRenderer renderer, BaseOptions options, FileSystem fileSystem) : base(host, renderer, options, fileSystem)
		{
		}


		/// <summary>
		/// Advances the OpenBVE simulation by the specified
		/// elapsed time in seconds.
		/// </summary>
		public void UpdateSimulation(double timeElapsed)
		{
			if (double.IsNaN(timeElapsed) ||
				double.IsInfinity(timeElapsed) ||
				timeElapsed < 0.0)
			{
				throw new ArgumentOutOfRangeException(
					nameof(timeElapsed));
			}

			UpdateTrains(timeElapsed);
		}

		/// <summary>
		/// Gets a snapshot of the player's current train state.
		/// </summary>

		public PlayerTrainState GetPlayerTrainState()
		{
			var train = TrainManagerBase.PlayerTrain;

			if (train == null)
			{
				return null;
			}

			var carStates = new List<CarWorldState>();

			if (train.Cars != null)
			{
				for (int i = 0; i < train.Cars.Length; i++)
				{
					var car = train.Cars[i];

					if (car == null)
					{
						continue;
					}

					System.Diagnostics.Debug.WriteLine(
	$"[OpenBVE] Car {i}: Length={car.Length}, Width={car.Width}, Height={car.Height}"
);
					var anchor = car.GetAnchor();


					carStates.Add(new CarWorldState
					{
						Length = car.Length,
						Width = car.Width,
						Height = car.Height,
						Index = car.Index,
						TrackPosition = anchor.trackPosition,

						WorldX = anchor.worldPosition.X,
						WorldY = anchor.worldPosition.Y,
						WorldZ = anchor.worldPosition.Z,

						DirectionX = anchor.worldDirection.X,
						DirectionY = anchor.worldDirection.Y,
						DirectionZ = anchor.worldDirection.Z,

						UpX = anchor.worldUp.X,
						UpY = anchor.worldUp.Y,
						UpZ = anchor.worldUp.Z,

						SideX = anchor.worldSide.X,
						SideY = anchor.worldSide.Y,
						SideZ = anchor.worldSide.Z
					});
				}
			}

			bool hasDriverCar =
				train.Cars != null &&
				train.DriverCar >= 0 &&
				train.DriverCar < train.Cars.Length &&
				train.Cars[train.DriverCar] != null;

			double trackPosition = 0.0;

			int trackIndex = 0;

			double worldX = 0.0;
			double worldY = 0.0;
			double worldZ = 0.0;

			double directionX = 0.0;
			double directionY = 0.0;
			double directionZ = 1.0;

			double upX = 0.0;
			double upY = 1.0;
			double upZ = 0.0;

			if (hasDriverCar)
			{
				var follower =
					train.Cars[train.DriverCar].FrontAxle.Follower;

				trackPosition = follower.TrackPosition;
				trackIndex = follower.TrackIndex;

				worldX = follower.WorldPosition.X;
				worldY = follower.WorldPosition.Y;
				worldZ = follower.WorldPosition.Z;

				directionX = follower.WorldDirection.X;
				directionY = follower.WorldDirection.Y;
				directionZ = follower.WorldDirection.Z;

				upX = follower.WorldUp.X;
				upY = follower.WorldUp.Y;
				upZ = follower.WorldUp.Z;
			}

			return new PlayerTrainState
			{
				Speed = train.CurrentSpeed,
				PowerNotch = train.Handles.Power.Driver,
				BrakeNotch = train.Handles.Brake.Driver,
				PowerMaximum = train.Handles.Power.MaximumNotch,
				BrakeMaximum = train.Handles.Brake.MaximumNotch,
				EmergencyBrake = train.Handles.EmergencyBrake.Driver,

				CarCount = train.Cars == null ? 0 : train.Cars.Length,

				ReverserPosition = (int)train.Handles.Reverser.Driver,
				TrainLength = train.Length,
				SpeedKmh = train.CurrentSpeed * 3.6,

				TrackPositionMeters = trackPosition,
				TrackIndex = trackIndex,

				WorldX = worldX,
				WorldY = worldY,
				WorldZ = worldZ,

				DirectionX = directionX,
				DirectionY = directionY,
				DirectionZ = directionZ,

				UpX = upX,
				UpY = upY,
				UpZ = upZ,

				Cars = carStates,
			};
		}


		/// <summary>
		/// A graphics-independent snapshot of the player's train.
		/// </summary>

		[DataContract]
		public class PlayerTrainState
		{
			[DataMember]
			public double Speed
			{
				get; set;
			}

			[DataMember]
			public int PowerNotch
			{
				get; set;
			}

			[DataMember]
			public int BrakeNotch
			{
				get; set;
			}

			[DataMember]
			public int PowerMaximum
			{
				get; set;
			}

			[DataMember]
			public int BrakeMaximum
			{
				get; set;
			}

			[DataMember]
			public bool EmergencyBrake
			{
				get; set;
			}

			[DataMember]
			public int CarCount
			{
				get; set;
			}

			[DataMember]
			public int ReverserPosition
			{
				get; set;
			}

			[DataMember]
			public double TrainLength
			{
				get; set;
			}

			[DataMember]
			public double SpeedKmh
			{
				get; set;
			}

			[DataMember]
			public double TrackPositionMeters
			{
				get; set;
			}

			public double WorldX
			{
				get; set;
			}
			public double WorldY
			{
				get; set;
			}
			public double WorldZ
			{
				get; set;
			}

			public double DirectionX
			{
				get; set;
			}
			public double DirectionY
			{
				get; set;
			}
			public double DirectionZ
			{
				get; set;
			}

			public double UpX
			{
				get; set;
			}
			public double UpY
			{
				get; set;
			}
			public double UpZ
			{
				get; set;
			}

			public int TrackIndex
			{
				get; set;
			}
			public List<CarWorldState> Cars
			{
				get;
				internal set;
			}
		}
		[DataContract]
		public class CarWorldState
		{
			[DataMember(Name = "index")]
			public int Index
			{
				get; set;
			}

			[DataMember(Name = "trackPosition")]
			public double TrackPosition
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
			[DataMember(Name = "length")]
			public double Length
			{
				get; set;
			}

			[DataMember(Name = "width")]
			public double Width
			{
				get; set;
			}

			[DataMember(Name = "height")]
			public double Height
			{
				get; set;
			}
		}




		/// <summary>This method should be called once a frame to update the position, speed and state of all trains within the simulation</summary>
		/// <param name="TimeElapsed">The time elapsed since the last call to this function</param>
		internal void UpdateTrains(double TimeElapsed)
		{
			if (Interface.CurrentOptions.GameMode == GameMode.Developer)
			{
				return;
			}
			for (int i = 0; i < Trains.Count; i++) {
				Trains[i].Update(TimeElapsed);
			}

			// ReSharper disable once PossibleInvalidCastExceptionInForeachLoop
			foreach (ScriptedTrain Train in TFOs) //Must not use var, as otherwise the wrong inferred type
			{
				Train.Update(TimeElapsed);
			}

			// detect collision
			if (!Game.MinimalisticSimulation & Interface.CurrentOptions.Collisions)
			{
				
				for (int i = 0; i < Trains.Count; i++) {
					Trains[i].DetectTrainCollision(TimeElapsed, i, Trains);
					Trains[i].DetectBufferCollision(TimeElapsed, Program.CurrentRoute.BufferTrackPositions);
				}
			}

			for (int i = Trains.Count - 1; i > 0; i--)
			{
				switch (Trains[i].State)
				{
					case TrainState.DisposePending:
						Trains[i].State = TrainState.Disposed;
						break;
					case TrainState.Disposed:
						Trains.RemoveAt(i);
						break;
				}
			}

			// compute final angles and positions
			System.Threading.Tasks.Parallel.For(0, Trains.Count, i =>
			{
				if (Trains[i].State < TrainState.DisposePending) 
				{
					for (int j = 0; j < Trains[i].Cars.Length; j++)
					{
						Trains[i].Cars[j].FrontAxle.Follower.UpdateWorldCoordinates(true);
						Trains[i].Cars[j].FrontBogie.FrontAxle.Follower.UpdateWorldCoordinates(true);
						Trains[i].Cars[j].FrontBogie.RearAxle.Follower.UpdateWorldCoordinates(true);
						Trains[i].Cars[j].RearAxle.Follower.UpdateWorldCoordinates(true);
						Trains[i].Cars[j].RearBogie.FrontAxle.Follower.UpdateWorldCoordinates(true);
						Trains[i].Cars[j].RearBogie.RearAxle.Follower.UpdateWorldCoordinates(true);
						if (TimeElapsed == 0.0 | TimeElapsed > 0.5)
						{
							//Don't update the toppling etc. with excessive or no time
							continue;
						}
						Trains[i].Cars[j].UpdateTopplingCantAndSpring(TimeElapsed);
						Trains[i].Cars[j].FrontBogie.UpdateTopplingCantAndSpring();
						Trains[i].Cars[j].RearBogie.UpdateTopplingCantAndSpring();
					}
				}
			});

			System.Threading.Tasks.Parallel.For(0, TFOs.Count, i =>
			{
				if (TFOs[i].State < TrainState.DisposePending)
				{
					ScriptedTrain t = (ScriptedTrain) TFOs[i];
					foreach (var Car in t.Cars)
					{
						Car.FrontAxle.Follower.UpdateWorldCoordinates(true);
						Car.FrontBogie.FrontAxle.Follower.UpdateWorldCoordinates(true);
						Car.FrontBogie.RearAxle.Follower.UpdateWorldCoordinates(true);
						Car.RearAxle.Follower.UpdateWorldCoordinates(true);
						Car.RearBogie.FrontAxle.Follower.UpdateWorldCoordinates(true);
						Car.RearBogie.RearAxle.Follower.UpdateWorldCoordinates(true);
						if (TimeElapsed == 0.0 | TimeElapsed > 0.5)
						{
							//Don't update the toppling etc. with excessive or no time
							continue;
						}
						Car.UpdateTopplingCantAndSpring(TimeElapsed);
						Car.FrontBogie.UpdateTopplingCantAndSpring();
						Car.RearBogie.UpdateTopplingCantAndSpring();
					}
				}
			});
		}
	}
}
