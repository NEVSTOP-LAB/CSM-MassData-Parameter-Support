using System.Text;
using CsmFeature;

namespace CsmFeature.Demo;

internal static class Program
{
    private static int Main(string[] args)
    {
        if (args.Length == 0)
        {
            const string text = "hello from C#";
            string argument = MassDataFeature.WriteText(text);
            string restored = MassDataFeature.ReadText(argument);
            if (!string.Equals(text, restored, StringComparison.Ordinal))
            {
                Console.Error.WriteLine("roundtrip mismatch");
                return 1;
            }

            Console.WriteLine(argument);
            Console.WriteLine(restored);
            return 0;
        }

        if (args.Length == 3 && args[0] == "write")
        {
            string argument = MassDataFeature.WriteText(args[2]);
            File.WriteAllText(args[1], argument, Encoding.ASCII);
            Console.WriteLine(argument);
            return 0;
        }

        if (args.Length == 4 && args[0] == "write-hold")
        {
            string argument = MassDataFeature.WriteText(args[3]);
            File.WriteAllText(args[1], argument, Encoding.ASCII);
            Console.WriteLine(argument);
            DateTime deadline = DateTime.UtcNow.AddSeconds(30);
            while (!File.Exists(args[2]))
            {
                if (DateTime.UtcNow > deadline)
                {
                    Console.Error.WriteLine("timed out waiting for reader");
                    return 3;
                }

                Thread.Sleep(20);
            }

            return 0;
        }

        if (args.Length == 2 && args[0] == "read")
        {
            string argument = File.ReadAllText(args[1], Encoding.ASCII);
            Console.WriteLine(MassDataFeature.ReadText(argument));
            return 0;
        }

        Console.Error.WriteLine(
            "usage: CsmFeature.Demo [write <argument-file> <text> | " +
            "write-hold <argument-file> <done-file> <text> | read <argument-file>]");
        return 2;
    }
}
