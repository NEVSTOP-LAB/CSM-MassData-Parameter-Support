using System.Text;
using Csm.MassData;

namespace CsmFeature;

/// <summary>
/// 调用共享 MassData 核心的示例功能程序集，可由 .NET 程序或 LabVIEW 的 .NET 节点调用。
/// </summary>
public static class MassDataFeature
{
    public static string WriteText(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        return CsmMassData.ConvertMassDataToArgument(Encoding.UTF8.GetBytes(text));
    }

    public static string ReadText(string argument)
    {
        byte[] data = CsmMassData.ConvertArgumentToMassData(argument);
        return Encoding.UTF8.GetString(data);
    }

    public static string WriteBytes(byte[] data)
    {
        ArgumentNullException.ThrowIfNull(data);
        return CsmMassData.ConvertMassDataToArgument(data);
    }

    public static byte[] ReadBytes(string argument)
        => CsmMassData.ConvertArgumentToMassData(argument);
}
