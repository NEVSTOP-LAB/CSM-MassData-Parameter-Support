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
                string library = OperatingSystem.IsWindows()
                    ? Path.Combine(directory.FullName, "build", "win64", "csm_massdata.dll")
                    : Path.Combine(directory.FullName, "build", "linux64", "libcsm_massdata.so");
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
