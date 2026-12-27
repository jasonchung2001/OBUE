using OpenBVESimulationHost.Protocol;

namespace OpenBVESimulationHost.Simulation
{
    // Keeps IPC independent from OpenBVE's internal types.
    public interface ISimulationAdapter
    {
        long SessionGeneration { get; }
        void Apply(SimulationCommand command);
        SimulationState ReadState(long sequence);
        StaticObjectSnapshot ReadStaticObjectSnapshot();
        StaticObjectSnapshot ReadTrainObjectSnapshot();
        TextureData ReadTexture(
    string textureId,
    bool includePixels = false);
    }
}
