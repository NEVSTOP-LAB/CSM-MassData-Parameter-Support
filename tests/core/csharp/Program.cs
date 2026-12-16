using System.Diagnostics;
using System.Text;
using Csm.MassData;

namespace CsmMassDataCheck;

internal static class Program
{
    private static int Main(string[] args)
    {
        if (!PrepareEnvironment())
        {
            return 2;
        }

        if (args.Length == 3 && (args[0] == "a" || args[0] == "b"))
        {
            return RunPeer(args[0], args[1], int.Parse(args[2]));
        }

        if (args.Length == 1 && args[0] == "bench")
        {
            return RunBenchmark();
        }

        return RunBasicChecks();
    }

    private static bool PrepareEnvironment()
    {
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("CSM_MASSDATA_ARENA")))
        {
            Environment.SetEnvironmentVariable(
                "CSM_MASSDATA_ARENA", $"csharp-check-{Environment.ProcessId}");
        }

        if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("CSM_MASSDATA_LIBRARY")))
        {
            return true;
        }

        DirectoryInfo? directory = new(AppContext.BaseDirectory);
        while (directory is not null)
        {
            if (File.Exists(Path.Combine(directory.FullName, "core", "include", "csm_massdata.h")))
            {
                string platform = OperatingSystem.IsWindows() ? "win" : "linux";
                string bits = Environment.Is64BitProcess ? "64" : "32";
                string tag = Environment.Is64BitProcess
                    ? (System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture.ToString() == "Arm64" ? "arm64" : "x64")
                    : "x86";
                string library = OperatingSystem.IsWindows()
                    ? Path.Combine(directory.FullName, "build", platform + bits, $"csm_massdata.{tag}.dll")
                    : Path.Combine(directory.FullName, "build", platform + bits, $"libcsm_massdata.{tag}.so");
                if (File.Exists(library))
                {
                    Environment.SetEnvironmentVariable("CSM_MASSDATA_LIBRARY", library);
                }

                return true;
            }

            directory = directory.Parent;
        }

        return true;
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    private static int RunBasicChecks()
    {
        try
        {
            CsmMassData.ConfigMassDataParameterCacheSize(4096);
            byte[] payload = Enumerable.Range(0, 300).Select(i => (byte)(i * 3 + 1)).ToArray();
            string argument = CsmMassData.ConvertMassDataToArgumentWithDataType(payload, "1D U8");
            Check(argument.StartsWith("<MassData>Start:", StringComparison.Ordinal), "argument prefix");
            string type = CsmMassData.MassDataDataTypeString(argument, out string duplicate);
            Check(type == "1D U8", "data type");
            Check(duplicate == argument, "argument duplicate");
            byte[] restored = CsmMassData.ConvertArgumentToMassData(argument);
            Check(restored.AsSpan().SequenceEqual(payload), "roundtrip");

            CsmMassData.ConfigMassDataParameterCacheSize(32);
            string first = CsmMassData.ConvertMassDataToArgument(new byte[] { 1, 2, 3, 4 });
            CsmMassData.ConvertMassDataToArgument(new byte[32]);
            byte[] overwritten = CsmMassData.ConvertArgumentToMassData(first);
            Check(overwritten.AsSpan().SequenceEqual(new byte[4]), "overwritten data");

            CsmMassData.ConfigMassDataParameterCacheSize(16);
            bool tooSmall = false;
            try
            {
                CsmMassData.ConvertMassDataToArgument(new byte[64]);
            }
            catch (CsmMassDataException ex)
            {
                tooSmall = ex.Status == CsmMassDataStatus.CacheTooSmall;
            }

            Check(tooSmall, "cache too small status");
            bool parseError = false;
            try
            {
                CsmMassData.ConvertArgumentToMassData("garbage");
            }
            catch (CsmMassDataException ex)
            {
                parseError = ex.Status == CsmMassDataStatus.ParseError;
            }

            Check(parseError, "parse error status");
            long allocatedBefore = GC.GetAllocatedBytesForCurrentThread();
            bool invalidSize = false;
            try
            {
                CsmMassData.ConvertArgumentToMassData("<MassData>Start:0;Size:268435456");
            }
            catch (CsmMassDataException ex)
            {
                invalidSize = ex.Status == CsmMassDataStatus.InvalidArgument;
            }

            long staleAllocation = GC.GetAllocatedBytesForCurrentThread() - allocatedBefore;
            Check(invalidSize, "large argument status");
            Check(staleAllocation < 16 * 1024 * 1024,
                $"stale large argument allocated {staleAllocation} bytes");
            CsmMassData.MassDataParameterStatus(out _, out _, out int capacity);
            Check(capacity == 16, "capacity status");
            Console.WriteLine("csharp binding checks passed");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex);
            return 1;
        }
    }

    private static int RunBenchmark()
    {
        (int Size, int Count)[] cases =
        {
            (64, 20000),
            (4096, 20000),
            (65536, 2000),
            (1024 * 1024, 200),
            (16 * 1024 * 1024, 20),
        };
        Console.WriteLine("size,operation,calls,seconds,MiB/s,us_per_call");
        foreach ((int size, int count) in cases)
        {
            int capacity = Math.Max(64 * 1024, size * 2);
            byte[] data = Enumerable.Range(0, size).Select(i => (byte)((i * 17 + 5) & 0xFF)).ToArray();
            CsmMassData.ConfigMassDataParameterCacheSize(capacity);
            for (int i = 0; i < 10; i++)
            {
                CsmMassData.ConvertMassDataToArgument(data);
            }

            Stopwatch watch = Stopwatch.StartNew();
            for (int i = 0; i < count; i++)
            {
                CsmMassData.ConvertMassDataToArgument(data);
            }

            watch.Stop();
            PrintBenchmark(size, "write", count, watch.Elapsed.TotalSeconds);

            CsmMassData.ConfigMassDataParameterCacheSize(capacity);
            string argument = CsmMassData.ConvertMassDataToArgument(data);
            for (int i = 0; i < 10; i++)
            {
                CsmMassData.ConvertArgumentToMassData(argument);
            }

            watch.Restart();
            byte[] restored = Array.Empty<byte>();
            for (int i = 0; i < count; i++)
            {
                restored = CsmMassData.ConvertArgumentToMassData(argument);
            }

            watch.Stop();
            Check(restored.AsSpan().SequenceEqual(data), "benchmark read mismatch");
            PrintBenchmark(size, "read", count, watch.Elapsed.TotalSeconds);
        }

        return 0;
    }

    private static void PrintBenchmark(int size, string operation, int count, double seconds)
    {
        double mib = (double)size * count / (1024.0 * 1024.0);
        Console.WriteLine(
            $"{size},{operation},{count},{seconds:F6},{mib / seconds:F2},{seconds * 1e6 / count:F1}");
    }

    private static byte[] BuildPayload(int size, int seed)
        => Enumerable.Range(0, size).Select(i => (byte)((i * 37 + seed) & 0xFF)).ToArray();

    private static void WaitFor(string path, int timeoutMs)
    {
        DateTime deadline = DateTime.UtcNow.AddMilliseconds(timeoutMs);
        while (!File.Exists(path))
        {
            if (DateTime.UtcNow > deadline)
            {
                throw new TimeoutException(path);
            }

            Thread.Sleep(10);
        }
    }

    private static void WriteAtomic(string path, string text)
    {
        string temporary = path + ".tmp";
        File.WriteAllText(temporary, text, Encoding.ASCII);
        File.Move(temporary, path, overwrite: true);
    }

    private static int RunPeer(string role, string directory, int size)
    {
        try
        {
            int seed = role == "a" ? 11 : 197;
            string argument = CsmMassData.ConvertMassDataToArgument(BuildPayload(size, seed));
            WriteAtomic(Path.Combine(directory, role + ".arg"), argument);

            if (role == "a")
            {
                string otherPath = Path.Combine(directory, "b.arg");
                WaitFor(otherPath, 15000);
                byte[] data = CsmMassData.ConvertArgumentToMassData(File.ReadAllText(otherPath));
                Check(data.AsSpan().SequenceEqual(BuildPayload(size, 197)), "b data mismatch");
                WriteAtomic(Path.Combine(directory, "b.ack"), "ok");
            }
            else
            {
                string otherPath = Path.Combine(directory, "a.arg");
                WaitFor(otherPath, 15000);
                byte[] data = CsmMassData.ConvertArgumentToMassData(File.ReadAllText(otherPath));
                Check(data.AsSpan().SequenceEqual(BuildPayload(size, 11)), "a data mismatch");
                WaitFor(Path.Combine(directory, "b.ack"), 15000);
            }

            Console.WriteLine($"{role} completed");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex);
            return 1;
        }
    }
}
