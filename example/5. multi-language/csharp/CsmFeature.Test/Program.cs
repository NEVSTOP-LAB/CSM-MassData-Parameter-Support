using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text;
using CsmFeature;

namespace CsmFeature.Test;

internal static class Program
{
    private const int SampleCount = 512;
    private const double SampleRate = 1000.0;
    private const double Frequency = 37.5;
    private const double Amplitude = 2.25;
    private const double Offset = -0.75;
    private const double Phase = 0.4;
    private const double Tolerance = 1e-6;

    private static int Main(string[] args)
    {
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("CSM_MASSDATA_ARENA")))
        {
            Environment.SetEnvironmentVariable(
                "CSM_MASSDATA_ARENA",
                $"csm-feature-csharp-test-{Process.GetCurrentProcess().Id}");
        }

        try
        {
            if (args.Length == 0)
            {
                return SelfTest();
            }
            if (args.Length == 3 && args[0] == "verify")
            {
                string argument = File.ReadAllText(args[1], Encoding.ASCII);
                double sampleRate = double.Parse(args[2], CultureInfo.InvariantCulture);
                double[] result = SineFeature.VerifySineMassData(argument, sampleRate);
                Console.WriteLine(string.Join(", ",
                    Array.ConvertAll(result, value => value.ToString("R", CultureInfo.InvariantCulture))));
                return 0;
            }
            if (args.Length == 8 && args[0] == "generate")
            {
                int sampleCount = int.Parse(args[2], CultureInfo.InvariantCulture);
                double sampleRate = double.Parse(args[3], CultureInfo.InvariantCulture);
                double frequency = double.Parse(args[4], CultureInfo.InvariantCulture);
                double amplitude = double.Parse(args[5], CultureInfo.InvariantCulture);
                double offset = double.Parse(args[6], CultureInfo.InvariantCulture);
                double phase = double.Parse(args[7], CultureInfo.InvariantCulture);
                string argument = SineFeature.GenerateSineMassData(
                    sampleCount, sampleRate, frequency, amplitude, offset, phase);
                File.WriteAllText(args[1], argument, Encoding.ASCII);
                Console.WriteLine(argument);
                return 0;
            }
            Console.Error.WriteLine(
                "usage: CsmFeature.Test [verify <argument-file> <sample-rate> | " +
                "generate <argument-file> <sample-count> <sample-rate> <frequency> " +
                "<amplitude> <offset> <phase>]");
            return 2;
        }
        catch (CsmFeatureException exception)
        {
            Console.Error.WriteLine($"CsmFeatureException status={exception.Status}: {exception.Message}");
            return 1;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine(exception);
            return 1;
        }
    }

    private static int SelfTest()
    {
#if NETFRAMEWORK
    string expectedAssembly = "CsmFeature.CSharp.net48";
#else
    string expectedAssembly = "CsmFeature.CSharp.net8.0";
#endif
    string actualAssembly = typeof(LabViewSineFeature).Assembly.GetName().Name;
    if (actualAssembly != expectedAssembly &&
        actualAssembly != expectedAssembly + ".x86" &&
        actualAssembly != expectedAssembly + ".x64")
        {
        Console.Error.WriteLine($"C# assembly identity mismatch: {actualAssembly}");
            return 1;
        }
        LabViewSineFeature feature = new LabViewSineFeature();
        string argument = feature.GenerateSineMassData(
            SampleCount, SampleRate, Frequency, Amplitude, Offset, Phase);
        if (argument.IndexOf(";DataType:1D DBL", StringComparison.Ordinal) < 0)
        {
            Console.Error.WriteLine("generated argument missing DataType");
            return 1;
        }

        double[] result = feature.VerifySineMassData(argument, SampleRate);
        if (result.Length != SineFeature.ResultCount ||
            Math.Abs(result[0] - Amplitude) > Tolerance ||
            Math.Abs(result[1] - Frequency) > Tolerance ||
            Math.Abs(result[3] - Offset) > Tolerance ||
            NormalizedPhaseDifference(result[2], Phase) > Tolerance ||
            result[4] > Tolerance)
        {
            Console.Error.WriteLine(
                $"verify sine mismatch: [{string.Join(", ", result)}]");
            return 1;
        }
        Console.WriteLine("CsmFeature test passed");
        return 0;
    }

    private static double NormalizedPhaseDifference(double left, double right)
    {
        double diff = (left - right + Math.PI) % (2.0 * Math.PI);
        if (diff < 0.0)
        {
            diff += 2.0 * Math.PI;
        }
        return Math.Abs(diff - Math.PI);
    }
}
