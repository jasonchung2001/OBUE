
using System;
using System.Threading;

using OpenBVESimulationHost.Simulation;
using OpenBVESimulationHost.Transport;

namespace OpenBVESimulationHost
{
    internal static class Program
    {
        private static void Main(string[] args)
        {
            string pipeName = args.Length > 0
                ? args[0]
                : "OpenBVE.Unreal";

            using (var shutdown = new CancellationTokenSource())
            {
                Console.CancelKeyPress += (sender, eventArgs) =>
                {
                    eventArgs.Cancel = true;
                    shutdown.Cancel();
                };

                Console.WriteLine(
                    "OpenBVE Migration Host - Milestone 3");

                Console.WriteLine(
                    "OpenBVE pipe: OpenBVE.Simulation");

                Console.WriteLine(
                    "Unreal pipe: " + pipeName);

                using (var adapter = new OpenBveSimulationAdapter())
                {
                    var host = new NamedPipeHost(
                        pipeName,
                        adapter);

                    host.Run(shutdown.Token);
                }
            }

            Console.WriteLine("Migration host terminated.");
        }
    }
}
