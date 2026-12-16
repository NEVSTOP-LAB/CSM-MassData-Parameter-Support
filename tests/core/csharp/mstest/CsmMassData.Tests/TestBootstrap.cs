using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace CsmMassData.Tests;

[TestClass]
public static class TestBootstrap
{
    [AssemblyInitialize]
    public static void Initialize(TestContext context)
    {
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("CSM_MASSDATA_ARENA")))
        {
            Environment.SetEnvironmentVariable(
                "CSM_MASSDATA_ARENA",
                $"csharp-test-{Environment.ProcessId}");
        }

        if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("CSM_MASSDATA_LIBRARY")))
        {
            return;
        }

        DirectoryInfo? directory = new(AppContext.BaseDirectory);
        while (directory is not null)
        {
            string header = Path.Combine(
                directory.FullName, "core", "include", "csm_massdata.h");
            if (File.Exists(header))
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

                return;
            }

            directory = directory.Parent;
        }
    }
}
